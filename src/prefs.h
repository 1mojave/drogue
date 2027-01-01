#pragma once

#include <QFont>
#include <QObject>

#include "model.h"

struct Folder {
    QString name;
    bool open = true;
    QStringList items;
};

struct Account {
    QString key, name, avatar, presence, game;
    Id user = 0;
    QList<Id> order;
};

class Prefs : public QObject {
    Q_OBJECT

public:
    static Prefs &get();

    bool images = true, previews = true;
    int spacing = 0;
    bool closeButtons = true, tabHighlight = false, restoreTabs = true, accountsOnLaunch = true, reuseTabs = true;
    bool wideScrollbar = false, invertDrag = false, invertWheel = false, hideSidebarScrollbar = false;
    double dragSpeed = 2.0, scrollSpeed = 1.0, middleSpeed = 1.0;
    bool smoothScroll = true;
    bool decorations = true, nameColors = true, serverTags = true, customStatus = true, profileDetails = true;
    bool autoIdle = true;
    int idleMinutes = 5;
    bool reportTyping = true, showTyping = true;
    bool flash = true, tray = false, stayInTray = false;
    int popups = 1;
    bool tabIcons = true, statusBar = true, codeReturn = false, lowData = false;
    bool nicknames = true, tags = false, statusInChat = false, avatars = true, friendAlerts = true;
    int avatarSize = 32, emojiSize = 28, pictureSize = 300, volume = 70;
    bool markdown = true, moveGifs = true;
    QString theme = "Carbon";
    QString chatFont, codeFont, sidebarFont;
    bool chatSmooth = true, codeSmooth = true, sidebarSmooth = true;
    int proxyType = 0, proxyPort = 0;
    QString proxyHost, proxyUser, proxyPassword;
    bool sidebar = true, autoConnect = true, users = false, userAvatars = true;
    int sidebarWidth = 181, usersWidth = 165;
    bool sidebarFits = true, usersFit = true;
    QList<Folder> folders;
    QList<Account> accounts;
    QStringList leaving;
    Account &account(const QString &key);
    QSet<Id> shutCategories, ignored;
    QSet<QString> openGuilds;
    QHash<Id, QString> names;
    QSet<QString> shutSections;
    QStringList tabs, recentEmoji;
    int tab = 0;
    QByteArray geometry;

    void load();
    void save();
    void read(const QJsonObject &o);
    QJsonObject write() const;
    void later();
    QFont font(const QString &wanted, bool smooth) const;
    QFont chat() const { return font(chatFont, chatSmooth); }
    QFont code() const;
    QFont side() const { return font(sidebarFont, sidebarSmooth); }

    static bool adopt();
    static QString folder();
    static QString dataFolder();

signals:
    void changed();
    void bookmarksChanged();

private:
    Prefs() = default;
    template <typename Visit>
    static void fields(Visit visit);
    bool waiting = false;
};

class Journal : public QObject {
    Q_OBJECT

public:
    struct Entry {
        QDateTime when;
        QString level, type, text;
    };
    static Journal &get();
    static void note(const QString &type, const QString &text, const QString &level = "Info");
    static QString plain(const QString &path);
    QList<Entry> entries;

signals:
    void added();
};
