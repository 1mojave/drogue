#pragma once

#include <QAbstractScrollArea>
#include <QFrame>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QTimer>

#include "client.h"

class EmojiGrid : public QAbstractScrollArea {
    Q_OBJECT

public:
    EmojiGrid(Client &client, Id guild, QWidget *parent);
    void filter(const QString &text);
    Emoji first() const;

signals:
    void chosen(const Emoji &emoji);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override { arrange(); }
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    bool viewportEvent(QEvent *event) override;

private:
    struct Group {
        QString title;
        QList<Emoji> items;
        int y = 0;
    };
    void arrange();
    const Emoji *at(const QPoint &point) const;
    Client &client;
    Id guild;
    QList<Group> groups;
    QPoint mouse{-1, -1};
};

class EmojiPicker : public QFrame {
    Q_OBJECT

public:
    EmojiPicker(Client &client, Id guild, QWidget *parent);
    void openAt(const QPoint &corner, bool above);

signals:
    void chosen(const Emoji &emoji);

private:
    QLineEdit *search;
    EmojiGrid *grid;
};

class GifGrid : public QAbstractScrollArea {
    Q_OBJECT

public:
    struct Entry {
        QString url, src;
        bool video = false;
        int width = 0, height = 0;
    };
    GifGrid(Client &client, QWidget *parent);
    void show(const QList<Entry> &entries, const QString &note);

signals:
    void chosen(const QString &url);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override { arrange(); }
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *) override;

private:
    void arrange();
    int at(const QPoint &point) const;
    QRect star(int index) const;
    Client &client;
    QList<Entry> entries;
    QList<QRect> boxes;
    QString note;
    int hover = -1;
};

class GifPicker : public QFrame {
    Q_OBJECT

public:
    GifPicker(Client &client, QWidget *parent);
    void openAt(const QPoint &corner);

signals:
    void chosen(const QString &url);

private:
    void showSaved();
    Client &client;
    QLineEdit *search;
    GifGrid *grid;
    QTimer wait;
    int asked = 0;
};

class JumpBox : public QFrame {
    Q_OBJECT

public:
    JumpBox(Client &client, QWidget *parent);

signals:
    void chosen(const QString &place, bool newTab);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void fill(const QString &text);
    Client &client;
    QLineEdit *search;
    QListWidget *list;
};
