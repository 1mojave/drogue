#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <QStringList>
#include <QUrl>

using Id = quint64;

Id idOf(const QJsonValue &value);
qint64 millisOf(Id id);
QJsonArray arrayOf(const QJsonValue &value);

struct User {
    Id id = 0;
    QString username, globalName, avatar, discriminator;
    bool bot = false;
    QString decoration, guildTag, badge;
    Id tagGuild = 0;
    QList<int> colors;
    static User from(const QJsonObject &o);
    QString display() const { return globalName.isEmpty() ? username : globalName; }
    QString tag() const;
    QString avatarUrl(int size = 64) const;
};

struct Profile {
    QString bio, pronouns;
    QList<int> colors;
    bool known = false;
    static Profile from(const QJsonObject &o);
};

struct Member {
    Id user = 0;
    QString nick;
    QList<Id> roles;
};

struct Emoji {
    Id id = 0;
    QString name;
    bool animated = false;
    static Emoji from(const QJsonObject &o);
    QString route() const;
    QString url(int size = 64) const;
    bool operator==(const Emoji &o) const { return id || o.id ? id == o.id : name == o.name; }
};

struct Picture {
    QString url, link;
    int width = 0, height = 0;
    bool video = false;
    QString full;
    bool clip = false, hidden = false;
};

struct Choice {
    QString label, value;
};

struct Press {
    int type = 2, style = 2;
    QString label, id, url;
    Emoji emoji;
    bool disabled = false;
    QList<Choice> choices;
};

struct Part {
    enum Kind { Text, Pictures, File, Line, Presses, Box };
    Kind kind = Text;
    QString text, link;
    qint64 size = 0;
    bool visible = true;
    QList<Picture> pictures;
    QList<Press> presses;
    QList<Part> inside;
    static QList<Part> from(const QJsonArray &components);
    static QString words(const QList<Part> &parts);
};

struct Attachment {
    QString name, url, proxy, type;
    qint64 size = 0;
    int width = 0, height = 0;
    bool spoiler() const { return name.startsWith("SPOILER_"); }
    bool isImage() const;
    bool isVideo() const;
    bool isAudio() const;
};

struct Embed {
    QString type, title, description, url, author, provider, footer;
    int color = -1;
    Picture image, thumbnail, video;
    QList<std::pair<QString, QString>> fields;
    static Embed from(const QJsonObject &o);
    bool empty() const;
};

struct Reaction {
    int count = 0;
    bool me = false;
    Emoji emoji;
};

struct Message {
    Id id = 0, channel = 0, guild = 0;
    int type = 0;
    qint64 flags = 0;
    User author;
    QString content, system;
    Id application = 0;
    bool edited = false, everyone = false, pinned = false;
    QList<Attachment> attachments;
    QList<Embed> embeds;
    QList<Part> parts;
    QByteArray layout;
    QList<Reaction> reactions;
    QList<User> mentions;
    QList<Id> mentionRoles;
    QList<Emoji> stickers;
    Id replyId = 0;
    QString replyText;
    User replyAuthor;
    static Message from(const QJsonObject &o);
    bool isReply() const { return replyId != 0; }
    void takeParts(const QJsonArray &components);
};

struct Overwrite {
    Id id = 0;
    int type = 0;
    quint64 allow = 0, deny = 0;
};

struct Channel {
    Id id = 0, guild = 0, parent = 0, last = 0;
    int type = 0, position = 0;
    bool nsfw = false;
    QString name, topic, icon;
    QList<Id> recipients;
    QList<Overwrite> overwrites;
    bool isDm() const { return type == 1 || type == 3; }
    bool isThread() const { return type >= 10 && type <= 12; }
    bool isText() const { return type == 0 || type == 5 || isDm() || isThread(); }
};

struct Role {
    Id id = 0;
    QString name;
    int color = 0, position = 0;
    quint64 permissions = 0;
    bool hoist = false, mentionable = false;
    static Role from(const QJsonObject &o);
};

struct Guild {
    Id id = 0, owner = 0;
    QString name, icon;
    QList<Role> roles;
    QList<Emoji> emojis;
    QList<Id> mine;
    QString iconUrl() const;
};

struct Read {
    Id last = 0;
    int mentions = 0, fresh = 0;
};

struct Log {
    QList<Message> messages;
    bool loaded = false, loading = false, complete = false;
    int find(Id id) const;
    void insert(const Message &message);
};

struct Row {
    QString group;
    Id user = 0;
};

namespace Perm {
constexpr quint64 Kick = 1ull << 1, Ban = 1ull << 2, Admin = 1ull << 3, ManageChannels = 1ull << 4, ManageGuild = 1ull << 5,
                  View = 1ull << 10, Send = 1ull << 11, ManageMessages = 1ull << 13, Invite = 1ull << 0,
                  ManageRoles = 1ull << 28, SendThreads = 1ull << 38, AuditLog = 1ull << 7;
}

class Store {
public:
    User me;
    QMap<Id, Guild> guilds;
    QList<Id> order;
    QHash<Id, Channel> channels;
    QHash<Id, User> users;
    QHash<std::pair<Id, Id>, Member> members;
    QHash<Id, Log> logs;
    QHash<Id, Read> reads;
    QSet<Id> muted, quiet;
    QHash<Id, QHash<Id, qint64>> typing;
    QHash<Id, QList<Row>> rows;
    QHash<Id, QString> presence, notes;
    QHash<Id, int> relations;

    void ready(const QJsonObject &data);
    void addUser(const User &user);
    void addGuild(const QJsonObject &o);
    void removeGuild(Id id);
    void addChannel(const QJsonObject &o, Id guild = 0);
    void addMember(Id guild, const QJsonObject &o);
    void guildSetting(const QJsonObject &o);
    int relate(const QJsonObject &o);
    void see(const QJsonObject &o);
    void note(Id user, const QJsonObject &presence);
    void seeSelf(const QJsonArray &sessions, const QString &session);
    void addHistory(Id channel, Id before, const QList<Message> &messages);
    bool addMessage(const Message &message, bool reading);
    void editMessage(const QJsonObject &o);
    void deleteMessage(Id channel, Id id);
    void react(Id channel, Id message, Id user, const Emoji &emoji, bool add);
    void updateRows(const QJsonObject &o);

    bool mentionsMe(const Message &message) const;
    Id markRead(Id channel);
    bool unread(Id channel) const;
    int badge(Id channel) const;
    quint64 permissions(Id channel) const;
    quint64 guildPermissions(Id guild) const;
    bool can(Id channel, quint64 permission) const { return (permissions(channel) & permission) == permission; }
    bool canSend(Id channel) const;
    QString title(Id channel) const;
    QString name(Id guild, Id user) const;
    int color(Id guild, Id user) const;
    QString status(Id user) const;
    QList<Id> directMessages() const;
    QList<Id> orderedGuilds() const;
    QList<Id> categories(Id guild) const;
    QList<Id> channelsIn(Id guild, Id category) const;
    QList<Id> textChannels(Id guild) const;
    QList<Id> related(const QList<int> &kinds) const;
    QStringList typingNames(Id channel);

private:
    void learn(const Message &message);
    Row row(Id guild, const QJsonObject &item);
    quint64 base(const Guild &guild) const;
};
