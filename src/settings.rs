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

#[derive(Clone, Debug, Deserialize, PartialEq, Serialize)]
#[serde(default)]
pub struct Settings {
    pub scale: f32,
    pub light: bool,
    pub avatars: bool,
    pub images: bool,
    pub moving: Moving,
    pub notifications: bool,
    pub send_typing: bool,
    pub members: bool,
    pub tabs: Vec<Id>,
    pub active: usize,
    pub open_guilds: Vec<Id>,
}

impl Default for Settings {
    fn default() -> Self {
        Self {
            scale: 1.0,
            light: false,
            avatars: true,
            images: true,
            moving: Moving::Always,
            notifications: true,
            send_typing: true,
            members: true,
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
        let settings = Settings { scale: 1.25, tabs: vec![u64::MAX], ..Settings::default() };
        let text = serde_json::to_string(&settings).unwrap();
        assert_eq!(serde_json::from_str::<Settings>(&text).unwrap(), settings);
        assert_eq!(serde_json::from_str::<Settings>("{\"light\":true}").unwrap().scale, 1.0);
    }
}
