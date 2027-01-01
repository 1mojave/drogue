use std::collections::{BTreeMap, HashMap, HashSet};
use std::time::{Duration, Instant};

use serde_json::Value;

use crate::model::*;

const ADMINISTRATOR: u64 = 1 << 3;
pub const VIEW_CHANNEL: u64 = 1 << 10;
pub const SEND_MESSAGES: u64 = 1 << 11;
pub const MANAGE_MESSAGES: u64 = 1 << 13;
const SEND_IN_THREADS: u64 = 1 << 38;
const KEEP: usize = 800;

#[derive(Default)]
pub struct Log {
    pub messages: Vec<Message>,
    pub loaded: bool,
    pub loading: bool,
    pub complete: bool,
}

impl Log {
    fn find(&mut self, id: Id) -> Option<&mut Message> {
        let index = self.messages.binary_search_by_key(&id, |message| message.id).ok()?;
        self.messages.get_mut(index)
    }

    fn insert(&mut self, message: Message) {
        match self.messages.binary_search_by_key(&message.id, |message| message.id) {
            Ok(index) => self.messages[index] = message,
            Err(index) => self.messages.insert(index, message),
        }
    }
}

#[derive(Clone, Copy, Default)]
pub struct Read {
    pub last: Id,
    pub mentions: u32,
}

#[derive(Clone, Debug, PartialEq)]
pub enum Row {
    Group(String),
    Person { user: Id, status: String },
}

#[derive(Default)]
pub struct Store {
    pub me: User,
    pub guilds: BTreeMap<Id, Guild>,
    pub guild_order: Vec<Id>,
    pub channels: HashMap<Id, Channel>,
    pub users: HashMap<Id, User>,
    pub members: HashMap<(Id, Id), Member>,
    pub logs: HashMap<Id, Log>,
    pub reads: HashMap<Id, Read>,
    pub muted: HashSet<Id>,
    pub quiet: HashSet<Id>,
    pub typing: HashMap<Id, HashMap<Id, Instant>>,
    pub rows: HashMap<Id, Vec<Row>>,
    pub presence: HashMap<Id, String>,
    pub relations: HashMap<Id, u8>,
    pub aliases: BTreeMap<Id, String>,
    pub plain: bool,
}

fn guild_from(value: &Value) -> Option<Guild> {
    let details = if value["properties"].is_object() { &value["properties"] } else { value };
    Some(Guild {
        id: id_of(&value["id"])?,
        name: details["name"].as_str().unwrap_or("Unavailable server").to_owned(),
        icon: details["icon"].as_str().map(str::to_owned),
        owner_id: id_of(&details["owner_id"]).unwrap_or_default(),
        roles: list(&value["roles"]),
        emojis: list(&value["emojis"]),
        my_roles: Vec::new(),
    })
}

impl Store {
    pub fn from_ready(data: &Value) -> Self {
        let mut store = Store { me: serde_json::from_value(data["user"].clone()).unwrap_or_default(), ..Store::default() };
        for user in list::<User>(&data["users"]).into_iter().chain([store.me.clone()]) {
            store.users.insert(user.id, user);
        }
        for relation in data["relationships"].as_array().into_iter().flatten() {
            store.relate(relation);
        }
        store.see_self(&data["sessions"], &data["session_id"]);
        let friends = data["presences"].as_array().or_else(|| data["merged_presences"]["friends"].as_array());
        for presence in friends.into_iter().flatten() {
            store.see(presence);
        }
        let merged = data["merged_members"].as_array();
        for (index, guild) in data["guilds"].as_array().into_iter().flatten().enumerate() {
            store.add_guild(guild);
            if let (Some(id), Some(members)) = (id_of(&guild["id"]), merged.and_then(|all| all.get(index))) {
                for member in list::<Member>(members) {
                    store.add_member(id, member);
                }
            }
        }
        for channel in list::<Channel>(&data["private_channels"]) {
            store.add_channel(channel);
        }
        let reads = data["read_state"].as_array().or_else(|| data["read_state"]["entries"].as_array());
        for read in reads.into_iter().flatten() {
            if read["read_state_type"].as_u64().unwrap_or(0) == 0
                && let Some(id) = id_of(&read["id"])
            {
                let last = id_of(&read["last_message_id"]).unwrap_or_default();
                let mentions = read["mention_count"].as_u64().unwrap_or_default() as u32;
                store.reads.insert(id, Read { last, mentions });
            }
        }
        let settings = &data["user_guild_settings"];
        for setting in settings.as_array().or_else(|| settings["entries"].as_array()).into_iter().flatten() {
            store.apply_guild_setting(setting);
        }
        let order = &data["user_settings"]["guild_positions"];
        store.guild_order = order.as_array().into_iter().flatten().filter_map(id_of).collect();
        store
    }

    pub fn relate(&mut self, relation: &Value) -> Option<(Id, u8)> {
        if let Ok(user) = serde_json::from_value::<User>(relation["user"].clone())
            && user.id != 0
        {
            self.users.insert(user.id, user);
        }
        let id = id_of(&relation["id"])?;
        let kind = relation["type"].as_u64()? as u8;
        self.relations.insert(id, kind);
        Some((id, kind))
    }

    pub fn see_self(&mut self, sessions: &Value, session: &Value) {
        let sessions = || sessions.as_array().into_iter().flatten();
        let all = sessions().find(|known| known["session_id"] == "all");
        let own = || sessions().find(|known| known["session_id"] == *session);
        if let Some(status) = all.or_else(own).and_then(|known| known["status"].as_str()) {
            self.presence.insert(self.me.id, status.to_owned());
        }
    }

    pub fn see(&mut self, presence: &Value) {
        let user = id_of(&presence["user"]["id"]).or_else(|| id_of(&presence["user_id"]));
        if let (Some(user), Some(status)) = (user, presence["status"].as_str()) {
            self.presence.insert(user, status.to_owned());
        }
    }

    pub fn status(&self, user: Id) -> &str {
        self.presence.get(&user).map_or("offline", String::as_str)
    }

    pub fn related(&self, kinds: &[u8]) -> Vec<Id> {
        let mut found: Vec<Id> =
            self.relations.iter().filter(|(_, kind)| kinds.contains(kind)).map(|(id, _)| *id).collect();
        found.sort_by_cached_key(|id| self.name_in(None, *id).unwrap_or_default().to_lowercase());
        found
    }

    pub fn read_guild(&mut self, guild: Id) -> Vec<(Id, Id)> {
        let inside = |channel: &&Channel| channel.guild_id == Some(guild) && channel.is_text();
        let channels: Vec<Id> = self.channels.values().filter(inside).map(|channel| channel.id).collect();
        let known: Vec<Id> = channels.into_iter().filter(|id| self.reads.contains_key(id)).collect();
        known.into_iter().filter_map(|id| Some((id, self.mark_read(id)?))).collect()
    }

    pub fn apply_guild_setting(&mut self, setting: &Value) {
        let guild = id_of(&setting["guild_id"]).unwrap_or_default();
        let mark = |set: &mut HashSet<Id>, id: Id, on: bool| {
            if on { set.insert(id) } else { set.remove(&id) };
        };
        mark(&mut self.muted, guild, setting["muted"].as_bool().unwrap_or(false));
        mark(&mut self.quiet, guild, setting["message_notifications"].as_u64().unwrap_or(1) != 0);
        for channel in setting["channel_overrides"].as_array().into_iter().flatten() {
            if let Some(id) = id_of(&channel["channel_id"]) {
                mark(&mut self.muted, id, channel["muted"].as_bool().unwrap_or(false));
            }
        }
    }

    pub fn add_guild(&mut self, value: &Value) {
        let Some(mut guild) = guild_from(value) else { return };
        let id = guild.id;
        if value["roles"].is_null()
            && let Some(old) = self.guilds.get(&id)
        {
            guild.roles = old.roles.clone();
            guild.emojis = old.emojis.clone();
        }
        guild.my_roles = self.guilds.get(&id).map(|old| old.my_roles.clone()).unwrap_or_default();
        self.guilds.insert(id, guild);
        for member in list::<Member>(&value["members"]) {
            self.add_member(id, member);
        }
        for mut channel in list::<Channel>(&value["channels"]).into_iter().chain(list(&value["threads"])) {
            channel.guild_id = Some(id);
            self.add_channel(channel);
        }
    }

    pub fn remove_guild(&mut self, id: Id) {
        self.guilds.remove(&id);
        self.channels.retain(|_, channel| channel.guild_id != Some(id));
    }

    pub fn add_member(&mut self, guild: Id, mut member: Member) {
        if let Some(user) = member.user.take() {
            member.user_id = Some(user.id);
            self.users.insert(user.id, user);
        }
        let Some(user) = member.user_id else { return };
        if user == self.me.id
            && let Some(guild) = self.guilds.get_mut(&guild)
        {
            guild.my_roles = member.roles.clone();
        }
        self.members.insert((guild, user), member);
    }

    pub fn add_channel(&mut self, mut channel: Channel) {
        for user in &channel.recipients {
            self.users.insert(user.id, user.clone());
        }
        if channel.recipients.is_empty() {
            channel.recipients = channel.recipient_ids.iter().filter_map(|id| self.users.get(id).cloned()).collect();
        }
        if let Some(old) = self.channels.get(&channel.id) {
            channel.last_message_id = channel.last_message_id.max(old.last_message_id);
            channel.guild_id = channel.guild_id.or(old.guild_id);
        }
        self.channels.insert(channel.id, channel);
    }

    fn learn(&mut self, message: &Message) {
        for user in message.mentions.iter().chain([&message.author]) {
            if user.id != 0 {
                self.users.insert(user.id, user.clone());
            }
        }
        if let (Some(guild), Some(mut member)) = (message.guild_id, message.member.clone()) {
            member.user_id = Some(message.author.id);
            self.add_member(guild, member);
        }
    }

    pub fn add_history(&mut self, channel: Id, before: Option<Id>, messages: Vec<Message>) {
        for message in &messages {
            self.learn(message);
        }
        let log = self.logs.entry(channel).or_default();
        if before.is_none() {
            let oldest = messages.iter().map(|message| message.id).min().unwrap_or_default();
            let newest = messages.iter().map(|message| message.id).max().unwrap_or_default();
            log.messages.retain(|message| message.id > newest && message.id > oldest);
        }
        log.loading = false;
        log.loaded = true;
        log.complete = messages.len() < 50;
        messages.into_iter().for_each(|message| log.insert(message));
    }

    pub fn mentions_me(&self, message: &Message) -> bool {
        let guild = self.channels.get(&message.channel_id).and_then(|channel| channel.guild_id);
        let roles = guild.and_then(|id| self.guilds.get(&id)).map(|guild| guild.my_roles.as_slice()).unwrap_or_default();
        message.mention_everyone
            || message.mentions.iter().any(|user| user.id == self.me.id)
            || message.mention_roles.iter().any(|role| roles.contains(role))
    }

    pub fn add_message(&mut self, message: Message, reading: bool) -> bool {
        self.learn(&message);
        let id = message.channel_id;
        if let Some(typing) = self.typing.get_mut(&id) {
            typing.remove(&message.author.id);
        }
        let mine = message.author.id == self.me.id;
        let mentioned = self.mentions_me(&message);
        let mut dm = false;
        let mut guild = None;
        if let Some(channel) = self.channels.get_mut(&id) {
            channel.last_message_id = channel.last_message_id.max(Some(message.id));
            dm = channel.is_dm();
            guild = channel.guild_id;
        }
        let loud = mentioned || dm;
        let read = self.reads.entry(id).or_default();
        if mine || reading {
            *read = Read { last: read.last.max(message.id), mentions: 0 };
        } else if loud {
            read.mentions += 1;
        }
        if let Some(log) = self.logs.get_mut(&id).filter(|log| log.loaded) {
            log.insert(message);
            if reading && log.messages.len() > KEEP {
                log.messages.drain(..KEEP / 4);
                log.complete = false;
            }
        }
        let silenced = self.muted.contains(&id) || guild.is_some_and(|id| self.muted.contains(&id));
        let quiet = guild.is_none_or(|id| self.quiet.contains(&id));
        !mine && !reading && !silenced && (loud || !quiet)
    }

    pub fn edit_message(&mut self, value: &Value) {
        let (Some(channel), Some(id)) = (id_of(&value["channel_id"]), id_of(&value["id"])) else { return };
        let Some(old) = self.logs.get_mut(&channel).and_then(|log| log.find(id)) else { return };
        let Ok(new) = serde_json::from_value::<Message>(value.clone()) else { return };
        let has = |key: &str| value.get(key).is_some();
        if has("content") {
            old.content = new.content;
        }
        if has("embeds") {
            old.embeds = new.embeds;
        }
        if has("attachments") {
            old.attachments = new.attachments;
        }
        if has("mentions") {
            old.mentions = new.mentions;
        }
        if has("edited_timestamp") {
            old.edited_timestamp = new.edited_timestamp;
        }
    }

    pub fn delete_message(&mut self, channel: Id, id: Id) {
        if let Some(log) = self.logs.get_mut(&channel) {
            log.messages.retain(|message| message.id != id);
        }
    }

    pub fn react(&mut self, channel: Id, message: Id, user: Id, emoji: &Emoji, add: bool) {
        let mine = user == self.me.id;
        let Some(message) = self.logs.get_mut(&channel).and_then(|log| log.find(message)) else { return };
        let at = message.reactions.iter().position(|reaction| reaction.emoji.same(emoji));
        match (at, add) {
            (Some(at), true) => {
                message.reactions[at].count += 1;
                message.reactions[at].me |= mine;
            }
            (None, true) => message.reactions.push(Reaction { count: 1, me: mine, emoji: emoji.clone() }),
            (Some(at), false) => {
                let reaction = &mut message.reactions[at];
                reaction.count = reaction.count.saturating_sub(1);
                reaction.me &= !mine;
                if reaction.count == 0 {
                    message.reactions.remove(at);
                }
            }
            (None, false) => {}
        }
    }

    pub fn mark_read(&mut self, channel: Id) -> Option<Id> {
        let last = self.channels.get(&channel)?.last_message_id?;
        let read = self.reads.entry(channel).or_default();
        if read.last >= last && read.mentions == 0 {
            return None;
        }
        *read = Read { last: read.last.max(last), mentions: 0 };
        Some(last)
    }

    pub fn unread(&self, id: Id) -> bool {
        let Some(channel) = self.channels.get(&id) else { return false };
        !self.muted.contains(&id)
            && self.reads.get(&id).is_some_and(|read| channel.last_message_id.unwrap_or_default() > read.last)
    }

    pub fn mention_count(&self, id: Id) -> u32 {
        self.reads.get(&id).map_or(0, |read| read.mentions)
    }

    pub fn permissions(&self, id: Id) -> u64 {
        let Some(channel) = self.channels.get(&id) else { return 0 };
        let Some(guild) = channel.guild_id.and_then(|id| self.guilds.get(&id)) else { return u64::MAX };
        if guild.owner_id == self.me.id {
            return u64::MAX;
        }
        let mine = |id: Id| id == guild.id || guild.my_roles.contains(&id);
        let base = guild.roles.iter().filter(|role| mine(role.id)).fold(0, |all, role| all | role.permissions);
        if base & ADMINISTRATOR != 0 {
            return u64::MAX;
        }
        let source = match channel.parent_id {
            Some(parent) if channel.is_thread() => self.channels.get(&parent).unwrap_or(channel),
            _ => channel,
        };
        let apply = |base: u64, matches: &dyn Fn(Id) -> bool| {
            let (mut allow, mut deny) = (0, 0);
            for rule in source.permission_overwrites.iter().filter(|rule| matches(rule.id)) {
                allow |= rule.allow;
                deny |= rule.deny;
            }
            base & !deny | allow
        };
        let everyone = apply(base, &|id| id == guild.id);
        let roles = apply(everyone, &|id| guild.my_roles.contains(&id));
        apply(roles, &|id| id == self.me.id)
    }

    pub fn can(&self, channel: Id, permission: u64) -> bool {
        self.permissions(channel) & permission == permission
    }

    pub fn can_send(&self, id: Id) -> bool {
        let thread = self.channels.get(&id).is_some_and(Channel::is_thread);
        self.can(id, if thread { SEND_IN_THREADS } else { SEND_MESSAGES })
    }

    pub fn title(&self, id: Id) -> String {
        let Some(channel) = self.channels.get(&id) else { return "Unknown channel".into() };
        if !channel.name.is_empty() {
            return channel.name.clone();
        }
        let names: Vec<&str> = channel.recipients.iter().map(User::display).collect();
        if names.is_empty() { "Empty group".into() } else { names.join(", ") }
    }

    pub fn name_in(&self, guild: Option<Id>, user: Id) -> Option<String> {
        let nick = || self.members.get(&(guild.filter(|_| !self.plain)?, user))?.nick.clone();
        self.aliases
            .get(&user)
            .cloned()
            .or_else(nick)
            .or_else(|| self.users.get(&user).map(|user| user.display().to_owned()))
    }

    pub fn color_in(&self, guild: Option<Id>, user: Id) -> Option<u32> {
        let guild = self.guilds.get(&guild?)?;
        let member = self.members.get(&(guild.id, user))?;
        let roles = guild.roles.iter().filter(|role| role.color != 0 && member.roles.contains(&role.id));
        roles.max_by_key(|role| role.position).map(|role| role.color)
    }

    pub fn direct_messages(&self) -> Vec<Id> {
        let mut found: Vec<&Channel> = self.channels.values().filter(|channel| channel.is_dm()).collect();
        found.sort_by_key(|channel| std::cmp::Reverse(channel.last_message_id.unwrap_or(channel.id)));
        found.into_iter().map(|channel| channel.id).collect()
    }

    pub fn ordered_guilds(&self) -> Vec<Id> {
        let known = self.guild_order.iter().copied().filter(|id| self.guilds.contains_key(id));
        let rest = self.guilds.keys().copied().filter(|id| !self.guild_order.contains(id));
        known.chain(rest).collect()
    }

    pub fn guild_channels(&self, guild: Id) -> Vec<(Option<Id>, Vec<Id>)> {
        let all: Vec<&Channel> = self.channels.values().filter(|channel| channel.guild_id == Some(guild)).collect();
        let mut categories: Vec<&&Channel> = all.iter().filter(|channel| channel.kind == 4).collect();
        categories.sort_by_key(|channel| (channel.position, channel.id));
        let heads = std::iter::once(None).chain(categories.iter().map(|channel| Some(channel.id)));
        heads
            .filter_map(|head| {
                let known = |id: &Id| categories.iter().any(|category| category.id == *id);
                let mut inside: Vec<&&Channel> = all
                    .iter()
                    .filter(|channel| matches!(channel.kind, 0 | 5 | 15) && channel.parent_id.filter(known) == head)
                    .filter(|channel| self.can(channel.id, VIEW_CHANNEL))
                    .collect();
                inside.sort_by_key(|channel| (channel.position, channel.id));
                let mut ids = Vec::new();
                for channel in inside {
                    let mut threads: Vec<Id> = all
                        .iter()
                        .filter(|thread| thread.is_thread() && thread.parent_id == Some(channel.id))
                        .map(|thread| thread.id)
                        .collect();
                    threads.sort_unstable();
                    if channel.kind != 15 || !threads.is_empty() {
                        ids.push(channel.id);
                    }
                    ids.extend(threads);
                }
                (!ids.is_empty()).then_some((head, ids))
            })
            .collect()
    }

    pub fn now_typing(&mut self, channel: Id) -> Vec<Id> {
        let Some(typing) = self.typing.get_mut(&channel) else { return Vec::new() };
        typing.retain(|_, since| since.elapsed() < Duration::from_secs(9));
        typing.keys().copied().filter(|id| *id != self.me.id).collect()
    }

    fn row(&mut self, guild: Id, item: &Value) -> Row {
        if let Some(group) = item.get("group") {
            let id = group["id"].as_str().unwrap_or_default();
            let role = id.parse().ok().and_then(|id: Id| {
                Some(self.guilds.get(&guild)?.roles.iter().find(|role| role.id == id)?.name.clone())
            });
            let name = role.unwrap_or_else(|| match id {
                "online" => "Online".into(),
                "offline" => "Offline".into(),
                other => other.to_owned(),
            });
            return Row::Group(name);
        }
        let value = &item["member"];
        let status = value["presence"]["status"].as_str().unwrap_or("offline").to_owned();
        let mut user = 0;
        if let Ok(member) = serde_json::from_value::<Member>(value.clone()) {
            user = member.user.as_ref().map_or(0, |user| user.id);
            self.add_member(guild, member);
        }
        self.presence.insert(user, status.clone());
        Row::Person { user, status }
    }

    pub fn update_members(&mut self, data: &Value) {
        let Some(guild) = id_of(&data["guild_id"]) else { return };
        let mut rows = self.rows.remove(&guild).unwrap_or_default();
        for op in data["ops"].as_array().into_iter().flatten() {
            let index = op["index"].as_u64().unwrap_or_default() as usize;
            match op["op"].as_str().unwrap_or_default() {
                "SYNC" => {
                    let start = op["range"][0].as_u64().unwrap_or_default() as usize;
                    let new: Vec<Row> =
                        op["items"].as_array().into_iter().flatten().map(|item| self.row(guild, item)).collect();
                    if start == 0 {
                        rows = new;
                    } else if start <= rows.len() {
                        rows.truncate(start);
                        rows.extend(new);
                    }
                }
                "INSERT" if index <= rows.len() => rows.insert(index, self.row(guild, &op["item"])),
                "UPDATE" if index < rows.len() => rows[index] = self.row(guild, &op["item"]),
                "DELETE" if index < rows.len() => {
                    rows.remove(index);
                }
                "INVALIDATE" => rows.truncate(op["range"][0].as_u64().unwrap_or_default() as usize),
                _ => {}
            }
        }
        self.rows.insert(guild, rows);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    fn ready() -> Store {
        Store::from_ready(&json!({
            "user": {"id": "1", "username": "me"},
            "guilds": [{
                "id": "10", "name": "Home", "owner_id": "2",
                "roles": [
                    {"id": "10", "permissions": "3072", "position": 0, "color": 0, "name": "@everyone"},
                    {"id": "11", "permissions": "0", "position": 1, "color": 255, "name": "Blue"},
                ],
                "members": [{"user": {"id": "1", "username": "me"}, "roles": ["11"], "nick": "Boss"}],
                "channels": [
                    {"id": "20", "type": 4, "name": "Cat", "position": 1},
                    {"id": "21", "type": 0, "name": "general", "position": 2, "parent_id": "20", "last_message_id": "500"},
                    {"id": "22", "type": 0, "name": "secret", "position": 1, "parent_id": "20",
                     "permission_overwrites": [{"id": "10", "type": 0, "allow": "0", "deny": "1024"}]},
                    {"id": "23", "type": 0, "name": "blue", "position": 0,
                     "permission_overwrites": [{"id": "10", "allow": "0", "deny": "1024"}, {"id": "11", "allow": "1024", "deny": "0"}]},
                    {"id": "24", "type": 0, "name": "readonly", "position": 9,
                     "permission_overwrites": [{"id": "10", "allow": "0", "deny": "2048"}]},
                ],
            }],
            "private_channels": [{"id": "30", "type": 1, "recipients": [{"id": "3", "username": "pal", "global_name": "Pal"}]}],
            "read_state": {"entries": [{"id": "21", "last_message_id": "400", "mention_count": 2}, {"id": "30", "last_message_id": "0"}]},
            "user_guild_settings": [{"guild_id": "10", "muted": false, "message_notifications": 1, "channel_overrides": []}],
        }))
    }

    fn message(id: u64, channel: u64, author: u64) -> Message {
        serde_json::from_value(json!({
            "id": id.to_string(), "channel_id": channel.to_string(), "content": "hi",
            "author": {"id": author.to_string(), "username": "x"},
        }))
        .unwrap()
    }

    #[test]
    fn reads_the_first_payload() {
        let store = ready();
        assert_eq!(store.guild_channels(10), vec![(None, vec![23, 24]), (Some(20), vec![21])]);
        assert!(store.unread(21));
        assert_eq!(store.mention_count(21), 2);
        assert_eq!(store.title(30), "Pal");
        assert_eq!(store.name_in(Some(10), 1).unwrap(), "Boss");
        assert_eq!(store.color_in(Some(10), 1), Some(255));
        assert!(store.can_send(21) && !store.can_send(24) && store.can_send(30));
    }

    #[test]
    fn names_follow_the_choices() {
        let mut store = ready();
        store.plain = true;
        assert_eq!(store.name_in(Some(10), 1).unwrap(), "me");
        store.aliases.insert(1, "Myself".into());
        assert_eq!(store.name_in(Some(10), 1).unwrap(), "Myself");
    }

    #[test]
    fn a_whole_server_can_be_marked_read() {
        let mut store = ready();
        assert_eq!(store.read_guild(10), [(21, 500)]);
        assert!(!store.unread(21) && store.mention_count(21) == 0);
        assert!(store.read_guild(10).is_empty());
    }

    #[test]
    fn friends_are_sorted_by_kind_and_name() {
        let mut store = ready();
        for (id, name, kind) in [("5", "zed", 1), ("6", "Amy", 1), ("7", "new", 3)] {
            let added = store.relate(&json!({"id": id, "type": kind, "user": {"id": id, "username": name}}));
            assert_eq!(added, Some((id.parse().unwrap(), kind)));
        }
        store.see(&json!({"user": {"id": "5"}, "status": "idle"}));
        assert_eq!((store.related(&[1]), store.related(&[3, 4])), (vec![6, 5], vec![7]));
        assert_eq!((store.status(5), store.status(6)), ("idle", "offline"));
    }

    #[test]
    fn notifies_only_when_it_should() {
        let mut store = ready();
        assert!(!store.add_message(message(600, 21, 5), false));
        assert!(store.add_message(message(601, 30, 3), false));
        assert_eq!(store.mention_count(30), 1);
        assert!(!store.add_message(message(602, 30, 3), true));
        assert_eq!(store.mention_count(30), 0);
        let mut ping = message(603, 21, 5);
        ping.mentions.push(User { id: 1, ..User::default() });
        assert!(store.add_message(ping.clone(), false));
        store.muted.insert(21);
        ping.id = 604;
        assert!(!store.add_message(ping, false));
        assert!(!store.add_message(message(605, 30, 1), false));
    }

    #[test]
    fn history_stays_sorted_and_unique() {
        let mut store = ready();
        store.add_history(21, None, vec![message(9, 21, 5), message(7, 21, 5)]);
        store.add_message(message(12, 21, 5), true);
        store.add_message(message(12, 21, 5), true);
        store.add_history(21, Some(7), vec![message(3, 21, 5), message(5, 21, 5)]);
        let ids: Vec<Id> = store.logs[&21].messages.iter().map(|message| message.id).collect();
        assert_eq!(ids, [3, 5, 7, 9, 12]);
        assert!(store.logs[&21].complete);
    }

    #[test]
    fn partial_edits_keep_the_rest() {
        let mut store = ready();
        store.add_history(21, None, vec![message(9, 21, 5)]);
        store.edit_message(&json!({"id": "9", "channel_id": "21", "embeds": [{"type": "gifv"}]}));
        let edited = &store.logs[&21].messages[0];
        assert_eq!((edited.content.as_str(), edited.embeds.len()), ("hi", 1));
    }

    #[test]
    fn reactions_count_up_and_down() {
        let mut store = ready();
        store.add_history(21, None, vec![message(9, 21, 5)]);
        let emoji = Emoji { name: "👍".into(), ..Emoji::default() };
        store.react(21, 9, 1, &emoji, true);
        store.react(21, 9, 5, &emoji, true);
        store.react(21, 9, 1, &emoji, false);
        let reaction = &store.logs[&21].messages[0].reactions[0];
        assert_eq!((reaction.count, reaction.me), (1, false));
        store.react(21, 9, 5, &emoji, false);
        assert!(store.logs[&21].messages[0].reactions.is_empty());
    }

    #[test]
    fn member_list_follows_changes() {
        let mut store = ready();
        let person = |id: &str| json!({"member": {"user": {"id": id, "username": id}, "roles": [], "presence": {"status": "online"}}});
        store.update_members(&json!({"guild_id": "10", "ops": [
            {"op": "SYNC", "range": [0, 99], "items": [{"group": {"id": "11", "count": 1}}, person("5")]},
            {"op": "INSERT", "index": 1, "item": person("6")},
            {"op": "DELETE", "index": 2},
            {"op": "DELETE", "index": 90},
        ]}));
        assert_eq!(store.rows[&10], [Row::Group("Blue".into()), Row::Person { user: 6, status: "online".into() }]);
    }
}
