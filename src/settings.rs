use std::collections::BTreeMap;
use std::fs;
use std::io::Write;
use std::path::PathBuf;

use serde::{Deserialize, Serialize};

use crate::model::Id;

#[derive(Clone, Copy, Debug, Default, Deserialize, PartialEq, Serialize)]
pub enum Moving {
    #[default]
    Always,
    Hover,
}

#[derive(Clone, Copy, Debug, Default, Deserialize, PartialEq, Serialize)]
pub enum Theme {
    #[default]
    Carbon,
    Polar,
    Stealth,
    Sakura,
}

impl Theme {
    pub const ALL: [(Self, &'static str); 4] = [
        (Self::Carbon, "Carbon (dark)"),
        (Self::Stealth, "Stealth (darker)"),
        (Self::Polar, "Polar (light)"),
        (Self::Sakura, "Sakura (light pink)"),
    ];

    pub fn is_light(self) -> bool {
        matches!(self, Self::Polar | Self::Sakura)
    }
}

#[derive(Clone, Copy, Debug, Deserialize, Eq, PartialEq, Serialize)]
pub enum Page {
    Blank,
    Friends,
    Notifications,
}

#[derive(Clone, Copy, Debug, Deserialize, Eq, PartialEq, Serialize)]
#[serde(untagged)]
pub enum Place {
    Channel(Id),
    Page(Page),
}

#[derive(Clone, Debug, Deserialize, PartialEq, Serialize)]
#[serde(from = "Place", into = "Place")]
pub struct Tab {
    pub place: Place,
    back: Vec<Place>,
    forward: Vec<Place>,
}

impl From<Place> for Tab {
    fn from(place: Place) -> Self {
        Self { place, back: Vec::new(), forward: Vec::new() }
    }
}

impl From<Tab> for Place {
    fn from(tab: Tab) -> Self {
        tab.place
    }
}

impl Tab {
    pub fn go(&mut self, place: Place) {
        if place == self.place {
            return;
        }
        if self.place != Place::Page(Page::Blank) {
            self.back.push(self.place);
            if self.back.len() > 50 {
                self.back.remove(0);
            }
        }
        self.forward.clear();
        self.place = place;
    }

    pub fn can_step(&self, back: bool) -> bool {
        !if back { &self.back } else { &self.forward }.is_empty()
    }

    pub fn step(&mut self, back: bool) -> bool {
        let (from, to) = if back { (&mut self.back, &mut self.forward) } else { (&mut self.forward, &mut self.back) };
        let Some(place) = from.pop() else { return false };
        to.push(std::mem::replace(&mut self.place, place));
        true
    }

    pub fn forget(&mut self, keep: impl Fn(&Place) -> bool) {
        self.back.retain(&keep);
        self.forward.retain(&keep);
    }
}

#[derive(Clone, Debug, Deserialize, PartialEq, Serialize)]
pub struct Folder {
    pub name: String,
    pub open: bool,
    pub items: Vec<Id>,
}

impl Folder {
    pub fn new(name: &str) -> Self {
        Self { name: name.to_owned(), open: true, items: Vec::new() }
    }

    pub fn shift(&mut self, item: Id, up: bool) {
        let Some(at) = self.items.iter().position(|known| *known == item) else { return };
        let to = if up { at.checked_sub(1) } else { Some(at + 1) };
        if let Some(to) = to.filter(|to| *to < self.items.len()) {
            self.items.swap(at, to);
        }
    }
}

#[derive(Clone, Debug, Deserialize, PartialEq, Serialize)]
#[serde(default)]
pub struct Settings {
    pub scale: f32,
    pub theme: Theme,
    pub avatars: bool,
    pub avatar_size: f32,
    pub spacing: f32,
    pub every_time: bool,
    pub status_in_chat: bool,
    pub nicknames: bool,
    pub previews: bool,
    pub show_typing: bool,
    pub code_return: bool,
    pub scroll_speed: f32,
    pub sidebar: bool,
    pub status_bar: bool,
    pub close_buttons: bool,
    pub reuse_tabs: bool,
    pub restore_tabs: bool,
    pub friend_alerts: bool,
    pub presence: Option<String>,
    pub auto_idle: bool,
    pub bookmarks: bool,
    pub folders: Vec<Folder>,
    pub shut_categories: Vec<Id>,
    pub ignored: Vec<Id>,
    pub names: BTreeMap<Id, String>,
    pub images: bool,
    pub moving: Moving,
    pub notifications: bool,
    pub send_typing: bool,
    pub members: bool,
    pub tabs: Vec<Tab>,
    pub active: usize,
    pub open_guilds: Vec<Id>,
}

impl Default for Settings {
    fn default() -> Self {
        Self {
            scale: 1.0,
            theme: Theme::Carbon,
            avatars: true,
            avatar_size: 32.0,
            spacing: 0.0,
            every_time: false,
            status_in_chat: false,
            nicknames: true,
            previews: true,
            show_typing: true,
            code_return: false,
            scroll_speed: 1.0,
            sidebar: true,
            status_bar: true,
            close_buttons: true,
            reuse_tabs: true,
            restore_tabs: true,
            friend_alerts: true,
            presence: None,
            auto_idle: true,
            bookmarks: true,
            folders: vec![Folder::new("Favorites")],
            shut_categories: Vec::new(),
            ignored: Vec::new(),
            names: BTreeMap::new(),
            images: true,
            moving: Moving::Always,
            notifications: true,
            send_typing: true,
            members: false,
            tabs: Vec::new(),
            active: 0,
            open_guilds: Vec::new(),
        }
    }
}

fn folder() -> Option<PathBuf> {
    if let Some(path) = std::env::var_os("PULLCORD_HOME") {
        return Some(path.into());
    }
    Some(directories::ProjectDirs::from("", "", "Pullcord")?.config_dir().to_owned())
}

fn write_private(name: &str, content: &[u8]) -> std::io::Result<()> {
    let folder = folder().ok_or(std::io::ErrorKind::NotFound)?;
    fs::create_dir_all(&folder)?;
    let temporary = folder.join(format!("{name}.new"));
    let _ = fs::remove_file(&temporary);
    let mut options = fs::OpenOptions::new();
    options.write(true).create_new(true);
    #[cfg(unix)]
    std::os::unix::fs::OpenOptionsExt::mode(&mut options, 0o600);
    let mut file = options.open(&temporary)?;
    file.write_all(content)?;
    file.sync_all()?;
    fs::rename(temporary, folder.join(name))
}

pub fn load() -> Settings {
    folder()
        .and_then(|folder| fs::read(folder.join("settings.json")).ok())
        .and_then(|bytes| serde_json::from_slice(&bytes).ok())
        .unwrap_or_default()
}

pub fn save(settings: &Settings) {
    if let Ok(text) = serde_json::to_vec_pretty(settings) {
        let _ = write_private("settings.json", &text);
    }
}

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Kept {
    Keyring,
    File,
    Nowhere,
}

fn entry() -> Option<keyring::Entry> {
    if std::env::var_os("PULLCORD_HOME").is_some() {
        return None;
    }
    keyring::Entry::new("Pullcord", "discord").ok()
}

pub fn load_token() -> Option<String> {
    let saved = entry().and_then(|entry| entry.get_password().ok());
    let token = saved.or_else(|| fs::read_to_string(folder()?.join("session")).ok())?;
    Some(token.trim().to_owned()).filter(|token| !token.is_empty())
}

pub fn save_token(token: &str) -> Kept {
    if let Some(entry) = entry()
        && entry.set_password(token).is_ok()
        && entry.get_password().is_ok_and(|saved| saved == token)
    {
        if let Some(folder) = folder() {
            let _ = fs::remove_file(folder.join("session"));
        }
        return Kept::Keyring;
    }
    if cfg!(unix) && write_private("session", token.as_bytes()).is_ok() { Kept::File } else { Kept::Nowhere }
}

pub fn forget_token() {
    if let Some(entry) = entry() {
        let _ = entry.delete_credential();
    }
    if let Some(folder) = folder() {
        let _ = fs::remove_file(folder.join("session"));
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn settings_survive_a_round_trip_and_new_fields() {
        let tabs = vec![Place::Channel(u64::MAX).into(), Place::Page(Page::Friends).into()];
        let names = BTreeMap::from([(7, "Pal".to_owned())]);
        let settings = Settings { scale: 1.25, tabs, names, ..Settings::default() };
        let text = serde_json::to_string(&settings).unwrap();
        assert_eq!(serde_json::from_str::<Settings>(&text).unwrap(), settings);
        let old = serde_json::from_str::<Settings>("{\"light\":true,\"tabs\":[5]}").unwrap();
        assert_eq!((old.scale, old.tabs), (1.0, vec![Place::Channel(5).into()]));
    }

    #[test]
    fn a_tab_remembers_where_it_has_been() {
        let at = Place::Channel;
        let mut tab = Tab::from(Place::Page(Page::Blank));
        tab.go(at(1));
        assert!(!tab.can_step(true));
        tab.go(at(2));
        tab.go(at(2));
        tab.go(at(3));
        assert!(tab.step(true) && tab.place == at(2));
        assert!(tab.step(true) && tab.place == at(1) && !tab.step(true));
        assert!(tab.step(false) && tab.place == at(2));
        tab.go(at(9));
        assert!(!tab.can_step(false));
        tab.forget(|place| *place != at(1));
        assert!(tab.step(true) && tab.place == at(2) && !tab.step(true));
    }

    #[test]
    fn bookmarks_move_within_their_folder() {
        let mut folder = Folder { items: vec![1, 2, 3], ..Folder::new("x") };
        folder.shift(1, true);
        folder.shift(3, false);
        folder.shift(8, true);
        assert_eq!(folder.items, [1, 2, 3]);
        folder.shift(3, true);
        folder.shift(1, false);
        assert_eq!(folder.items, [3, 1, 2]);
    }
}
