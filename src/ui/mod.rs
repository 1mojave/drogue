mod chat;
mod message;
mod pages;
mod picker;
mod sidebar;
mod theme;

use std::collections::{HashMap, HashSet};
use std::process::{Command as Process, Stdio};
use std::sync::mpsc::{Receiver, channel};
use std::time::{Duration, Instant};

use eframe::egui::{
    self, Button, CentralPanel, Context, Frame, Key, KeyboardShortcut, Label, Modal, Modifiers, Panel,
    RichText, ScrollArea, Sense, TextEdit, Ui, vec2,
};
use serde_json::Value;
use tokio::sync::mpsc::{UnboundedSender, unbounded_channel};

use crate::media::Media;
use crate::model::*;
use crate::net::{self, Command, Event, Outbox, Upload};
use crate::settings::{self, Kept, Page, Place, Settings, Tab};
use crate::store::Store;
use message::Paint;
use pages::{Alert, Ask, Naming};
use picker::Picker;
use theme::Palette;

pub enum Action {
    Open(Id),
    OpenTab(Id),
    OpenBehind(Id),
    Visit(Page),
    Switch(usize),
    Step(bool),
    NewTab,
    Duplicate(usize),
    CloseOthers(usize),
    Close(usize),
    Menu(Message, egui::Pos2),
    Select { channel: Id, message: Id },
    Mute { guild: Option<Id>, channel: Option<Id>, on: bool },
    ReadGuild(Id),
    Ask(Ask),
    Name(Naming),
    Bookmark { folder: usize, channel: Id, add: bool },
    ShiftBookmark { folder: usize, channel: Id, up: bool },
    Details(Id),
    Ignore(Id),
    Accept(Id),
    Mentions,
    Dismiss(Option<usize>),
    Browse(String),
    Preview { url: String, width: u32, height: u32 },
    Favorite { gif: FavoriteGif, add: bool },
    React { channel: Id, message: Id, emoji: Emoji, add: bool },
    PickEmoji(Option<(Id, Id)>),
    PickGif,
    InsertEmoji(Emoji),
    SendGif(String),
    Reply(Message),
    Edit(Message),
    AskDelete(Message),
    Copy(String),
    Person(Id),
    Older(Id),
    Submit(Id),
    Attach(Id),
    Pins(Id),
    Search { channel: Id, query: String },
    MarkRead(Id),
}

#[derive(Default)]
pub struct View {
    pub draft: String,
    pub reply: Option<(Id, String)>,
    pub editing: Option<Id>,
    pub files: Vec<Upload>,
    pub heights: HashMap<Id, f32>,
    pub width: f32,
    pub first: Id,
    pub anchor: Option<(Id, f32)>,
    pub jump: Option<f32>,
    pub end: f32,
    pub bottom: bool,
    pub fresh: Option<Id>,
    pub typed: Option<Instant>,
    pub focus: bool,
    pub search: String,
    pub selected: Option<Id>,
    pub offset: f32,
    pub page: f32,
}

pub struct App {
    _runtime: tokio::runtime::Runtime,
    commands: UnboundedSender<Command>,
    events: Receiver<Event>,
    store: Store,
    media: Media,
    settings: Settings,
    saved: Settings,
    saved_at: Instant,
    colors: Palette,
    signed: bool,
    ready: bool,
    status: &'static str,
    token: String,
    note: String,
    helper: Option<Receiver<Result<String, String>>>,
    views: HashMap<Id, View>,
    revealed: HashSet<Id>,
    favorites: Vec<FavoriteGif>,
    favorites_known: bool,
    picker: Option<Picker>,
    found: Option<(String, Vec<Message>)>,
    preview: Option<(String, u32, u32)>,
    deleting: Option<Message>,
    switcher: Option<(String, usize)>,
    notices: Vec<(String, Instant)>,
    show_settings: bool,
    show_about: bool,
    closed: Vec<Tab>,
    alerts: Vec<Alert>,
    menu_for: Option<(Message, egui::Pos2)>,
    ask: Option<Ask>,
    naming: Option<(Naming, String)>,
    details: Option<Id>,
    friends: u8,
    touched: f64,
    away: bool,
    actions: Vec<Action>,
    attached: (std::sync::mpsc::Sender<(Id, Upload)>, Receiver<(Id, Upload)>),
}

const REST_AFTER: f64 = 300.0;
const SEND: KeyboardShortcut = KeyboardShortcut::new(Modifiers::NONE, Key::Enter);
const MAX_FILE: u64 = 500 << 20;

impl App {
    pub fn new(ctx: &Context) -> Self {
        let runtime = tokio::runtime::Builder::new_multi_thread()
            .worker_threads(2)
            .max_blocking_threads(4)
            .enable_all()
            .build()
            .expect("the background worker should start");
        let (commands, receive) = unbounded_channel();
        let (send, events) = channel();
        let wake = ctx.clone();
        runtime.spawn(net::serve(receive, Outbox::new(send, move || wake.request_repaint())));
        let mut settings = settings::load();
        if !settings.restore_tabs {
            settings.tabs.clear();
        }
        theme::apply(ctx, settings.theme);
        scroll_speed(ctx, settings.scroll_speed);
        ctx.set_zoom_factor(settings.scale.clamp(0.6, 2.5));
        let mut app = Self {
            media: Media::new(runtime.handle().clone()),
            _runtime: runtime,
            commands,
            events,
            store: Store::default(),
            colors: theme::palette(settings.theme),
            saved: settings.clone(),
            settings,
            saved_at: Instant::now(),
            signed: false,
            ready: false,
            status: "Signed out",
            token: String::new(),
            note: String::new(),
            helper: None,
            views: HashMap::new(),
            revealed: HashSet::new(),
            favorites: Vec::new(),
            favorites_known: false,
            picker: None,
            found: None,
            preview: None,
            deleting: None,
            switcher: None,
            notices: Vec::new(),
            show_settings: false,
            show_about: false,
            closed: Vec::new(),
            alerts: Vec::new(),
            menu_for: None,
            ask: None,
            naming: None,
            details: None,
            friends: 0,
            touched: 0.0,
            away: false,
            actions: Vec::new(),
            attached: channel(),
        };
        if let Some(token) = settings::load_token() {
            app.sign_in(token);
        }
        app
    }

    fn command(&self, command: Command) {
        let _ = self.commands.send(command);
    }

    fn notice(&mut self, text: impl Into<String>) {
        let text = text.into();
        self.notices.retain(|(old, _)| *old != text);
        self.notices.push((text, Instant::now()));
    }

    fn sign_in(&mut self, token: String) {
        self.signed = true;
        self.note.clear();
        self.command(Command::Login(token));
    }

    fn accept_token(&mut self, token: &str) {
        let token = token.trim().trim_matches('"').to_owned();
        if token.len() < 20 || token.contains(char::is_whitespace) {
            self.note = "That doesn't look like a Discord token.".into();
            return;
        }
        match settings::save_token(&token) {
            Kept::Keyring => {}
            Kept::File => self.notice("No system keyring found. Your sign-in is saved in a file only your account can read."),
            Kept::Nowhere => self.notice("Couldn't save your sign-in, so you'll need to sign in again next time."),
        }
        self.sign_in(token);
    }

    fn sign_out(&mut self) {
        settings::forget_token();
        self.command(Command::Logout);
        self.signed = false;
        self.ready = false;
        self.store = Store::default();
        self.views.clear();
        self.favorites.clear();
        self.favorites_known = false;
        self.picker = None;
        self.found = None;
        self.settings.tabs.clear();
        self.closed.clear();
        self.alerts.clear();
        self.menu_for = None;
        self.ask = None;
        self.naming = None;
        self.details = None;
    }

    fn open_helper(&mut self, ctx: &Context) {
        let (send, receive) = channel();
        self.helper = Some(receive);
        self.note.clear();
        let ctx = ctx.clone();
        std::thread::spawn(move || {
            let run = || -> Result<String, String> {
                let missing = "The sign-in window couldn't open. On Debian, install it with: sudo apt install libwebkit2gtk-4.1-0. Or paste a token below.";
                let name = if cfg!(windows) { "pullcord-login.exe" } else { "pullcord-login" };
                let path = std::env::current_exe().map_err(|_| missing)?.with_file_name(name);
                let output = Process::new(path)
                    .stdin(Stdio::null())
                    .stderr(Stdio::null())
                    .output()
                    .map_err(|_| missing)?;
                let token = String::from_utf8_lossy(&output.stdout).trim().to_owned();
                match (output.status.success(), token.is_empty()) {
                    (true, false) => Ok(token),
                    (true, true) => Err("The sign-in window was closed before you signed in.".into()),
                    _ => Err(missing.into()),
                }
            };
            let _ = send.send(run());
            ctx.request_repaint();
        });
    }

    fn covered(&self) -> bool {
        self.preview.is_some()
            || self.deleting.is_some()
            || self.switcher.is_some()
            || self.picker.is_some()
            || self.ask.is_some()
            || self.naming.is_some()
    }

    fn place(&self) -> Place {
        self.settings.tabs.get(self.settings.active).map_or(Place::Page(Page::Blank), |tab| tab.place)
    }

    fn active(&self) -> Option<Id> {
        if let Place::Channel(id) = self.place() { Some(id) } else { None }
    }

    fn open(&mut self, id: Id, new_tab: bool) {
        self.go(Place::Channel(id), new_tab);
    }

    fn go(&mut self, place: Place, new_tab: bool) {
        let tabs = &mut self.settings.tabs;
        let reuse = self.settings.reuse_tabs || matches!(place, Place::Page(_));
        let known = tabs.iter().position(|tab| tab.place == place).filter(|_| reuse);
        if let Some(at) = known {
            self.settings.active = at;
        } else if new_tab || tabs.is_empty() {
            tabs.push(place.into());
            self.settings.active = tabs.len() - 1;
        } else {
            self.settings.active = self.settings.active.min(tabs.len() - 1);
            tabs[self.settings.active].go(place);
        }
        self.arrive();
    }

    fn switch(&mut self, at: usize) {
        if at < self.settings.tabs.len() {
            self.settings.active = at;
            self.arrive();
        }
    }

    fn drop_lost_places(&mut self) {
        let channels = &self.store.channels;
        let known = |place: &Place| match place {
            Place::Channel(id) => channels.contains_key(id),
            Place::Page(_) => true,
        };
        let before = self.place();
        let kept = self.settings.tabs.iter().take(self.settings.active).filter(|tab| known(&tab.place)).count();
        let tabs = &mut self.settings.tabs;
        for list in [&mut *tabs, &mut self.closed] {
            list.retain(|tab| known(&tab.place));
            list.iter_mut().for_each(|tab| tab.forget(known));
        }
        self.settings.active = kept.min(self.settings.tabs.len().saturating_sub(1));
        if self.place() != before {
            self.arrive();
        }
    }

    fn step(&mut self, back: bool) {
        if self.found.take().is_some() && back {
            return;
        }
        if self.settings.tabs.get_mut(self.settings.active).is_some_and(|tab| tab.step(back)) {
            self.arrive();
        }
    }

    fn arrive(&mut self) {
        self.found = None;
        if let Some(id) = self.active() {
            self.enter(id);
        }
    }

    fn own_status(&self) -> &str {
        match self.store.status(self.store.me.id) {
            "offline" | "unknown" => "online",
            status => status,
        }
    }

    fn set_status(&mut self, status: String, away: bool) {
        self.store.presence.insert(self.store.me.id, status.clone());
        self.command(Command::Presence { status, away });
    }

    fn rest(&mut self, ctx: &Context) {
        let (now, busy) = ctx.input(|input| (input.time, !input.events.is_empty()));
        if busy || self.touched == 0.0 {
            self.touched = now;
            if std::mem::take(&mut self.away) {
                self.set_status(self.settings.presence.clone().unwrap_or_else(|| "online".into()), false);
            }
        } else if self.settings.auto_idle && !self.away && self.own_status() == "online" {
            let left = REST_AFTER - (now - self.touched);
            if left > 0.0 {
                ctx.request_repaint_after(Duration::from_secs_f64(left + 0.1));
            } else {
                self.away = true;
                self.set_status("idle".into(), true);
            }
        }
    }

    fn name_rules(&mut self) {
        self.store.aliases = self.settings.names.clone();
        self.store.plain = !self.settings.nicknames;
    }

    fn alert(&mut self, alert: Alert) {
        if self.settings.notifications {
            notify(alert.title.clone(), alert.body.clone());
        }
        self.alerts.insert(0, alert);
        self.alerts.truncate(200);
    }

    fn seen(&mut self, channel: Id) {
        self.alerts.retain(|alert| alert.place != Place::Channel(channel));
    }

    fn enter(&mut self, id: Id) {
        let last = self.store.reads.get(&id).map(|read| read.last);
        let fresh = last.filter(|_| self.store.unread(id));
        let view = self.views.entry(id).or_default();
        view.fresh = fresh;
        view.focus = true;
        view.bottom = true;
        if let Some(guild) = self.store.channels.get(&id).and_then(|channel| channel.guild_id) {
            self.command(Command::Watch { guild, channel: id });
        }
        let log = self.store.logs.entry(id).or_default();
        if !log.loaded && !log.loading {
            log.loading = true;
            self.command(Command::History { channel: id, before: None });
        }
    }

    fn close_tab(&mut self, at: usize) {
        if at >= self.settings.tabs.len() {
            return;
        }
        self.closed.push(self.settings.tabs.remove(at));
        if self.closed.len() > 30 {
            self.closed.remove(0);
        }
        if self.settings.active > at || self.settings.active >= self.settings.tabs.len() {
            self.settings.active = self.settings.active.saturating_sub(1);
        }
        self.arrive();
    }

    fn reading(&self, ctx: &Context, channel: Id) -> bool {
        self.active() == Some(channel)
            && self.found.is_none()
            && ctx.input(|input| input.viewport().focused.unwrap_or(true))
            && self.views.get(&channel).is_some_and(|view| view.bottom)
    }

    fn receive(&mut self, ctx: &Context) {
        while let Ok(event) = self.events.try_recv() {
            match event {
                Event::Status(status) => self.status = status,
                Event::Rejected => {
                    self.sign_out();
                    self.note = "Discord didn't accept that sign-in. Please sign in again.".into();
                }
                Event::Ready(data) => {
                    self.store = Store::from_ready(&data);
                    self.ready = true;
                    self.name_rules();
                    self.drop_lost_places();
                    self.settings.active = self.settings.active.min(self.settings.tabs.len().saturating_sub(1));
                    if let Some(id) = self.active() {
                        self.enter(id);
                    }
                    self.command(Command::Favorites);
                    if let Some(status) = self.settings.presence.clone() {
                        self.set_status(status, self.away);
                    }
                }
                Event::Dispatch(name, data) => self.dispatch(ctx, &name, &data),
                Event::History { channel, before, messages } => self.store.add_history(channel, before, messages),
                Event::HistoryFailed(channel) => {
                    if let Some(log) = self.store.logs.get_mut(&channel) {
                        log.loading = false;
                        log.loaded = true;
                        log.complete = true;
                    }
                }
                Event::SendFailed { channel, content } => {
                    let view = self.views.entry(channel).or_default();
                    if view.draft.is_empty() {
                        view.draft = content;
                    }
                }
                Event::Favorites(gifs) => {
                    self.favorites = gifs;
                    self.favorites_known = true;
                }
                Event::Gifs(gifs) => {
                    if let Some(picker) = &mut self.picker {
                        picker.results = Some(gifs);
                    }
                }
                Event::Found { title, messages } => self.found = Some((title, messages)),
                Event::OpenChannel(channel) => {
                    let id = channel.id;
                    self.store.add_channel(channel);
                    self.open(id, false);
                }
                Event::Notice(text) => self.notice(text),
            }
        }
        if let Some(result) = self.helper.as_ref().and_then(|helper| helper.try_recv().ok()) {
            self.helper = None;
            match result {
                Ok(token) => self.accept_token(&token),
                Err(error) => self.note = error,
            }
        }
        while let Ok((channel, file)) = self.attached.1.try_recv() {
            self.views.entry(channel).or_default().files.push(file);
        }
    }

    fn dispatch(&mut self, ctx: &Context, name: &str, data: &Value) {
        let channel = id_of(&data["channel_id"]).unwrap_or_default();
        let guild = id_of(&data["guild_id"]);
        let item = id_of(&data["id"]).unwrap_or_default();
        match name {
            "MESSAGE_CREATE" => {
                let Ok(message) = serde_json::from_value::<Message>(data.clone()) else { return };
                let reading = self.reading(ctx, channel);
                let id = message.id;
                let ignored = self.settings.ignored.contains(&message.author.id);
                let title = self.store.name_in(guild, message.author.id).unwrap_or_else(|| message.author.display().into());
                let content = if message.content.is_empty() { "Sent an attachment".into() } else { message.content.clone() };
                if self.store.add_message(message, reading) && !ignored {
                    let place = self.store.channels.get(&channel).filter(|channel| !channel.is_dm());
                    let title = place.map_or(title.clone(), |place| format!("{title} in #{}", place.name));
                    self.alert(Alert { place: Place::Channel(channel), title, body: content.chars().take(240).collect(), message: id });
                }
                if reading {
                    self.command(Command::Ack { channel, message: id });
                }
            }
            "MESSAGE_UPDATE" => self.store.edit_message(data),
            "MESSAGE_DELETE" => self.store.delete_message(channel, item),
            "MESSAGE_DELETE_BULK" => {
                for id in data["ids"].as_array().into_iter().flatten().filter_map(id_of) {
                    self.store.delete_message(channel, id);
                }
            }
            "MESSAGE_REACTION_ADD" | "MESSAGE_REACTION_REMOVE" => {
                let emoji = serde_json::from_value(data["emoji"].clone()).unwrap_or_default();
                let message = id_of(&data["message_id"]).unwrap_or_default();
                let user = id_of(&data["user_id"]).unwrap_or_default();
                self.store.react(channel, message, user, &emoji, name.ends_with("ADD"));
            }
            "MESSAGE_ACK" => {
                let last = id_of(&data["message_id"]).unwrap_or_default();
                let mentions = data["mention_count"].as_u64().unwrap_or_default() as u32;
                self.store.reads.insert(channel, crate::store::Read { last, mentions });
                self.seen(channel);
            }
            "TYPING_START" => {
                if let (Some(guild), Ok(member)) = (guild, serde_json::from_value::<Member>(data["member"].clone())) {
                    self.store.add_member(guild, member);
                }
                let user = id_of(&data["user_id"]).unwrap_or_default();
                self.store.typing.entry(channel).or_default().insert(user, Instant::now());
                ctx.request_repaint_after(Duration::from_secs(10));
            }
            "GUILD_CREATE" | "GUILD_UPDATE" => self.store.add_guild(data),
            "GUILD_DELETE" if data["unavailable"].as_bool() != Some(true) => {
                self.store.remove_guild(item);
                self.drop_lost_places();
            }
            "GUILD_ROLE_CREATE" | "GUILD_ROLE_UPDATE" => {
                if let (Some(guild), Ok(role)) = (
                    guild.and_then(|id| self.store.guilds.get_mut(&id)),
                    serde_json::from_value::<Role>(data["role"].clone()),
                ) {
                    guild.roles.retain(|old| old.id != role.id);
                    guild.roles.push(role);
                }
            }
            "GUILD_ROLE_DELETE" => {
                if let Some(guild) = guild.and_then(|id| self.store.guilds.get_mut(&id)) {
                    guild.roles.retain(|role| Some(role.id) != id_of(&data["role_id"]));
                }
            }
            "GUILD_EMOJIS_UPDATE" => {
                if let Some(guild) = guild.and_then(|id| self.store.guilds.get_mut(&id)) {
                    guild.emojis = list(&data["emojis"]);
                }
            }
            "GUILD_MEMBER_UPDATE" => {
                if let (Some(guild), Ok(member)) = (guild, serde_json::from_value::<Member>(data.clone())) {
                    self.store.add_member(guild, member);
                }
            }
            "GUILD_MEMBER_LIST_UPDATE" => self.store.update_members(data),
            "CHANNEL_CREATE" | "CHANNEL_UPDATE" | "THREAD_CREATE" | "THREAD_UPDATE" => {
                if let Ok(channel) = serde_json::from_value(data.clone()) {
                    self.store.add_channel(channel);
                }
            }
            "THREAD_LIST_SYNC" => {
                for mut thread in list::<Channel>(&data["threads"]) {
                    thread.guild_id = guild;
                    self.store.add_channel(thread);
                }
            }
            "CHANNEL_DELETE" | "THREAD_DELETE" => {
                self.store.channels.remove(&item);
                self.drop_lost_places();
            }
            "PRESENCE_UPDATE" => self.store.see(data),
            "SESSIONS_REPLACE" => self.store.see_self(data, &Value::Null),
            "READY_SUPPLEMENTAL" => {
                for presence in data["merged_presences"]["friends"].as_array().into_iter().flatten() {
                    self.store.see(presence);
                }
            }
            "RELATIONSHIP_ADD" => {
                if let Some((user, 3)) = self.store.relate(data)
                    && self.settings.friend_alerts
                {
                    let name = self.store.name_in(None, user).unwrap_or_else(|| "Someone".into());
                    let body = format!("{name} wants to be friends");
                    self.alert(Alert { place: Place::Page(Page::Friends), title: "Friend request".into(), body, message: 0 });
                }
            }
            "RELATIONSHIP_REMOVE" => {
                self.store.relations.remove(&item);
            }
            "USER_GUILD_SETTINGS_UPDATE" => self.store.apply_guild_setting(data),
            "USER_SETTINGS_PROTO_UPDATE" if data["settings"]["type"].as_u64() == Some(2) => {
                self.command(Command::Favorites);
            }
            _ => {}
        }
    }

    fn paint(&mut self, guild: Option<Id>) -> Paint<'_> {
        Paint {
            store: &self.store,
            media: &mut self.media,
            settings: &self.settings,
            favorites: &self.favorites,
            revealed: &mut self.revealed,
            actions: &mut self.actions,
            colors: self.colors,
            guild,
        }
    }

    fn act(&mut self, ctx: &Context) {
        for action in std::mem::take(&mut self.actions) {
            match action {
                Action::Open(id) => self.open(id, false),
                Action::OpenTab(id) => self.open(id, true),
                Action::OpenBehind(id) => self.settings.tabs.push(Place::Channel(id).into()),
                Action::Visit(page) => self.go(Place::Page(page), true),
                Action::Switch(at) => self.switch(at),
                Action::Step(back) => self.step(back),
                Action::NewTab => {
                    self.settings.tabs.push(Place::Page(Page::Blank).into());
                    self.switch(self.settings.tabs.len() - 1);
                }
                Action::Duplicate(at) => {
                    if let Some(tab) = self.settings.tabs.get(at).cloned() {
                        self.settings.tabs.insert(at + 1, tab);
                        self.switch(at + 1);
                    }
                }
                Action::CloseOthers(at) => {
                    for other in (0..self.settings.tabs.len()).rev().filter(|other| *other != at) {
                        self.close_tab(other);
                    }
                }
                Action::Close(at) => self.close_tab(at),
                Action::Menu(message, at) => self.menu_for = Some((message, at)),
                Action::Select { channel, message } => self.views.entry(channel).or_default().selected = Some(message),
                Action::Mute { guild, channel, on } => {
                    if let Some(id) = channel.or(guild) {
                        if on { self.store.muted.insert(id) } else { self.store.muted.remove(&id) };
                        self.command(Command::Mute { guild, channel, on });
                    }
                }
                Action::ReadGuild(guild) => {
                    let channels = self.store.read_guild(guild);
                    channels.iter().for_each(|(channel, _)| self.seen(*channel));
                    if !channels.is_empty() {
                        self.command(Command::ReadMany(channels));
                    }
                }
                Action::Ask(ask) => self.ask = Some(ask),
                Action::Name(naming) => {
                    let text = match naming {
                        Naming::Folder(Some(at), _) => self.settings.folders.get(at).map(|folder| folder.name.clone()),
                        Naming::Folder(None, _) => None,
                        Naming::Person(user) => self.settings.names.get(&user).cloned(),
                    };
                    self.naming = Some((naming, text.unwrap_or_default()));
                }
                Action::Bookmark { folder, channel, add } => {
                    if let Some(folder) = self.settings.folders.get_mut(folder) {
                        folder.items.retain(|known| *known != channel);
                        if add {
                            folder.items.push(channel);
                        }
                    }
                }
                Action::ShiftBookmark { folder, channel, up } => {
                    if let Some(folder) = self.settings.folders.get_mut(folder) {
                        folder.shift(channel, up);
                    }
                }
                Action::Details(channel) => self.details = Some(channel),
                Action::Ignore(user) => {
                    if self.settings.ignored.contains(&user) {
                        self.settings.ignored.retain(|known| *known != user);
                    } else {
                        self.settings.ignored.push(user);
                    }
                    self.views.values_mut().for_each(|view| view.heights.clear());
                }
                Action::Accept(user) => self.command(Command::Accept(user)),
                Action::Mentions => self.command(Command::Mentions),
                Action::Dismiss(None) => self.alerts.clear(),
                Action::Dismiss(Some(at)) => {
                    if at < self.alerts.len() {
                        self.alerts.remove(at);
                    }
                }
                Action::Browse(url) => {
                    if url.starts_with("https://") || url.starts_with("http://") {
                        ctx.open_url(egui::OpenUrl::new_tab(url));
                    }
                }
                Action::Preview { url, width, height } => self.preview = Some((url, width, height)),
                Action::Favorite { gif, add } => {
                    self.favorites.retain(|known| known.url != gif.url);
                    if add {
                        self.favorites.insert(0, gif.clone());
                    }
                    self.command(Command::Favorite { gif, add });
                }
                Action::React { channel, message, emoji, add } => {
                    self.command(Command::React { channel, message, emoji, add });
                    self.picker = None;
                }
                Action::PickEmoji(target) => self.picker = Some(Picker::emoji(target)),
                Action::PickGif => {
                    let open = self.picker.as_ref().is_some_and(|picker| !picker.is_emoji());
                    self.picker = if open { None } else { Some(Picker::gifs()) };
                    if self.picker.is_some() {
                        self.command(Command::Favorites);
                    }
                }
                Action::InsertEmoji(emoji) => {
                    if let Some(id) = self.active() {
                        let view = self.views.entry(id).or_default();
                        view.draft.push_str(&match emoji.id {
                            Some(_) => format!(":{}: ", emoji.name),
                            None => emoji.name,
                        });
                        view.focus = true;
                    }
                }
                Action::SendGif(content) => {
                    if let Some(channel) = self.active() {
                        let reply = self.views.entry(channel).or_default().reply.take().map(|(id, _)| id);
                        self.command(Command::Send { channel, content, reply, files: Vec::new() });
                    }
                    self.picker = None;
                }
                Action::Reply(message) => {
                    let view = self.views.entry(message.channel_id).or_default();
                    view.reply = Some((message.id, message.author.display().to_owned()));
                    view.editing = None;
                    view.focus = true;
                }
                Action::Edit(message) => {
                    let guild = self.store.channels.get(&message.channel_id).and_then(|channel| channel.guild_id);
                    let view = self.views.entry(message.channel_id).or_default();
                    view.editing = Some(message.id);
                    view.draft = chat::editable(&self.store, guild, &message.content);
                    view.reply = None;
                    view.focus = true;
                }
                Action::AskDelete(message) => self.deleting = Some(message),
                Action::Copy(text) => ctx.copy_text(text),
                Action::Person(user) => self.command(Command::DirectMessage(user)),
                Action::Older(channel) => {
                    if let Some(log) = self.store.logs.get_mut(&channel)
                        && !log.loading
                        && !log.complete
                    {
                        log.loading = true;
                        let before = log.messages.first().map(|message| message.id);
                        self.command(Command::History { channel, before });
                    }
                }
                Action::Submit(channel) => self.submit(channel),
                Action::Attach(channel) => {
                    let (send, ctx) = (self.attached.0.clone(), ctx.clone());
                    std::thread::spawn(move || {
                        for path in rfd::FileDialog::new().pick_files().unwrap_or_default() {
                            if let Some(file) = read_file(&path) {
                                let _ = send.send((channel, file));
                            }
                        }
                        ctx.request_repaint();
                    });
                }
                Action::Pins(channel) => self.command(Command::Pins(channel)),
                Action::Search { channel, query } => {
                    let guild = self.store.channels.get(&channel).and_then(|channel| channel.guild_id);
                    self.command(Command::Search { guild, channel, query });
                }
                Action::MarkRead(channel) => {
                    self.seen(channel);
                    if let Some(message) = self.store.mark_read(channel) {
                        self.command(Command::Ack { channel, message });
                    }
                }
            }
        }
    }

    fn submit(&mut self, channel: Id) {
        let guild = self.store.channels.get(&channel).and_then(|channel| channel.guild_id);
        let Some(view) = self.views.get_mut(&channel) else { return };
        let content = chat::outgoing(&self.store, guild, view.draft.trim());
        if let Some(message) = view.editing.take() {
            view.draft.clear();
            if content.is_empty() {
                let log = self.store.logs.get(&channel);
                self.deleting = log.and_then(|log| log.messages.iter().find(|old| old.id == message).cloned());
            } else {
                self.command(Command::Edit { channel, message, content });
            }
            return;
        }
        if content.is_empty() && view.files.is_empty() {
            return;
        }
        if content.chars().count() > 4000 {
            self.notice("That message is too long to send. Split it into smaller parts.");
            return;
        }
        view.draft.clear();
        view.typed = None;
        view.bottom = true;
        view.fresh = None;
        view.jump = Some(view.end);
        let reply = view.reply.take().map(|(id, _)| id);
        let files = std::mem::take(&mut view.files);
        self.command(Command::Send { channel, content, reply, files });
    }

    fn shortcuts(&mut self, ctx: &Context) {
        let pressed = |modifiers: Modifiers, key: Key| ctx.input_mut(|input| input.consume_shortcut(&KeyboardShortcut::new(modifiers, key)));
        let control = Modifiers::COMMAND;
        let both = Modifiers::COMMAND | Modifiers::SHIFT;
        if pressed(both, Key::T)
            && let Some(tab) = self.closed.pop()
        {
            self.settings.tabs.push(tab);
            self.switch(self.settings.tabs.len() - 1);
        }
        if pressed(both, Key::W) {
            ctx.send_viewport_cmd(egui::ViewportCommand::Close);
        }
        if pressed(both, Key::E) {
            self.actions.push(Action::PickEmoji(None));
        }
        if pressed(both, Key::Num2) {
            self.actions.push(Action::Mentions);
        }
        if pressed(control, Key::K) || pressed(control, Key::P) {
            self.switcher = if self.switcher.is_some() { None } else { Some((String::new(), 0)) };
        }
        if pressed(control, Key::T) {
            self.actions.push(Action::NewTab);
        }
        if pressed(control, Key::W) {
            self.close_tab(self.settings.active);
        }
        if pressed(control, Key::D) {
            self.actions.push(Action::Visit(Page::Notifications));
        }
        if pressed(control, Key::G) {
            self.actions.push(Action::Visit(Page::Friends));
        }
        if pressed(control, Key::U) {
            self.settings.members = !self.settings.members;
        }
        if pressed(Modifiers::ALT, Key::Num0) {
            ctx.input_mut(|input| input.events.retain(|event| !matches!(event, egui::Event::Text(text) if text == "0")));
            self.settings.sidebar = !self.settings.sidebar;
        }
        let count = self.settings.tabs.len();
        if pressed(Modifiers::CTRL | Modifiers::SHIFT, Key::Tab) && count > 0 {
            self.switch((self.settings.active + count - 1) % count);
        }
        if pressed(Modifiers::CTRL, Key::Tab) && count > 0 {
            self.switch((self.settings.active + 1) % count);
        }
        let numbers = [Key::Num1, Key::Num2, Key::Num3, Key::Num4, Key::Num5, Key::Num6, Key::Num7, Key::Num8, Key::Num9];
        for (at, key) in numbers.into_iter().enumerate() {
            if pressed(control, key) {
                self.switch(at);
            }
        }
        let side = |button| ctx.input(|input| input.pointer.button_pressed(button));
        if pressed(Modifiers::ALT, Key::ArrowLeft) || side(egui::PointerButton::Extra1) {
            self.step(true);
        }
        if pressed(Modifiers::ALT, Key::ArrowRight) || side(egui::PointerButton::Extra2) {
            self.step(false);
        }
        let Some(channel) = self.active().filter(|_| self.found.is_none()) else { return };
        if pressed(control, Key::I) {
            self.actions.push(Action::Details(channel));
        }
        let (edit, reply) = (pressed(control, Key::E), pressed(control, Key::R));
        if edit || reply {
            let chosen = self.views.get(&channel).and_then(|view| view.selected);
            let me = self.store.me.id;
            let messages = self.store.logs.get(&channel).map(|log| log.messages.as_slice()).unwrap_or_default();
            let fits = |message: &&Message| message.system_text().is_none() && (reply || message.author.id == me);
            let picked = messages.iter().find(|message| Some(message.id) == chosen).filter(fits);
            if let Some(message) = picked.or_else(|| messages.iter().rev().find(fits)).cloned()
                && self.store.can_send(channel)
            {
                self.actions.push(if reply { Action::Reply(message) } else { Action::Edit(message) });
            }
        }
    }

    fn sign_in_page(&mut self, ui: &mut Ui) {
        ui.vertical_centered(|ui| {
            ui.set_max_width(430.0);
            ui.add_space((ui.available_height() * 0.2).max(20.0));
            ui.label(RichText::new("Pullcord").size(34.0).strong());
            ui.label(RichText::new("A small, fast Discord client").weak());
            ui.add_space(26.0);
            let waiting = self.helper.is_some();
            let text = if waiting { "Waiting for you to sign in…" } else { "Sign in with Discord" };
            let button = Button::new(RichText::new(text).size(16.0)).min_size(vec2(280.0, 40.0));
            if ui.add_enabled(!waiting, button).clicked() {
                let ctx = ui.ctx().clone();
                self.open_helper(&ctx);
            }
            ui.add_space(4.0);
            ui.label(RichText::new("Opens Discord's own login page. Scan its QR code with your phone, or use your password.").small().weak());
            if !self.note.is_empty() {
                ui.add_space(10.0);
                ui.colored_label(self.colors.alert, &self.note);
            }
            ui.add_space(24.0);
            ui.collapsing("Use a token instead", |ui| {
                ui.horizontal(|ui| {
                    let edit = TextEdit::singleline(&mut self.token).password(true).hint_text("Paste your Discord token");
                    let response = ui.add(edit.desired_width(260.0));
                    let enter = response.lost_focus() && ui.input(|input| input.key_pressed(Key::Enter));
                    if ui.button("Sign in").clicked() || enter {
                        let token = std::mem::take(&mut self.token);
                        self.accept_token(&token);
                    }
                });
                ui.label(RichText::new("A token gives full access to your account. Never share it with anyone.").small().weak());
            });
            ui.add_space(20.0);
            let warning = "Discord doesn't approve unofficial apps and may limit accounts that use them.";
            ui.label(RichText::new(warning).small().weak());
        });
    }

    fn overlays(&mut self, ctx: &Context) {
        if let Some((url, width, height)) = self.preview.clone() {
            let shown = Modal::new(egui::Id::unique("preview")).show(ctx, |ui| {
                let space = ctx.content_rect().size() - vec2(80.0, 110.0);
                let size = message::fit(width, height, space);
                let response = self.paint(None).picture(ui, &url, size, true);
                ui.horizontal(|ui| {
                    if ui.button("Open in browser").clicked() {
                        self.actions.push(Action::Browse(url.clone()));
                    }
                    if ui.button("Copy link").clicked() {
                        ui.ctx().copy_text(url.clone());
                    }
                });
                response.clicked()
            });
            if shown.should_close() || shown.inner {
                self.preview = None;
            }
        }
        if let Some(message) = self.deleting.clone() {
            let shown = Modal::new(egui::Id::unique("delete")).show(ctx, |ui| {
                ui.set_max_width(380.0);
                ui.label(RichText::new("Delete this message?").strong());
                let text: String = message.content.chars().take(200).collect();
                ui.add(Label::new(RichText::new(text).weak()).wrap());
                ui.horizontal(|ui| {
                    let delete = ui.button(RichText::new("Delete").color(self.colors.alert)).clicked();
                    (delete, ui.button("Keep").clicked())
                })
                .inner
            });
            if shown.inner.0 {
                self.command(Command::Delete { channel: message.channel_id, message: message.id });
            }
            if shown.should_close() || shown.inner.0 || shown.inner.1 {
                self.deleting = None;
            }
        }
        self.quick_switch(ctx);
        self.message_menu(ctx);
        self.dialogs(ctx);
        self.notices.retain(|(_, since)| since.elapsed() < Duration::from_secs(8));
        if !self.notices.is_empty() {
            ctx.request_repaint_after(Duration::from_secs(1));
            egui::Area::new(egui::Id::unique("notices")).anchor(egui::Align2::RIGHT_BOTTOM, vec2(-16.0, -40.0)).show(ctx, |ui| {
                for (text, _) in &self.notices {
                    Frame::popup(ui.style()).show(ui, |ui| {
                        ui.set_max_width(340.0);
                        ui.label(text);
                    });
                }
            });
        }
    }

    fn quick_switch(&mut self, ctx: &Context) {
        let Some((mut query, mut index)) = self.switcher.take() else { return };
        let found = self.matches(&query);
        let down = ctx.input_mut(|input| input.consume_key(Modifiers::NONE, Key::ArrowDown));
        let up = ctx.input_mut(|input| input.consume_key(Modifiers::NONE, Key::ArrowUp));
        let go = ctx.input_mut(|input| input.consume_key(Modifiers::NONE, Key::Enter));
        index = (index + usize::from(down)).saturating_sub(usize::from(up)).min(found.len().saturating_sub(1));
        let mut choice = go.then(|| found.get(index).map(|(id, _)| *id)).flatten();
        let shown = Modal::new(egui::Id::unique("switch")).show(ctx, |ui| {
            ui.set_width(420.0);
            let edit = ui.add(TextEdit::singleline(&mut query).hint_text("Jump to a channel or person").desired_width(f32::INFINITY));
            edit.request_focus();
            if edit.changed() {
                index = 0;
            }
            for (at, (id, label)) in found.iter().enumerate() {
                if ui.add(Button::selectable(at == index, label.as_str()).truncate().min_size(vec2(410.0, 24.0))).clicked() {
                    choice = Some(*id);
                }
            }
            if found.is_empty() {
                ui.label(RichText::new("Nothing matches").weak());
            }
        });
        if let Some(id) = choice {
            self.open(id, false);
        } else if !shown.should_close() {
            self.switcher = Some((query, index));
        }
    }

    fn matches(&self, query: &str) -> Vec<(Id, String)> {
        let query = query.to_lowercase();
        let mut found: Vec<(i64, Id, String)> = self
            .store
            .channels
            .values()
            .filter(|channel| channel.is_text() && self.store.can(channel.id, crate::store::VIEW_CHANNEL))
            .filter_map(|channel| {
                let title = self.store.title(channel.id);
                let lower = title.to_lowercase();
                let rank = match lower.find(&query) {
                    Some(0) => 0,
                    Some(_) => 1,
                    None => return None,
                };
                let place = channel.guild_id.and_then(|id| self.store.guilds.get(&id));
                let label = place.map_or_else(|| format!("@ {title}"), |guild| format!("# {title}   ·   {}", guild.name));
                let recent = channel.last_message_id.unwrap_or_default() >> 22;
                Some((rank * (1 << 50) - recent as i64, channel.id, label))
            })
            .collect();
        found.sort_unstable();
        found.truncate(12);
        found.into_iter().map(|(_, id, label)| (id, label)).collect()
    }

    fn remember(&mut self, ctx: &Context) {
        if self.settings.theme != self.saved.theme {
            self.colors = theme::palette(self.settings.theme);
            theme::apply(ctx, self.settings.theme);
        }
        if (self.settings.scroll_speed - self.saved.scroll_speed).abs() > f32::EPSILON {
            scroll_speed(ctx, self.settings.scroll_speed);
        }
        if self.settings.names != self.saved.names || self.settings.nicknames != self.saved.nicknames {
            self.name_rules();
        }
        if (self.settings.scale - self.saved.scale).abs() > f32::EPSILON {
            ctx.set_zoom_factor(self.settings.scale);
        }
        if self.settings != self.saved && (self.saved_at.elapsed() > Duration::from_secs(1)) {
            settings::save(&self.settings);
            self.saved = self.settings.clone();
            self.saved_at = Instant::now();
        }
    }
}

impl eframe::App for App {
    fn ui(&mut self, ui: &mut Ui, _frame: &mut eframe::Frame) {
        let ctx = ui.ctx().clone();
        self.receive(&ctx);
        self.media.collect(&ctx);
        let bar = Frame::new().fill(self.colors.raised).inner_margin(egui::Margin::symmetric(6, 2));
        Panel::top("menu").frame(bar).show(ui, |ui| self.menu(ui));
        if self.settings.status_bar || !self.ready {
            Panel::bottom("status").frame(bar).show(ui, |ui| self.status_line(ui));
        }
        if !self.signed {
            CentralPanel::default().show(ui, |ui| self.sign_in_page(ui));
        } else if !self.ready {
            CentralPanel::default().show(ui, |ui| {
                ui.centered_and_justified(|ui| ui.label(RichText::new(self.status).size(17.0).weak()));
            });
        } else {
            self.rest(&ctx);
            self.shortcuts(&ctx);
            if self.settings.sidebar {
                self.sidebar(ui);
            }
            self.tabs(ui);
            self.members(ui);
            CentralPanel::default().frame(Frame::new().fill(self.colors.base)).show(ui, |ui| {
                match (self.found.is_some(), self.place()) {
                    (true, _) => self.found_page(ui),
                    (_, Place::Channel(id)) => self.chat(ui, id),
                    (_, Place::Page(Page::Friends)) => self.friends_page(ui),
                    (_, Place::Page(Page::Notifications)) => self.alerts_page(ui),
                    _ => {
                        ui.centered_and_justified(|ui| {
                            ui.label(RichText::new("Pick a channel, or press Ctrl+K to jump to one").weak())
                        });
                    }
                }
            });
            self.show_picker(&ctx);
            self.overlays(&ctx);
        }
        self.settings_window(&ctx);
        self.act(&ctx);
        self.remember(&ctx);
    }

    fn on_exit(&mut self, _gl: Option<&eframe::glow::Context>) {
        settings::save(&self.settings);
    }
}

impl App {
    fn found_page(&mut self, ui: &mut Ui) {
        let Some((title, messages)) = self.found.take() else { return };
        let mut keep = true;
        Frame::new().inner_margin(egui::Margin::symmetric(10, 6)).show(ui, |ui| {
            ui.horizontal(|ui| {
                keep = !ui.button("⬅ Back").clicked();
                ui.label(RichText::new(&title).strong());
            });
        });
        ui.separator();
        if messages.is_empty() {
            ui.centered_and_justified(|ui| ui.label(RichText::new("Nothing found").weak()));
        }
        ScrollArea::vertical().id_salt("found").auto_shrink(false).show(ui, |ui| {
            for message in &messages {
                let guild = self.store.channels.get(&message.channel_id).and_then(|channel| channel.guild_id);
                let place = Label::new(RichText::new(format!("# {}", self.store.title(message.channel_id))).small().weak());
                ui.horizontal(|ui| {
                    ui.add_space(10.0);
                    if ui.add(place.sense(Sense::click())).on_hover_text("Open channel").clicked() {
                        self.actions.push(Action::Open(message.channel_id));
                    }
                });
                ui.push_id(message.id, |ui| self.paint(guild).message(ui, message, false, false, false));
            }
        });
        if keep {
            self.found = Some((title, messages));
        }
    }
}

fn scroll_speed(ctx: &Context, speed: f32) {
    ctx.options_mut(|options| options.input_options.line_scroll_speed = 40.0 * speed.clamp(0.1, 8.0));
}

fn read_file(path: &std::path::Path) -> Option<Upload> {
    let details = std::fs::metadata(path).ok()?;
    if !details.is_file() || details.len() > MAX_FILE {
        return None;
    }
    let name = path.file_name()?.to_string_lossy().into_owned();
    Some(Upload { name, bytes: std::fs::read(path).ok()? })
}

fn notify(title: String, body: String) {
    std::thread::spawn(move || {
        let _ = notify_rust::Notification::new().appname("Pullcord").summary(&title).body(&body).show();
    });
}
