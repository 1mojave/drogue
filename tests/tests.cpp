#include <QBuffer>
#include <QJsonDocument>
#include <QPainter>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>

#include "chat.h"
#include "client.h"
#include "emoji.h"
#include "host.h"
#include "markup.h"
#include "media.h"
#include "prefs.h"
#include "proto.h"
#include "theme.h"

static QJsonObject json(const char *text)
{
    QJsonParseError error;
    const auto out = QJsonDocument::fromJson(text, &error).object();
    Q_ASSERT(error.error == QJsonParseError::NoError);
    return out;
}

static Store sample()
{
    Store store;
    store.ready(json(R"({
        "user": {"id": "1", "username": "me"},
        "guilds": [{
            "id": "10", "name": "Home", "owner_id": "2",
            "roles": [
                {"id": "10", "permissions": "3072", "position": 0, "color": 0, "name": "@everyone"},
                {"id": "11", "permissions": "0", "position": 1, "color": 255, "name": "Blue"}],
            "members": [{"user": {"id": "1", "username": "me"}, "roles": ["11"], "nick": "Boss"}],
            "channels": [
                {"id": "20", "type": 4, "name": "Cat", "position": 1},
                {"id": "21", "type": 0, "name": "general", "position": 2, "parent_id": "20", "last_message_id": "500"},
                {"id": "22", "type": 0, "name": "secret", "position": 1, "parent_id": "20",
                 "permission_overwrites": [{"id": "10", "type": 0, "allow": "0", "deny": "1024"}]},
                {"id": "23", "type": 0, "name": "blue", "position": 0,
                 "permission_overwrites": [{"id": "10", "allow": "0", "deny": "1024"}, {"id": "11", "allow": "1024", "deny": "0"}]},
                {"id": "24", "type": 0, "name": "readonly", "position": 9,
                 "permission_overwrites": [{"id": "10", "allow": "0", "deny": "2048"}]}]
        }],
        "private_channels": [{"id": "30", "type": 1, "recipients": [{"id": "3", "username": "pal", "global_name": "Pal"}]}],
        "read_state": {"entries": [{"id": "21", "last_message_id": "400", "mention_count": 2}, {"id": "30", "last_message_id": "0"}]},
        "user_guild_settings": [{"guild_id": "10", "muted": false, "message_notifications": 1, "channel_overrides": []}]
    })"));
    return store;
}

static Message message(Id id, Id channel, Id author)
{
    return Message::from({{"id", QString::number(id)}, {"channel_id", QString::number(channel)}, {"content", "hi"}, {"author", QJsonObject{{"id", QString::number(author)}, {"username", "x"}}}});
}

static FavoriteGif gif(const QString &name)
{
    return {"https://tenor.com/view/" + name, "https://media.tenor.com/" + name + ".mp4", true, 320, 240, 0};
}

struct Piece {
    QString text;
    QTextCharFormat format;
};

static QList<Piece> pieces(const QString &text, int block = 0)
{
    static QTextDocument doc;
    Markup::Style style;
    style.unicode = [](QStringView from) {
        int length = 0;
        return EmojiSet::match(from, length) ? length : 0;
    };
    Markup::build(doc, text, style);
    QList<Piece> out;
    const auto line = doc.findBlockByNumber(block);
    for (auto it = line.begin(); !it.atEnd(); ++it)
        out << Piece{it.fragment().text(), it.fragment().charFormat()};
    return out;
}

static QString whole(const QString &text)
{
    QString out;
    for (const auto &piece : pieces(text))
        out += piece.text;
    return out;
}

static QByteArray moving()
{
    return QByteArray::fromBase64("R0lGODlhCAAGAIEAAAAAAAAAAAAAAAAAACH/C05FVFNDQVBFMi4wAwEAAAAh+QQACgAAACwAAAAACAAGAAAIDgABCBxIsKDBgwgTDgwIACH5BAEKAAEALAAAAAAIAAYAgXgAAAAAAAAAAAAAAAgOAAEIHEiwoMGDCBMODAgAIfkEAQoAAQAsAAAAAAgABgCB8AAAAAAAAAAAAAAACA4AAQgcSLCgwYMIEw4MCAA7");
}

class Tests : public QObject {
    Q_OBJECT

private slots:
    void logLeavesOutIdsAndSearches()
    {
        QCOMPARE(Journal::plain("/channels/123/messages?limit=50"), QString("/channels/…/messages"));
        QCOMPARE(Journal::plain("/users/@me/settings-proto/2"), QString("/users/@me/settings-proto/…"));
        QCOMPARE(Journal::plain("/guilds/5/messages/search?content=secret"), QString("/guilds/…/messages/search"));
    }

    void nestsStyles()
    {
        auto out = pieces("a **b *c*** d");
        QCOMPARE(out.size(), 4);
        QCOMPARE(out[0].text, QString("a "));
        QVERIFY(out[1].format.fontWeight() >= QFont::Bold && !out[1].format.fontItalic());
        QVERIFY(out[2].format.fontWeight() >= QFont::Bold && out[2].format.fontItalic());
        QCOMPARE(out[3].text, QString(" d"));
        out = pieces("*a **b** c*");
        QCOMPARE(out.size(), 3);
        for (const auto &piece : out)
            QVERIFY(piece.format.fontItalic());
        QVERIFY(out[1].format.fontWeight() >= QFont::Bold);
    }

    void leavesOrdinaryTextAlone()
    {
        for (const char *text : {"snake_case_name", "2 * 3 * 4", "a < b", "**", "`", "[x](y)", "||", "5 # 6", "123"})
            QCOMPARE(whole(text), QString(text));
        QCOMPARE(whole("\\*no\\*"), QString("*no*"));
    }

    void readsReferences()
    {
        const auto out = pieces("<@!12><@&3><#4><a:wow:5><t:60:R>");
        QVERIFY(out.size() >= 5);
        QVERIFY(out[0].text.contains("12") && out[0].format.isAnchor());
        QVERIFY(out[1].text.contains("3"));
        QVERIFY(out[2].text.contains("4") && out[2].format.isAnchor());
        QCOMPARE(out[3].format.objectType(), int(Markup::EmojiObject));
    }

    void trimsLinks()
    {
        const auto out = pieces("see https://a.b/c_(d)).");
        QCOMPARE(out.size(), 3);
        QCOMPARE(out[1].text, QString("https://a.b/c_(d)"));
        QCOMPARE(out[1].format.anchorHref(), QString("https://a.b/c_(d)"));
        QCOMPARE(out[2].text, QString(")."));
    }

    void splitsCodeAndQuotes()
    {
        QTextDocument doc;
        Markup::build(doc, "hi\n```rs\nlet x = 1;\n```\n> q\nr", {});
        QStringList lines;
        int code = 0, quote = 0;
        for (auto block = doc.begin(); block.isValid(); block = block.next()) {
            lines << block.text();
            code += block.blockFormat().hasProperty(Markup::CodeBlock);
            quote += block.blockFormat().hasProperty(Markup::Quote);
        }
        QCOMPARE(lines, QStringList({"hi", "rs\u2028let x = 1;", "q", "r"}));
        QCOMPARE(code, 1);
        QCOMPARE(quote, 1);
    }

    void findsEmoji()
    {
        const auto emoji = [](const QString &text, int at) { return pieces(text).value(at).format.objectType() == Markup::EmojiObject; };
        QVERIFY(emoji("a👍b", 1));
        QVERIFY(emoji("👍🏽", 0));
        QVERIFY(emoji("🇯🇵", 0));
        QVERIFY(emoji("❤️", 0));
        QCOMPARE(pieces("👍🏽").size(), 1);
        QCOMPARE(pieces("🇯🇵").size(), 1);
    }

    void survivesOddInput()
    {
        for (const char *text : {"", "```", "``````", "<", "<@", "**__~~||", "\\", "🇯", "👨\u200d", "> ", "h", "[](", "é_é_", "***", "```a```b```", "<t:99999999999999999999:R>", "<a:x:>", ":::", "||```||"})
            pieces(text);
        for (const char *mark : {"*", "_", "~", "|", "`", "**_", "~~||"})
            pieces(QString(mark).repeated(4000 / int(qstrlen(mark))));
        pieces("```" + QString(3990, '\n'));
        pieces(QString("`a``b").repeated(800));
        pieces(QString("> ").repeated(1500));
        pieces(QString("[a](").repeated(1000));
    }

    void playsEveryGifFrame()
    {
        Asset asset("https://x/a.gif", false);
        asset.finish(moving());
        QCOMPARE(asset.state, Asset::Ready);
        QVERIFY(asset.moving());
        QCOMPARE(asset.size(), QSize(8, 6));
        QSet<int> shades;
        const auto look = [&] {
            shades << qRound(asset.frame().toImage().pixelColor(3, 3).red() / 120.0);
            return shades.size() == 3;
        };
        QTRY_VERIFY_WITH_TIMEOUT(look(), 3000);
    }

    void gifsPauseWhenNobodyLooks()
    {
        Asset asset("https://x/a.gif", false);
        asset.finish(moving());
        asset.frame();
        QSignalSpy spy(&asset, &Asset::changed);
        QTest::qWait(1900);
        spy.clear();
        QTest::qWait(350);
        QCOMPARE(spy.count(), 0);
        asset.frame();
        QTRY_VERIFY(spy.count() > 0);
    }

    void shrinksLargePictures()
    {
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        QImage image(6000, 3000, QImage::Format_RGB32);
        image.fill(Qt::red);
        image.save(&buffer, "PNG", 90);
        Asset asset("https://x/a.png", false);
        asset.finish(bytes);
        QCOMPARE(asset.frame().size(), QSize(4096, 2048));
    }

    void brokenFilesFailQuietly()
    {
        for (const auto &bytes : {QByteArray(), QByteArray("\0\0\0\x18 nonsense", 13), moving().left(15)}) {
            Asset asset("https://x/a.gif", false);
            asset.finish(bytes);
            QCOMPARE(asset.state, Asset::Failed);
        }
    }

    void onlyLoadsSecureAddresses()
    {
        QVERIFY(Media::allowed("https://cdn.discordapp.com/x.png"));
        for (const char *url : {"http://192.168.0.1/x.png", "http://127.0.0.1:80/x.png", "http://127.0.0.1:80@evil.example/x", "file:///etc/passwd"})
            QVERIFY(!Media::allowed(url));
        qputenv("PULLCORD_SITE", "http://127.0.0.1:9100");
        QVERIFY(Media::allowed("http://127.0.0.1:9100/x.png"));
        QVERIFY(!Media::allowed("http://127.0.0.1:9100@evil.example/x.png"));
        qunsetenv("PULLCORD_SITE");
    }

    void explainsErrors()
    {
        QVERIFY(Client::explain(400, json(R"({"captcha_key": ["x"]})")).contains("human check"));
        QVERIFY(Client::explain(403, json(R"({"message": "Missing Access"})")).contains("Missing Access"));
        QVERIFY(Client::explain(500, {}).contains("500"));
    }

    void onlyThisComputerCanReplaceDiscord()
    {
        const auto read = [](const char *value) {
            qputenv("PULLCORD_TEST_URL", value);
            return Client::local("PULLCORD_TEST_URL", "http");
        };
        QCOMPARE(read("http://127.0.0.1:9000"), QString("http://127.0.0.1:9000"));
        for (const char *bad : {"http://127.0.0.1.evil.com/", "http://127.0.0.1:x@evil.com/", "http://127.0.0.1:80@evil.com/", "ws://127.0.0.1:80", "https://evil.example"})
            QVERIFY(read(bad).isEmpty());
        QVERIFY(host::isLocal("http://127.0.0.1:9100"));
        for (const char *bad : {"http://127.0.0.1:9100@evil.example", "https://evil.example", "http://127.0.0.1:", "http://127.0.0.1:123456"})
            QVERIFY(!host::isLocal(bad));
    }

    void windowListensOnlyToItsOwnSite()
    {
        const auto site = "https://discord.com";
        QVERIFY(host::within(site, "https://discord.com/login"));
        QVERIFY(host::within(site, "https://discord.com"));
        QVERIFY(!host::within(site, "http://discord.com/login"));
        QVERIFY(!host::within(site, "https://discord.com.evil.example/"));
        QVERIFY(host::script(site).find("\"https://discord.com\"") != std::string::npos);
    }

    void answersReachTheRequestThatAsked()
    {
        Client client;
        client.session = true;
        int got = 0;
        QString why;
        client.pending[7] = {"GET", "/x", {}, [&](const QJsonValue &) { ++got; }, [&](const QString &text) { why = text; }, {}, 0};
        client.line(R"(r{"id":8,"status":200,"body":1})");
        QCOMPARE(got, 0);
        client.line(R"(r{"id":7,"status":403,"body":{"message":"no"}})");
        QCOMPARE(got, 0);
        QVERIFY(why.contains("no"));
        client.line(R"(r{"id":7,"status":200,"body":1})");
        QCOMPARE(got, 0);
    }

    void understandsWhatTheWindowSays()
    {
        Client client;
        client.wanted = false;
        for (const char *text : {"", "?", "r", "r{", "g", "g{}", "c", "cnope"})
            client.line(text);
        client.line("y");
        QCOMPARE(client.state, Client::Disconnected);
        QVERIFY(client.signedIn());
        client.line("o");
        QCOMPARE(client.state, Client::SignedOut);
        QVERIFY(!client.signedIn());
    }

    void signInRefusedOnlyWhenDiscordSaysSo()
    {
        Client client;
        client.session = true;
        for (const char *code : {"c1006", "c1000", "c4000", "c4007", "c4009"}) {
            client.line(code);
            QVERIFY(client.state != Client::Rejected);
        }
        client.line("c4004");
        QCOMPARE(client.state, Client::Rejected);
    }

    void firstFramesOpenTheChannels()
    {
        Client client;
        client.session = true;
        QSignalSpy ready(&client, &Client::ready);
        client.line(R"(g{"op": 10, "d": {"heartbeat_interval": 41250}})");
        client.line(R"(g{"op": 0, "s": 1, "t": "READY", "d": {"session_id":"a","resume_gateway_url":"x","user":{"id":"1","username":"me"},"users":[{"id":"3","username":"pal"}],"guilds":[{"id":"10","joined_at":"x","properties":{"name":"Home","owner_id":"2"},"roles":[{"id":"10","permissions":"3072","name":"@everyone"}],"channels":[{"id":"21","type":0,"name":"general"}]}],"merged_members":[[{"user_id":"1","roles":[]}]],"private_channels":[{"id":"30","type":1,"recipient_ids":["3"]}],"read_state":{"entries":[]},"user_guild_settings":{"entries":[]}}})");
        QCOMPARE(ready.count(), 1);
        QCOMPARE(client.state, Client::Online);
        QCOMPARE(client.store.guilds[10].name, QString("Home"));
        QCOMPARE(client.store.textChannels(10), QList<Id>{21});
        QCOMPARE(client.store.title(30), QString("pal"));
    }

    void favoritesAddReadAndRemove()
    {
        const auto one = Proto::withFavorite({}, gif("a"), true), two = Proto::withFavorite(*one, gif("b"), true);
        const auto read = *Proto::favorites(*two);
        QCOMPARE(read.size(), 2);
        QCOMPARE(read[0].url, gif("b").url);
        QCOMPARE(read[0].src, gif("b").src);
        QVERIFY(read[0].width == 320 && read[0].height == 240 && read[0].video);
        const auto left = *Proto::favorites(*Proto::withFavorite(*two, gif("b"), false));
        QCOMPARE(left.size(), 1);
        QCOMPARE(left[0].url, gif("a").url);
        QCOMPARE(Proto::favorites(*Proto::withFavorite(*one, gif("a"), true))->size(), 1);
    }

    void favoritesKeepUnrelatedSettings()
    {
        const auto other = QByteArray::fromHex("0a02080548ac023d01020304");
        const auto changed = *Proto::withFavorite(other, gif("a"), true);
        QVERIFY(changed.startsWith(other));
        QCOMPARE(Proto::favorites(changed)->size(), 1);
    }

    void favoritesRejectBrokenData()
    {
        QVERIFY(!Proto::favorites(QByteArray::fromHex("12ff")));
        QVERIFY(!Proto::withFavorite(QByteArray::fromHex("ff"), gif("a"), true));
    }

    void settingsSurviveARoundTrip()
    {
        auto &p = Prefs::get();
        const auto before = p.write();
        p.spacing = 7;
        p.tabs = {"channel:18446744073709551615", "friends"};
        p.names = {{7, "Pal"}};
        p.folders = {{"Work", false, {"1", "2", "2/18446744073709551615"}}};
        p.ignored = {9};
        const auto text = QJsonDocument(p.write()).toJson();
        p.read(before);
        QCOMPARE(p.spacing, 0);
        p.read(QJsonDocument::fromJson(text).object());
        QCOMPARE(p.spacing, 7);
        QCOMPARE(p.tabs, QStringList({"channel:18446744073709551615", "friends"}));
        QCOMPARE(p.names.value(7), QString("Pal"));
        QCOMPARE(p.folders.value(0).items, QStringList({"1", "2", "2/18446744073709551615"}));
        QVERIFY(!p.folders.value(0).open && p.ignored.contains(9));
        p.read(json(R"({"extra_spacing": 3, "unknown": [1], "tabs": 5})"));
        QCOMPARE(p.spacing, 3);
        p.read(before);
    }

    void readsTheFirstPayload()
    {
        const auto store = sample();
        QCOMPARE(store.channelsIn(10, 0), QList<Id>({23, 24}));
        QCOMPARE(store.channelsIn(10, 20), QList<Id>{21});
        QVERIFY(store.unread(21));
        QCOMPARE(store.badge(21), 2);
        QCOMPARE(store.title(30), QString("Pal"));
        QCOMPARE(store.name(10, 1), QString("Boss"));
        QCOMPARE(store.color(10, 1), 255);
        QVERIFY(store.canSend(21) && !store.canSend(24) && store.canSend(30));
    }

    void namesFollowTheChoices()
    {
        const auto store = sample();
        auto &p = Prefs::get();
        p.nicknames = false;
        QCOMPARE(store.name(10, 1), QString("me"));
        p.names[1] = "Myself";
        QCOMPARE(store.name(10, 1), QString("Myself"));
        p.names.clear();
        p.nicknames = true;
    }

    void channelsCanBeMarkedRead()
    {
        auto store = sample();
        QCOMPARE(store.markRead(21), Id(500));
        QVERIFY(!store.unread(21) && store.badge(21) == 0);
        QCOMPARE(store.markRead(21), Id(0));
    }

    void friendsAreSortedByKindAndName()
    {
        auto store = sample();
        for (const auto &[id, name, kind] : {std::tuple("5", "zed", 1), std::tuple("6", "Amy", 1), std::tuple("7", "new", 3)})
            store.relate({{"id", id}, {"type", kind}, {"user", QJsonObject{{"id", id}, {"username", name}}}});
        store.see(json(R"({"user": {"id": "5"}, "status": "idle"})"));
        QCOMPARE(store.related({1}), QList<Id>({6, 5}));
        QCOMPARE(store.related({3, 4}), QList<Id>{7});
        QCOMPARE(store.status(5), QString("idle"));
        QCOMPARE(store.status(6), QString("offline"));
    }

    void notifiesOnlyWhenItShould()
    {
        auto store = sample();
        QVERIFY(!store.addMessage(message(600, 21, 5), false));
        QVERIFY(store.addMessage(message(601, 30, 3), false));
        QCOMPARE(store.badge(30), 1);
        QCOMPARE(store.badge(23), 0);
        store.addMessage(message(700, 23, 5), false);
        store.addMessage(message(701, 23, 5), false);
        QCOMPARE(store.badge(23), 2);
        QVERIFY(!store.addMessage(message(602, 30, 3), true));
        QCOMPARE(store.badge(30), 0);
        auto ping = message(603, 21, 5);
        User mine;
        mine.id = 1;
        ping.mentions << mine;
        QVERIFY(store.addMessage(ping, false));
        store.muted.insert(21);
        ping.id = 604;
        QVERIFY(!store.addMessage(ping, false));
        QVERIFY(!store.addMessage(message(605, 30, 1), false));
    }

    void historyStaysSortedAndUnique()
    {
        auto store = sample();
        store.addHistory(21, 0, {message(9, 21, 5), message(7, 21, 5)});
        store.addMessage(message(12, 21, 5), true);
        store.addMessage(message(12, 21, 5), true);
        store.addHistory(21, 7, {message(3, 21, 5), message(5, 21, 5)});
        QList<Id> ids;
        for (const auto &m : store.logs[21].messages)
            ids << m.id;
        QCOMPARE(ids, QList<Id>({3, 5, 7, 9, 12}));
        QVERIFY(store.logs[21].complete);
    }

    void partialEditsKeepTheRest()
    {
        auto store = sample();
        store.addHistory(21, 0, {message(9, 21, 5)});
        store.editMessage(json(R"({"id": "9", "channel_id": "21", "embeds": [{"type": "rich", "title": "New"}]})"));
        QCOMPARE(store.logs[21].messages[0].content, QString("hi"));
        QCOMPARE(store.logs[21].messages[0].embeds.size(), 1);
    }

    void reactionsCountUpAndDown()
    {
        auto store = sample();
        store.addHistory(21, 0, {message(9, 21, 5)});
        Emoji emoji;
        emoji.name = "👍";
        store.react(21, 9, 1, emoji, true);
        store.react(21, 9, 5, emoji, true);
        store.react(21, 9, 1, emoji, false);
        const auto reaction = store.logs[21].messages[0].reactions[0];
        QVERIFY(reaction.count == 1 && !reaction.me);
        store.react(21, 9, 5, emoji, false);
        QVERIFY(store.logs[21].messages[0].reactions.isEmpty());
    }

    void memberListFollowsChanges()
    {
        auto store = sample();
        store.updateRows(json(R"({"guild_id": "10", "ops": [
            {"op": "SYNC", "range": [0, 99], "items": [{"group": {"id": "11", "count": 1}}, {"member": {"user": {"id": "5", "username": "5"}, "roles": [], "presence": {"status": "online"}}}]},
            {"op": "INSERT", "index": 1, "item": {"member": {"user": {"id": "6", "username": "6"}, "roles": [], "presence": {"status": "online"}}}},
            {"op": "DELETE", "index": 2},
            {"op": "DELETE", "index": 90}]})"));
        QCOMPARE(store.rows[10].size(), 2);
        QCOMPARE(store.rows[10][0].group, QString("Blue"));
        QCOMPARE(store.rows[10][1].user, Id(6));
        QCOMPARE(store.status(6), QString("online"));
    }

    void chatDrawsAndSurvivesResizing()
    {
        Client client;
        client.store = sample();
        QList<Message> many;
        for (Id id = 1; id <= 60; ++id)
            many << message(id << 22, 21, id % 3 + 1);
        client.store.addHistory(21, 0, many);
        ChatView view(client);
        view.resize(600, 400);
        view.show();
        view.setChannel(21);
        QVERIFY(view.atBottom());
        for (int width : {900, 200, 60, 600}) {
            view.resize(width, 400);
            QCoreApplication::processEvents();
            const auto shot = view.grab().toImage();
            QVERIFY(shot.width() >= width);
        }
        QVERIFY(view.atBottom());
        client.store.deleteMessage(21, many.last().id);
        view.setChannel(21);
        view.select(many[3].id);
        QVERIFY(!view.atBottom());
    }
};

int main(int count, char **words)
{
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QTemporaryDir folder;
    qputenv("PULLCORD_HOME", folder.path().toUtf8());
    QApplication app(count, words);
    applyTheme("Carbon");
    Tests tests;
    return QTest::qExec(&tests, count, words);
}

#include "tests.moc"
