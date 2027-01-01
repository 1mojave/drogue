#pragma once

#include <QCheckBox>
#include <QLabel>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QToolButton>
#include <QTreeWidget>
#include <QWidget>

#include "accounts.h"
#include "chat.h"
#include "desk.h"
#include "prefs.h"

class Page : public QWidget {
    Q_OBJECT

public:
    Page(Desk &desk, const QString &place) : desk(desk), client(desk.client), place(Accounts::full(&desk.client, place)) {}
    Desk &desk;
    Client &client;
    const QString place;
    bool shared() const { return Accounts::shared(place); }
    virtual QString title() const { return "New Tab"; }
    virtual QString topic() const { return {}; }
    virtual QString symbol() const { return {}; }
    virtual QString picture() const { return {}; }
    virtual bool ring() const { return false; }
    virtual int badge() const { return 0; }
    virtual QString menuName() const { return {}; }
    virtual void fillMenu(QMenu *) {}
    virtual bool discord() const { return false; }
    virtual void addTools(QWidget *) {}
    virtual void shown() {}
    virtual QString status() const { return {}; }

signals:
    void changed();
};

QToolButton *tool(const QString &symbol, const QString &text, QWidget *bar);
QFrame *divider(QWidget *bar);

class AccountsPage : public Page {
    Q_OBJECT

public:
    explicit AccountsPage(Desk &desk);
    QString title() const override { return "Accounts"; }
    QString symbol() const override { return "user"; }
    QString menuName() const override { return "Accounts"; }
    void fillMenu(QMenu *menu) override;
    void addTools(QWidget *bar) override;

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    void update();
    void remove();
    QList<Client *> people() const;
    Client *picked() const;
    bool open = true;
    QPointer<Client> chosen;
    QWidget *panel;
    QLabel *labels[4];
    QCheckBox *automatic;
    QPushButton *enter;
    QList<QPointer<QToolButton>> tools;
};

class NotificationsPage : public Page {
    Q_OBJECT

public:
    struct Entry {
        QString text, button, place;
        Id message = 0;
        Client *friends = nullptr;
    };
    static QList<Entry> entries;
    static int count();
    explicit NotificationsPage(Desk &desk);
    QString title() const override { return "Notifications"; }
    QString symbol() const override { return "bell"; }
    QString menuName() const override { return "Notification"; }
    int badge() const override { return count(); }
    void fillMenu(QMenu *menu) override;
    void addTools(QWidget *bar) override;
    void rebuild();
    static QSet<const Client *> hidden;

signals:
    void dismissed();
    void chosen(const QString &place);

private:
    void clear();
    QWidget *inside;
};

class FriendsPage : public Page {
    Q_OBJECT

public:
    explicit FriendsPage(Desk &desk);
    QString title() const override { return "Discord Friends"; }
    QString symbol() const override { return "book"; }
    QString menuName() const override { return "Friends"; }
    bool discord() const override { return true; }
    void fillMenu(QMenu *menu) override;
    void addTools(QWidget *bar) override;
    void rebuild();

private:
    void addFriend();
    void menu(const QPoint &at);
    QListWidget *list;
};

class MessagesPage : public Page {
    Q_OBJECT

public:
    MessagesPage(Desk &desk, const QString &place);
    QString title() const override { return name; }
    QString symbol() const override { return mark; }
    bool discord() const override { return true; }

private:
    QString name, mark;
    ChatView *view;
};

class LogPage : public Page {
    Q_OBJECT

public:
    explicit LogPage(Desk &desk);
    QString title() const override { return "Event Log"; }
    QString symbol() const override { return "list-ul"; }

private:
    void fill();
    void add(const Journal::Entry &entry);
    QTreeWidget *tree;
    QString wanted;
};

Page *makePage(Desk &desk, const QString &place);
