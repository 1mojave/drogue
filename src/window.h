#pragma once

#include <QMainWindow>
#include <QMenuBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QSystemTrayIcon>

#include "channel.h"
#include "desk.h"
#include "sidebar.h"

struct Tab {
    Page *page = nullptr;
    QStringList back, forward;
};

class TabStrip : public QWidget {
    Q_OBJECT

public:
    explicit TabStrip(QList<Tab> &tabs, QWidget *parent = nullptr);
    int current = 0;

signals:
    void chosen(int index);
    void closed(int index);
    void added();
    void moved(int from, int to);
    void menuWanted(int index, const QPoint &at);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    QRect box(int index) const;
    QRect cross(int index) const;
    QRect plus() const;
    int at(const QPoint &point) const;
    QList<Tab> &tabs;
    QPoint mouse{-1, -1};
    int held = -1;
};

class NavBar : public QWidget {
    Q_OBJECT

public:
    explicit NavBar(QWidget *parent = nullptr);
    void show(Page *page, bool back, bool forward);
    void renew() { page = nullptr; }

signals:
    void stepped(bool back);

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    bool event(QEvent *event) override;

private:
    QPointer<Page> page;
    QWidget *tools = nullptr;
    bool canBack = false, canForward = false;
    int hover = 0;
};

class StatusBar : public QWidget {
    Q_OBJECT

public:
    explicit StatusBar(QWidget *parent = nullptr);
    void say(const QString &text);
    QString typing;
    int split = 181;
    Client *client = nullptr;

signals:
    void clicked();

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    QString text;
    QTimer clear;
};

class Window : public QMainWindow {
    Q_OBJECT

public:
    Window(const QStringList &places, int chosen, bool first);
    void open(const QString &place, bool newTab);
    void notify(const QString &title, const QString &text, const QString &place);
    bool showing(const Client *client, Id channel) const;
    QStringList places() const;
    int chosenTab() const { return strip->current; }
    static QList<Window *> all;

protected:
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    Page *page() const;
    Page *make(const QString &place);
    void put(Tab &tab, const QString &place);
    void addTab(const QString &place, int at = -1);
    void closeTab(int index);
    void reopen();
    void select(int index);
    void step(bool back);
    void refresh();
    void menus();
    void jumpBox();
    void tabMenu(int index, const QPoint &at);
    void applyPrefs();
    void remember();

    Desk *deskOf(Client *client);
    void attach(Client *client);
    void detach(Client *client);
    void fit();

    QHash<Client *, Desk *> desks;
    Client *who = nullptr;
    QList<Tab> tabs;
    QStringList gone;
    Sidebar *sidebar;
    TabStrip *strip;
    NavBar *nav;
    QStackedWidget *stack;
    StatusBar *status;
    QSplitter *split;
    const bool first;
    QTimer sidebarLater;
};

class Alerts : public QObject {
    Q_OBJECT

public:
    Alerts();
    void attach(Client *client);
    void show(const QString &title, const QString &text, const QString &place);
    void setup();

private:
    void active();
    QSystemTrayIcon *tray = nullptr;
    QString place;
    QTimer watch;
    QPoint pointer;
    QElapsedTimer still;
};

qint64 idleMillis();
