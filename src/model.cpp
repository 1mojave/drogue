#include "model.h"

#include <algorithm>

#include "prefs.h"

Id idOf(const QJsonValue &value)
{
    if (value.isString())
        return value.toString().toULongLong();
    return value.isDouble() ? Id(value.toInteger()) : 0;
}

qint64 millisOf(Id id)
{
    return qint64(id >> 22) + 1420070400000;
}

QJsonArray arrayOf(const QJsonValue &value)
{
    return value.isArray() ? value.toArray() : value.toObject()["entries"].toArray();
}

static QList<Id> idsOf(const QJsonValue &value)
{
    QList<Id> out;
    for (const QJsonValue item : value.toArray())
        out << idOf(item);
    return out;
}

User User::from(const QJsonObject &o)
{
    return {idOf(o["id"]), o["username"].toString(), o["global_name"].toString(), o["avatar"].toString(), o["discriminator"].toString(), o["bot"].toBool()};
}

QString User::tag() const
{
    return discriminator.isEmpty() || discriminator == "0" ? "@" + username : username + "#" + discriminator;
}

QString User::avatarUrl(int size) const
{
    if (avatar.isEmpty())
        return QString("https://cdn.discordapp.com/embed/avatars/%1.png").arg((id >> 22) % 6);
    return QString("https://cdn.discordapp.com/avatars/%1/%2.png?size=%3").arg(id).arg(avatar).arg(size);
}

Emoji Emoji::from(const QJsonObject &o)
{
    return {idOf(o["id"]), o["name"].toString(), o["animated"].toBool()};
}

QString Emoji::route() const
{
    return QString::fromUtf8(QUrl::toPercentEncoding(id ? QString("%1:%2").arg(name).arg(id) : name));
}

QString Emoji::url(int size) const
{
    return QString("https://cdn.discordapp.com/emojis/%1.%2?size=%3").arg(id).arg(animated ? "gif" : "png").arg(size);
}

static bool endsWithAny(const QString &name, std::initializer_list<const char *> ends)
{
    return std::any_of(ends.begin(), ends.end(), [&](const char *end) { return name.endsWith(QLatin1String(end), Qt::CaseInsensitive); });
}

bool Attachment::isImage() const
{
    return width > 0 && (type.startsWith("image/") || endsWithAny(name, {".png", ".jpg", ".jpeg", ".gif", ".webp"}));
}

bool Attachment::isVideo() const
{
    return width > 0 && (type.startsWith("video/") || endsWithAny(name, {".mp4", ".webm", ".mov"}));
}

static Picture pictureOf(const QJsonObject &o, bool video = false)
{
    const auto url = o["url"].toString(), proxy = o["proxy_url"].toString();
    return {proxy.isEmpty() ? url : proxy, url, o["width"].toInt(), o["height"].toInt(), video};
}

Embed Embed::from(const QJsonObject &o)
{
    Embed e{o["type"].toString(), o["title"].toString(), o["description"].toString(), o["url"].toString(),
            o["author"].toObject()["name"].toString(), o["provider"].toObject()["name"].toString(), o["footer"].toObject()["text"].toString()};
    e.color = o["color"].toInt(-1);
    e.image = pictureOf(o["image"].toObject());
    e.thumbnail = pictureOf(o["thumbnail"].toObject());
    e.video = pictureOf(o["video"].toObject(), true);
    for (const QJsonValue field : o["fields"].toArray())
        e.fields << std::pair(field.toObject()["name"].toString(), field.toObject()["value"].toString());
    return e;
}

static QString systemText(int type)
{
    switch (type) {
    case 0: case 19: case 20: case 23: return {};
    case 1: return "added someone to the group.";
    case 2: return "left or removed someone from the group.";
    case 3: return "started a call.";
    case 4: return "changed the channel name.";
    case 5: return "changed the channel icon.";
    case 6: return "pinned a message to this channel.";
    case 7: return "joined the server.";
    case 8: case 9: case 10: case 11: return "boosted the server.";
    case 18: return "started a thread.";
    case 21: return "opened this thread.";
    case 46: return "posted poll results.";
    default: return "sent something that can't be shown yet.";
    }
}

Message Message::from(const QJsonObject &o)
{
    Message m;
    m.id = idOf(o["id"]);
    m.channel = idOf(o["channel_id"]);
    m.guild = idOf(o["guild_id"]);
    m.type = o["type"].toInt();
    m.author = User::from(o["author"].toObject());
    m.content = o["content"].toString();
    m.system = systemText(m.type);
    m.edited = o["edited_timestamp"].isString();
    m.everyone = o["mention_everyone"].toBool();
    m.pinned = o["pinned"].toBool();
    for (const QJsonValue item : o["attachments"].toArray()) {
        const auto a = item.toObject();
        m.attachments << Attachment{a["filename"].toString(), a["url"].toString(), a["proxy_url"].toString(), a["content_type"].toString(),
                                    a["size"].toInteger(), a["width"].toInt(), a["height"].toInt()};
    }
    for (const QJsonValue item : o["embeds"].toArray())
        m.embeds << Embed::from(item.toObject());
    for (const QJsonValue item : o["reactions"].toArray()) {
        const auto r = item.toObject();
        m.reactions << Reaction{r["count"].toInt(), r["me"].toBool(), Emoji::from(r["emoji"].toObject())};
    }
    for (const QJsonValue item : o["mentions"].toArray())
        m.mentions << User::from(item.toObject());
    m.mentionRoles = idsOf(o["mention_roles"]);
    for (const QJsonValue item : o["sticker_items"].toArray())
        m.stickers << Emoji{idOf(item.toObject()["id"]), item.toObject()["name"].toString(), item.toObject()["format_type"].toInt() != 3};
    const auto reply = o["referenced_message"].toObject();
    if (!reply.isEmpty()) {
        m.replyId = idOf(reply["id"]);
        m.replyAuthor = User::from(reply["author"].toObject());
        m.replyText = reply["content"].toString();
        if (m.replyText.isEmpty())
            m.replyText = "[Attachment]";
    } else if (m.type == 19) {
        m.replyId = idOf(o["message_reference"].toObject()["message_id"]);
        m.replyText = "[Deleted message]";
    }
    for (const QJsonValue item : o["message_snapshots"].toArray()) {
        const auto inner = Message::from(item.toObject()["message"].toObject());
        m.content += (m.content.isEmpty() ? "" : "\n") + QString("*Forwarded:*\n") + inner.content;
        m.attachments << inner.attachments;
        m.embeds << inner.embeds;
    }
    return m;
}

Role Role::from(const QJsonObject &o)
{
    return {idOf(o["id"]), o["name"].toString(), o["color"].toInt(), o["position"].toInt(), idOf(o["permissions"]), o["hoist"].toBool(), o["mentionable"].toBool()};
}

QString Guild::iconUrl() const
{
    return icon.isEmpty() ? QString() : QString("https://cdn.discordapp.com/icons/%1/%2.png?size=64").arg(id).arg(icon);
}

int Log::find(Id id) const
{
    const auto at = std::lower_bound(messages.begin(), messages.end(), id, [](const Message &m, Id id) { return m.id < id; });
    return at != messages.end() && at->id == id ? int(at - messages.begin()) : -1;
}

void Log::insert(const Message &message)
{
    const auto at = std::lower_bound(messages.begin(), messages.end(), message.id, [](const Message &m, Id id) { return m.id < id; });
    if (at != messages.end() && at->id == message.id)
        *at = message;
    else
        messages.insert(at, message);
}

void Store::ready(const QJsonObject &data)
{
    *this = Store();
    me = User::from(data["user"].toObject());
    addUser(me);
    for (const QJsonValue user : data["users"].toArray())
        addUser(User::from(user.toObject()));
    for (const QJsonValue item : data["relationships"].toArray())
        relate(item.toObject());
    seeSelf(data["sessions"].toArray(), data["session_id"].toString());
    for (const QJsonValue item : data["presences"].toArray())
        see(item.toObject());
    const auto merged = data["merged_members"].toArray();
    int index = 0;
    for (const QJsonValue item : data["guilds"].toArray()) {
        const auto guild = item.toObject();
        addGuild(guild);
        for (const QJsonValue member : merged.at(index++).toArray())
            addMember(idOf(guild["id"]), member.toObject());
    }
    for (const QJsonValue channel : data["private_channels"].toArray())
        addChannel(channel.toObject());
    for (const auto &item : arrayOf(data["read_state"])) {
        const auto read = item.toObject();
        if (read["read_state_type"].toInt() == 0)
            reads[idOf(read["id"])] = {idOf(read["last_message_id"]), read["mention_count"].toInt()};
    }
    for (const auto &item : arrayOf(data["user_guild_settings"]))
        guildSetting(item.toObject());
    order = idsOf(data["user_settings"].toObject()["guild_positions"]);
}

void Store::addUser(const User &user)
{
    if (user.id)
        users[user.id] = user;
}

void Store::addGuild(const QJsonObject &o)
{
    const Id id = idOf(o["id"]);
    if (!id || o["unavailable"].toBool())
        return;
    const auto details = o["properties"].isObject() ? o["properties"].toObject() : o;
    auto &guild = guilds[id];
    guild.id = id;
    guild.name = details["name"].toString(guild.name);
    guild.icon = details["icon"].toString();
    guild.owner = idOf(details["owner_id"]);
    if (o["roles"].isArray()) {
        guild.roles.clear();
        for (const QJsonValue role : o["roles"].toArray())
            guild.roles << Role::from(role.toObject());
    }
    if (o["emojis"].isArray()) {
        guild.emojis.clear();
        for (const QJsonValue emoji : o["emojis"].toArray())
            guild.emojis << Emoji::from(emoji.toObject());
    }
    for (const QJsonValue member : o["members"].toArray())
        addMember(id, member.toObject());
    for (const QJsonValue channel : o["channels"].toArray())
        addChannel(channel.toObject(), id);
    for (const QJsonValue thread : o["threads"].toArray())
        addChannel(thread.toObject(), id);
}

void Store::removeGuild(Id id)
{
    guilds.remove(id);
    channels.removeIf([id](const auto &item) { return item.value().guild == id; });
}

void Store::addChannel(const QJsonObject &o, Id guild)
{
    Channel c;
    c.id = idOf(o["id"]);
    if (!c.id)
        return;
    const auto old = channels.value(c.id);
    c.guild = guild ? guild : idOf(o["guild_id"]);
    c.guild = c.guild ? c.guild : old.guild;
    c.parent = idOf(o["parent_id"]);
    c.last = std::max(idOf(o["last_message_id"]), old.last);
    c.type = o["type"].toInt();
    c.position = o["position"].toInt();
    c.nsfw = o["nsfw"].toBool();
    c.name = o["name"].toString();
    c.topic = o["topic"].toString();
    c.icon = o["icon"].toString();
    for (const QJsonValue item : o["recipients"].toArray()) {
        const auto user = User::from(item.toObject());
        addUser(user);
        c.recipients << user.id;
    }
    if (c.recipients.isEmpty())
        c.recipients = idsOf(o["recipient_ids"]);
    for (const QJsonValue item : o["permission_overwrites"].toArray()) {
        const auto rule = item.toObject();
        c.overwrites << Overwrite{idOf(rule["id"]), rule["type"].toInt(), idOf(rule["allow"]), idOf(rule["deny"])};
    }
    channels[c.id] = c;
}

void Store::addMember(Id guild, const QJsonObject &o)
{
    const auto user = User::from(o["user"].toObject());
    addUser(user);
    const Member member{user.id ? user.id : idOf(o["user_id"]), o["nick"].toString(), idsOf(o["roles"])};
    if (!member.user)
        return;
    if (member.user == me.id && guilds.contains(guild))
        guilds[guild].mine = member.roles;
    members[{guild, member.user}] = member;
}

void Store::guildSetting(const QJsonObject &o)
{
    const auto mark = [](QSet<Id> &set, Id id, bool on) { on ? void(set.insert(id)) : void(set.remove(id)); };
    const Id guild = idOf(o["guild_id"]);
    mark(muted, guild, o["muted"].toBool());
    mark(quiet, guild, o["message_notifications"].toInt(1) != 0);
    for (const QJsonValue item : o["channel_overrides"].toArray())
        mark(muted, idOf(item.toObject()["channel_id"]), item.toObject()["muted"].toBool());
}

int Store::relate(const QJsonObject &o)
{
    addUser(User::from(o["user"].toObject()));
    return relations[idOf(o["id"])] = o["type"].toInt();
}

void Store::see(const QJsonObject &o)
{
    const Id id = idOf(o["user"].toObject()["id"]);
    if (o["status"].isString())
        presence[id ? id : idOf(o["user_id"])] = o["status"].toString();
}

void Store::seeSelf(const QJsonArray &sessions, const QString &session)
{
    for (const auto &wanted : {QString("all"), session})
        for (const auto &item : sessions)
            if (item.toObject()["session_id"].toString() == wanted && !wanted.isEmpty()) {
                presence[me.id] = item.toObject()["status"].toString();
                return;
            }
}

void Store::learn(const Message &message)
{
    addUser(message.author);
    for (const auto &user : message.mentions)
        addUser(user);
}

void Store::addHistory(Id channel, Id before, const QList<Message> &messages)
{
    auto &log = logs[channel];
    if (!before && !messages.isEmpty()) {
        const auto newest = std::max_element(messages.begin(), messages.end(), [](auto &a, auto &b) { return a.id < b.id; })->id;
        log.messages.removeIf([newest](const Message &m) { return m.id <= newest; });
    }
    for (const auto &message : messages) {
        learn(message);
        log.insert(message);
    }
    log.loading = false;
    log.loaded = true;
    log.complete = messages.size() < 50;
}

bool Store::mentionsMe(const Message &message) const
{
    const auto mine = guilds.value(channels.value(message.channel).guild).mine;
    return message.everyone || std::any_of(message.mentions.begin(), message.mentions.end(), [&](auto &user) { return user.id == me.id; })
        || std::any_of(message.mentionRoles.begin(), message.mentionRoles.end(), [&](Id role) { return mine.contains(role); });
}

bool Store::addMessage(const Message &message, bool reading)
{
    learn(message);
    const Id id = message.channel;
    typing[id].remove(message.author.id);
    const bool mine = message.author.id == me.id;
    auto channel = channels.find(id);
    const Id guild = channel == channels.end() ? 0 : channel->guild;
    if (channel != channels.end())
        channel->last = std::max(channel->last, message.id);
    const bool loud = mentionsMe(message) || guild == 0;
    auto &read = reads[id];
    if (mine || reading)
        read = {std::max(read.last, message.id), 0, 0};
    else {
        ++read.fresh;
        read.mentions += loud;
    }
    auto &log = logs[id];
    if (log.loaded) {
        log.insert(message);
        if (reading && log.messages.size() > 800) {
            log.messages.remove(0, 200);
            log.complete = false;
        }
    }
    const bool silenced = muted.contains(id) || (guild && muted.contains(guild));
    return !mine && !reading && !silenced && (loud || (guild && !quiet.contains(guild)));
}

void Store::editMessage(const QJsonObject &o)
{
    auto &log = logs[idOf(o["channel_id"])];
    const int at = log.find(idOf(o["id"]));
    if (at < 0)
        return;
    auto &old = log.messages[at];
    const auto fresh = Message::from(o);
    if (o.contains("content"))
        old.content = fresh.content;
    if (o.contains("embeds"))
        old.embeds = fresh.embeds;
    if (o.contains("attachments"))
        old.attachments = fresh.attachments;
    if (o.contains("mentions"))
        old.mentions = fresh.mentions;
    if (o.contains("edited_timestamp"))
        old.edited = fresh.edited;
    if (o.contains("pinned"))
        old.pinned = fresh.pinned;
}

void Store::deleteMessage(Id channel, Id id)
{
    auto &log = logs[channel];
    const int at = log.find(id);
    if (at >= 0)
        log.messages.removeAt(at);
}

void Store::react(Id channel, Id message, Id user, const Emoji &emoji, bool add)
{
    auto &log = logs[channel];
    const int at = log.find(message);
    if (at < 0)
        return;
    auto &all = log.messages[at].reactions;
    const auto found = std::find_if(all.begin(), all.end(), [&](const Reaction &r) { return r.emoji == emoji; });
    const bool mine = user == me.id;
    if (found == all.end()) {
        if (add)
            all << Reaction{1, mine, emoji};
        return;
    }
    found->count += add ? 1 : -1;
    if (mine)
        found->me = add;
    if (found->count <= 0)
        all.erase(found);
}

Row Store::row(Id guild, const QJsonObject &item)
{
    if (item["group"].isObject()) {
        const auto id = item["group"].toObject()["id"].toString();
        for (const auto &role : guilds.value(guild).roles)
            if (QString::number(role.id) == id)
                return {role.name, 0};
        return {id == "online" ? "Online" : id == "offline" ? "Offline" : id, 0};
    }
    const auto member = item["member"].toObject();
    addMember(guild, member);
    const Id user = idOf(member["user"].toObject()["id"]);
    presence[user] = member["presence"].toObject()["status"].toString("offline");
    return {{}, user};
}

void Store::updateRows(const QJsonObject &o)
{
    const Id guild = idOf(o["guild_id"]);
    auto all = rows.value(guild);
    for (const QJsonValue entry : o["ops"].toArray()) {
        const auto op = entry.toObject();
        const auto kind = op["op"].toString();
        const int index = op["index"].toInt(), start = op["range"].toArray().at(0).toInt();
        if (kind == "SYNC" && start <= all.size()) {
            all.resize(start);
            for (const QJsonValue item : op["items"].toArray())
                all << row(guild, item.toObject());
        } else if (kind == "INSERT" && index <= all.size()) {
            all.insert(index, row(guild, op["item"].toObject()));
        } else if (kind == "UPDATE" && index < all.size()) {
            all[index] = row(guild, op["item"].toObject());
        } else if (kind == "DELETE" && index < all.size()) {
            all.removeAt(index);
        } else if (kind == "INVALIDATE" && start <= all.size()) {
            all.resize(start);
        }
    }
    rows[guild] = all;
}

Id Store::markRead(Id channel)
{
    const Id last = channels.value(channel).last;
    auto &read = reads[channel];
    if (!last || (read.last >= last && !read.mentions))
        return 0;
    read = {std::max(read.last, last), 0, 0};
    return last;
}

bool Store::unread(Id channel) const
{
    const auto place = channels.value(channel);
    if (muted.contains(channel) || (place.guild && muted.contains(place.guild)) || (place.isThread() && !reads.contains(channel)))
        return false;
    return place.last > reads.value(channel).last;
}

int Store::badge(Id channel) const
{
    const auto read = reads.value(channel);
    return unread(channel) ? std::max({1, read.fresh, read.mentions}) : read.mentions;
}

quint64 Store::base(const Guild &guild) const
{
    if (guild.owner == me.id)
        return ~0ull;
    quint64 all = 0;
    for (const auto &role : guild.roles)
        if (role.id == guild.id || guild.mine.contains(role.id))
            all |= role.permissions;
    return all & Perm::Admin ? ~0ull : all;
}

quint64 Store::guildPermissions(Id guild) const
{
    return guilds.contains(guild) ? base(guilds[guild]) : 0;
}

quint64 Store::permissions(Id id) const
{
    const auto found = channels.find(id);
    if (found == channels.end())
        return 0;
    if (!found->guild || !guilds.contains(found->guild))
        return ~0ull;
    const auto guild = guilds[found->guild];
    quint64 all = base(guild);
    if (all == ~0ull)
        return all;
    const auto source = found->isThread() && channels.contains(found->parent) ? channels[found->parent] : *found;
    const auto apply = [&](auto matches) {
        quint64 allow = 0, deny = 0;
        for (const auto &rule : source.overwrites)
            if (matches(rule.id)) {
                allow |= rule.allow;
                deny |= rule.deny;
            }
        all = (all & ~deny) | allow;
    };
    apply([&](Id rule) { return rule == guild.id; });
    apply([&](Id rule) { return rule != guild.id && guild.mine.contains(rule); });
    apply([&](Id rule) { return rule == me.id; });
    return all;
}

bool Store::canSend(Id channel) const
{
    return can(channel, channels.value(channel).isThread() ? Perm::SendThreads : Perm::Send);
}

QString Store::title(Id id) const
{
    const auto channel = channels.value(id);
    if (!channel.isDm())
        return channel.name.isEmpty() ? "Unknown Channel" : "#" + channel.name;
    if (!channel.name.isEmpty())
        return channel.name;
    QStringList names;
    for (Id user : channel.recipients)
        names << name(0, user);
    return names.isEmpty() ? "Unknown DM" : names.join(", ");
}

QString Store::name(Id guild, Id user) const
{
    const auto custom = Prefs::get().names.value(user);
    if (!custom.isEmpty())
        return custom;
    if (guild && Prefs::get().nicknames) {
        const auto nick = members.value({guild, user}).nick;
        if (!nick.isEmpty())
            return nick;
    }
    const auto known = users.find(user);
    return known == users.end() ? "Unknown User" : known->display();
}

int Store::color(Id guild, Id user) const
{
    const auto roles = members.value({guild, user}).roles;
    int color = 0, top = -1;
    if (!roles.isEmpty())
        for (const auto &role : guilds.value(guild).roles)
            if (role.color && role.position > top && roles.contains(role.id)) {
                color = role.color;
                top = role.position;
            }
    return color;
}

QString Store::status(Id user) const
{
    return presence.value(user, "offline");
}

QList<Id> Store::directMessages() const
{
    QList<Id> out;
    for (const auto &channel : channels)
        if (channel.isDm())
            out << channel.id;
    const auto when = [&](Id id) { return std::max(channels[id].last, id); };
    std::sort(out.begin(), out.end(), [&](Id a, Id b) { return when(a) > when(b); });
    return out;
}

QList<Id> Store::orderedGuilds() const
{
    QList<Id> out;
    for (Id id : order)
        if (guilds.contains(id))
            out << id;
    for (const auto &guild : guilds)
        if (!order.contains(guild.id))
            out << guild.id;
    return out;
}

template <typename Keep>
static QList<Id> sorted(const QHash<Id, Channel> &channels, Keep keep)
{
    QList<const Channel *> found;
    for (const auto &channel : channels)
        if (keep(channel))
            found << &channel;
    std::sort(found.begin(), found.end(), [](auto *a, auto *b) { return std::pair(a->position, a->id) < std::pair(b->position, b->id); });
    QList<Id> out;
    for (const auto *channel : found)
        out << channel->id;
    return out;
}

QList<Id> Store::categories(Id guild) const
{
    return sorted(channels, [&](const Channel &c) { return c.guild == guild && c.type == 4; });
}

QList<Id> Store::channelsIn(Id guild, Id category) const
{
    QList<Id> out;
    const auto here = [&](const Channel &c) {
        const Id parent = channels.contains(c.parent) ? c.parent : 0;
        return c.guild == guild && (c.type == 0 || c.type == 5 || c.type == 15) && parent == category && can(c.id, Perm::View);
    };
    for (Id id : sorted(channels, here)) {
        const auto threads = sorted(channels, [&](const Channel &c) { return c.isThread() && c.parent == id; });
        if (channels[id].type != 15 || !threads.isEmpty())
            out << id;
        out << threads;
    }
    return out;
}

QList<Id> Store::textChannels(Id guild) const
{
    auto out = channelsIn(guild, 0);
    for (Id category : categories(guild))
        out << channelsIn(guild, category);
    out.removeIf([&](Id id) { return !channels[id].isText(); });
    return out;
}

QList<Id> Store::related(const QList<int> &kinds) const
{
    QList<Id> out;
    for (auto item = relations.begin(); item != relations.end(); ++item)
        if (kinds.contains(item.value()))
            out << item.key();
    std::sort(out.begin(), out.end(), [&](Id a, Id b) { return name(0, a).compare(name(0, b), Qt::CaseInsensitive) < 0; });
    return out;
}

QStringList Store::typingNames(Id channel)
{
    auto &all = typing[channel];
    const auto now = QDateTime::currentMSecsSinceEpoch();
    all.removeIf([now](const auto &item) { return now - item.value() > 9000; });
    QStringList out;
    for (auto item = all.begin(); item != all.end(); ++item)
        if (item.key() != me.id)
            out << name(channels.value(channel).guild, item.key());
    out.sort();
    return out;
}
