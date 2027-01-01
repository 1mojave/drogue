use std::sync::mpsc::Sender;
use std::time::Duration;

use base64::Engine;
use base64::engine::general_purpose::STANDARD;
use serde_json::{Value, json};
use tokio::sync::mpsc::{UnboundedReceiver, UnboundedSender, unbounded_channel};
use tokio::time::{Instant, sleep, sleep_until};

use crate::diary;
use crate::model::*;
use crate::page::{Page, Said, Wire};
use crate::proto;

pub const AGENT: &str = concat!("Pullcord/", env!("CARGO_PKG_VERSION"));

#[derive(Clone, Debug)]
pub struct Upload {
    pub name: String,
    pub bytes: Vec<u8>,
}

#[derive(Debug)]
pub enum Command {
    SignIn,
    Logout,
    History { channel: Id, before: Option<Id> },
    Send { channel: Id, content: String, reply: Option<Id>, files: Vec<Upload> },
    Edit { channel: Id, message: Id, content: String },
    Delete { channel: Id, message: Id },
    React { channel: Id, message: Id, emoji: Emoji, add: bool },
    Typing(Id),
    Ack { channel: Id, message: Id },
    Watch { guild: Id, channel: Id },
    Favorites,
    Favorite { gif: FavoriteGif, add: bool },
    Gifs(String),
    Search { guild: Option<Id>, channel: Id, query: String },
    Pins(Id),
    DirectMessage(Id),
    Mentions,
    Mute { guild: Option<Id>, channel: Option<Id>, on: bool },
    ReadMany(Vec<(Id, Id)>),
    LeaveGuild(Id),
    CloseChannel(Id),
    Accept(Id),
    Unfriend(Id),
    Presence { status: String, away: bool },
}

#[derive(Debug)]
pub enum Event {
    Status(&'static str),
    SignedIn,
    SignedOut,
    Helpless,
    Rejected,
    Ready(Value),
    Dispatch(String, Value),
    History { channel: Id, before: Option<Id>, messages: Vec<Message> },
    HistoryFailed(Id),
    SendFailed { channel: Id, content: String },
    Favorites(Vec<FavoriteGif>),
    Gifs(Vec<GifResult>),
    Found { title: String, messages: Vec<Message> },
    OpenChannel(Channel),
    Notice(String),
}

#[derive(Clone)]
pub struct Outbox {
    events: Sender<Event>,
    wake: std::sync::Arc<dyn Fn() + Send + Sync>,
}

impl Outbox {
    pub fn new(events: Sender<Event>, wake: impl Fn() + Send + Sync + 'static) -> Self {
        Self { events, wake: std::sync::Arc::new(wake) }
    }

    pub fn send(&self, event: Event) {
        if self.events.send(event).is_ok() {
            (self.wake)();
        }
    }
}

pub fn local(name: &str, schemes: &[&str]) -> Option<String> {
    let local = |value: &String| {
        schemes.iter().any(|scheme| {
            value.strip_prefix(&format!("{scheme}://127.0.0.1:")).is_some_and(|rest| {
                let port = rest.split('/').next().unwrap_or_default();
                !port.is_empty() && port.bytes().all(|byte| byte.is_ascii_digit())
            })
        })
    };
    std::env::var(name).ok().filter(local)
}

#[derive(Clone)]
struct Api {
    page: Page,
}

fn explain(status: u16, body: &Value) -> String {
    if body.get("captcha_key").is_some() {
        return "Discord wants a human check that this app can't show. Do this once in the official app, then try again.".into();
    }
    match (status, body["message"].as_str()) {
        (_, Some(message)) => format!("Discord said: {message}"),
        (status, None) => format!("Discord answered with error {status}."),
    }
}

impl Api {
    async fn call(&self, method: &str, path: &str, body: Option<&Value>, files: &[Upload]) -> Result<Value, String> {
        for _ in 0..4 {
            let Some((status, body)) = self.page.request(method, path, body, files).await else {
                return Err("Couldn't reach Discord. Check your connection.".into());
            };
            if status == 429 {
                let wait = body["retry_after"].as_f64().unwrap_or(1.0).clamp(0.1, 60.0);
                sleep(Duration::from_secs_f64(wait)).await;
                continue;
            }
            if (200..300).contains(&status) {
                return Ok(body);
            }
            diary::note(&format!("{method} {} answered {status}", diary::plain(path)));
            return Err(explain(status, &body));
        }
        Err("Discord is asking this app to slow down. Try again in a minute.".into())
    }

    async fn get(&self, path: &str) -> Result<Value, String> {
        self.call("GET", path, None, &[]).await
    }

    async fn settings(&self) -> Result<Vec<u8>, String> {
        let body = self.get("/users/@me/settings-proto/2").await?;
        STANDARD.decode(body["settings"].as_str().unwrap_or_default()).map_err(|_| "Couldn't read your saved GIFs.".into())
    }

    async fn refresh(&self, gifs: &mut [FavoriteGif]) {
        let mut stale: Vec<&mut FavoriteGif> = gifs.iter_mut().filter(|gif| is_attachment(&gif.src)).collect();
        for group in stale.chunks_mut(50) {
            let urls: Vec<&str> = group.iter().map(|gif| gif.src.as_str()).collect();
            let body = json!({"attachment_urls": urls});
            let Ok(body) = self.call("POST", "/attachments/refresh-urls", Some(&body), &[]).await else { return };
            for pair in body["refreshed_urls"].as_array().into_iter().flatten() {
                let (Some(old), Some(new)) = (pair["original"].as_str(), pair["refreshed"].as_str()) else { continue };
                group.iter_mut().filter(|gif| gif.src == old).for_each(|gif| gif.src = new.to_owned());
            }
        }
    }

    async fn run(&self, command: Command, out: &Outbox) -> Result<(), String> {
        match command {
            Command::History { channel, before } => {
                let before_text = before.map(|id| format!("&before={id}")).unwrap_or_default();
                match self.get(&format!("/channels/{channel}/messages?limit=50{before_text}")).await {
                    Ok(body) => out.send(Event::History { channel, before, messages: list(&body) }),
                    Err(error) => {
                        out.send(Event::HistoryFailed(channel));
                        return Err(error);
                    }
                }
            }
            Command::Send { channel, content, reply, files } => {
                let mut body = json!({"content": content, "tts": false});
                if let Some(id) = reply {
                    body["message_reference"] = json!({"channel_id": channel.to_string(), "message_id": id.to_string()});
                }
                if !files.is_empty() {
                    let names = files.iter().enumerate().map(|(id, file)| json!({"id": id, "filename": file.name}));
                    body["attachments"] = names.collect();
                }
                let path = format!("/channels/{channel}/messages");
                if let Err(error) = self.call("POST", &path, Some(&body), &files).await {
                    out.send(Event::SendFailed { channel, content });
                    return Err(error);
                }
            }
            Command::Edit { channel, message, content } => {
                let path = format!("/channels/{channel}/messages/{message}");
                self.call("PATCH", &path, Some(&json!({"content": content})), &[]).await?;
            }
            Command::Delete { channel, message } => {
                self.call("DELETE", &format!("/channels/{channel}/messages/{message}"), None, &[]).await?;
            }
            Command::React { channel, message, emoji, add } => {
                let emoji = escape(&emoji.route());
                let path = format!("/channels/{channel}/messages/{message}/reactions/{emoji}/@me");
                self.call(if add { "PUT" } else { "DELETE" }, &path, None, &[]).await?;
            }
            Command::Typing(channel) => {
                let _ = self.call("POST", &format!("/channels/{channel}/typing"), None, &[]).await;
            }
            Command::Ack { channel, message } => {
                let path = format!("/channels/{channel}/messages/{message}/ack");
                let _ = self.call("POST", &path, Some(&json!({"token": null})), &[]).await;
            }
            Command::Favorites => {
                let mut gifs = proto::favorites(&self.settings().await?).ok_or("Couldn't read your saved GIFs.")?;
                self.refresh(&mut gifs).await;
                out.send(Event::Favorites(gifs));
            }
            Command::Favorite { gif, add } => {
                let changed = proto::with_favorite(&self.settings().await?, &gif, add)
                    .ok_or("Couldn't read your saved GIFs, so nothing was changed.")?;
                let body = json!({"settings": STANDARD.encode(&changed)});
                self.call("PATCH", "/users/@me/settings-proto/2", Some(&body), &[]).await?;
                let mut gifs = proto::favorites(&changed).unwrap_or_default();
                self.refresh(&mut gifs).await;
                out.send(Event::Favorites(gifs));
            }
            Command::Gifs(query) => {
                let path = if query.is_empty() {
                    "/gifs/trending-gifs?media_format=mp4".to_owned()
                } else {
                    format!("/gifs/search?media_format=mp4&q={}", escape(&query))
                };
                out.send(Event::Gifs(list(&self.get(&path).await?)));
            }
            Command::Search { guild, channel, query } => {
                let query_text = escape(&query);
                let path = match guild {
                    Some(guild) => format!("/guilds/{guild}/messages/search?content={query_text}"),
                    None => format!("/channels/{channel}/messages/search?content={query_text}"),
                };
                let body = self.get(&path).await?;
                let groups = body["messages"].as_array().into_iter().flatten();
                let messages = groups.filter_map(|group| list(group).into_iter().next()).collect();
                out.send(Event::Found { title: format!("Search: {query}"), messages });
            }
            Command::Pins(channel) => {
                let body = self.get(&format!("/channels/{channel}/pins")).await?;
                out.send(Event::Found { title: "Pinned messages".into(), messages: list(&body) });
            }
            Command::DirectMessage(user) => {
                let body = json!({"recipients": [user.to_string()]});
                let body = self.call("POST", "/users/@me/channels", Some(&body), &[]).await?;
                let channel = serde_json::from_value(body).map_err(|_| "Couldn't open that conversation.")?;
                out.send(Event::OpenChannel(channel));
            }
            Command::Mentions => {
                let body = self.get("/users/@me/mentions?limit=50&roles=true&everyone=true").await?;
                out.send(Event::Found { title: "Mentions".into(), messages: list(&body) });
            }
            Command::Mute { guild, channel, on } => {
                let place = guild.map_or_else(|| "@me".to_owned(), |id| id.to_string());
                let body = match channel {
                    Some(id) => json!({"channel_overrides": {id.to_string(): {"muted": on}}}),
                    None => json!({"muted": on}),
                };
                self.call("PATCH", &format!("/users/@me/guilds/{place}/settings"), Some(&body), &[]).await?;
            }
            Command::ReadMany(channels) => {
                for group in channels.chunks(100) {
                    let states: Vec<Value> = group
                        .iter()
                        .map(|(channel, message)| {
                            json!({"channel_id": channel.to_string(), "message_id": message.to_string(), "read_state_type": 0})
                        })
                        .collect();
                    self.call("POST", "/read-states/ack-bulk", Some(&json!({"read_states": states})), &[]).await?;
                }
            }
            Command::LeaveGuild(guild) => {
                let body = json!({"lurking": false});
                self.call("DELETE", &format!("/users/@me/guilds/{guild}"), Some(&body), &[]).await?;
            }
            Command::CloseChannel(channel) => {
                self.call("DELETE", &format!("/channels/{channel}"), None, &[]).await?;
            }
            Command::Accept(user) => {
                self.call("PUT", &format!("/users/@me/relationships/{user}"), Some(&json!({})), &[]).await?;
            }
            Command::Unfriend(user) => {
                self.call("DELETE", &format!("/users/@me/relationships/{user}"), None, &[]).await?;
            }
            Command::SignIn | Command::Logout | Command::Watch { .. } | Command::Presence { .. } => {}
        }
        Ok(())
    }
}

fn is_attachment(url: &str) -> bool {
    ["https://cdn.discordapp.com/", "https://media.discordapp.net/"].iter().any(|host| {
        url.strip_prefix(host).is_some_and(|path| path.starts_with("attachments/") || path.starts_with("ephemeral-attachments/"))
    })
}

pub fn escape(text: &str) -> String {
    let mut out = String::new();
    for byte in text.bytes() {
        if byte.is_ascii_alphanumeric() || b"-_.~".contains(&byte) {
            out.push(byte as char);
        } else {
            out.push_str(&format!("%{byte:02X}"));
        }
    }
    out
}

pub fn client() -> reqwest::Client {
    reqwest::Client::builder()
        .user_agent(AGENT)
        .connect_timeout(Duration::from_secs(15))
        .timeout(Duration::from_secs(60))
        .build()
        .expect("the network client should start")
}

pub async fn serve(mut commands: UnboundedReceiver<Command>, out: Outbox) {
    loop {
        let started = Instant::now();
        let Ok((page, said)) = Page::open() else {
            out.send(Event::Helpless);
            while !matches!(commands.recv().await, Some(Command::SignIn)) {
                if commands.is_closed() {
                    return;
                }
            }
            continue;
        };
        if !attend(&mut commands, &out, &page, said).await {
            return;
        }
        diary::note("The session window stopped");
        if started.elapsed() < Duration::from_secs(5) {
            out.send(Event::Helpless);
            loop {
                match commands.recv().await {
                    Some(Command::SignIn) => break,
                    Some(_) => {}
                    None => return,
                }
            }
        }
    }
}

async fn attend(commands: &mut UnboundedReceiver<Command>, out: &Outbox, page: &Page, mut said: UnboundedReceiver<Said>) -> bool {
    let api = Api { page: page.clone() };
    let mut session: Option<Session> = None;
    loop {
        tokio::select! {
            heard = said.recv() => match heard {
                Some(Said::SignedIn) => {
                    let (send, receive) = unbounded_channel();
                    let (wire, frames) = unbounded_channel();
                    let task = tokio::spawn(gateway(page.clone(), frames, receive, out.clone()));
                    session = Some(Session { send, wire, task });
                    out.send(Event::SignedIn);
                }
                Some(Said::SignedOut) => {
                    session = None;
                    out.send(Event::SignedOut);
                }
                Some(Said::Offline) => out.send(Event::Status("Can't reach Discord. Trying again…")),
                Some(Said::Wire(wire)) => {
                    if let Some(session) = &session {
                        let _ = session.wire.send(wire);
                    }
                }
                None => return true,
            },
            command = commands.recv() => match command {
                Some(Command::SignIn) => page.say("show"),
                Some(Command::Logout) => {
                    session = None;
                    page.say("forget");
                }
                Some(Command::Watch { guild, channel }) => {
                    if let Some(session) = &session {
                        let _ = session.send.send(json!({"op": 14, "d": {
                            "guild_id": guild.to_string(), "typing": true, "threads": true, "activities": true,
                            "members": [], "channels": {channel.to_string(): [[0, 99]]},
                        }}));
                    }
                }
                Some(Command::Presence { status, away }) => {
                    if let Some(session) = &session {
                        let _ = session.send.send(json!({"op": 3, "d": {
                            "status": status, "activities": [], "afk": away,
                            "since": if away { chrono::Utc::now().timestamp_millis() } else { 0 },
                        }}));
                    }
                }
                Some(command) => {
                    if session.is_some() {
                        let (api, out) = (api.clone(), out.clone());
                        tokio::spawn(async move {
                            if let Err(error) = api.run(command, &out).await {
                                out.send(Event::Notice(error));
                            }
                        });
                    }
                }
                None => return false,
            },
        }
    }
}

struct Session {
    send: UnboundedSender<Value>,
    wire: UnboundedSender<Wire>,
    task: tokio::task::JoinHandle<()>,
}

impl Drop for Session {
    fn drop(&mut self) {
        self.task.abort();
    }
}

#[derive(Default)]
struct Resume {
    session: Option<(String, String)>,
    sequence: Option<u64>,
}

enum Ended {
    Retry,
    Rejected,
}

async fn gateway(page: Page, mut frames: UnboundedReceiver<Wire>, mut outgoing: UnboundedReceiver<Value>, out: Outbox) {
    let mut resume = Resume::default();
    let mut failures = 0u32;
    loop {
        out.send(Event::Status("Connecting…"));
        let started = Instant::now();
        if let Ended::Rejected = connection(&page, &mut resume, &mut frames, &mut outgoing, &out).await {
            out.send(Event::Rejected);
            return;
        }
        failures = if started.elapsed() > Duration::from_secs(60) { 0 } else { failures + 1 };
        out.send(Event::Status("Connection lost. Reconnecting…"));
        let jitter = u64::from(std::time::UNIX_EPOCH.elapsed().map_or(0, |t| t.subsec_millis()));
        sleep(Duration::from_millis((1000 << failures.min(5)) + jitter)).await;
    }
}

async fn connection(
    page: &Page,
    resume: &mut Resume,
    frames: &mut UnboundedReceiver<Wire>,
    outgoing: &mut UnboundedReceiver<Value>,
    out: &Outbox,
) -> Ended {
    let main = local("PULLCORD_GATEWAY", &["ws"]).unwrap_or_else(|| "wss://gateway.discord.gg".into());
    let base = match &resume.session {
        Some((_, url)) if main.starts_with("wss") && url.starts_with("wss://") => url.clone(),
        _ => main,
    };
    while frames.try_recv().is_ok() {}
    page.connect(&format!("{}/?v=9&encoding=json", base.trim_end_matches('/')));
    let mut beat: Option<Duration> = None;
    let mut next = Instant::now() + Duration::from_secs(30);
    let mut acknowledged = true;
    let mut ready = false;
    loop {
        tokio::select! {
            () = sleep_until(next) => {
                let Some(every) = beat.filter(|_| acknowledged) else {
                    if beat.is_none() {
                        resume.session = None;
                    }
                    return Ended::Retry;
                };
                acknowledged = false;
                next = Instant::now() + every;
                page.transmit(json!({"op": 1, "d": resume.sequence}));
            }
            Some(payload) = outgoing.recv(), if ready => page.transmit(payload),
            wire = frames.recv() => {
                let text = match wire {
                    Some(Wire::Frame(text)) => text,
                    Some(Wire::Closed(code)) => {
                        diary::note(&format!("Gateway closed with {code}"));
                        match code {
                            4004 => return Ended::Rejected,
                            4007 | 4009 => *resume = Resume::default(),
                            _ if beat.is_none() => resume.session = None,
                            _ => {}
                        }
                        return Ended::Retry;
                    }
                    None => return Ended::Retry,
                };
                let Ok(mut packet) = serde_json::from_slice::<Value>(&text) else { continue };
                if let Some(sequence) = packet["s"].as_u64() {
                    resume.sequence = Some(sequence);
                }
                let data = packet["d"].take();
                match packet["op"].as_u64() {
                    Some(0) => {
                        let name = packet["t"].as_str().unwrap_or_default().to_owned();
                        if name == "READY" {
                            let id = data["session_id"].as_str().unwrap_or_default().to_owned();
                            let url = data["resume_gateway_url"].as_str().unwrap_or_default().to_owned();
                            resume.session = Some((id, url));
                        }
                        if name == "READY" || name == "RESUMED" {
                            ready = true;
                            diary::note(&name);
                            out.send(Event::Status("Connected"));
                        }
                        out.send(if name == "READY" { Event::Ready(data) } else { Event::Dispatch(name, data) });
                    }
                    Some(1) => next = Instant::now(),
                    Some(7) => return Ended::Retry,
                    Some(9) => {
                        diary::note("Gateway session ended");
                        if data != Value::Bool(true) {
                            *resume = Resume::default();
                        }
                        return Ended::Retry;
                    }
                    Some(10) => {
                        let every = Duration::from_millis(data["heartbeat_interval"].as_u64().unwrap_or(41_250).max(1000));
                        beat = Some(every);
                        next = Instant::now() + every / 2;
                        page.transmit(match (&resume.session, resume.sequence) {
                            (Some((session, _)), Some(sequence)) => json!({"op": 6, "d": {"session_id": session, "seq": sequence}}),
                            _ => json!({"op": 2, "d": {
                                "presence": {"status": "unknown", "since": 0, "activities": [], "afk": false},
                                "compress": false,
                            }}),
                        });
                    }
                    Some(11) => acknowledged = true,
                    _ => {}
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn escapes_for_addresses() {
        assert_eq!(escape("a b&c/👍"), "a%20b%26c%2F%F0%9F%91%8D");
        assert_eq!(escape("wow:5"), "wow%3A5");
    }

    #[test]
    fn explains_errors() {
        assert!(explain(400, &json!({"captcha_key": ["x"]})).contains("human check"));
        assert!(explain(403, &json!({"message": "Missing Access"})).contains("Missing Access"));
        assert!(explain(500, &Value::Null).contains("500"));
    }

    #[test]
    fn only_this_computer_can_replace_discord() {
        let read = |value: &str| {
            unsafe { std::env::set_var("PULLCORD_TEST_URL", value) };
            local("PULLCORD_TEST_URL", &["http"]).unwrap_or_else(|| "safe".into())
        };
        assert_eq!(read("http://127.0.0.1:9000/x"), "http://127.0.0.1:9000/x");
        assert_eq!(read("http://127.0.0.1.evil.com/"), "safe");
        assert_eq!(read("http://127.0.0.1:x@evil.com/"), "safe");
        assert_eq!(read("http://127.0.0.1:80@evil.com/"), "safe");
    }
}
