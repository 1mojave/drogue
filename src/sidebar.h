#pragma once

#include <QAbstractScrollArea>

#include "client.h"

class Sidebar : public QAbstractScrollArea {
    Q_OBJECT

public:
    enum Kind { Notifications, Bookmarks, FolderRow, Discord, Directs, Direct, Server, Category, ChannelRow, Gap };
    explicit Sidebar(Client &client, QWidget *parent = nullptr);
    void rebuild();
    void setCurrent(const QString &place);
    int alerts = 0;

signals:
    void opened(const QString &place, bool newTab);
    void menuWanted(int kind, Id id, int folder, const QPoint &at);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void leaveEvent(QEvent *) override;
    bool viewportEvent(QEvent *event) override;

private:
    struct Row {
        Kind kind;
        Id id = 0;
        QString text;
        int y = 0, height = 0;
        bool open = false;
        int badge = 0;
        bool unread = false, muted = false;
        int folder = -1;
    };
    void add(Row row, int height);
    void channelRows(Id guild, Id category, int folder);
    int rowAt(const QPoint &at) const;
    void toggle(const Row &row);
    void paintRow(QPainter &painter, const Row &row, const QRect &box, bool hot);

    Client &client;
    QList<Row> rows;
    QString current;
    int hover = -1, pressed = -1, bottom = 0;
};
