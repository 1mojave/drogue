#include "client.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>

#include "prefs.h"

static QByteArray compact(const QJsonObject &o)
{
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

static QString text(Id id)
{
    return QString::number(id);
}

Client::Client(const QString &key, QObject *parent) : QObject(parent), key(key)
{
    heart.setSingleShot(true);
    again.setSingleShot(true);
    acks.setSingleShot(true);
    acks.setInterval(700);
    connect(&heart, &QTimer::timeout, this, &Client::beat);
    connect(&again, &QTimer::timeout, this, &Client::open);
    connect(&acks, &QTimer::timeout, this, [this] {
        for (Id channel : std::as_const(ackQueue))
            call("POST", QString("/channels/%1/messages/%2/ack").arg(channel).arg(store.channels.value(channel).last), QJsonObject{{"token", QJsonValue::Null}}, {}, [](auto) {});
        ackQueue.clear();
    });
}

Client::~Client()
{
    finish();
    if (helper) {
        helper->disconnect(this);
        if (!helper->waitForFinished(1500)) {
            helper->kill();
            helper->waitForFinished(1000);
        }
    }
}

void Client::finish()
{
    quitting = true;
    if (helper)
        helper->closeWriteChannel();
}

void Client::retire()
{
    heart.stop();
    again.stop();
    acks.stop();
    session = live = known = false;
    pending.clear();
    say("forget");
    finish();
    const auto clear = [key = key] {
        if (QDir(profile(key)).removeRecursively())
            Prefs::get().leaving.removeAll(key);
        Prefs::get().save();
    };
    if (!helper) {
        clear();
        return;
    }
    connect(helper, &QProcess::finished, this, [this, clear] {
        helper->deleteLater();
        helper = nullptr;
        clear();
    });
    QTimer::singleShot(3000, helper, &QProcess::kill);
}

QString Client::profile(const QString &key)
{
    return Prefs::dataFolder() + "/browser" + (key.isEmpty() ? QString() : "-" + key);
}

QString Client::local(const char *name, const QString &scheme)
{
    static const QRegularExpression address("^(http|ws)://127\\.0\\.0\\.1:\\d{1,5}$");
    const auto value = qEnvironmentVariable(name);
    return value.startsWith(scheme + "://") && address.match(value).hasMatch() ? value : QString();
}

QString Client::explain(int status, const QJsonObject &body)
{
    if (body.contains("captcha_key"))
        return "Discord wants a human check that Pullcord can't show. Do this once in the official app, then try again.";
    const auto message = body["message"].toString();
    return message.isEmpty() ? QString("Discord answered with error %1.").arg(status) : "Discord said: " + message;
}

QString Client::statusText() const
{
    switch (state) {
    case Starting: return "Starting";
    case SignedOut: return "Signed out";
    case Connecting: return "Connecting";
    case Online: return "Online";
    case Disconnected: return "Disconnected";
    case Unreachable: return "Can't reach Discord";
    case Rejected: return "Signed out by Discord";
    case Helpless: return "Sign-in window unavailable";
    }
    return {};
}

void Client::set(State next)
{
    if (state == next)
        return;
    state = next;
    emit stateChanged();
}

void Client::start()
{
    wanted = Prefs::get().autoConnect;
    spawn();
}

void Client::spawn()
{
    if (helper)
        return;
    const auto folder = profile(key);
    QDir().mkpath(folder);
    QFile::setPermissions(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    helper = new QProcess(this);
    helper->setStandardErrorFile(QProcess::nullDevice());
    connect(helper, &QProcess::readyReadStandardOutput, this, &Client::heard);
    connect(helper, &QProcess::finished, this, &Client::stopped);
    connect(helper, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            stopped();
    });
    spawned.start();
#ifdef Q_OS_WIN
    const QString name = "/pullcord-login.exe";
#else
    const QString name = "/pullcord-login";
#endif
    helper->start(QCoreApplication::applicationDirPath() + name, {QDir::toNativeSeparators(folder)});
}

void Client::stopped()
{
    if (quitting || !helper)
        return;
    helper->deleteLater();
    helper = nullptr;
    session = live = false;
    heart.stop();
    again.stop();
    auto lost = std::exchange(pending, {});
    for (const auto &item : lost)
        if (item.fail)
            item.fail("Couldn't reach Discord. Check your connection.");
    Journal::note("Networking", "The session window stopped", "Warning");
    if (spawned.elapsed() < 5000)
        set(Helpless);
    else
        spawn();
}

void Client::say(const QByteArray &line)
{
    if (!helper)
        return;
    helper->write(line);
    helper->write("\n");
}

void Client::transmit(const QJsonObject &frame)
{
    say(compact({{"frame", frame}}));
}

void Client::signIn()
{
    wanted = true;
    if (!helper)
        spawn();
    say("show");
}

void Client::signOut()
{
    session = live = known = false;
    heart.stop();
    again.stop();
    sessionId.clear();
    sequence = -1;
    store = Store();
    saved.clear();
    savedLoaded = false;
    say("forget");
    set(SignedOut);
    emit ready();
}

void Client::connectNow()
{
    wanted = true;
    if (!helper)
        spawn();
    else if (session && !live)
        open();
    else if (!session)
        signIn();
}

void Client::disconnectNow()
{
    wanted = live = false;
    heart.stop();
    again.stop();
    sessionId.clear();
    sequence = -1;
    say(compact({{"leave", true}}));
    set(Disconnected);
}

void Client::heard()
{
    while (helper && helper->canReadLine())
        line(helper->readLine().trimmed());
}

void Client::line(const QByteArray &text)
{
    if (text.isEmpty())
        return;
    const auto rest = text.mid(1);
    switch (text[0]) {
    case 'y':
        session = true;
        live = false;
        sessionId.clear();
        sequence = -1;
        failures = 0;
        if (wanted)
            open();
        else
            set(Disconnected);
        break;
    case 'o':
        session = live = false;
        heart.stop();
        again.stop();
        set(SignedOut);
        break;
    case 'x':
        set(Unreachable);
        break;
    case 'g':
        if (session)
            frame(rest);
        break;
    case 'c':
        if (session)
            closed(rest.toInt());
        break;
    case 'r':
        answer(QJsonDocument::fromJson(rest).object());
        break;
    default:
        break;
    }
}

void Client::call(const QByteArray &method, const QString &path, const QJsonValue &body, Done done, Fail fail, const QList<Upload> &files)
{
    if (!session) {
        if (fail)
            fail("You are not signed in.");
        return;
    }
    submit({method, path, body, std::move(done), std::move(fail), files});
}

void Client::submit(Pending item)
{
    const auto id = counter++;
    QJsonArray names;
    for (int at = 0; at < item.files.size(); ++at) {
        const auto &bytes = item.files[at].bytes;
        names << item.files[at].name;
        for (qsizetype from = 0; from < bytes.size(); from += 3 << 20)
            say(compact({{"id", id}, {"file", at}, {"part", QString::fromLatin1(bytes.mid(from, 3 << 20).toBase64())}}));
    }
    say(compact({{"id", id}, {"method", QString::fromLatin1(item.method)}, {"path", item.path}, {"body", item.body.isUndefined() ? QJsonValue() : item.body}, {"names", names}}));
    pending[id] = std::move(item);
}

void Client::answer(const QJsonObject &o)
{
    const auto found = pending.find(o["id"].toInteger(-1));
    if (found == pending.end())
        return;
    auto item = std::move(*found);
    pending.erase(found);
    const int status = o["status"].toInt();
    const auto fail = [&](const QString &why) {
        if (item.fail)
            item.fail(why);
        else
            emit notice(why);
    };
    if (status == 429 && ++item.tries < 4) {
        const double wait = qBound(0.1, o["body"].toObject()["retry_after"].toDouble(1), 60.0);
        QTimer::singleShot(int(wait * 1000), this, [this, item = std::move(item)]() mutable {
            if (session)
                submit(std::move(item));
        });
    } else if (status >= 200 && status < 300) {
        if (item.done)
            item.done(o["body"]);
    } else if (!status) {
        fail("Couldn't reach Discord. Check your connection.");
    } else {
        Journal::note("Networking", QString("%1 %2 answered %3").arg(QString::fromLatin1(item.method), Journal::plain(item.path)).arg(status), "Warning");
        fail(status == 429 ? "Discord is asking this app to slow down. Try again in a minute." : explain(status, o["body"].toObject()));
    }
}

void Client::open()
{
    if (!session || !wanted)
        return;
    const auto test = local("PULLCORD_GATEWAY", "ws");
    const auto base = !test.isEmpty() ? test : resumeUrl.startsWith("wss://") && !sessionId.isEmpty() ? resumeUrl : "wss://gateway.discord.gg";
    greeted = live = false;
    acknowledged = true;
    opened.start();
    set(Connecting);
    say(compact({{"connect", base + "/?v=9&encoding=json"}}));
    heart.start(30000);
}

void Client::retry()
{
    heart.stop();
    live = false;
    if (!session || !wanted)
        return;
    failures = opened.elapsed() > 60000 ? 0 : failures + 1;
    say(compact({{"leave", true}}));
    set(Connecting);
    again.start((1000 << qMin(failures, 5)) + QRandomGenerator::global()->bounded(1000));
}

void Client::closed(int code)
{
    Journal::note("Networking", QString("Gateway closed with %1").arg(code), "Warning");
    if (code == 4004) {
        heart.stop();
        live = wanted = false;
        set(Rejected);
        return;
    }
    if (code == 4007 || code == 4009 || !greeted) {
        sessionId.clear();
        sequence = -1;
    }
    retry();
}

void Client::beat()
{
    if (!greeted || !acknowledged) {
        if (!greeted)
            sessionId.clear();
        retry();
        return;
    }
    acknowledged = false;
    transmit({{"op", 1}, {"d", sequence < 0 ? QJsonValue() : QJsonValue(sequence)}});
    heart.start(heart.property("every").toInt());
}

void Client::frame(const QByteArray &text)
{
    const auto packet = QJsonDocument::fromJson(text).object();
    if (packet["s"].isDouble())
        sequence = packet["s"].toInteger();
    const auto data = packet["d"];
    switch (packet["op"].toInt(-1)) {
    case 0: {
        const auto name = packet["t"].toString();
        if (name == "READY") {
            sessionId = data["session_id"].toString();
            resumeUrl = data["resume_gateway_url"].toString();
            Journal::note("Networking", "Acquired Discord session");
        }
        if (name == "READY" || name == "RESUMED") {
            live = true;
            if (name == "RESUMED")
                Journal::note("Networking", "Resumed Discord session");
        }
        if (name == "SESSIONS_REPLACE") {
            store.seeSelf(data.toArray(), sessionId);
            emit stateChanged();
        }
        dispatch(name, data.toObject());
        if (name == "READY" || name == "RESUMED")
            set(Online);
        break;
    }
    case 1:
        acknowledged = true;
        beat();
        break;
    case 7:
        retry();
        break;
    case 9:
        Journal::note("Networking", "Discord ended the session", "Warning");
        if (!data.toBool()) {
            sessionId.clear();
            sequence = -1;
        }
        retry();
        break;
    case 10: {
        Journal::note("Networking", "Received Hello from Discord gateway");
        const int every = qMax(1000, data["heartbeat_interval"].toInt(41250));
        greeted = acknowledged = true;
        heart.setProperty("every", every);
        heart.start(every / 2);
        if (!sessionId.isEmpty() && sequence >= 0) {
            transmit({{"op", 6}, {"d", QJsonObject{{"session_id", sessionId}, {"seq", sequence}}}});
        } else {
            Journal::note("Networking", "Sending identify message to Discord gateway");
            const QJsonObject presence{{"status", "unknown"}, {"since", 0}, {"activities", QJsonArray()}, {"afk", false}};
            transmit({{"op", 2}, {"d", QJsonObject{{"presence", presence}, {"compress", false}}}});
        }
        break;
    }
    case 11:
        acknowledged = true;
        break;
    default:
        break;
    }
}

void Client::dispatch(const QString &name, const QJsonObject &d)
{
    const Id channel = idOf(d["channel_id"]), guild = idOf(d["guild_id"]);
    if (name == "READY") {
        QList<Id> open;
        for (auto log = store.logs.begin(); log != store.logs.end(); ++log)
            if (log->loaded || log->loading)
                open << log.key();
        store.ready(d);
        if (const auto &order = Prefs::get().account(key).order; !order.isEmpty())
            store.order = order;
        known = true;
        watched = 0;
        emit ready();
        for (Id id : open)
            emit logChanged(id);
    } else if (name == "MESSAGE_CREATE") {
        auto message = Message::from(d);
        if (d["member"].isObject() && message.guild) {
            auto member = d["member"].toObject();
            member["user_id"] = text(message.author.id);
            store.addMember(message.guild, member);
        }
        const bool reading = this->reading(channel);
        const bool alert = store.addMessage(message, reading);
        if (reading && message.author.id != store.me.id) {
            ackQueue << channel;
            acks.start();
        }
        emit messageAdded(message, alert);
        emit unreadChanged();
    } else if (name == "MESSAGE_UPDATE") {
        store.editMessage(d);
        emit logChanged(channel);
    } else if (name == "MESSAGE_DELETE") {
        store.deleteMessage(channel, idOf(d["id"]));
        emit logChanged(channel);
    } else if (name == "MESSAGE_DELETE_BULK") {
        for (const QJsonValue id : d["ids"].toArray())
            store.deleteMessage(channel, idOf(id));
        emit logChanged(channel);
    } else if (name == "MESSAGE_REACTION_ADD" || name == "MESSAGE_REACTION_REMOVE") {
        store.react(channel, idOf(d["message_id"]), idOf(d["user_id"]), Emoji::from(d["emoji"].toObject()), name.endsWith("ADD"));
        emit logChanged(channel);
    } else if (name == "MESSAGE_REACTION_REMOVE_ALL") {
        auto &log = store.logs[channel];
        const int at = log.find(idOf(d["message_id"]));
        if (at >= 0)
            log.messages[at].reactions.clear();
        emit logChanged(channel);
    } else if (name == "MESSAGE_ACK") {
        store.reads[channel] = {idOf(d["message_id"]), d["mention_count"].toInt()};
        emit unreadChanged();
    } else if (name == "TYPING_START") {
        store.typing[channel][idOf(d["user_id"])] = QDateTime::currentMSecsSinceEpoch();
        if (d["member"].isObject() && guild)
            store.addMember(guild, d["member"].toObject());
        emit typingChanged(channel);
    } else if (name == "CHANNEL_CREATE" || name == "CHANNEL_UPDATE" || name == "THREAD_CREATE" || name == "THREAD_UPDATE") {
        store.addChannel(d);
        emit listsChanged();
    } else if (name == "THREAD_LIST_SYNC") {
        for (const QJsonValue thread : d["threads"].toArray())
            store.addChannel(thread.toObject(), guild);
        emit listsChanged();
    } else if (name == "CHANNEL_DELETE" || name == "THREAD_DELETE") {
        store.channels.remove(idOf(d["id"]));
        emit listsChanged();
    } else if (name == "CHANNEL_RECIPIENT_ADD" || name == "CHANNEL_RECIPIENT_REMOVE") {
        const auto user = User::from(d["user"].toObject());
        store.addUser(user);
        auto &people = store.channels[channel].recipients;
        people.removeAll(user.id);
        if (name.endsWith("ADD"))
            people << user.id;
        emit listsChanged();
    } else if (name == "GUILD_CREATE" || name == "GUILD_UPDATE") {
        store.addGuild(d);
        emit listsChanged();
    } else if (name == "GUILD_DELETE") {
        if (!d["unavailable"].toBool())
            store.removeGuild(idOf(d["id"]));
        emit listsChanged();
    } else if (name == "GUILD_ROLE_CREATE" || name == "GUILD_ROLE_UPDATE" || name == "GUILD_ROLE_DELETE") {
        if (!store.guilds.contains(guild))
            return;
        auto &roles = store.guilds[guild].roles;
        const auto role = Role::from(d["role"].toObject());
        const Id id = role.id ? role.id : idOf(d["role_id"]);
        roles.removeIf([id](const Role &known) { return known.id == id; });
        if (role.id)
            roles << role;
        emit listsChanged();
    } else if (name == "GUILD_EMOJIS_UPDATE") {
        if (!store.guilds.contains(guild))
            return;
        auto &emojis = store.guilds[guild].emojis;
        emojis.clear();
        for (const QJsonValue emoji : d["emojis"].toArray())
            emojis << Emoji::from(emoji.toObject());
    } else if (name == "GUILD_MEMBER_UPDATE" || name == "GUILD_MEMBER_ADD") {
        store.addMember(guild, d);
        emit rowsChanged(guild);
    } else if (name == "GUILD_MEMBERS_CHUNK") {
        for (const QJsonValue member : d["members"].toArray())
            store.addMember(guild, member.toObject());
        emit rowsChanged(guild);
    } else if (name == "GUILD_MEMBER_LIST_UPDATE") {
        store.updateRows(d);
        emit rowsChanged(guild);
    } else if (name == "PRESENCE_UPDATE") {
        store.see(d);
        emit presenceChanged();
    } else if (name == "READY_SUPPLEMENTAL") {
        for (const QJsonValue friendly : d["merged_presences"].toObject()["friends"].toArray())
            store.see(friendly.toObject());
        emit presenceChanged();
    } else if (name == "RELATIONSHIP_ADD" || name == "RELATIONSHIP_UPDATE") {
        const bool asks = store.relate(d) == 3;
        emit relationsChanged(asks && name.endsWith("ADD") ? idOf(d["id"]) : 0);
    } else if (name == "RELATIONSHIP_REMOVE") {
        store.relations.remove(idOf(d["id"]));
        emit relationsChanged(0);
    } else if (name == "INTERACTION_FAILURE") {
        emit notice("The bot didn't answer that button.");
    } else if (name == "INTERACTION_MODAL_CREATE") {
        emit notice("This button opens a form, which Pullcord can't show yet. Open Discord in your browser to fill it in.");
    } else if (name == "USER_GUILD_SETTINGS_UPDATE") {
        store.guildSetting(d);
        emit unreadChanged();
    } else if (name == "USER_UPDATE") {
        store.me = User::from(d);
        store.addUser(store.me);
        emit stateChanged();
    }
}

void Client::history(Id channel, Id before)
{
    auto &log = store.logs[channel];
    if (log.loading)
        return;
    log.loading = true;
    auto path = QString("/channels/%1/messages?limit=50").arg(channel);
    if (before)
        path += "&before=" + text(before);
    call("GET", path, {}, [this, channel, before](const QJsonValue &body) {
        QList<Message> messages;
        for (const QJsonValue item : body.toArray())
            messages << Message::from(item.toObject());
        store.addHistory(channel, before, messages);
        emit logChanged(channel);
    }, [this, channel](const QString &why) {
        store.logs[channel].loading = false;
        emit notice(why);
        emit logChanged(channel);
    });
}

void Client::send(Id channel, const QString &content, Id reply, const QList<Upload> &files, Fail fail)
{
    QJsonObject body{{"content", content}, {"tts", false}};
    if (reply)
        body["message_reference"] = QJsonObject{{"channel_id", text(channel)}, {"message_id", text(reply)}};
    QJsonArray attachments;
    for (int at = 0; at < files.size(); ++at)
        attachments << QJsonObject{{"id", at}, {"filename", files[at].name}};
    if (!files.isEmpty())
        body["attachments"] = attachments;
    call("POST", QString("/channels/%1/messages").arg(channel), body, {}, [this, fail](const QString &why) {
        if (fail)
            fail(why);
        emit notice(why);
    }, files);
}

void Client::edit(Id channel, Id message, const QString &content)
{
    call("PATCH", QString("/channels/%1/messages/%2").arg(channel).arg(message), QJsonObject{{"content", content}});
}

void Client::remove(Id channel, Id message)
{
    call("DELETE", QString("/channels/%1/messages/%2").arg(channel).arg(message));
}

void Client::react(Id channel, Id message, const Emoji &emoji, bool add)
{
    call(add ? "PUT" : "DELETE", QString("/channels/%1/messages/%2/reactions/").arg(channel).arg(message) + emoji.route() + "/@me");
}

void Client::pin(Id channel, Id message, bool on)
{
    call(on ? "PUT" : "DELETE", QString("/channels/%1/pins/%2").arg(channel).arg(message));
}

void Client::typing(Id channel)
{
    if (Prefs::get().reportTyping)
        call("POST", QString("/channels/%1/typing").arg(channel), {}, {}, [](auto) {});
}

void Client::read(Id channel)
{
    if (!session || !store.markRead(channel))
        return;
    ackQueue << channel;
    acks.start();
    emit unreadChanged();
}

void Client::readMany(const QList<Id> &channels)
{
    QJsonArray states;
    for (Id id : channels)
        if (store.reads.contains(id))
            if (const Id last = store.markRead(id))
                states << QJsonObject{{"channel_id", text(id)}, {"message_id", text(last)}, {"read_state_type", 0}};
    while (!states.isEmpty()) {
        QJsonArray part;
        for (int n = 0; n < 100 && !states.isEmpty(); ++n)
            part << states.takeAt(0);
        call("POST", "/read-states/ack-bulk", QJsonObject{{"read_states", part}});
    }
    emit unreadChanged();
}

void Client::watch(Id channel, int last)
{
    const Id guild = store.channels.value(channel).guild;
    if (!live || !guild || (watched == channel && watchedLast >= last))
        return;
    watched = channel;
    watchedLast = qMax(99, (last / 100) * 100 + 99);
    QJsonArray ranges{QJsonArray{0, 99}};
    for (int from = qMax(100, watchedLast - 199); from < watchedLast; from += 100)
        ranges << QJsonArray{from, from + 99};
    transmit({{"op", 14}, {"d", QJsonObject{{"guild_id", text(guild)}, {"typing", true}, {"threads", true}, {"activities", true},
                                             {"members", QJsonArray()}, {"channels", QJsonObject{{text(channel), ranges}}}}}});
}

Profile Client::profile(Id user)
{
    if (!profiles.contains(user) && session && user) {
        profiles[user] = {};
        call("GET", "/users/" + text(user) + "/profile?with_mutual_guilds=false&with_mutual_friends=false", {}, [this, user](const QJsonValue &body) {
            profiles[user] = Profile::from(body.toObject());
            emit profileChanged(user);
        }, [this, user](const QString &) { profiles.remove(user); });
    }
    return profiles.value(user);
}

void Client::press(const Message &message, const Press &press, const QStringList &values)
{
    QJsonObject data{{"component_type", press.type}, {"custom_id", press.id}};
    if (press.type != 2) {
        data["type"] = press.type;
        data["values"] = QJsonArray::fromStringList(values);
    }
    const Id guild = store.channels.value(message.channel).guild;
    const Id nonce = Id(QDateTime::currentMSecsSinceEpoch() - 1420070400000) << 22;
    call("POST", "/interactions", QJsonObject{{"type", 3}, {"nonce", text(nonce)}, {"guild_id", guild ? QJsonValue(text(guild)) : QJsonValue()},
                                              {"channel_id", text(message.channel)}, {"message_id", text(message.id)}, {"message_flags", message.flags},
                                              {"application_id", text(message.application ? message.application : message.author.id)}, {"session_id", sessionId}, {"data", data}});
}

void Client::mute(Id guild, Id channel, bool on)
{
    const auto body = channel ? QJsonObject{{"channel_overrides", QJsonObject{{text(channel), QJsonObject{{"muted", on}}}}}} : QJsonObject{{"muted", on}};
    call("PATCH", "/users/@me/guilds/" + (guild ? text(guild) : "@me") + "/settings", body);
}

void Client::openDirect(Id user, std::function<void(Id)> done)
{
    for (const auto &channel : std::as_const(store.channels))
        if (channel.type == 1 && channel.recipients == QList<Id>{user}) {
            done(channel.id);
            return;
        }
    call("POST", "/users/@me/channels", QJsonObject{{"recipients", QJsonArray{text(user)}}}, [this, done](const QJsonValue &body) {
        store.addChannel(body.toObject());
        emit listsChanged();
        done(idOf(body["id"]));
    });
}

void Client::presence(const QString &status, bool away)
{
    if (!live)
        return;
    store.presence[store.me.id] = status;
    QJsonArray games;
    if (const auto &game = Prefs::get().account(key).game; !game.isEmpty())
        games << QJsonObject{{"name", game}, {"type", 0}};
    transmit({{"op", 3}, {"d", QJsonObject{{"status", status}, {"activities", games}, {"afk", away},
                                            {"since", away ? QDateTime::currentMSecsSinceEpoch() : 0}}}});
    emit presenceChanged();
    emit stateChanged();
}

static bool isAttachment(const QString &url)
{
    static const QRegularExpression place("^https://(cdn\\.discordapp\\.com|media\\.discordapp\\.net)/(ephemeral-)?attachments/");
    return place.match(url).hasMatch();
}

void Client::refresh(QList<FavoriteGif> gifs)
{
    saved = std::move(gifs);
    savedLoaded = true;
    emit savedChanged();
    QStringList old;
    for (const auto &gif : std::as_const(saved))
        if (isAttachment(gif.src))
            old << gif.src;
    for (qsizetype from = 0; from < old.size(); from += 50)
        call("POST", "/attachments/refresh-urls", QJsonObject{{"attachment_urls", QJsonArray::fromStringList(old.mid(from, 50))}}, [this](const QJsonValue &body) {
            for (const QJsonValue pair : body["refreshed_urls"].toArray())
                for (auto &gif : saved)
                    if (gif.src == pair["original"].toString() && pair["refreshed"].isString())
                        gif.src = pair["refreshed"].toString();
            emit savedChanged();
        });
}

static const QString savedPath = "/users/@me/settings-proto/2";

void Client::favorites(std::function<void(const QList<FavoriteGif> &)> done)
{
    call("GET", savedPath, {}, [this, done](const QJsonValue &body) {
        const auto gifs = Proto::favorites(QByteArray::fromBase64(body["settings"].toString().toLatin1()));
        if (!gifs) {
            emit notice("Couldn't read your saved GIFs.");
            return;
        }
        refresh(*gifs);
        if (done)
            done(saved);
    });
}

void Client::favorite(const FavoriteGif &gif, bool add)
{
    call("GET", savedPath, {}, [this, gif, add](const QJsonValue &body) {
        const auto changed = Proto::withFavorite(QByteArray::fromBase64(body["settings"].toString().toLatin1()), gif, add);
        if (!changed) {
            emit notice("Couldn't read your saved GIFs, so nothing was changed.");
            return;
        }
        call("PATCH", savedPath, QJsonObject{{"settings", QString::fromLatin1(changed->toBase64())}}, [this, changed](const QJsonValue &) {
            refresh(Proto::favorites(*changed).value_or(QList<FavoriteGif>()));
        });
    });
}

void Client::gifs(const QString &query, std::function<void(const QList<GifResult> &)> done)
{
    const auto path = query.isEmpty() ? QString("/gifs/trending-gifs?media_format=mp4")
                                      : "/gifs/search?media_format=mp4&q=" + QString::fromLatin1(QUrl::toPercentEncoding(query));
    call("GET", path, {}, [done](const QJsonValue &body) {
        QList<GifResult> out;
        for (const QJsonValue gif : body.toArray())
            out << GifResult{gif["url"].toString(), gif["src"].toString(), gif["width"].toInt(), gif["height"].toInt()};
        done(out);
    });
}

void Client::messages(const QString &path, std::function<void(const QList<Message> &)> done)
{
    call("GET", path, {}, [this, done](const QJsonValue &body) {
        QList<Message> out;
        for (const QJsonValue item : body.isArray() ? body.toArray() : body["messages"].toArray()) {
            const auto message = Message::from(item.isArray() ? item.toArray().first().toObject() : item.toObject());
            store.addUser(message.author);
            out << message;
        }
        done(out);
    });
}
