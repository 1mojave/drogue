use std::collections::HashMap;
use std::io::Cursor;
use std::sync::Arc;
use std::sync::mpsc::{Receiver, Sender, channel};
use std::time::Duration;

use eframe::egui::{Color32, ColorImage, Context, TextureHandle, TextureOptions};
use futures_util::StreamExt;
use image::codecs::{gif::GifDecoder, png::PngDecoder, webp::WebPDecoder};
use image::{AnimationDecoder, DynamicImage, Frames, ImageFormat, ImageReader, RgbaImage};
use openh264::OpenH264API;
use openh264::decoder::{DecodedYUV, Decoder, DecoderConfig, Flush};
use openh264::formats::YUVSource;
use tokio::runtime::Handle;
use tokio::sync::Semaphore;

const MAX_DOWNLOAD: usize = 40 << 20;
const MAX_SIDE: u32 = 1024;
const MAX_MOVING_SIDE: u32 = 360;
const MAX_CLIP_BYTES: usize = 96 << 20;
const BUDGET: usize = 384 << 20;

pub struct Clip {
    frames: Vec<(ColorImage, f64)>,
    length: f64,
}

impl Clip {
    fn new(frames: Vec<(RgbaImage, f64)>) -> Option<Self> {
        let frames: Vec<_> = frames
            .into_iter()
            .map(|(image, seconds)| {
                let size = [image.width() as usize, image.height() as usize];
                (ColorImage::from_rgba_unmultiplied(size, image.as_raw()), seconds.max(0.02))
            })
            .collect();
        let length = frames.iter().map(|(_, seconds)| seconds).sum();
        (!frames.is_empty()).then_some(Self { frames, length })
    }

    fn bytes(&self) -> usize {
        self.frames.iter().map(|(image, _)| image.width() * image.height() * 4).sum()
    }

    fn at(&self, time: f64) -> (usize, f64) {
        let mut left = time.rem_euclid(self.length);
        for (index, (_, seconds)) in self.frames.iter().enumerate() {
            if left < *seconds {
                return (index, seconds - left);
            }
            left -= seconds;
        }
        (0, self.frames[0].1)
    }
}

enum State {
    Loading,
    Failed,
    Ready { clip: Clip, texture: TextureHandle, shown: usize },
}

struct Entry {
    state: State,
    used: f64,
}

pub enum Look {
    Loading,
    Failed,
    Ready(TextureHandle),
}

pub struct Media {
    entries: HashMap<String, Entry>,
    http: reqwest::Client,
    runtime: Handle,
    slots: Arc<Semaphore>,
    send: Sender<(String, Option<Clip>)>,
    receive: Receiver<(String, Option<Clip>)>,
}

fn allowed(url: &str) -> bool {
    url.starts_with("https://")
}

impl Media {
    pub fn new(runtime: Handle) -> Self {
        let (send, receive) = channel();
        let http = crate::net::client();
        Self { entries: HashMap::new(), http, runtime, slots: Arc::new(Semaphore::new(8)), send, receive }
    }

    pub fn collect(&mut self, ctx: &Context) {
        while let Ok((url, clip)) = self.receive.try_recv() {
            let state = match clip {
                Some(clip) => {
                    let texture = ctx.load_texture(&url, clip.frames[0].0.clone(), TextureOptions::LINEAR);
                    State::Ready { clip, texture, shown: 0 }
                }
                None => State::Failed,
            };
            self.entries.insert(url, Entry { state, used: ctx.input(|input| input.time) });
        }
        self.trim(ctx);
    }

    fn trim(&mut self, ctx: &Context) {
        let size = |entry: &Entry| if let State::Ready { clip, .. } = &entry.state { clip.bytes() } else { 0 };
        let mut total: usize = self.entries.values().map(size).sum();
        if total <= BUDGET {
            return;
        }
        let now = ctx.input(|input| input.time);
        let mut old: Vec<(String, f64, usize)> = self
            .entries
            .iter()
            .filter(|(_, entry)| now - entry.used > 2.0)
            .map(|(url, entry)| (url.clone(), entry.used, size(entry)))
            .collect();
        old.sort_by(|a, b| a.1.total_cmp(&b.1));
        for (url, _, bytes) in old {
            if total <= BUDGET {
                break;
            }
            self.entries.remove(&url);
            total -= bytes;
        }
    }

    pub fn retry(&mut self, url: &str) {
        self.entries.remove(url);
    }

    pub fn get(&mut self, ctx: &Context, url: &str, play: bool) -> Look {
        let now = ctx.input(|input| input.time);
        if let Some(entry) = self.entries.get_mut(url) {
            entry.used = now;
            return match &mut entry.state {
                State::Loading => Look::Loading,
                State::Failed => Look::Failed,
                State::Ready { clip, texture, shown } => {
                    if clip.frames.len() > 1 && play {
                        let (index, left) = clip.at(now);
                        if index != *shown {
                            texture.set(clip.frames[index].0.clone(), TextureOptions::LINEAR);
                            *shown = index;
                        }
                        ctx.request_repaint_after(Duration::from_secs_f64(left.max(0.005)));
                    }
                    Look::Ready(texture.clone())
                }
            };
        }
        let state = if allowed(url) { State::Loading } else { State::Failed };
        self.entries.insert(url.to_owned(), Entry { state, used: now });
        if !allowed(url) {
            return Look::Failed;
        }
        let (url, http, slots) = (url.to_owned(), self.http.clone(), self.slots.clone());
        let (send, ctx) = (self.send.clone(), ctx.clone());
        self.runtime.spawn(async move {
            let Ok(_slot) = slots.acquire_owned().await else { return };
            let clip = match download(&http, &url).await {
                Some(bytes) => tokio::task::spawn_blocking(move || decode(&bytes)).await.ok().flatten(),
                None => None,
            };
            if send.send((url, clip)).is_ok() {
                ctx.request_repaint();
            }
        });
        Look::Loading
    }
}

async fn download(http: &reqwest::Client, url: &str) -> Option<Vec<u8>> {
    let response = http.get(url).send().await.ok()?.error_for_status().ok()?;
    if response.content_length().is_some_and(|length| length > MAX_DOWNLOAD as u64) {
        return None;
    }
    let mut bytes = Vec::new();
    let mut stream = response.bytes_stream();
    while let Some(chunk) = stream.next().await {
        bytes.extend_from_slice(&chunk.ok()?);
        if bytes.len() > MAX_DOWNLOAD {
            return None;
        }
    }
    Some(bytes)
}

fn shrink(image: RgbaImage, side: u32) -> RgbaImage {
    if image.width().max(image.height()) <= side {
        return image;
    }
    DynamicImage::ImageRgba8(image).thumbnail(side, side).into_rgba8()
}

pub fn decode(bytes: &[u8]) -> Option<Clip> {
    if bytes.get(4..8) == Some(b"ftyp") {
        return Clip::new(video(bytes)?);
    }
    let frames = match image::guess_format(bytes).ok()? {
        ImageFormat::Gif => moving(GifDecoder::new(Cursor::new(bytes)).ok()?.into_frames()),
        ImageFormat::WebP => {
            let decoder = WebPDecoder::new(Cursor::new(bytes)).ok()?;
            if decoder.has_animation() { moving(decoder.into_frames()) } else { Vec::new() }
        }
        ImageFormat::Png => {
            let decoder = PngDecoder::new(Cursor::new(bytes)).ok()?;
            if decoder.is_apng().unwrap_or(false) { moving(decoder.apng().ok()?.into_frames()) } else { Vec::new() }
        }
        _ => Vec::new(),
    };
    if !frames.is_empty() {
        return Clip::new(frames);
    }
    let image = ImageReader::new(Cursor::new(bytes)).with_guessed_format().ok()?.decode().ok()?;
    Clip::new(vec![(shrink(image.into_rgba8(), MAX_SIDE), 1.0)])
}

fn moving(frames: Frames) -> Vec<(RgbaImage, f64)> {
    let mut out = Vec::new();
    let mut total = 0;
    for frame in frames {
        let Ok(frame) = frame else { break };
        let (top, bottom) = frame.delay().numer_denom_ms();
        let seconds = f64::from(top) / f64::from(bottom.max(1)) / 1000.0;
        let image = shrink(frame.into_buffer(), MAX_MOVING_SIDE);
        total += image.as_raw().len();
        out.push((image, if seconds < 0.011 { 0.1 } else { seconds }));
        if total > MAX_CLIP_BYTES {
            break;
        }
    }
    out
}

fn video(bytes: &[u8]) -> Option<Vec<(RgbaImage, f64)>> {
    let mp4 = re_mp4::Mp4::read_bytes(bytes).ok()?;
    let track = mp4.tracks().values().find(|track| track.kind == Some(re_mp4::TrackKind::Video))?;
    let config = track.raw_codec_config(&mp4)?;
    let (prefix, header) = stream_header(&config)?;
    let count = track.samples.len().max(1);
    let seconds = track.duration as f64 / track.timescale.max(1) as f64 / count as f64;
    let seconds = if (0.005..1.0).contains(&seconds) { seconds } else { 1.0 / 25.0 };
    let config = DecoderConfig::new().flush_after_decode(Flush::NoFlush);
    let mut decoder = Decoder::with_api_config(OpenH264API::from_source(), config).ok()?;
    let mut out = Vec::new();
    let mut total = 0;
    let mut packet = header;
    for sample in &track.samples {
        let mut data = bytes.get(sample.byte_range())?;
        while data.len() > prefix {
            let (length, rest) = data.split_at(prefix);
            let length = length.iter().fold(0usize, |all, byte| all << 8 | usize::from(*byte));
            let Some(unit) = rest.get(..length) else { break };
            packet.extend_from_slice(&[0, 0, 0, 1]);
            packet.extend_from_slice(unit);
            data = &rest[length..];
        }
        match decoder.decode(&packet) {
            Ok(Some(picture)) => {
                let image = rgba(&picture)?;
                total += image.as_raw().len();
                out.push((image, seconds));
            }
            Ok(None) => {}
            Err(_error) => {
                #[cfg(test)]
                println!("sample {} failed: {_error}", sample.id);
            }
        }
        packet.clear();
        if total > MAX_CLIP_BYTES {
            return Some(out);
        }
    }
    for picture in decoder.flush_remaining().unwrap_or_default() {
        out.push((rgba(&picture)?, seconds));
    }
    Some(out)
}

fn rgba(picture: &DecodedYUV<'_>) -> Option<RgbaImage> {
    let (width, height) = picture.dimensions();
    let mut data = vec![0; width * height * 4];
    picture.write_rgba8(&mut data);
    Some(shrink(RgbaImage::from_raw(width as u32, height as u32, data)?, MAX_MOVING_SIDE))
}

fn stream_header(config: &[u8]) -> Option<(usize, Vec<u8>)> {
    let prefix = usize::from(config.get(4)? & 3) + 1;
    let mut out = Vec::new();
    let mut at = 6;
    let mut sets = usize::from(config.get(5)? & 31);
    for round in 0..2 {
        for _ in 0..sets {
            let length = usize::from(u16::from_be_bytes([*config.get(at)?, *config.get(at + 1)?]));
            out.extend_from_slice(&[0, 0, 0, 1]);
            out.extend_from_slice(config.get(at + 2..at + 2 + length)?);
            at += 2 + length;
        }
        if round == 0 {
            sets = usize::from(*config.get(at)?);
            at += 1;
        }
    }
    Some((prefix, out))
}

pub fn encode_png(image: &ColorImage) -> Option<Vec<u8>> {
    let pixels: Vec<u8> = image.pixels().iter().flat_map(Color32::to_srgba_unmultiplied).collect();
    let image = RgbaImage::from_raw(image.width() as u32, image.height() as u32, pixels)?;
    let mut out = Cursor::new(Vec::new());
    image.write_to(&mut out, ImageFormat::Png).ok()?;
    Some(out.into_inner())
}

#[cfg(test)]
mod tests {
    use super::*;
    use image::{Delay, Frame, codecs::gif::GifEncoder};

    fn animated() -> Vec<u8> {
        let mut out = Vec::new();
        let mut encoder = GifEncoder::new(&mut out);
        for shade in [0, 120, 240] {
            let image = RgbaImage::from_pixel(8, 6, image::Rgba([shade, 0, 0, 255]));
            encoder.encode_frame(Frame::from_parts(image, 0, 0, Delay::from_numer_denom_ms(100, 1))).unwrap();
        }
        drop(encoder);
        out
    }

    #[test]
    fn plays_every_gif_frame_in_order() {
        let clip = decode(&animated()).unwrap();
        assert_eq!(clip.frames.len(), 3);
        assert!((clip.length - 0.3).abs() < 1e-6);
        assert_eq!([0.05, 0.15, 0.25, 0.35].map(|time| clip.at(time).0), [0, 1, 2, 0]);
    }

    #[test]
    fn shrinks_large_pictures() {
        let mut out = Cursor::new(Vec::new());
        RgbaImage::new(3000, 1500).write_to(&mut out, ImageFormat::Png).unwrap();
        let clip = decode(&out.into_inner()).unwrap();
        assert_eq!((clip.frames[0].0.width(), clip.frames[0].0.height()), (1024, 512));
    }

    #[test]
    fn broken_files_fail_quietly() {
        assert!(decode(b"").is_none());
        assert!(decode(b"\0\0\0\x18ftypmp42nonsense").is_none());
        assert!(decode(&animated()[..20]).is_none());
        assert!(stream_header(&[1, 2, 3, 4, 255, 225, 0, 200, 1]).is_none());
    }

    #[test]
    fn only_loads_secure_addresses() {
        assert!(allowed("https://cdn.discordapp.com/x.png"));
        assert!(!allowed("http://192.168.0.1/x.png") && !allowed("file:///etc/passwd"));
    }

    #[test]
    #[ignore = "needs a folder of GIFs and videos in PULLCORD_TEST_MEDIA"]
    fn plays_real_files() {
        for file in std::fs::read_dir(std::env::var("PULLCORD_TEST_MEDIA").unwrap()).unwrap() {
            let path = file.unwrap().path();
            let started = std::time::Instant::now();
            let clip = decode(&std::fs::read(&path).unwrap()).unwrap();
            let (first, _) = &clip.frames[0];
            println!(
                "{} {} frames {:.2}s {}x{} in {} ms",
                path.file_name().unwrap().display(),
                clip.frames.len(),
                clip.length,
                first.width(),
                first.height(),
                started.elapsed().as_millis(),
            );
            assert!(first.pixels().iter().any(|pixel| *pixel != first.pixels()[0]));
        }
    }
}
