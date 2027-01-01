use std::collections::HashMap;
use std::process::Stdio;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Arc, Mutex};

use base64::Engine;
use base64::engine::general_purpose::STANDARD;
use serde_json::{Value, json};
use tokio::io::{AsyncBufReadExt, AsyncWriteExt, BufReader};
use tokio::process::Command;
use tokio::sync::mpsc::{UnboundedReceiver, UnboundedSender, unbounded_channel};
use tokio::sync::oneshot;

use crate::net::Upload;

const PART: usize = 3 << 20;

pub enum Wire {
    Frame(Vec<u8>),
    Closed(u16),
}

pub enum Said {
    SignedIn,
    SignedOut,
    Offline,
    Wire(Wire),
}

type Waiting = Arc<Mutex<HashMap<u64, oneshot::Sender<(u16, Value)>>>>;

#[derive(Clone)]
pub struct Page {
    lines: UnboundedSender<String>,
    waiting: Waiting,
    count: Arc<AtomicU64>,
}

impl Page {
    pub fn open() -> std::io::Result<(Self, UnboundedReceiver<Said>)> {
        let name = if cfg!(windows) { "pullcord-login.exe" } else { "pullcord-login" };
        let mut child = Command::new(std::env::current_exe()?.with_file_name(name))
            .arg(crate::settings::browser_folder()?)
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::null())
            .kill_on_drop(true)
            .spawn()?;
        let (Some(mut input), Some(output)) = (child.stdin.take(), child.stdout.take()) else {
            return Err(std::io::ErrorKind::BrokenPipe.into());
        };
        let (lines, mut queue) = unbounded_channel::<String>();
        let (send, said) = unbounded_channel();
        let waiting = Waiting::default();
        tokio::spawn(async move {
            while let Some(mut line) = queue.recv().await {
                line.push('\n');
                if input.write_all(line.as_bytes()).await.is_err() || input.flush().await.is_err() {
                    return;
                }
            }
        });
        let answers = waiting.clone();
        tokio::spawn(async move {
            let mut output = BufReader::with_capacity(64 << 10, output);
            loop {
                let mut line = Vec::new();
                if output.read_until(b'\n', &mut line).await.is_ok_and(|size| size > 0) {
                    while line.last().is_some_and(u8::is_ascii_whitespace) {
                        line.pop();
                    }
                    if let Some(heard) = hear(line, &answers)
                        && send.send(heard).is_err()
                    {
                        break;
                    }
                } else {
                    break;
                }
            }
            answers.lock().unwrap().clear();
            let _ = child.kill().await;
        });
        Ok((Self { lines, waiting, count: Arc::default() }, said))
    }

    pub fn say(&self, line: &str) {
        let _ = self.lines.send(line.to_owned());
    }

    pub fn connect(&self, url: &str) {
        self.say(&json!({"connect": url}).to_string());
    }

    pub fn transmit(&self, frame: Value) {
        self.say(&json!({"frame": frame}).to_string());
    }

    pub async fn request(&self, method: &str, path: &str, body: Option<&Value>, files: &[Upload]) -> Option<(u16, Value)> {
        let id = self.count.fetch_add(1, Ordering::Relaxed);
        for (at, file) in files.iter().enumerate() {
            for part in file.bytes.chunks(PART) {
                self.say(&json!({"id": id, "file": at, "part": STANDARD.encode(part)}).to_string());
            }
        }
        let names: Vec<&str> = files.iter().map(|file| file.name.as_str()).collect();
        let (send, receive) = oneshot::channel();
        self.waiting.lock().unwrap().insert(id, send);
        self.say(&json!({"id": id, "method": method, "path": path, "body": body, "names": names}).to_string());
        let limit = std::time::Duration::from_secs(if files.is_empty() { 75 } else { 630 });
        let answer = tokio::time::timeout(limit, receive).await;
        self.waiting.lock().unwrap().remove(&id);
        answer.ok()?.ok().filter(|(status, _)| *status != 0)
    }
}

fn hear(mut line: Vec<u8>, waiting: &Waiting) -> Option<Said> {
    let kind = *line.first()?;
    line.remove(0);
    Some(match kind {
        b'y' => Said::SignedIn,
        b'o' => Said::SignedOut,
        b'x' => Said::Offline,
        b'g' => Said::Wire(Wire::Frame(line)),
        b'c' => Said::Wire(Wire::Closed(std::str::from_utf8(&line).ok()?.parse().ok()?)),
        b'r' => {
            let mut answer: Value = serde_json::from_slice(&line).ok()?;
            let send = waiting.lock().unwrap().remove(&answer["id"].as_u64()?)?;
            let _ = send.send((answer["status"].as_u64()? as u16, answer["body"].take()));
            return None;
        }
        _ => return None,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn answers_reach_the_request_that_asked() {
        let waiting = Waiting::default();
        let (send, mut receive) = oneshot::channel();
        waiting.lock().unwrap().insert(7, send);
        assert!(hear(br#"r{"id":8,"status":200,"body":1}"#.to_vec(), &waiting).is_none());
        assert!(receive.try_recv().is_err());
        assert!(hear(br#"r{"id":7,"status":401,"body":{"message":"no"}}"#.to_vec(), &waiting).is_none());
        assert_eq!(receive.try_recv().unwrap(), (401, json!({"message": "no"})));
    }

    #[test]
    fn understands_what_the_window_says() {
        let waiting = Waiting::default();
        assert!(matches!(hear(b"y".to_vec(), &waiting), Some(Said::SignedIn)));
        assert!(matches!(hear(b"c4004".to_vec(), &waiting), Some(Said::Wire(Wire::Closed(4004)))));
        assert!(matches!(hear(b"g{}".to_vec(), &waiting), Some(Said::Wire(Wire::Frame(text))) if text == b"{}"));
        assert!(hear(Vec::new(), &waiting).is_none());
        assert!(hear(b"cnope".to_vec(), &waiting).is_none());
    }
}
