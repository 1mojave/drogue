#pragma once

#include <QMenu>
#include <QObject>
#include <QWidgetAction>

#include "client.h"

class Desk : public QObject {
    Q_OBJECT

public:
    Desk(Client &client, QWidget *window) : QObject(window), client(client), window(window) {}

    Client &client;
    QWidget *const window;

    void userMenu(Id user, Id guild, Id channel, const QPoint &at);
    void messageMenu(const Message &message, const QString &link, const Picture &picture, const QPoint &at);
    void channelMenu(Id channel, int folder, const QPoint &at);
    void serverMenu(Id guild, const QPoint &at);
    void folderMenu(int folder, const QPoint &at);
    void sectionMenu(bool bookmarks, const QPoint &at);
    void directsMenu(const QPoint &at);
    void statusMenu(const QPoint &corner);
    void fillDiscord(QMenu *menu);

    void properties(Id channel);
    void serverSettings(Id guild, Id channel = 0);
    void invite(Id channel);
    void react(const Message &message, const QPoint &at);
    void details(const Message &message);
    void manageServers();
    void ignoredUsers();
    void acceptInvitation();
    void game();
    void manageBookmarks();
    void setStatus(const QString &status);
    bool confirm(const QString &title, const QString &question, const QString &button);

signals:
    void openWanted(const QString &place, bool newTab);
    void jumpWanted(Id channel, Id message);
    void replyWanted(Id channel, Id message);
    void editWanted(Id channel, Id message);

private:
    void addBookmarks(QMenu *menu, Id channel, int folder);
    void show(QMenu *menu, const QPoint &at);
};

QWidgetAction *userCard(Client &client, Id user, Id guild, QObject *parent);
