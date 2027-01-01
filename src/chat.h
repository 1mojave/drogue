#pragma once

#include <QAbstractScrollArea>
#include <QTextDocument>
#include <QTextObjectInterface>
#include <QTimer>
#include <memory>
#include <unordered_map>

#include "client.h"
#include "markup.h"

class EmojiPainter : public QObject, public QTextObjectInterface {
    Q_OBJECT
    Q_INTERFACES(QTextObjectInterface)

public:
    explicit EmojiPainter(QWidget *view) : QObject(view), view(view) {}
    QSizeF intrinsicSize(QTextDocument *, int, const QTextFormat &format) override;
    void drawObject(QPainter *painter, const QRectF &box, QTextDocument *, int, const QTextFormat &format) override;

private:
    QWidget *view;
};

Markup::Style chatStyle(const Store &store, Id guild);
QString plainText(const Store &store, Id guild, const QString &text);
void drawGlyph(QPainter &painter, const QRectF &box, const QString &key, QWidget *viewer);

class ChatView : public QAbstractScrollArea {
    Q_OBJECT

public:
    ChatView(Client &client, QWidget *parent = nullptr);
    ~ChatView() override;

    void setMessages(const QList<Message> &messages, bool jumps = false);
    void setChannel(Id channel);
    void refresh();
    void setTextTool(bool on);
    bool textTool() const { return selecting; }
    bool atBottom() const;
    void toBottom();
    void select(Id message);
    void step(int by);
    Id selected() const { return picked; }
    const Message *message(Id id) const;
    bool copy();
    void setNote(const QString &text);

signals:
    void wantsOlder();
    void reachedBottom();
    void menuWanted(Id message, const QPoint &at, const QString &link, const Picture &picture);
    void userMenuWanted(Id user, const QPoint &at);
    void channelWanted(Id channel);
    void openWanted(Id message);
    void typed(QKeyEvent *event);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void focusInEvent(QFocusEvent *) override { viewport()->update(); }
    void focusOutEvent(QFocusEvent *) override { viewport()->update(); }
    void scrollContentsBy(int, int) override;
    bool viewportEvent(QEvent *event) override;

private:
    struct Media {
        QRectF box;
        Picture picture;
        QString label;
        bool hidden = false;
    };
    struct Card {
        QRectF box;
        int color = -1;
        std::shared_ptr<QTextDocument> text;
        QPointF at;
        QList<Media> media;
    };
    struct Chip {
        QRectF box;
        Reaction reaction;
    };
    struct Item {
        Message message;
        bool head = true;
        bool laid = false;
        double top = 0, height = 40;
        std::unique_ptr<QTextDocument> text;
        QPointF textAt;
        QRectF avatar, name, reply, go;
        QString author, replyLine, replyName, place;
        QList<Media> media;
        QList<Card> cards;
        QList<Chip> chips;
        QSet<int> shown;
        bool opened = false;
    };
    struct Hit {
        int item = -1;
        QString link, tip;
        Picture picture;
        Id user = 0;
        int chip = -1, media = -1, card = -1;
        bool reply = false, go = false;
    };
    struct Spot {
        int item = -1, part = 0, position = 0;
        auto operator<=>(const Spot &) const = default;
    };

    void arrange(bool keep);
    void lay(Item &item);
    double layMedia(QList<Media> &list, const Picture &picture, const QString &label, double x, double y, double widest, bool hidden);
    void place();
    void paintItem(QPainter &painter, Item &item, int index);
    void paintDoc(QPainter &painter, QTextDocument &doc, QPointF at, int item, int part);
    void paintMedia(QPainter &painter, const Media &media);
    Hit hit(const QPoint &at);
    Spot spot(const QPoint &at);
    int itemAt(double y) const;
    QString selectedText() const;
    bool starts(const Message &before, const Message &now) const;
    void act(const Hit &hit, const QPoint &at);

    Client &client;
    std::vector<std::unique_ptr<Item>> items;
    Id channel = 0, guild = 0;
    bool jumps = false, selecting = false, sticking = true, settling = false;
    Id picked = 0;
    Spot from, to;
    QPoint pressed, last;
    bool dragging = false, moved = false, middle = false;
    double lineHeight = 18;
    QString note;
    EmojiPainter *emoji;
    QTimer glide;
};
