#include "pages.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include "channel.h"
#include "media.h"
#include "theme.h"

#ifdef Q_OS_WIN
static constexpr char helpless[] = "The sign-in window could not start.\nReinstall Pullcord and try again.";
#else
static constexpr char helpless[] = "The sign-in window could not start.\nInstall libwebkit2gtk-4.1-0 and try again.";
#endif

QToolButton *tool(const QString &symbol, const QString &text, QWidget *bar)
{
    auto *button = new QToolButton(bar);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::NoFocus);
    if (!symbol.isEmpty()) {
        button->setIcon(icon(symbol));
        button->setIconSize(QSize(18, 18));
    }
    if (symbol.isEmpty() || text.startsWith('+')) {
        button->setText(text.startsWith('+') ? text.mid(1) : text);
        button->setToolButtonStyle(symbol.isEmpty() ? Qt::ToolButtonTextOnly : Qt::ToolButtonTextBesideIcon);
        button->setFixedHeight(24);
    } else {
        button->setToolTip(text);
        button->setFixedSize(24, 24);
    }
    bar->layout()->addWidget(button);
    return button;
}

QFrame *divider(QWidget *bar)
{
    auto *line = new QFrame(bar);
    line->setFixedSize(1, 18);
    line->setStyleSheet("background:" + look().line.name());
    auto *row = static_cast<QHBoxLayout *>(bar->layout());
    row->addSpacing(4);
    row->addWidget(line);
    row->addSpacing(4);
    return line;
}

static void paintBase(QWidget *widget)
{
    QPainter(widget).fillRect(widget->rect(), look().base);
}

AccountsPage::AccountsPage(Desk &desk) : Page(desk, "accounts")
{
    panel = new QWidget;
    panel->setFixedWidth(190);
    auto *column = new QVBoxLayout(panel);
    column->setContentsMargins(13, 10, 20, 10);
    column->setSpacing(0);
    enter = new QPushButton("Sign In");
    connect(enter, &QPushButton::clicked, this, [this] {
        auto *one = picked();
        if (!one)
            Accounts::get().add();
        else
            one->signedIn() && one->state != Client::Rejected ? one->connectNow() : one->signIn();
    });
    column->addWidget(enter);
    column->addSpacing(5);
    automatic = new QCheckBox("Auto-connect");
    connect(automatic, &QCheckBox::toggled, this, [](bool on) {
        Prefs::get().autoConnect = on;
        Prefs::get().later();
    });
    column->addWidget(automatic);
    column->addSpacing(6);
    const char *names[] = {"Connection", "Sign-in", "User Name", "User ID"};
    for (int n = 0; n < 4; ++n) {
        auto *head = new QLabel(names[n]);
        head->setEnabled(false);
        labels[n] = new QLabel;
        labels[n]->setTextFormat(Qt::PlainText);
        labels[n]->setWordWrap(true);
        labels[n]->setTextInteractionFlags(Qt::TextSelectableByMouse);
        column->addWidget(head);
        column->addWidget(labels[n]);
    }
    column->addStretch();
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->addStretch();
    row->addWidget(panel);
    const auto follow = [this](Client *one) {
        connect(one, &Client::stateChanged, this, &AccountsPage::update);
        connect(one, &Client::ready, this, &AccountsPage::update);
    };
    for (auto *one : std::as_const(Accounts::get().all))
        follow(one);
    connect(&Accounts::get(), &Accounts::added, this, [this, follow](Client *one) {
        follow(one);
        chosen = one;
        update();
    });
    connect(&Accounts::get(), &Accounts::removed, this, &AccountsPage::update);
    connect(&Accounts::get(), &Accounts::renamed, this, &AccountsPage::update);
    update();
}

QList<Client *> AccountsPage::people() const
{
    auto out = Accounts::get().all;
    out.removeIf([](const Client *one) { return !Accounts::used(one); });
    return out;
}

Client *AccountsPage::picked() const
{
    const auto all = people();
    if (all.contains(chosen))
        return chosen;
    if (Accounts::get().all.contains(chosen))
        return nullptr;
    return all.value(0);
}

void AccountsPage::update()
{
    auto *one = picked();
    const auto state = one ? one->state : Accounts::get().all.contains(chosen) ? chosen->state : Accounts::get().all.first()->state;
    const bool inside = one && one->signedIn() && state != Client::Rejected;
    automatic->setChecked(Prefs::get().autoConnect);
    labels[0]->setText(one ? one->statusText() : "-");
    labels[1]->setText(inside ? "Accepted" : state == Client::Rejected ? "Refused by Discord" : "Not signed in");
    labels[2]->setText(one ? Accounts::name(one) : "-");
    const Id id = one ? one->known ? one->store.me.id : Prefs::get().account(one->key).user : 0;
    labels[3]->setText(id ? QString::number(id) : "-");
    enter->setText(inside ? "Connect" : "Sign In");
    enter->setEnabled(state != Client::Online && state != Client::Connecting && state != Client::Starting);
    if (!tools.isEmpty() && tools[0]) {
        tools[0]->setEnabled(one && enter->isEnabled());
        tools[1]->setEnabled(state == Client::Online || state == Client::Connecting);
        tools[2]->setEnabled(state != Client::Starting);
        tools[3]->setEnabled(one);
    }
    QWidget::update();
}

void AccountsPage::remove()
{
    auto *one = picked();
    if (one && desk.confirm("Confirm Account Deletion", "Sign out of " + Accounts::name(one) + " and remove it from Pullcord?", "Sign Out"))
        Accounts::get().remove(one);
}

void AccountsPage::fillMenu(QMenu *menu)
{
    auto *one = picked();
    const auto state = one ? one->state : Client::SignedOut;
    menu->addAction("Connect", enter, &QPushButton::click)->setEnabled(one && enter->isEnabled());
    menu->addAction("Disconnect", this, [one = QPointer(one)] {
        if (one)
            one->disconnectNow();
    })->setEnabled(state == Client::Online || state == Client::Connecting);
    menu->addSeparator();
    auto *flag = menu->addAction("Auto-connect");
    flag->setCheckable(true);
    flag->setChecked(Prefs::get().autoConnect);
    connect(flag, &QAction::toggled, automatic, &QCheckBox::setChecked);
    menu->addSeparator();
    menu->addAction(icon("plus"), "Add Account", &Accounts::get(), &Accounts::add);
    menu->addAction(icon("trash"), "Delete", this, &AccountsPage::remove)->setEnabled(one);
}

void AccountsPage::addTools(QWidget *bar)
{
    tools.clear();
    tools << tool({}, "Connect", bar) << tool({}, "Disconnect", bar);
    divider(bar);
    tools << tool("plus", "+Add Account", bar) << tool({}, "Delete", bar);
    connect(tools[0], &QToolButton::clicked, enter, &QPushButton::click);
    connect(tools[1], &QToolButton::clicked, this, [this] {
        if (auto *one = picked())
            one->disconnectNow();
    });
    connect(tools[2], &QToolButton::clicked, &Accounts::get(), &Accounts::add);
    connect(tools[3], &QToolButton::clicked, this, &AccountsPage::remove);
    update();
}

void AccountsPage::mousePressEvent(QMouseEvent *event)
{
    const int y = event->pos().y();
    if (y < 24)
        open = !open;
    else if (const auto all = people(); open && (y - 26) / 45 < all.size())
        chosen = all[(y - 26) / 45];
    update();
}

void AccountsPage::paintEvent(QPaintEvent *)
{
    paintBase(this);
    QPainter painter(this);
    const auto &l = look();
    const auto all = people();
    drawIcon(painter, QRectF(5, 6, 16, 14), open ? "chevron-down" : "chevron-right", l.dim);
    painter.setPen(l.dim);
    painter.drawText(QRect(27, 4, width(), 18), Qt::AlignVCenter, all.size() == 1 ? QString("1 account") : QString("%1 accounts").arg(all.size()));
    if (all.isEmpty()) {
        const auto state = Accounts::get().all.first()->state;
        painter.drawText(rect().adjusted(20, 0, -200, 0), Qt::AlignCenter, state == Client::Helpless ? helpless
                             : state == Client::Unreachable                                            ? "Can't reach Discord. Trying again."
                             : state == Client::Starting                                               ? "Starting"
                                                                                                       : "Press Add Account to sign in to Discord.");
        return;
    }
    if (!open)
        return;
    int y = 26;
    for (const auto *one : all) {
        const QRect box(0, y, width() - panel->width(), 45);
        const bool on = all.size() > 1 && one == picked();
        if (on)
            painter.fillRect(box, l.highlight);
        const auto text = on ? l.highlighted : l.text, quiet = on ? l.highlighted : l.dim;
        drawAvatar(painter, QRectF(26, y + 7, 32, 32), Accounts::avatar(one), text, this, SLOT(update()));
        auto name = Accounts::name(one);
        painter.setPen(text);
        painter.drawText(QRect(68, y + 4, box.width() - 72, 18), Qt::AlignVCenter, name);
        if (one->known && one->store.me.display() != name) {
            painter.setPen(quiet);
            painter.drawText(QRect(68 + painter.fontMetrics().horizontalAdvance(name) + 8, y + 4, 300, 18), Qt::AlignVCenter, one->store.me.display());
        }
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(statusColor(one->state == Client::Online ? "online" : "offline"));
        painter.drawEllipse(QPointF(72, y + 32), 3.5, 3.5);
        painter.setRenderHint(QPainter::Antialiasing, false);
        painter.setPen(quiet);
        painter.drawText(QRect(81, y + 22, 400, 18), Qt::AlignVCenter, one->statusText() + (Prefs::get().autoConnect ? "  (Auto-connect)" : ""));
        y += 45;
    }
}

QList<NotificationsPage::Entry> NotificationsPage::entries;
QSet<const Client *> NotificationsPage::hidden;

int NotificationsPage::count()
{
    int out = int(entries.size());
    for (const auto *one : std::as_const(Accounts::get().all))
        out += !hidden.contains(one) && !one->store.related({3}).isEmpty();
    return out;
}

NotificationsPage::NotificationsPage(Desk &desk) : Page(desk, "notifications")
{
    auto *area = new QScrollArea;
    area->setFrameShape(QFrame::NoFrame);
    area->setWidgetResizable(true);
    inside = new QWidget;
    inside->setBackgroundRole(QPalette::Base);
    inside->setAutoFillBackground(true);
    new QVBoxLayout(inside);
    inside->layout()->setContentsMargins(0, 0, 0, 0);
    inside->layout()->setSpacing(0);
    area->setWidget(inside);
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->addWidget(area);
    const auto follow = [this](Client *one) {
        connect(one, &Client::relationsChanged, this, &NotificationsPage::rebuild);
        connect(one, &Client::ready, this, &NotificationsPage::rebuild);
    };
    for (auto *one : std::as_const(Accounts::get().all))
        follow(one);
    connect(&Accounts::get(), &Accounts::added, this, follow);
    connect(&Accounts::get(), &Accounts::removed, this, &NotificationsPage::rebuild);
    rebuild();
}

void NotificationsPage::clear()
{
    entries.clear();
    for (const auto *one : std::as_const(Accounts::get().all))
        hidden << one;
    rebuild();
    emit dismissed();
}

void NotificationsPage::fillMenu(QMenu *menu)
{
    menu->addAction(icon("times"), "Dismiss All", this, &NotificationsPage::clear);
}

void NotificationsPage::addTools(QWidget *bar)
{
    connect(tool("times", "+Dismiss All", bar), &QToolButton::clicked, this, &NotificationsPage::clear);
}

void NotificationsPage::rebuild()
{
    auto *column = static_cast<QVBoxLayout *>(inside->layout());
    while (auto *item = column->takeAt(0)) {
        if (item->widget())
            item->widget()->deleteLater();
        delete item;
    }
    auto shown = entries;
    for (auto *one : std::as_const(Accounts::get().all)) {
        const int waiting = int(one->store.related({3}).size());
        if (waiting && !hidden.contains(one))
            shown.prepend({(Accounts::get().several() ? Accounts::name(one) + ": " : QString()) + QString("%1 pending friend request(s)").arg(waiting), "Open Friends", Accounts::full(one, "friends"), 0, one});
    }
    for (const auto &entry : shown) {
        auto *box = new QFrame;
        box->setObjectName("entry");
        box->setStyleSheet("#entry{border:0;border-bottom:1px solid " + look().edge.name() + "}");
        auto *inner = new QVBoxLayout(box);
        inner->setContentsMargins(6, 5, 6, 4);
        inner->setSpacing(4);
        auto *label = new QLabel(entry.text);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        inner->addWidget(label);
        auto *row = new QHBoxLayout;
        auto *gone = new QPushButton(icon("times"), "Dismiss"), *go = new QPushButton(entry.button);
        row->addWidget(gone);
        row->addWidget(go);
        row->addStretch();
        inner->addLayout(row);
        column->addWidget(box);
        const auto dismiss = [this, entry] {
            if (entry.friends)
                hidden << entry.friends;
            else
                entries.removeIf([&](const Entry &known) { return known.message == entry.message && known.place == entry.place; });
            QMetaObject::invokeMethod(this, &NotificationsPage::rebuild, Qt::QueuedConnection);
            emit dismissed();
        };
        connect(gone, &QPushButton::clicked, this, dismiss);
        connect(go, &QPushButton::clicked, this, [this, entry, dismiss] {
            if (!entry.friends)
                dismiss();
            emit chosen(entry.place);
        });
    }
    if (shown.isEmpty()) {
        auto *label = new QLabel("No notifications");
        label->setEnabled(false);
        label->setMargin(8);
        column->addWidget(label);
    }
    column->addStretch();
    emit changed();
}

class FriendDelegate : public QStyledItemDelegate {
public:
    FriendDelegate(Client &client, QObject *parent) : QStyledItemDelegate(parent), client(client) {}
    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return {100, 18}; }
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const auto &l = look();
        const auto box = option.rect;
        const Id id = index.data(Qt::UserRole).toULongLong();
        const bool on = option.state & QStyle::State_Selected;
        if (on)
            painter->fillRect(box, l.highlight);
        const auto color = on ? l.highlighted : l.text;
        painter->setPen(on ? color : l.dim);
        if (!id) {
            painter->drawText(box.adjusted(4, 0, 0, 0), Qt::AlignVCenter, index.data().toString());
            return;
        }
        const auto person = client.store.users.value(id);
        drawAvatar(*painter, QRectF(box.left() + 2, box.top() + 1, 16, 16), person.avatarUrl(), color, const_cast<QWidget *>(option.widget), SLOT(update()));
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(statusColor(client.store.status(id)));
        painter->drawEllipse(QPointF(box.left() + 26, box.center().y() + 1), 3, 3);
        painter->setPen(color);
        const auto name = client.store.name(0, id);
        painter->drawText(box.adjusted(34, 0, 0, 0), Qt::AlignVCenter, name);
        painter->setPen(on ? color : l.dim);
        const auto note = index.data(Qt::UserRole + 1).toString();
        painter->drawText(box.adjusted(34 + painter->fontMetrics().horizontalAdvance(name) + 6, 0, 0, 0), Qt::AlignVCenter, person.tag().section('#', 1).isEmpty() ? person.tag() + note : "#" + person.discriminator + note);
    }

private:
    Client &client;
};

FriendsPage::FriendsPage(Desk &desk) : Page(desk, "friends")
{
    list = new QListWidget;
    list->setFrameShape(QFrame::NoFrame);
    list->setItemDelegate(new FriendDelegate(client, this));
    list->setContextMenuPolicy(Qt::CustomContextMenu);
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 2, 0, 0);
    column->addWidget(list);
    connect(list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        if (const Id id = item->data(Qt::UserRole).toULongLong())
            client.openDirect(id, [this](Id channel) { emit this->desk.openWanted(QString("channel:%1").arg(channel), false); });
    });
    connect(list, &QListWidget::customContextMenuRequested, this, &FriendsPage::menu);
    connect(&client, &Client::relationsChanged, this, &FriendsPage::rebuild);
    connect(&client, &Client::ready, this, &FriendsPage::rebuild);
    connect(&client, &Client::presenceChanged, list->viewport(), qOverload<>(&QWidget::update));
    rebuild();
}

void FriendsPage::rebuild()
{
    list->clear();
    const auto add = [&](const QList<int> &kinds, const QString &head, const QString &note) {
        const auto people = client.store.related(kinds);
        if (people.isEmpty())
            return;
        if (!head.isEmpty())
            (new QListWidgetItem(head, list))->setFlags(Qt::NoItemFlags);
        for (Id id : people) {
            auto *item = new QListWidgetItem(list);
            item->setData(Qt::UserRole, id);
            item->setData(Qt::UserRole + 1, client.store.relations[id] == 4 ? "  (sent)" : note);
        }
    };
    add({1}, {}, {});
    add({3, 4}, "Pending", {});
    add({2}, "Blocked", {});
}

void FriendsPage::menu(const QPoint &at)
{
    const auto *item = list->itemAt(at);
    const Id id = item ? item->data(Qt::UserRole).toULongLong() : 0;
    if (!id)
        return;
    const int kind = client.store.relations.value(id);
    if (kind != 3 && kind != 4) {
        desk.userMenu(id, 0, 0, list->viewport()->mapToGlobal(at));
        return;
    }
    const auto path = QString("/users/@me/relationships/%1").arg(id);
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (kind == 3)
        menu->addAction("Accept Friend Request", this, [this, path] { client.call("PUT", path, QJsonObject()); });
    menu->addAction(kind == 3 ? "Decline Friend Request" : "Revoke Friend Request", this, [this, path] { client.call("DELETE", path); });
    menu->popup(list->viewport()->mapToGlobal(at));
}

void FriendsPage::addFriend()
{
    bool ok = false;
    const auto name = QInputDialog::getText(this, "Add Friend", "User name", QLineEdit::Normal, {}, &ok).trimmed();
    if (ok && !name.isEmpty())
        client.call("POST", "/users/@me/relationships", QJsonObject{{"username", name}, {"discriminator", QJsonValue()}});
}

void FriendsPage::fillMenu(QMenu *menu)
{
    menu->addAction(icon("plus"), "Add Friend...", this, &FriendsPage::addFriend);
}

void FriendsPage::addTools(QWidget *bar)
{
    connect(tool("plus", "+Add Friend", bar), &QToolButton::clicked, this, &FriendsPage::addFriend);
}

MessagesPage::MessagesPage(Desk &desk, const QString &place) : Page(desk, place)
{
    view = new ChatView(client);
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->addWidget(view);
    const auto kind = place.section(':', 0, 0);
    const Id where = place.section(':', 1, 1).toULongLong();
    QString path;
    if (kind == "mentions") {
        name = "Mentions";
        mark = "at";
        path = "/users/@me/mentions?limit=50&roles=true&everyone=true";
    } else if (kind == "pins") {
        name = "Pinned Messages - " + client.store.title(where);
        mark = "thumbtack";
        path = QString("/channels/%1/pins").arg(where);
    } else {
        const auto words = place.section(':', 2);
        name = "Search: " + words;
        mark = "search";
        const Id guild = client.store.channels.value(where).guild;
        path = (guild ? QString("/guilds/%1").arg(guild) : QString("/channels/%1").arg(where)) + "/messages/search?content=" + QString::fromLatin1(QUrl::toPercentEncoding(words));
    }
    view->setNote("Loading");
    const auto load = [this, path] {
        client.messages(path, [self = QPointer(this)](const QList<Message> &messages) {
            if (!self)
                return;
            self->view->setNote("Nothing here");
            self->view->setMessages(messages, true);
            self->view->verticalScrollBar()->setValue(0);
        });
    };
    if (client.signedIn())
        load();
    else
        connect(&client, &Client::ready, this, load, Qt::SingleShotConnection);
    connect(view, &ChatView::openWanted, this, [this](Id id) {
        if (const auto *m = view->message(id))
            emit this->desk.jumpWanted(m->channel, id);
    });
    connect(view, &ChatView::channelWanted, this, [this](Id id) { emit this->desk.openWanted(QString("channel:%1").arg(id), false); });
    connect(view, &ChatView::menuWanted, this, [this](Id id, const QPoint &at, const QString &link, const Picture &picture) {
        if (const auto *m = view->message(id))
            this->desk.messageMenu(*m, link, picture, at);
    });
    connect(view, &ChatView::userMenuWanted, this, [this](Id user, const QPoint &at) { this->desk.userMenu(user, 0, 0, at); });
    connect(&Prefs::get(), &Prefs::changed, view, &ChatView::refresh);
}

LogPage::LogPage(Desk &desk) : Page(desk, "log")
{
    auto *bar = new QWidget;
    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(4, 2, 4, 2);
    row->setSpacing(4);
    QList<QToolButton *> buttons{tool({}, "All", bar)};
    for (const auto &[symbol, name] : {std::pair("cog", "Application"), std::pair("laptop", "Networking"), std::pair("image", "Images"), std::pair("question-circle", "Unknown")})
        buttons << tool(symbol, QString("+") + name, bar);
    row->addStretch();
    for (auto *button : buttons) {
        button->setCheckable(true);
        button->setAutoExclusive(true);
        connect(button, &QToolButton::clicked, this, [this, button] {
            wanted = button->text() == "All" ? QString() : button->text();
            fill();
        });
    }
    buttons[0]->setChecked(true);
    tree = new QTreeWidget;
    tree->setFrameShape(QFrame::NoFrame);
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->setHeaderLabels({"Time", "Level", "Type", "Message"});
    tree->header()->setDefaultAlignment(Qt::AlignCenter);
    tree->setColumnWidth(0, 70);
    tree->setColumnWidth(1, 60);
    tree->setColumnWidth(2, 110);
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    column->addWidget(bar);
    column->addWidget(tree);
    connect(&Journal::get(), &Journal::added, this, [this] { add(Journal::get().entries.last()); });
    fill();
}

void LogPage::add(const Journal::Entry &entry)
{
    static const QHash<QString, QString> symbols{{"Application", "cog"}, {"Networking", "laptop"}, {"Images", "image"}};
    if (!wanted.isEmpty() && wanted != (symbols.contains(entry.type) ? entry.type : "Unknown"))
        return;
    auto *item = new QTreeWidgetItem(tree, {entry.when.toString("HH:mm:ss"), entry.level, entry.type, entry.text});
    item->setIcon(2, icon(symbols.value(entry.type, "question-circle")));
    tree->scrollToItem(item);
}

void LogPage::fill()
{
    tree->clear();
    for (const auto &entry : Journal::get().entries)
        add(entry);
}

Page *makePage(Desk &desk, const QString &place)
{
    const auto kind = place.section(':', 0, 0);
    if (kind == "channel")
        return new ChannelPage(desk, place.section(':', 1).toULongLong());
    if (kind == "accounts")
        return new AccountsPage(desk);
    if (kind == "notifications")
        return new NotificationsPage(desk);
    if (kind == "friends")
        return new FriendsPage(desk);
    if (kind == "mentions" || kind == "pins" || kind == "search")
        return new MessagesPage(desk, place);
    if (kind == "log")
        return new LogPage(desk);
    return new Page(desk, {});
}
