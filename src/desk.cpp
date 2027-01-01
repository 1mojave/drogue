#include "desk.h"
#include "accounts.h"

#include <QAbstractButton>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QTimer>
#include <QTextEdit>
#include <QTextLayout>
#include <QVBoxLayout>
#include <cmath>

#include "chat.h"
#include "media.h"
#include "picker.h"
#include "prefs.h"
#include "server.h"
#include "sidebar.h"
#include "theme.h"
#include "viewer.h"

static QString tagOf(const User &person)
{
    return person.discriminator.isEmpty() || person.discriminator == "0" ? person.tag() : "#" + person.discriminator;
}

static QString statusOf(const Store &store, Id user)
{
    const auto status = store.status(user);
    const auto note = Prefs::get().customStatus ? store.notes.value(user) : QString();
    return QString(status == "online" ? "Online" : status == "idle" ? "Idle" : status == "dnd" ? "Do Not Disturb" : "Offline") + (note.isEmpty() ? "" : " - " + note);
}

static QSizeF flow(QPainter *painter, const QString &text, const QFont &font, const QPointF &at, double width)
{
    QTextLayout layout(QString(text).replace('\n', QChar::LineSeparator), font);
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(option);
    layout.beginLayout();
    QSizeF size;
    for (auto line = layout.createLine(); line.isValid(); line = layout.createLine()) {
        line.setLineWidth(width);
        line.setPosition({0, size.height()});
        size = {qMax(size.width(), line.naturalTextWidth()), size.height() + std::ceil(line.height())};
    }
    layout.endLayout();
    if (painter)
        layout.draw(painter, at);
    return size;
}

static double glow(const QColor &color)
{
    const auto part = [](double value) { return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4); };
    return 0.2126 * part(color.redF()) + 0.7152 * part(color.greenF()) + 0.0722 * part(color.blueF());
}

static double contrast(const QColor &a, const QColor &b)
{
    const double one = glow(a), two = glow(b);
    return (qMax(one, two) + 0.05) / (qMin(one, two) + 0.05);
}

class CardWidget : public QWidget {
public:
    CardWidget(Client &client, Id user, Id guild, bool large = false) : client(client), user(user), guild(guild), face(large ? 64 : 40), left(large ? 92 : 62)
    {
        const QFontMetrics metrics(font()), strong(heavy());
        const int name = strong.horizontalAdvance(client.store.name(guild, user)) + int(chip()) + 8;
        const int room = large ? 254 : qBound(90, qMax(qMin(300, qMax(name, metrics.horizontalAdvance(tagOf(client.store.users.value(user))))), qMin(260, metrics.horizontalAdvance(statusOf(client.store, user)) + 16)), 300);
        setMinimumWidth(left + room + 14);
        setMinimumHeight(qMax(large ? 88 : 74, int(std::ceil(lay(nullptr, minimumWidth()))) + 22));
    }
    void setInk(const QColor &color)
    {
        ink = color;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const double top = qMin((height() - face) / 2.0, 16.0);
        drawPerson(painter, QRectF((left - face) / 2.0, top, face, face), client.store.users.value(user), ink.isValid() ? ink : look().text, this, SLOT(update()));
        lay(&painter, width());
    }

private:
    QFont heavy() const
    {
        auto bold = font();
        bold.setBold(true);
        return bold;
    }
    double chip() const
    {
        QPixmap sheet(1, 1);
        QPainter painter(&sheet);
        painter.setFont(font());
        const double wide = tagWidth(painter, client.store.users.value(user));
        return wide > 0 ? wide + 6 : 0;
    }
    double lay(QPainter *painter, double width)
    {
        const auto &store = client.store;
        const auto person = store.users.value(user);
        const auto &l = look();
        const auto plain = ink.isValid() ? ink : l.text;
        auto quiet = ink.isValid() ? ink : l.dim;
        if (ink.isValid())
            quiet.setAlphaF(0.85f);
        const double room = width - left - 12, tag = chip();
        const auto name = store.name(guild, user), status = statusOf(store, user);
        const auto wide = flow(nullptr, name, heavy(), {}, room - tag);
        const double under = wide.height() + QFontMetrics(font()).height() + 4;
        const double tall = under + flow(nullptr, status, font(), {}, room - 14).height();
        if (!painter)
            return tall;
        const double y = qMax(10.0, (height() - tall) / 2);
        const int color = store.color(guild, user);
        painter->setPen(ink.isValid() ? QPen(ink) : color ? QPen(readable(color)) : namePen(person, l.text, 0, wide.width()));
        painter->save();
        painter->translate(left, 0);
        flow(painter, name, heavy(), {0, y}, room - tag);
        painter->restore();
        painter->setFont(font());
        drawTag(*painter, left + wide.width() + 6, y + QFontMetrics(heavy()).height() / 2.0, person, this, SLOT(update()));
        painter->setPen(quiet);
        painter->drawText(QRectF(left, y + wide.height() + 1, room, QFontMetrics(font()).height()), Qt::AlignVCenter, painter->fontMetrics().elidedText(tagOf(person), Qt::ElideRight, int(room)));
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(ink.isValid() ? QPen(ink, 1) : QPen(Qt::NoPen));
        painter->setBrush(statusColor(store.status(user)));
        painter->drawEllipse(QPointF(left + 4, y + under + QFontMetrics(font()).height() / 2.0), 4.5, 4.5);
        painter->setPen(plain);
        flow(painter, status, font(), {left + 14.0, y + under}, room - 14);
        return tall;
    }
    Client &client;
    Id user, guild;
    int face, left;
    QColor ink;
};

class Words : public QTextEdit {
public:
    Words()
    {
        setReadOnly(true);
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        setFocusPolicy(Qt::ClickFocus);
        document()->setDocumentMargin(0);
        viewport()->setAutoFillBackground(false);
        setFixedWidth(332);
    }
    void put(const QString &text, const QColor &color)
    {
        setTextColor(color);
        setPlainText(text);
        document()->setTextWidth(332);
        const int tall = int(std::ceil(document()->size().height()));
        setVerticalScrollBarPolicy(tall > 420 ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
        setFixedHeight(qMin(420, tall));
        setVisible(!text.isEmpty());
    }
};

class Option : public QAbstractButton {
public:
    explicit Option(QAction *action) : action(action)
    {
        setText(QString(action->text()).replace("&&", QChar(1)).remove('&').replace(QChar(1), "&"));
        setEnabled(action->isEnabled());
        setFocusPolicy(Qt::TabFocus);
        setAttribute(Qt::WA_Hover);
        setFixedHeight(action->isSeparator() ? 9 : qMax(26, fontMetrics().height() + 8));
        if (action->isSeparator())
            setEnabled(false);
    }
    QAction *const action;
    QColor ink;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        const auto color = ink.isValid() ? ink : look().text;
        auto faint = color;
        faint.setAlphaF(0.22f);
        if (action->isSeparator()) {
            painter.fillRect(QRect(14, 4, width() - 28, 1), faint);
            return;
        }
        auto *menu = action->menu();
        if (isEnabled() && (underMouse() || hasFocus() || isDown() || (menu && menu->isVisible())))
            painter.fillRect(rect(), faint);
        if (!isEnabled())
            painter.setOpacity(0.5);
        if (const auto shape = action->icon(); !shape.isNull()) {
            auto picture = shape.pixmap(QSize(16, 16), devicePixelRatioF());
            QPainter tint(&picture);
            tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
            tint.fillRect(QRect(QPoint(), picture.size()), color);
            tint.end();
            painter.drawPixmap(QRect(14, (height() - 16) / 2, 16, 16), picture);
        }
        painter.setPen(color);
        painter.drawText(QRect(40, 0, width() - 70, height()), Qt::AlignVCenter, fontMetrics().elidedText(text(), Qt::ElideRight, width() - 70));
        if (menu) {
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(color, 1.6));
            const QPointF middle(width() - 19, height() / 2.0);
            painter.drawPolyline(QPolygonF({middle + QPointF(-2, -4), middle + QPointF(2, 0), middle + QPointF(-2, 4)}));
        }
    }
};

class ProfileDialog : public QDialog {
public:
    ProfileDialog(Client &client, Id user, Id guild, QMenu *menu, QWidget *parent) : QDialog(parent), client(client), user(user)
    {
        menu->setParent(this, menu->windowFlags());
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(client.store.name(guild, user));
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(0, 4, 0, 8);
        column->setSpacing(0);
        column->setSizeConstraint(QLayout::SetFixedSize);
        card = new CardWidget(client, user, guild, true);
        column->addWidget(card);
        auto *inside = new QVBoxLayout;
        inside->setContentsMargins(14, 2, 14, 0);
        inside->setSpacing(6);
        column->addLayout(inside);
        for (auto **words : {&pronouns, &bio, &since}) {
            *words = new Words;
            inside->addWidget(*words);
        }
        column->addSpacing(8);
        auto *line = new QAction(this);
        line->setSeparator(true);
        add(line);
        for (auto *action : menu->actions())
            add(action);
        setFocusPolicy(Qt::StrongFocus);
        setFocus();
        connect(&client, &Client::profileChanged, this, [this](Id changed) {
            if (changed == this->user)
                fill();
        });
        fill();
    }
    void open(const QPoint &at)
    {
        adjustSize();
        keepInside(at);
        show();
        raise();
        activateWindow();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QDialog::resizeEvent(event);
        if (isVisible())
            keepInside(pos());
    }
    void changeEvent(QEvent *event) override
    {
        QDialog::changeEvent(event);
        if (event->type() != QEvent::ActivationChange || isActiveWindow())
            return;
        QTimer::singleShot(150, this, [this] {
            const auto *other = QApplication::activeWindow();
            if (other && other != this && !QApplication::activePopupWidget())
                close();
        });
    }
    void paintEvent(QPaintEvent *event) override
    {
        if (shades.isEmpty()) {
            QDialog::paintEvent(event);
            return;
        }
        QPainter painter(this);
        QLinearGradient blend(0, 0, 0, height());
        for (int n = 0; n < shades.size(); ++n)
            blend.setColorAt(shades.size() > 1 ? double(n) / (shades.size() - 1) : 0, shades[n]);
        painter.fillRect(rect(), blend);
    }

private:
    void add(QAction *action)
    {
        auto *option = new Option(action);
        options << option;
        layout()->addWidget(option);
        if (auto *menu = action->menu()) {
            menu->setParent(this, menu->windowFlags());
            connect(option, &QAbstractButton::clicked, menu, [option, menu] { menu->popup(option->mapToGlobal(QPoint(option->width() - 4, 0))); });
            connect(menu, &QMenu::aboutToHide, option, qOverload<>(&QWidget::update));
            connect(menu, &QMenu::triggered, this, &QWidget::close);
        } else if (!action->isSeparator()) {
            connect(option, &QAbstractButton::clicked, this, [this, action] {
                close();
                action->trigger();
            });
        }
    }
    void keepInside(QPoint at)
    {
        const auto *near = QApplication::screenAt(at);
        const auto room = (near ? near : screen())->availableGeometry();
        move(qMax(room.left(), qMin(at.x(), room.right() - width())), qMax(room.top(), qMin(at.y(), room.bottom() - height() - 30)));
    }
    void fill()
    {
        const auto about = Prefs::get().profileDetails ? client.profile(user) : Profile();
        QColor ink = look().text, quiet = look().dim;
        shades.clear();
        for (const int color : about.colors)
            shades << QColor::fromRgb(QRgb(color));
        if (!shades.isEmpty()) {
            const auto worst = [this](const QColor &color) {
                double least = 21;
                for (const auto &shade : std::as_const(shades))
                    least = qMin(least, contrast(color, shade));
                return least;
            };
            ink = worst(Qt::white) >= worst(Qt::black) ? Qt::white : Qt::black;
            const QColor away = ink == QColor(Qt::white) ? Qt::black : Qt::white;
            for (auto &shade : shades)
                for (int n = 0; n < 40 && contrast(ink, shade) < 6; ++n)
                    shade = mix(shade, away, 0.05);
            quiet = ink;
            quiet.setAlphaF(0.85f);
            card->setInk(ink);
            for (auto *option : std::as_const(options)) {
                option->ink = ink;
                option->update();
            }
        }
        pronouns->put(about.pronouns, quiet);
        static const QRegularExpression emoji("<a?(:\\w+:)\\d+>");
        bio->put(QString(about.bio).replace(emoji, "\\1"), ink);
        since->put("Account created " + QLocale().toString(QDateTime::fromMSecsSinceEpoch(millisOf(user)).date(), QLocale::LongFormat), quiet);
        update();
    }
    Client &client;
    const Id user;
    CardWidget *card;
    Words *pronouns, *bio, *since;
    QList<Option *> options;
    QList<QColor> shades;
};

QWidgetAction *userCard(Client &client, Id user, Id guild, QObject *parent)
{
    auto *action = new QWidgetAction(parent);
    action->setDefaultWidget(new CardWidget(client, user, guild));
    return action;
}

static void copyText(const QString &text)
{
    QApplication::clipboard()->setText(text);
}

static QString made(Id id)
{
    return QLocale().toString(QDateTime::fromMSecsSinceEpoch(millisOf(id)), QLocale::ShortFormat);
}

static QString escaped(QString text)
{
    return text.replace('&', "&&");
}

void Desk::show(QMenu *menu, const QPoint &at)
{
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->popup(at);
}

bool Desk::confirm(const QString &title, const QString &question, const QString &button)
{
    QMessageBox box(QMessageBox::NoIcon, title, question, QMessageBox::Cancel, window);
    box.setTextFormat(Qt::PlainText);
    auto *yes = box.addButton(button, QMessageBox::AcceptRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    return box.clickedButton() == yes;
}

void Desk::userMenu(Id user, Id guild, Id channel, const QPoint &at)
{
    auto *menu = new QMenu(window);
    const auto person = client.store.users.value(user);
    auto &p = Prefs::get();
    menu->addAction(icon("at"), "Copy Name && Tag", this, [person] { copyText(person.tag().startsWith('@') ? person.username : person.tag()); });
    menu->addAction(icon("image"), "View Avatar", this, [this, person] { Viewer::open(window, {Picture{person.avatarUrl(64), person.avatarUrl(1024), 1024, 1024, false, person.avatarUrl(1024)}}, 0); })->setEnabled(!person.avatar.isEmpty());
    auto *more = menu->addMenu(icon("wrench"), "Advanced");
    more->addAction(QString("Copy User ID: %1").arg(user), this, [user] { copyText(QString::number(user)); });
    more->addAction("Account created " + made(user))->setEnabled(false);
    more->addSeparator();
    auto *ignore = more->addAction("Ignore Messages");
    ignore->setCheckable(true);
    ignore->setChecked(p.ignored.contains(user));
    connect(ignore, &QAction::toggled, this, [user](bool on) {
        auto &p = Prefs::get();
        on ? void(p.ignored.insert(user)) : void(p.ignored.remove(user));
        p.save();
        emit p.changed();
    });
    more->addAction("Substitute Name...", this, [this, user] {
        bool ok = false;
        auto &p = Prefs::get();
        const auto name = QInputDialog::getText(window, "Name Override", "New Name", QLineEdit::Normal, p.names.value(user), &ok);
        if (!ok)
            return;
        name.trimmed().isEmpty() ? void(p.names.remove(user)) : void(p.names.insert(user, name.trimmed()));
        p.save();
        emit p.changed();
    });
    menu->addSeparator();
    if (user != client.store.me.id) {
        menu->addAction("Direct Message", this, [this, user] { client.openDirect(user, [this](Id id) { emit openWanted(QString("channel:%1").arg(id), false); }); });
        const int relation = client.store.relations.value(user);
        const auto path = QString("/users/@me/relationships/%1").arg(user);
        if (relation == 1)
            menu->addAction("Remove Friend", this, [this, person, path] {
                if (confirm("Remove Friend", QString("Remove %1 from your friends?").arg(person.display()), "Remove Friend"))
                    client.call("DELETE", path);
            });
        if (relation == 3)
            menu->addAction("Accept Friend Request", this, [this, path] { client.call("PUT", path, QJsonObject()); });
        if (relation == 2)
            menu->addAction("Unblock", this, [this, path] { client.call("DELETE", path); });
        else
            menu->addAction("Block", this, [this, person, path] {
                if (confirm("Block", QString("Block %1?").arg(person.display()), "Block"))
                    client.call("PUT", path, QJsonObject{{"type", 2}});
            });
    }
    const auto rights = client.store.guildPermissions(guild);
    if (guild) {
        auto *moderation = menu->addMenu(icon("shield-alt"), "Moderation");
        const auto member = client.store.members.value({guild, user});
        auto *roles = moderation->addMenu("Roles");
        for (const auto &role : client.store.guilds.value(guild).roles) {
            if (role.id == guild)
                continue;
            auto *entry = roles->addAction(escaped(role.name));
            entry->setCheckable(true);
            entry->setChecked(member.roles.contains(role.id));
            entry->setEnabled(rights & Perm::ManageRoles);
            const Id id = role.id;
            connect(entry, &QAction::toggled, this, [this, guild, user, id](bool on) {
                client.call(on ? "PUT" : "DELETE", QString("/guilds/%1/members/%2/roles/%3").arg(guild).arg(user).arg(id));
            });
        }
        roles->setEnabled(!roles->isEmpty());
        const bool self = user == client.store.me.id;
        moderation->addAction("Kick...", this, [this, guild, user, person] {
            if (confirm("Kick", QString("Kick %1 from %2?").arg(person.display(), client.store.guilds.value(guild).name), "Kick"))
                client.call("DELETE", QString("/guilds/%1/members/%2").arg(guild).arg(user));
        })->setEnabled(!self && rights & Perm::Kick);
        moderation->addAction("Ban...", this, [this, guild, user, person] {
            if (confirm("Ban", QString("Ban %1 from %2?").arg(person.display(), client.store.guilds.value(guild).name), "Ban"))
                client.call("PUT", QString("/guilds/%1/bans/%2").arg(guild).arg(user), QJsonObject());
        })->setEnabled(!self && rights & Perm::Ban);
    } else if (client.store.channels.value(channel).type == 3 && user != client.store.me.id) {
        menu->addAction("Remove from Group Chat", this, [this, channel, user] { client.call("DELETE", QString("/channels/%1/recipients/%2").arg(channel).arg(user)); });
    }
    static QPointer<ProfileDialog> shown;
    if (shown)
        shown->close();
    auto *over = QApplication::activeModalWidget();
    shown = new ProfileDialog(client, user, guild, menu, over ? over : window);
    shown->open(at);
}

static bool gifOf(const Message &message, const Picture &picture, FavoriteGif &out)
{
    for (const auto &e : message.embeds)
        if (e.type == "gifv" && !e.video.url.isEmpty() && (picture.url.isEmpty() || picture.url == e.video.url)) {
            out = {e.url, e.video.url, true, e.video.width, e.video.height};
            return true;
        }
    const auto isGif = [](const QString &url) { return QUrl(url).path().endsWith(".gif", Qt::CaseInsensitive); };
    for (const auto &a : message.attachments)
        if (isGif(a.url) && (picture.link.isEmpty() || picture.link == a.url)) {
            out = {a.url, a.url, false, a.width, a.height};
            return true;
        }
    for (const auto &e : message.embeds) {
        const auto &shown = e.image.url.isEmpty() ? e.thumbnail : e.image;
        if (e.type == "image" && isGif(e.url)) {
            out = {e.url, shown.url, false, shown.width, shown.height};
            return true;
        }
    }
    return false;
}

void Desk::messageMenu(const Message &message, const QString &link, const Picture &picture, const QPoint &at)
{
    auto *menu = new QMenu(window);
    const auto &store = client.store;
    const Id guild = store.channels.value(message.channel).guild;
    const bool mine = message.author.id == store.me.id, manage = store.can(message.channel, Perm::ManageMessages);
    const auto address = link.startsWith("http") ? link : picture.link.isEmpty() ? picture.url : picture.link;
    if (!address.isEmpty()) {
        menu->addAction(icon("link"), "Copy Link to Clipboard", this, [address] { copyText(address); });
        menu->addAction(icon("external-link-alt"), "Open Link in Web Browser", this, [address] {
            if (address.startsWith("https://") || address.startsWith("http://"))
                QDesktopServices::openUrl(QUrl(address));
        });
        menu->addSeparator();
    }
    FavoriteGif gif;
    if (gifOf(message, picture, gif)) {
        const bool saved = std::any_of(client.saved.begin(), client.saved.end(), [&](auto &known) { return known.url == gif.url; });
        menu->addAction(icon("star"), saved ? "Remove from Favorite GIFs" : "Add to Favorite GIFs", this, [this, gif, saved] { client.favorite(gif, !saved); });
        menu->addSeparator();
    }
    if (mine)
        menu->addAction(icon("edit"), "Edit Message", this, [this, message] { emit editWanted(message.channel, message.id); });
    menu->addAction(icon("paperclip"), "Copy Message to Clipboard", this, [message] { copyText(message.content.isEmpty() ? Part::words(message.parts) : message.content); });
    menu->addAction(icon("comments"), "Message Details...", this, [this, message] { details(message); });
    menu->addAction(icon("times"), "Delete Message", this, [this, message] {
        if (QApplication::keyboardModifiers() & Qt::ShiftModifier || confirm("Delete Message", "Delete this message? This can't be undone.", "Delete"))
            client.remove(message.channel, message.id);
    })->setEnabled(mine || (guild && manage));
    menu->addAction(icon("thumbtack"), message.pinned ? "Unpin Message" : "Pin Message", this, [this, message] { client.pin(message.channel, message.id, !message.pinned); })->setEnabled(manage);
    menu->addSeparator();
    menu->addAction(icon("plus"), "Add Reaction...", this, [this, message, at] { react(message, at); });
    menu->addAction(icon("reply"), "Reply", this, [this, message] { emit replyWanted(message.channel, message.id); })->setEnabled(store.canSend(message.channel));
    menu->addSeparator();
    auto *more = menu->addMenu(icon("wrench"), "Advanced");
    more->addAction(QString("Copy Message Id: %1").arg(message.id), this, [message] { copyText(QString::number(message.id)); });
    more->addAction("Copy Link to Message", this, [message, guild] { copyText(QString("https://discord.com/channels/%1/%2/%3").arg(guild ? QString::number(guild) : "@me").arg(message.channel).arg(message.id)); });
    more->addAction("Mark as Unread from Here", this, [this, message] {
        client.call("POST", QString("/channels/%1/messages/%2/ack").arg(message.channel).arg(message.id - 1), QJsonObject{{"manual", true}, {"mention_count", 0}});
    });
    show(menu, at);
}

void Desk::addBookmarks(QMenu *menu, Id channel, int folder)
{
    auto &p = Prefs::get();
    const auto mark = client.mark(channel);
    const auto done = [] {
        Prefs::get().save();
        emit Prefs::get().bookmarksChanged();
    };
    if (folder >= 0 && folder < p.folders.size()) {
        menu->addAction(icon("bookmark"), "Remove from " + escaped(p.folders[folder].name), this, [=] {
            Prefs::get().folders[folder].items.removeAll(mark);
            done();
        });
        const auto shift = [=](int by) {
            auto &items = Prefs::get().folders[folder].items;
            const auto at = items.indexOf(mark), to = at + by;
            if (at >= 0 && to >= 0 && to < items.size())
                items.swapItemsAt(at, to);
            done();
        };
        menu->addAction(icon("arrow-up"), "Move Up", this, [=] { shift(-1); });
        menu->addAction(icon("arrow-down"), "Move Down", this, [=] { shift(1); });
        return;
    }
    auto *list = menu->addMenu(icon("bookmark"), "Add Bookmark");
    for (int n = 0; n < p.folders.size(); ++n) {
        auto *entry = list->addAction(icon("star"), escaped(p.folders[n].name), this, [=] {
            auto &target = Prefs::get().folders[n];
            if (!target.items.contains(mark))
                target.items << mark;
            target.open = true;
            done();
        });
        entry->setEnabled(!p.folders[n].items.contains(mark));
    }
    list->addSeparator();
    list->addAction("Add to New Bookmark Folder...", this, [=, this] {
        bool ok = false;
        const auto name = QInputDialog::getText(window, "Add Bookmark", "New folder name:", QLineEdit::Normal, "Unnamed Folder", &ok).trimmed();
        if (!ok || name.isEmpty())
            return;
        Prefs::get().folders << Folder{name, true, {mark}};
        done();
    });
}

void Desk::channelMenu(Id id, int folder, const QPoint &at)
{
    auto *menu = new QMenu(window);
    const auto &store = client.store;
    const auto channel = store.channels.value(id);
    const auto title = escaped(store.title(id));
    menu->addAction(icon("external-link-alt"), "Open in New Tab", this, [this, id] { emit openWanted(QString("channel:%1").arg(id), true); });
    addBookmarks(menu, id, folder);
    if (channel.guild)
        menu->addAction(icon("cog"), title + " Properties", this, [this, id] { properties(id); });
    auto *mute = menu->addAction("Mute");
    mute->setCheckable(true);
    mute->setChecked(store.muted.contains(id));
    connect(mute, &QAction::toggled, this, [this, channel](bool on) { client.mute(channel.guild, channel.id, on); });
    if (store.unread(id) || store.badge(id))
        menu->addAction("Mark as Read", this, [this, id] { client.read(id); });
    auto *more = menu->addMenu(icon("wrench"), "Advanced");
    more->addAction(QString("Copy Channel ID: %1").arg(id), this, [id] { copyText(QString::number(id)); });
    more->addAction("Channel created " + made(id))->setEnabled(false);
    menu->addSeparator();
    if (channel.guild)
        menu->addAction(icon("plus"), "Invite to " + title + "...", this, [this, id] { invite(id); })->setEnabled(store.can(id, Perm::Invite));
    else
        menu->addAction(icon("times"), channel.type == 3 ? "Leave Group Chat" : "Close Direct Message", this, [this, channel] {
            if (channel.type != 3 || confirm("Leave Group Chat", "Leave this group chat?", "Leave"))
                client.call("DELETE", QString("/channels/%1").arg(channel.id));
        });
    show(menu, at);
}

void Desk::serverMenu(Id id, const QPoint &at)
{
    auto *menu = new QMenu(window);
    const auto &store = client.store;
    const auto guild = store.guilds.value(id);
    const auto name = escaped(guild.name);
    menu->addAction("Mark " + name + " as Read", this, [this, id] { client.readMany(client.store.textChannels(id)); });
    auto *mute = menu->addAction("Mute");
    mute->setCheckable(true);
    mute->setChecked(store.muted.contains(id));
    connect(mute, &QAction::toggled, this, [this, id](bool on) { client.mute(id, 0, on); });
    menu->addSeparator();
    menu->addAction(icon("cog"), name + " Settings", this, [this, id] { serverSettings(id); });
    auto *more = menu->addMenu(icon("wrench"), "Advanced");
    more->addAction(QString("Copy Guild ID: %1").arg(id), this, [id] { copyText(QString::number(id)); });
    more->addAction("Guild created " + made(id))->setEnabled(false);
    menu->addAction("Manage Discord Servers", this, &Desk::manageServers);
    menu->addSeparator();
    menu->addAction(icon("sign-out-alt"), "Leave " + name, this, [this, guild] {
        if (confirm("Leave Server", QString("Leave %1?").arg(guild.name), "Leave"))
            client.call("DELETE", QString("/users/@me/guilds/%1").arg(guild.id), QJsonObject{{"lurking", false}});
    })->setEnabled(guild.owner != store.me.id);
    menu->addSeparator();
    const auto fold = [this, id](bool open) {
        auto &p = Prefs::get();
        for (Id category : client.store.categories(id))
            open ? void(p.shutCategories.remove(category)) : void(p.shutCategories.insert(category));
        p.openGuilds << client.mark(id);
        p.later();
        emit p.bookmarksChanged();
    };
    menu->addAction(icon("expand-arrows-alt"), "Expand Categories in " + name, this, [fold] { fold(true); });
    menu->addAction(icon("compress-arrows-alt"), "Collapse Categories in " + name, this, [fold] { fold(false); });
    show(menu, at);
}

void Desk::folderMenu(int index, const QPoint &at)
{
    auto *menu = new QMenu(window);
    const auto folder = Prefs::get().folders.value(index);
    const auto name = escaped(folder.name);
    menu->addAction("Rename " + name + "...", this, [this, index, folder] {
        bool ok = false;
        const auto fresh = QInputDialog::getText(window, "Rename " + folder.name, "New folder name:", QLineEdit::Normal, folder.name, &ok).trimmed();
        if (!ok || fresh.isEmpty())
            return;
        Prefs::get().folders[index].name = fresh;
        Prefs::get().save();
        emit Prefs::get().bookmarksChanged();
    });
    menu->addAction("Delete " + name, this, [this, index, folder] {
        if (!folder.items.isEmpty() && !confirm("Delete " + folder.name, QString("Delete %1 and its %2 bookmarks?").arg(folder.name).arg(folder.items.size()), "Delete"))
            return;
        Prefs::get().folders.removeAt(index);
        Prefs::get().save();
        emit Prefs::get().bookmarksChanged();
    });
    menu->addSeparator();
    menu->addAction("Manage Bookmarks", this, &Desk::manageBookmarks);
    show(menu, at);
}

void Desk::sectionMenu(bool bookmarks, const QPoint &at)
{
    auto *menu = new QMenu(window);
    const auto fold = [this, bookmarks](bool open) {
        auto &p = Prefs::get();
        if (bookmarks) {
            for (auto &folder : p.folders)
                folder.open = open;
        } else if (open) {
            p.openGuilds << client.mark(0);
            for (Id guild : client.store.orderedGuilds())
                p.openGuilds << client.mark(guild);
        } else {
            p.openGuilds.removeIf([this](const QString &item) { return Accounts::owns(&client, item); });
        }
        p.later();
        emit p.bookmarksChanged();
    };
    if (bookmarks) {
        menu->addAction("Create New Folder...", this, [this] {
            bool ok = false;
            const auto name = QInputDialog::getText(window, "Create New Folder", "New folder name:", QLineEdit::Normal, "Unnamed Folder", &ok).trimmed();
            if (!ok || name.isEmpty())
                return;
            Prefs::get().folders << Folder{name, true, {}};
            Prefs::get().save();
            emit Prefs::get().bookmarksChanged();
        });
        menu->addAction("Manage Bookmarks", this, &Desk::manageBookmarks);
    } else {
        fillDiscord(menu);
        menu->addSeparator();
        menu->addAction(icon("plus"), "Add Account", &Accounts::get(), &Accounts::add);
        menu->addAction(icon("sign-out-alt"), "Sign Out of " + escaped(Accounts::name(&client)) + "...", this, [this] {
            if (confirm("Sign Out", "Sign out of " + Accounts::name(&client) + " and remove it from Pullcord?", "Sign Out"))
                Accounts::get().remove(&client);
        });
    }
    menu->addSeparator();
    const QString place = bookmarks ? QString("Bookmarks") : escaped(Accounts::name(&client));
    menu->addAction(icon("expand-arrows-alt"), "Expand All in " + place, this, [fold] { fold(true); });
    menu->addAction(icon("compress-arrows-alt"), "Collapse All in " + place, this, [fold] { fold(false); });
    show(menu, at);
}

void Desk::directsMenu(const QPoint &at)
{
    auto *menu = new QMenu(window);
    menu->addAction("Mark Direct Messages as Read", this, [this] { client.readMany(client.store.directMessages()); });
    menu->addAction("Friends", this, [this] { emit openWanted("friends", false); });
    show(menu, at);
}

static QIcon dot(const QColor &color)
{
    QPixmap picture(32, 32);
    picture.fill(Qt::transparent);
    QPainter painter(&picture);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawEllipse(5, 5, 22, 22);
    return QIcon(picture);
}

void Desk::setStatus(const QString &status)
{
    Prefs::get().account(client.key).presence = status;
    Prefs::get().save();
    client.presence(status, false);
}

void Desk::statusMenu(const QPoint &corner)
{
    auto *menu = new QMenu(window);
    for (const auto &[name, label] : {std::pair("online", "Online"), std::pair("idle", "Idle"), std::pair("dnd", "Do Not Disturb"), std::pair("invisible", "Offline")})
        menu->addAction(dot(statusColor(name)), label, this, [this, name] { setStatus(name); });
    menu->addSeparator();
    menu->addAction(icon("sd-card"), "Game...", this, &Desk::game);
    menu->addSeparator();
    menu->addAction(userCard(client, client.store.me.id, 0, menu));
    show(menu, corner - QPoint(0, menu->sizeHint().height()));
}

void Desk::fillDiscord(QMenu *menu)
{
    menu->addAction("Friends", QKeySequence("Ctrl+G"), this, [this] { emit openWanted("friends", false); });
    menu->addAction("Mentions", QKeySequence("Ctrl+@"), this, [this] { emit openWanted("mentions", false); });
    menu->addAction("Reorder && Manage Servers...", this, &Desk::manageServers);
    menu->addAction("Games...", this, &Desk::game);
    menu->addAction("Ignored Users...", this, &Desk::ignoredUsers);
    menu->addAction("Accept Invitation...", this, &Desk::acceptInvitation);
}

void Desk::properties(Id channel)
{
    serverSettings(client.store.channels.value(channel).guild, channel);
}

void Desk::serverSettings(Id guild, Id channel)
{
    if (!client.store.guilds.contains(guild))
        return;
    auto *settings = new ServerSettings(*this, guild, channel);
    settings->show();
}

void Desk::invite(Id channel)
{
    client.call("POST", QString("/channels/%1/invites").arg(channel), QJsonObject{{"max_age", 86400}, {"max_uses", 0}, {"temporary", false}}, [this](const QJsonValue &body) {
        const auto link = "https://discord.gg/" + body["code"].toString();
        QMessageBox box(QMessageBox::NoIcon, "Invite", link + "\n\nThis link works for one day.", QMessageBox::Close, window);
        auto *copy = box.addButton("Copy Link", QMessageBox::AcceptRole);
        box.exec();
        if (box.clickedButton() == copy)
            copyText(link);
    });
}

void Desk::react(const Message &message, const QPoint &at)
{
    auto *picker = new EmojiPicker(client, client.store.channels.value(message.channel).guild, window);
    connect(picker, &EmojiPicker::chosen, this, [this, message](const Emoji &emoji) { client.react(message.channel, message.id, emoji, true); });
    picker->openAt(at, false);
}

void Desk::details(const Message &message)
{
    auto *dialog = new QDialog(window);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle("Message Details");
    auto *form = new QFormLayout;
    const auto line = [&](const QString &name, const QString &text) {
        auto *label = new QLabel(text);
        label->setTextFormat(Qt::PlainText);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        form->addRow(name, label);
    };
    line("Author", client.store.name(0, message.author.id) + "  " + message.author.tag());
    line("Author ID", QString::number(message.author.id));
    line("Channel", client.store.title(message.channel));
    line("Message ID", QString::number(message.id));
    line("Sent", QLocale().toString(QDateTime::fromMSecsSinceEpoch(millisOf(message.id)), QLocale::LongFormat));
    line("Edited", message.edited ? "Yes" : "No");
    line("Attachments", QString::number(message.attachments.size()));
    line("Embeds", QString::number(message.embeds.size()));
    auto *text = new QPlainTextEdit(message.content);
    text->setReadOnly(true);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    auto *column = new QVBoxLayout(dialog);
    column->addLayout(form);
    column->addWidget(text);
    column->addWidget(buttons);
    dialog->resize(480, 420);
    dialog->show();
}

class ListDialog : public QDialog {
public:
    ListDialog(const QString &title, QWidget *parent) : QDialog(parent)
    {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(title);
        list = new QListWidget;
        side = new QVBoxLayout;
        auto *row = new QHBoxLayout(this);
        row->addWidget(list, 1);
        row->addLayout(side);
        resize(420, 360);
    }
    QPushButton *button(const QString &text, std::function<void()> act)
    {
        auto *made = new QPushButton(text);
        made->setAutoDefault(false);
        QObject::connect(made, &QPushButton::clicked, this, [act] { act(); });
        side->addWidget(made);
        return made;
    }
    void finish()
    {
        side->addStretch();
        button("Close", [this] { close(); });
        show();
    }
    QListWidget *list;
    QVBoxLayout *side;
};

void Desk::manageServers()
{
    auto *dialog = new ListDialog("Manage Discord Servers", window);
    for (Id id : client.store.orderedGuilds()) {
        auto *item = new QListWidgetItem(client.store.guilds[id].name, dialog->list);
        item->setData(Qt::UserRole, id);
    }
    const auto keep = [this, dialog] {
        QList<Id> order;
        for (int n = 0; n < dialog->list->count(); ++n)
            order << dialog->list->item(n)->data(Qt::UserRole).toULongLong();
        client.store.order = order;
        Prefs::get().account(client.key).order = order;
        Prefs::get().save();
        emit Prefs::get().bookmarksChanged();
    };
    const auto shift = [dialog, keep](int by) {
        const int at = dialog->list->currentRow(), to = at + by;
        if (at < 0 || to < 0 || to >= dialog->list->count())
            return;
        dialog->list->insertItem(to, dialog->list->takeItem(at));
        dialog->list->setCurrentRow(to);
        keep();
    };
    const auto chosen = [dialog] { return dialog->list->currentItem() ? dialog->list->currentItem()->data(Qt::UserRole).toULongLong() : 0; };
    dialog->button("Move Up", [shift] { shift(-1); });
    dialog->button("Move Down", [shift] { shift(1); });
    dialog->button("Settings...", [this, chosen] { serverSettings(chosen()); });
    dialog->button("Leave...", [this, chosen, dialog] {
        const auto guild = client.store.guilds.value(chosen());
        if (!guild.id || !confirm("Leave Server", QString("Leave %1?").arg(guild.name), "Leave"))
            return;
        client.call("DELETE", QString("/users/@me/guilds/%1").arg(guild.id), QJsonObject{{"lurking", false}}, [list = QPointer(dialog)](const QJsonValue &) {
            if (list)
                delete list->list->currentItem();
        });
    });
    dialog->finish();
}

void Desk::ignoredUsers()
{
    auto *dialog = new ListDialog("Ignored Discord Users", window);
    for (Id id : std::as_const(Prefs::get().ignored)) {
        auto *item = new QListWidgetItem(client.store.name(0, id), dialog->list);
        item->setData(Qt::UserRole, id);
    }
    dialog->button("Stop Ignoring", [dialog] {
        auto *item = dialog->list->currentItem();
        if (!item)
            return;
        Prefs::get().ignored.remove(item->data(Qt::UserRole).toULongLong());
        Prefs::get().save();
        emit Prefs::get().changed();
        delete item;
    });
    dialog->finish();
}

void Desk::manageBookmarks()
{
    auto *dialog = new ListDialog("Manage Bookmarks", window);
    const auto fill = [this, dialog] {
        const int at = dialog->list->currentRow();
        dialog->list->clear();
        const auto &folders = Prefs::get().folders;
        for (int n = 0; n < folders.size(); ++n) {
            auto *head = new QListWidgetItem(icon("star"), folders[n].name, dialog->list);
            head->setData(Qt::UserRole, n);
            for (const auto &id : folders[n].items) {
                const auto *owner = Accounts::get().of(id);
                const auto title = owner ? owner->store.title(Accounts::bare(id).toULongLong()) : QString("Unknown Channel");
                auto *item = new QListWidgetItem("        " + title + (owner && Accounts::get().several() ? " - " + Accounts::name(owner) : QString()), dialog->list);
                item->setData(Qt::UserRole, n);
                item->setData(Qt::UserRole + 1, id);
            }
        }
        dialog->list->setCurrentRow(at);
    };
    const auto done = [fill] {
        Prefs::get().save();
        emit Prefs::get().bookmarksChanged();
        fill();
    };
    const auto shift = [dialog, done](int by) {
        auto *item = dialog->list->currentItem();
        if (!item)
            return;
        auto &folders = Prefs::get().folders;
        const int folder = item->data(Qt::UserRole).toInt();
        const auto id = item->data(Qt::UserRole + 1).toString();
        if (!id.isEmpty()) {
            auto &items = folders[folder].items;
            const auto at = items.indexOf(id);
            if (at + by >= 0 && at + by < items.size())
                items.swapItemsAt(at, at + by);
        } else if (folder + by >= 0 && folder + by < folders.size()) {
            folders.swapItemsAt(folder, folder + by);
        }
        done();
    };
    dialog->button("Create New Folder...", [this, done] {
        bool ok = false;
        const auto name = QInputDialog::getText(window, "Create New Folder", "New folder name:", QLineEdit::Normal, "Unnamed Folder", &ok).trimmed();
        if (ok && !name.isEmpty())
            Prefs::get().folders << Folder{name, true, {}};
        done();
    });
    dialog->button("Move Up", [shift] { shift(-1); });
    dialog->button("Move Down", [shift] { shift(1); });
    dialog->button("Delete", [dialog, done] {
        auto *item = dialog->list->currentItem();
        if (!item)
            return;
        const int folder = item->data(Qt::UserRole).toInt();
        const auto id = item->data(Qt::UserRole + 1).toString();
        !id.isEmpty() ? void(Prefs::get().folders[folder].items.removeAll(id)) : void(Prefs::get().folders.removeAt(folder));
        done();
    });
    fill();
    dialog->finish();
}

void Desk::acceptInvitation()
{
    bool ok = false;
    const auto text = QInputDialog::getText(window, "Accept Invitation", "Invitation link or code", QLineEdit::Normal, {}, &ok).trimmed();
    static const QRegularExpression pattern("([\\w-]+)/?$");
    const auto code = pattern.match(text).captured(1);
    if (!ok || code.isEmpty())
        return;
    client.call("GET", "/invites/" + code + "?with_counts=true", {}, [this, code](const QJsonValue &body) {
        const auto name = body["guild"]["name"].toString(body["channel"]["name"].toString("this chat"));
        if (confirm("Accept Invitation", QString("Join %1?").arg(name), "Join"))
            client.call("POST", "/invites/" + code, QJsonObject());
    });
}

void Desk::game()
{
    bool ok = false;
    auto &p = Prefs::get();
    const auto name = QInputDialog::getText(window, "Discord Games", "Show this game as being played. Leave empty to show none.", QLineEdit::Normal, p.account(client.key).game, &ok).trimmed();
    if (!ok)
        return;
    p.account(client.key).game = name;
    p.save();
    client.presence(client.store.status(client.store.me.id), false);
}
