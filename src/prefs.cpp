#include "prefs.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

Prefs &Prefs::get()
{
    static Prefs prefs;
    return prefs;
}

QString Prefs::folder()
{
    const auto home = qEnvironmentVariable("DROGUE_HOME");
    if (!home.isEmpty())
        return home;
#ifdef Q_OS_WIN
    return QDir::fromNativeSeparators(qEnvironmentVariable("APPDATA")) + "/Drogue/config";
#else
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/drogue";
#endif
}

QString Prefs::dataFolder()
{
    const auto home = qEnvironmentVariable("DROGUE_HOME");
    if (!home.isEmpty())
        return home;
#ifdef Q_OS_WIN
    return QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA")) + "/Drogue/data";
#else
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/drogue";
#endif
}

bool Prefs::adopt()
{
    if (!qEnvironmentVariable("DROGUE_HOME").isEmpty())
        return true;
    const auto earlier = [](QString path) {
        const auto at = path.lastIndexOf("drogue", -1, Qt::CaseInsensitive);
        return path.replace(at, 6, path[at].isUpper() ? "Pullcord" : "pullcord");
    };
    QList<std::pair<QString, QString>> moves;
    for (const auto &now : {dataFolder(), folder()})
        if (!QFileInfo::exists(now) && QFileInfo::exists(earlier(now)))
            moves << std::pair(earlier(now), now);
    if (moves.isEmpty())
        return true;
    if (QFileInfo::exists(earlier(folder()))) {
        QLockFile lock(earlier(folder()) + "/running.lock");
        lock.setStaleLockTime(0);
        if (!lock.tryLock(3000))
            return false;
    }
    for (const auto &[from, to] : moves) {
        QDir().mkpath(QFileInfo(to).path());
        bool done = false;
        for (int n = 0; n < 20 && !done; ++n) {
            done = QDir().rename(from, to);
            if (!done)
                QThread::msleep(150);
        }
        if (!done)
            return false;
    }
    return true;
}

template <typename Visit>
void Prefs::fields(Visit visit)
{
    visit("images", &Prefs::images);
    visit("previews", &Prefs::previews);
    visit("extra_spacing", &Prefs::spacing);
    visit("close_buttons", &Prefs::closeButtons);
    visit("tab_highlight", &Prefs::tabHighlight);
    visit("restore_tabs", &Prefs::restoreTabs);
    visit("accounts_on_launch", &Prefs::accountsOnLaunch);
    visit("reuse_tabs", &Prefs::reuseTabs);
    visit("wide_scrollbar", &Prefs::wideScrollbar);
    visit("invert_drag", &Prefs::invertDrag);
    visit("invert_wheel", &Prefs::invertWheel);
    visit("hide_sidebar_scrollbar", &Prefs::hideSidebarScrollbar);
    visit("drag_speed", &Prefs::dragSpeed);
    visit("scroll_speed", &Prefs::scrollSpeed);
    visit("smooth_scroll", &Prefs::smoothScroll);
    visit("decorations", &Prefs::decorations);
    visit("name_colors", &Prefs::nameColors);
    visit("server_tags", &Prefs::serverTags);
    visit("custom_status", &Prefs::customStatus);
    visit("profile_details", &Prefs::profileDetails);
    visit("middle_speed", &Prefs::middleSpeed);
    visit("auto_idle", &Prefs::autoIdle);
    visit("idle_minutes", &Prefs::idleMinutes);
    visit("send_typing", &Prefs::reportTyping);
    visit("show_typing", &Prefs::showTyping);
    visit("flash", &Prefs::flash);
    visit("tray", &Prefs::tray);
    visit("stay_in_tray", &Prefs::stayInTray);
    visit("popups", &Prefs::popups);
    visit("tab_icons", &Prefs::tabIcons);
    visit("status_bar", &Prefs::statusBar);
    visit("code_return", &Prefs::codeReturn);
    visit("low_data", &Prefs::lowData);
    visit("nicknames", &Prefs::nicknames);
    visit("tags", &Prefs::tags);
    visit("status_in_chat", &Prefs::statusInChat);
    visit("avatars", &Prefs::avatars);
    visit("friend_alerts", &Prefs::friendAlerts);
    visit("avatar_size", &Prefs::avatarSize);
    visit("emoji_size", &Prefs::emojiSize);
    visit("markdown", &Prefs::markdown);
    visit("move_gifs", &Prefs::moveGifs);
    visit("theme", &Prefs::theme);
    visit("chat_font", &Prefs::chatFont);
    visit("code_font", &Prefs::codeFont);
    visit("sidebar_font", &Prefs::sidebarFont);
    visit("chat_smooth", &Prefs::chatSmooth);
    visit("code_smooth", &Prefs::codeSmooth);
    visit("sidebar_smooth", &Prefs::sidebarSmooth);
    visit("proxy_type", &Prefs::proxyType);
    visit("proxy_port", &Prefs::proxyPort);
    visit("proxy_host", &Prefs::proxyHost);
    visit("proxy_user", &Prefs::proxyUser);
    visit("proxy_password", &Prefs::proxyPassword);
    visit("sidebar", &Prefs::sidebar);
    visit("auto_connect", &Prefs::autoConnect);
    visit("users_list", &Prefs::users);
    visit("sidebar_width", &Prefs::sidebarWidth);
    visit("users_width", &Prefs::usersWidth);
    visit("sidebar_fits", &Prefs::sidebarFits);
    visit("users_fit", &Prefs::usersFit);
    visit("picture_size", &Prefs::pictureSize);
    visit("volume", &Prefs::volume);
    visit("user_avatars", &Prefs::userAvatars);
    visit("tab", &Prefs::tab);
}

static void take(const QJsonValue &v, bool &out) { out = v.toBool(out); }
static void take(const QJsonValue &v, int &out) { out = v.toInt(out); }
static void take(const QJsonValue &v, double &out) { out = v.toDouble(out); }
static void take(const QJsonValue &v, QString &out) { out = v.toString(out); }

static QSet<Id> idSet(const QJsonValue &value)
{
    QSet<Id> out;
    for (const QJsonValue item : value.toArray())
        if (idOf(item))
            out << idOf(item);
    return out;
}

template <typename List>
static QJsonArray idList(const List &ids)
{
    QJsonArray out;
    for (Id id : ids)
        out << QString::number(id);
    return out;
}

static QStringList texts(const QJsonValue &value)
{
    QStringList out;
    for (const QJsonValue item : value.toArray())
        if (item.isString())
            out << item.toString();
    return out;
}

void Prefs::read(const QJsonObject &o)
{
    fields([&](const char *name, auto field) { take(o[QLatin1String(name)], this->*field); });
    folders.clear();
    for (const QJsonValue item : o["folders"].toArray()) {
        Folder folder{item.toObject()["name"].toString(), item.toObject()["open"].toBool(true), {}};
        folder.items = texts(item.toObject()["items"]);
        folders << folder;
    }
    if (!o.contains("folders"))
        folders << Folder{"Favorites", true, {}};
    accounts.clear();
    for (const QJsonValue item : o["accounts"].toArray()) {
        Account known{item["key"].toString(), item["name"].toString(), item["avatar"].toString(), item["presence"].toString(), item["game"].toString(), idOf(item["user"])};
        for (const QJsonValue id : item["server_order"].toArray())
            known.order << idOf(id);
        static const QRegularExpression number("^\\d{0,6}$");
        if (number.match(known.key).hasMatch())
            accounts << known;
    }
    if (!o["accounts"].isArray()) {
        Account first;
        first.presence = o["presence"].toString();
        first.game = o["game"].toString();
        for (const QJsonValue id : o["server_order"].toArray())
            first.order << idOf(id);
        accounts << first;
    }
    leaving = texts(o["leaving"]);
    openGuilds.clear();
    for (const auto &text : texts(o["open_guilds"]))
        openGuilds << text;
    shutCategories = idSet(o["shut_categories"]);
    ignored = idSet(o["ignored"]);
    names.clear();
    const auto known = o["names"].toObject();
    for (auto item = known.begin(); item != known.end(); ++item)
        names[item.key().toULongLong()] = item.value().toString();
    shutSections = QSet<QString>();
    for (const auto &text : texts(o["shut_sections"]))
        shutSections << text;
    tabs = texts(o["tabs"]);
    recentEmoji = texts(o["recent_emoji"]);
    geometry = QByteArray::fromBase64(o["geometry"].toString().toLatin1());
    avatarSize = qBound(16, avatarSize, 128);
    emojiSize = qBound(12, emojiSize, 128);
    pictureSize = qBound(80, pictureSize, 1200);
    volume = qBound(0, volume, 100);
    sidebarWidth = qBound(90, sidebarWidth, 600);
    usersWidth = qBound(90, usersWidth, 600);
}

QJsonObject Prefs::write() const
{
    QJsonObject o;
    fields([&](const char *name, auto field) { o[QLatin1String(name)] = this->*field; });
    QJsonArray shelves;
    for (const auto &folder : folders)
        shelves << QJsonObject{{"name", folder.name}, {"open", folder.open}, {"items", QJsonArray::fromStringList(folder.items)}};
    o["folders"] = shelves;
    QJsonArray people;
    for (const auto &known : accounts)
        people << QJsonObject{{"key", known.key}, {"name", known.name}, {"avatar", known.avatar}, {"presence", known.presence}, {"game", known.game},
                              {"user", QString::number(known.user)}, {"server_order", idList(known.order)}};
    o["accounts"] = people;
    o["leaving"] = QJsonArray::fromStringList(leaving);
    o["open_guilds"] = QJsonArray::fromStringList(QStringList(openGuilds.begin(), openGuilds.end()));
    o["shut_categories"] = idList(shutCategories);
    o["ignored"] = idList(ignored);
    QJsonObject known;
    for (auto item = names.begin(); item != names.end(); ++item)
        known[QString::number(item.key())] = item.value();
    o["names"] = known;
    o["shut_sections"] = QJsonArray::fromStringList(QStringList(shutSections.begin(), shutSections.end()));
    o["tabs"] = QJsonArray::fromStringList(tabs);
    o["recent_emoji"] = QJsonArray::fromStringList(recentEmoji);
    o["geometry"] = QString::fromLatin1(geometry.toBase64());
    return o;
}

Account &Prefs::account(const QString &key)
{
    for (auto &known : accounts)
        if (known.key == key)
            return known;
    accounts << Account{key};
    return accounts.last();
}

void Prefs::load()
{
    QFile file(folder() + "/settings.json");
    read(file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject());
}

void Prefs::save()
{
    waiting = false;
    QDir().mkpath(folder());
    QSaveFile file(folder() + "/settings.json");
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    file.write(QJsonDocument(write()).toJson());
    file.commit();
}

void Prefs::later()
{
    if (waiting)
        return;
    waiting = true;
    QTimer::singleShot(500, this, [this] {
        if (waiting)
            save();
    });
}

QFont Prefs::font(const QString &wanted, bool smooth) const
{
    QFont font = QApplication::font();
    if (!wanted.isEmpty())
        font.fromString(wanted);
    if (!smooth)
        font.setStyleStrategy(QFont::NoAntialias);
    return font;
}

QFont Prefs::code() const
{
    if (!codeFont.isEmpty())
        return font(codeFont, codeSmooth);
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPointSizeF(QApplication::font().pointSizeF());
    if (!codeSmooth)
        font.setStyleStrategy(QFont::NoAntialias);
    return font;
}

Journal &Journal::get()
{
    static Journal journal;
    return journal;
}

QString Journal::plain(const QString &path)
{
    static const QRegularExpression known("^[a-z@-]*$");
    auto parts = path.section('?', 0, 0).split('/');
    for (auto &part : parts)
        if (!known.match(part).hasMatch())
            part = QStringLiteral("…");
    return parts.join('/');
}

void Journal::note(const QString &type, const QString &text, const QString &level)
{
    auto &journal = get();
    journal.entries << Entry{QDateTime::currentDateTime(), level, type, text};
    if (journal.entries.size() > 2000)
        journal.entries.remove(0, 500);
    emit journal.added();
    QDir().mkpath(Prefs::folder());
    QFile file(Prefs::folder() + "/log.txt");
    const bool full = file.size() > (256 << 10);
    if (!file.open(full ? QIODevice::WriteOnly : QIODevice::Append))
        return;
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    file.write((QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss") + " " + text + "\n").toUtf8());
}
