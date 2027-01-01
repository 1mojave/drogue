#pragma once

#include <QSplitter>
#include <QTextEdit>

#include "pages.h"

class InputBox : public QTextEdit {
    Q_OBJECT

public:
    InputBox(Client &client, Id channel, QWidget *parent);
    void insertEmoji(const Emoji &emoji);
    QString message() const;
    void setMessage(const QString &text);
    static QString outgoing(const Client &client, Id channel, const QString &text);

signals:
    void sent();
    void escaped();
    void editLast();
    void dropped(const QList<Upload> &files);
    void typing();
    void step(int by);

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void insertFromMimeData(const QMimeData *data) override;
    bool canInsertFromMimeData(const QMimeData *data) const override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    void fit();
    void suggest();
    void accept();
    Client &client;
    const Id channel;
    QListWidget *popup;
    int wordStart = 0;
};

class UsersList : public QAbstractScrollArea {
    Q_OBJECT

public:
    UsersList(Desk &desk, Id channel, QWidget *parent);
    void rebuild();

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void scrollContentsBy(int, int) override;
    bool viewportEvent(QEvent *event) override;

signals:
    void wanted(int width);

private:
    QString label(Id user) const;
    Id at(const QPoint &point) const;
    Desk &desk;
    const Id channel;
    QList<Id> people;
    Id picked = 0;
    QToolButton *options;
};

class ChannelPage : public Page {
    Q_OBJECT

public:
    ChannelPage(Desk &desk, Id channel);
    ~ChannelPage() override;
    const Id channel;
    QString title() const override { return client.store.title(channel); }
    QString topic() const override { return client.store.channels.value(channel).topic.simplified(); }
    QString picture() const override;
    bool ring() const override { return client.store.channels.value(channel).isDm(); }
    int badge() const override { return client.store.badge(channel); }
    QString menuName() const override { return "&Channel"; }
    bool discord() const override { return true; }
    void fillMenu(QMenu *menu) override;
    void addTools(QWidget *bar) override;
    void shown() override;
    QString status() const override;
    bool reading() const;
    void jump(Id message);
    void reply(Id message);
    void edit(Id message);
    ChatView *view;
    InputBox *input;

private:
    void load();
    void send();
    void cancel();
    void upload(const QList<Upload> &files);
    void chooseFiles();
    void setTool(bool text);
    void openEmoji();
    void openGifs();
    void openPins();
    void search();
    Message pickedMessage() const;
    void showBar(const QString &text);

    QSplitter *split;
    UsersList *users = nullptr;
    QWidget *note;
    QLabel *noteText;
    Id replyTo = 0, editing = 0, wanted = 0;
    int reach = 0;
    QElapsedTimer typed;
    QPointer<QToolButton> arrow, caret, usersButton, emojiButton, gifButton, pinButton;
    static QHash<QString, QString> drafts;
};
