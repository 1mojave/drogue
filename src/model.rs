use serde::{Deserialize, Deserializer, de::DeserializeOwned};
use serde_json::Value;

pub type Id = u64;

pub fn id_of(value: &Value) -> Option<Id> {
    match value {
        Value::String(text) => text.parse().ok(),
        Value::Number(number) => number.as_u64(),
        _ => None,
    }
}

pub fn list<T: DeserializeOwned>(value: &Value) -> Vec<T> {
    let items = value.as_array().or_else(|| value["entries"].as_array());
    items
        .into_iter()
        .flatten()
        .filter_map(|item| T::deserialize(item).ok())
        .collect()
}

fn id<'de, D: Deserializer<'de>>(de: D) -> Result<Id, D::Error> {
    Ok(id_of(&Value::deserialize(de)?).unwrap_or_default())
}

fn id_opt<'de, D: Deserializer<'de>>(de: D) -> Result<Option<Id>, D::Error> {
    Ok(id_of(&Value::deserialize(de)?))
}

fn ids<'de, D: Deserializer<'de>>(de: D) -> Result<Vec<Id>, D::Error> {
    let value = Value::deserialize(de)?;
    Ok(value.as_array().into_iter().flatten().filter_map(id_of).collect())
}

fn soft<'de, D: Deserializer<'de>, T: DeserializeOwned + Default>(de: D) -> Result<T, D::Error> {
    Ok(T::deserialize(Value::deserialize(de)?).unwrap_or_default())
}

fn soft_list<'de, D: Deserializer<'de>, T: DeserializeOwned>(de: D) -> Result<Vec<T>, D::Error> {
    Ok(list(&Value::deserialize(de)?))
}

#[derive(Clone, Debug, Default, Deserialize)]
#[serde(default)]
pub struct User {
    #[serde(deserialize_with = "id")]
    pub id: Id,
    #[serde(deserialize_with = "soft")]
    pub username: String,
    pub global_name: Option<String>,
    pub avatar: Option<String>,
    #[serde(deserialize_with = "soft")]
    pub bot: bool,
}

impl User {
    pub fn display(&self) -> &str {
        self.global_name.as_deref().filter(|name| !name.is_empty()).unwrap_or(&self.username)
    }

    pub fn avatar_url(&self) -> String {
        match &self.avatar {
            Some(hash) => format!("https://cdn.discordapp.com/avatars/{}/{hash}.png?size=64", self.id),
            None => format!("https://cdn.discordapp.com/embed/avatars/{}.png", (self.id >> 22) % 6),
        }
    }
}

#[derive(Clone, Debug, Default, Deserialize)]
#[serde(default)]
pub struct Member {
    pub user: Option<User>,
    #[serde(deserialize_with = "id_opt")]
    pub user_id: Option<Id>,
    pub nick: Option<String>,
    #[serde(deserialize_with = "ids")]
    pub roles: Vec<Id>,
}

#[derive(Clone, Debug, Default, Deserialize)]
#[serde(default)]
pub struct Attachment {
    #[serde(deserialize_with = "soft")]
    pub filename: String,
    #[serde(deserialize_with = "soft")]
    pub size: u64,
    #[serde(deserialize_with = "soft")]
    pub url: String,
    pub proxy_url: Option<String>,
    pub width: Option<u32>,
    pub height: Option<u32>,
    pub content_type: Option<String>,
}

#[derive(Clone, Debug, Default, Deserialize)]
#[serde(default)]
pub struct EmbedMedia {
    pub url: Option<String>,
    pub proxy_url: Option<String>,
    pub width: Option<u32>,
    pub height: Option<u32>,
}

impl EmbedMedia {
    pub fn source(&self) -> Option<&str> {
        self.proxy_url.as_deref().or(self.url.as_deref())
    }
}

#[derive(Clone, Debug, Default, Deserialize)]
#[serde(default)]
pub struct EmbedText {
    pub name: Option<String>,
    pub text: Option<String>,
}

#[derive(Clone, Debug, Default, Deserialize)]
#[serde(default)]
pub struct EmbedField {
    #[serde(deserialize_with = "soft")]
    pub name: String,
    #[serde(deserialize_with = "soft")]
    pub value: String,
}

#[derive(Clone, Debug, Default, Deserialize)]
#[serde(default)]
pub struct Embed {
    #[serde(rename = "type", deserialize_with = "soft")]
    pub kind: String,
    pub title: Option<String>,
    pub description: Option<String>,
    pub url: Option<String>,
    pub color: Option<u32>,
    pub author: Option<EmbedText>,
    pub provider: Option<EmbedText>,
    pub footer: Option<EmbedText>,
    pub thumbnail: Option<EmbedMedia>,
    pub image: Option<EmbedMedia>,
    pub video: Option<EmbedMedia>,
    #[serde(deserialize_with = "soft_list")]
    pub fields: Vec<EmbedField>,
}

#[derive(Clone, Debug, Default, Deserialize, PartialEq)]
#[serde(default)]
pub struct Emoji {
    #[serde(deserialize_with = "id_opt")]
    pub id: Option<Id>,
    #[serde(deserialize_with = "soft")]
    pub name: String,
    #[serde(deserialize_with = "soft")]
    pub animated: bool,
}

impl Emoji {
    pub fn route(&self) -> String {
        match self.id {
            Some(id) => format!("{}:{id}", self.name),
            None => self.name.clone(),
        }
    }

    pub fn same(&self, other: &Emoji) -> bool {
        if self.id.is_some() || other.id.is_some() { self.id == other.id } else { self.name == other.name }
    }
}

#[derive(Clone, Debug, Default, Deserialize)]
#[serde(default)]
pub struct Reaction {
    #[serde(deserialize_with = "soft")]
    pub count: u32,
    #[serde(deserialize_with = "soft")]
    pub me: bool,
    pub emoji: Emoji,
}

#[derive(Clone, Debug, Default, Deserialize)]
#[serde(default)]
pub struct Sticker {
    #[serde(deserialize_with = "id")]
    pub id: Id,
    #[serde(deserialize_with = "soft")]
    pub name: String,
    #[serde(deserialize_with = "soft")]
    pub format_type: u8,
}

#[derive(Clone, Debug, Default, Deserialize)]
#[serde(default)]
pub struct Snapshot {
    #[serde(deserialize_with = "soft")]
    pub message: Box<Message>,
}

#[derive(Clone, Debug, Default, Deserialize)]
#[serde(default)]
pub struct Message {
    #[serde(deserialize_with = "id")]
    pub id: Id,
    #[serde(deserialize_with = "id")]
    pub channel_id: Id,
    #[serde(deserialize_with = "id_opt")]
    pub guild_id: Option<Id>,
    #[serde(rename = "type", deserialize_with = "soft")]
    pub kind: u8,
    #[serde(deserialize_with = "soft")]
    pub author: User,
    pub member: Option<Member>,
    #[serde(deserialize_with = "soft")]
    pub content: String,
    pub edited_timestamp: Option<String>,
    #[serde(deserialize_with = "soft_list")]
    pub attachments: Vec<Attachment>,
    #[serde(deserialize_with = "soft_list")]
    pub embeds: Vec<Embed>,
    #[serde(deserialize_with = "soft_list")]
    pub reactions: Vec<Reaction>,
    #[serde(deserialize_with = "soft_list")]
    pub mentions: Vec<User>,
    #[serde(deserialize_with = "ids")]
    pub mention_roles: Vec<Id>,
    #[serde(deserialize_with = "soft")]
    pub mention_everyone: bool,
    #[serde(deserialize_with = "soft_list")]
    pub sticker_items: Vec<Sticker>,
    #[serde(deserialize_with = "soft_list")]
    pub message_snapshots: Vec<Snapshot>,
    #[serde(deserialize_with = "soft")]
    pub referenced_message: Option<Box<Message>>,
}

impl Message {
    pub fn unix_millis(&self) -> i64 {
        (self.id >> 22) as i64 + 1_420_070_400_000
    }

    pub fn system_text(&self) -> Option<&'static str> {
        Some(match self.kind {
            0 | 19 | 20 | 23 => return None,
            1 => "added someone to the group",
            2 => "left or removed someone from the group",
            3 => "started a call",
            4 => "changed the channel name",
            5 => "changed the channel icon",
            6 => "pinned a message",
            7 => "joined the server",
            8..=11 => "boosted the server",
            18 => "started a thread",
            21 => "opened this thread",
            46 => "posted poll results",
            _ => "did something this app can't show yet",
        })
    }
}

#[derive(Clone, Debug, Default, Deserialize)]
#[serde(default)]
pub struct Overwrite {
    #[serde(deserialize_with = "id")]
    pub id: Id,
    #[serde(deserialize_with = "id")]
    pub allow: u64,
    #[serde(deserialize_with = "id")]
    pub deny: u64,
}

#[derive(Clone, Debug, Default, Deserialize)]
#[serde(default)]
pub struct Channel {
    #[serde(deserialize_with = "id")]
    pub id: Id,
    #[serde(rename = "type", deserialize_with = "soft")]
    pub kind: u8,
    #[serde(deserialize_with = "id_opt")]
    pub guild_id: Option<Id>,
    #[serde(deserialize_with = "id_opt")]
    pub parent_id: Option<Id>,
    #[serde(deserialize_with = "id_opt")]
    pub last_message_id: Option<Id>,
    #[serde(deserialize_with = "soft")]
    pub name: String,
    #[serde(deserialize_with = "soft")]
    pub topic: String,
    #[serde(deserialize_with = "soft")]
    pub position: i32,
    #[serde(deserialize_with = "soft_list")]
    pub recipients: Vec<User>,
    #[serde(deserialize_with = "ids")]
    pub recipient_ids: Vec<Id>,
    #[serde(deserialize_with = "soft_list")]
    pub permission_overwrites: Vec<Overwrite>,
}

impl Channel {
    pub fn is_dm(&self) -> bool {
        matches!(self.kind, 1 | 3)
    }

    pub fn is_thread(&self) -> bool {
        matches!(self.kind, 10..=12)
    }

    pub fn is_text(&self) -> bool {
        matches!(self.kind, 0 | 1 | 3 | 5) || self.is_thread()
    }
}

#[derive(Clone, Debug, Default, Deserialize)]
#[serde(default)]
pub struct Role {
    #[serde(deserialize_with = "id")]
    pub id: Id,
    #[serde(deserialize_with = "soft")]
    pub name: String,
    #[serde(deserialize_with = "soft")]
    pub color: u32,
    #[serde(deserialize_with = "soft")]
    pub position: i32,
    #[serde(deserialize_with = "id")]
    pub permissions: u64,
}

#[derive(Clone, Debug, Default)]
pub struct Guild {
    pub id: Id,
    pub name: String,
    pub icon: Option<String>,
    pub owner_id: Id,
    pub roles: Vec<Role>,
    pub emojis: Vec<Emoji>,
    pub my_roles: Vec<Id>,
}

#[derive(Clone, Debug, Default, PartialEq)]
pub struct FavoriteGif {
    pub url: String,
    pub src: String,
    pub video: bool,
    pub width: u32,
    pub height: u32,
    pub order: u32,
}

#[derive(Clone, Debug, Default, Deserialize)]
#[serde(default)]
pub struct GifResult {
    #[serde(deserialize_with = "soft")]
    pub url: String,
    #[serde(deserialize_with = "soft")]
    pub src: String,
    #[serde(deserialize_with = "soft")]
    pub width: u32,
    #[serde(deserialize_with = "soft")]
    pub height: u32,
}
