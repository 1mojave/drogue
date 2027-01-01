#include "sidebar.h"

#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QToolTip>

#include "media.h"
#include "prefs.h"
#include "theme.h"

Sidebar::Sidebar(QWidget *parent) : QAbstractScrollArea(parent)
{
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFocusPolicy(Qt::NoFocus);
    viewport()->setMouseTracking(true);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    verticalScrollBar()->setSingleStep(24);
}

void Sidebar::add(Row row, int height)
{
    row.y = bottom;
    row.height = height;
    bottom += height;
    rows << row;
}

static QString shownName(const Store &store, Id id)
{
    return store.channels.value(id).isThread() ? "  " + store.title(id).replace(0, 1, QChar(0x21b3)) : store.title(id);
}

void Sidebar::channelRow(Client *client, Id id, int folder)
{
    const auto &store = client->store;
    add({ChannelRow, id, shownName(store, id), 0, 0, false, store.badge(id), store.unread(id), store.muted.contains(id), folder, client}, 24);
}

static int waitingIn(const Store &store)
{
    int all = 0;
    for (Id id : store.directMessages())
        all += store.badge(id);
    for (Id guild : store.orderedGuilds())
        for (Id id : store.textChannels(guild))
            all += store.badge(id);
    return all;
}

void Sidebar::accountRows(Client *client)
{
    const auto &p = Prefs::get();
    const auto &store = client->store;
    const bool open = !p.shutSections.contains("discord" + client->key);
    bottom += 6;
    add({Person, 0, Accounts::name(client), 0, 0, open, open || !client->known ? 0 : waitingIn(store), false, false, -1, client}, 33);
    if (!open || !client->known)
        return;
    const auto directs = store.directMessages();
    const bool talks = p.openGuilds.contains(client->mark(0));
    int waiting = 0;
    for (Id id : directs)
        waiting += store.badge(id);
    add({Directs, 0, store.me.display() + " DMs", 0, 0, talks, waiting, false, false, -1, client}, 33);
    if (talks)
        for (Id id : directs) {
            const auto people = store.channels[id].recipients;
            const auto note = people.size() == 1 && p.customStatus ? store.notes.value(people[0]) : QString();
            add({Direct, id, store.title(id), 0, 0, false, store.badge(id), store.unread(id), store.muted.contains(id), -1, client, note}, note.isEmpty() ? 32 : 38);
        }
    for (Id guild : store.orderedGuilds()) {
        const bool shown = p.openGuilds.contains(client->mark(guild));
        const auto categories = store.categories(guild);
        int badge = 0;
        bool unread = false;
        for (Id id : store.textChannels(guild)) {
            badge += store.badge(id);
            unread = unread || store.unread(id);
        }
        add({Server, guild, store.guilds[guild].name, 0, 0, shown, badge, unread, store.muted.contains(guild), -1, client}, 33);
        if (!shown)
            continue;
        add({Gap}, 3);
        for (Id id : store.channelsIn(guild, 0))
            channelRow(client, id, -1);
        for (Id category : categories) {
            const auto inside = store.channelsIn(guild, category);
            if (inside.isEmpty())
                continue;
            const bool wide = !p.shutCategories.contains(category);
            int held = 0;
            bool fresh = false;
            if (!wide)
                for (Id id : inside) {
                    held += store.badge(id);
                    fresh = fresh || store.unread(id);
                }
            add({Category, category, store.channels[category].name, 0, 0, wide, held, fresh, false, -1, client}, 24);
            if (wide)
                for (Id id : inside)
                    channelRow(client, id, -1);
        }
        add({Gap}, 5);
    }
}

void Sidebar::rebuild()
{
    const auto &p = Prefs::get();
    setVerticalScrollBarPolicy(p.hideSidebarScrollbar ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOn);
    rows.clear();
    bottom = 3;
    add({Notifications, 0, "Notifications", 0, 0, false, alerts}, 28);
    bottom += 1;
    const bool marks = !p.shutSections.contains("bookmarks");
    add({Bookmarks, 0, "Bookmarks", 0, 0, marks}, 31);
    if (marks)
        for (int n = 0; n < p.folders.size(); ++n) {
            const auto &folder = p.folders[n];
            int badge = 0;
            if (!folder.open)
                for (const auto &item : folder.items)
                    if (const auto *client = Accounts::get().of(item))
                        badge += client->store.badge(Accounts::bare(item).toULongLong());
            add({FolderRow, 0, folder.name, 0, 0, folder.open, badge, false, false, n}, 33);
            if (folder.open && !folder.items.isEmpty()) {
                add({Gap}, 3);
                for (const auto &item : folder.items) {
                    auto *client = Accounts::get().of(item);
                    const Id id = Accounts::bare(item).toULongLong();
                    if (client && client->store.channels.contains(id))
                        channelRow(client, id, n);
                }
                add({Gap}, 5);
            }
        }
    bool any = false;
    for (auto *client : std::as_const(Accounts::get().all))
        if (Accounts::used(client)) {
            accountRows(client);
            any = true;
        }
    if (!any) {
        bottom += 6;
        add({SignIn, 0, "Sign In"}, 33);
    }
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, qMax(0, bottom + 4 - viewport()->height()));
    viewport()->update();
}

static int indent(const Client *client, int kind, Id id)
{
    switch (kind) {
    case Sidebar::Notifications: return 35;
    case Sidebar::Bookmarks: case Sidebar::Person: case Sidebar::SignIn: return 71;
    case Sidebar::FolderRow: case Sidebar::Directs: case Sidebar::Server: return 44;
    case Sidebar::Direct: return client->store.channels.value(id).recipients.size() == 1 ? 47 : 32;
    case Sidebar::Category: return 33;
    default: return 10;
    }
}

int Sidebar::wanted() const
{
    const QFontMetrics metrics(Prefs::get().side());
    int most = 0;
    for (const auto &row : rows)
        if (row.kind != Gap)
            most = qMax(most, indent(row.client, row.kind, row.id) + metrics.horizontalAdvance(row.text) + (row.badge ? 34 : 12));
    return most + (verticalScrollBarPolicy() == Qt::ScrollBarAlwaysOn || verticalScrollBar()->isVisible() ? verticalScrollBar()->sizeHint().width() : 0);
}

void Sidebar::setCurrent(const QString &place)
{
    if (current == place)
        return;
    current = place;
    viewport()->update();
}

static void chevron(QPainter &painter, QPointF at, bool open, const QColor &color)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(color, 2));
    if (open)
        painter.drawPolyline(QPolygonF({at + QPointF(-6.5, -3.5), at + QPointF(0, 3), at + QPointF(6.5, -3.5)}));
    else
        painter.drawPolyline(QPolygonF({at + QPointF(-3, -6.5), at + QPointF(3.5, 0), at + QPointF(-3, 6.5)}));
    painter.restore();
}

void Sidebar::paintRow(QPainter &painter, const Row &row, const QRect &box, bool hot)
{
    const auto &l = look();
    const int middle = box.top() + box.height() / 2, width = box.width();
    bool chosen = (row.kind == Notifications && current == "notifications") || ((row.kind == Direct || row.kind == ChannelRow) && current == Accounts::full(row.client, QString("channel:%1").arg(row.id)));
    auto text = row.muted ? l.dim : l.text;
    const int x = indent(row.client, row.kind, row.id);
    const auto tint = [&](const QColor &color) { return hot ? mix(color, l.text, 0.06) : color; };
    const auto choose = [&](const QRect &area) {
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(l.highlight);
        painter.drawRoundedRect(area, 2, 2);
        painter.restore();
        text = l.highlighted;
    };
    switch (row.kind) {
    case Notifications:
        painter.fillRect(box.adjusted(2, 0, -2, 0), tint(l.alternate));
        if (chosen)
            choose(box.adjusted(3, 2, -3, -2));
        drawIcon(painter, QRectF(6, middle - 9, 18, 18), "bell", chosen ? l.highlighted : l.text);
        break;
    case Bookmarks:
        chevron(painter, QPointF(18, middle), row.open, l.text);
        drawIcon(painter, QRectF(39, middle - 9, 20, 18), "bookmark", l.text);
        break;
    case Person:
        chevron(painter, QPointF(18, middle), row.open, l.text);
        drawAvatar(painter, QRectF(36, middle - 13, 26, 26), Accounts::avatar(row.client), l.text, viewport(), SLOT(update()));
        if (!row.client->known)
            text = l.dim;
        break;
    case SignIn:
        drawIcon(painter, QRectF(39, middle - 9, 20, 18), "user", l.text);
        break;
    case FolderRow:
    case Directs:
    case Server: {
        const auto area = box.adjusted(1, 0, -1, -1);
        painter.fillRect(area, tint(l.raised));
        painter.fillRect(QRect(0, box.bottom(), width, 1), l.edge);
        if (row.kind == FolderRow) {
            drawIcon(painter, QRectF(6, middle - 11, 22, 22), "star", l.text);
        } else if (row.kind == Directs) {
            const auto url = row.client->store.me.avatarUrl();
            drawAvatar(painter, QRectF(4, middle - 13, 26, 26), url, l.text, viewport(), SLOT(update()));
        } else {
            const auto url = row.client->store.guilds.value(row.id).iconUrl();
            if (!url.isEmpty())
                drawAvatar(painter, QRectF(4, middle - 13, 26, 26), url, Qt::transparent, viewport(), SLOT(update()));
        }
        break;
    }
    case Direct: {
        painter.fillRect(box, tint(l.alternate));
        if (chosen)
            choose(box.adjusted(4, 4, -4, -4));
        const auto channel = row.client->store.channels.value(row.id);
        const auto ring = chosen ? mix(l.highlight, l.text, 0.5) : l.text;
        const auto url = channel.recipients.size() == 1 ? row.client->store.users.value(channel.recipients[0]).avatarUrl() : QString();
        drawAvatar(painter, QRectF(7, middle - 9, 18, 18), url, ring, viewport(), SLOT(update()));
        if (channel.recipients.size() == 1) {
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(statusColor(row.client->store.status(channel.recipients[0])));
            painter.drawEllipse(QPointF(37, middle), 4, 4);
            painter.restore();
        }
        break;
    }
    case Category:
        painter.fillRect(box, mix(l.base, l.alternate, 1.2));
        painter.fillRect(box.adjusted(3, 0, -3, 0), tint(l.hollow));
        chevron(painter, QPointF(16, middle), row.open, l.dim);
        break;
    case ChannelRow:
        painter.fillRect(box, tint(mix(l.base, l.alternate, 1.2)));
        if (chosen)
            choose(box.adjusted(4, 0, -4, 0));
        break;
    case Gap:
        painter.fillRect(box, mix(l.base, l.alternate, 1.2));
        return;
    }
    painter.setPen(text);
    const int room = width - x - (row.badge ? 28 : 6);
    const auto line = QRect(x, box.top(), room, box.height() - (row.kind == Server ? 1 : 0)).adjusted(0, 0, 0, row.note.isEmpty() ? 0 : -13);
    if (!row.note.isEmpty()) {
        const auto usual = painter.font();
        auto small = usual;
        small.setPointSizeF(usual.pointSizeF() * 0.85);
        painter.setFont(small);
        painter.setPen(chosen ? l.highlighted : l.dim);
        painter.drawText(QRect(x, box.top() + 15, room, box.height() - 17), Qt::AlignVCenter, painter.fontMetrics().elidedText(row.note, Qt::ElideRight, room));
        painter.setFont(usual);
        painter.setPen(text);
    }
    painter.drawText(line, Qt::AlignVCenter, painter.fontMetrics().elidedText(row.text, Qt::ElideRight, room));
    if (row.badge)
        drawBadge(painter, QPointF(width - 14, middle), row.badge, chosen);
}

void Sidebar::paintEvent(QPaintEvent *)
{
    QPainter painter(viewport());
    painter.fillRect(viewport()->rect(), look().base);
    painter.setFont(Prefs::get().side());
    const int scroll = verticalScrollBar()->value();
    for (int n = 0; n < rows.size(); ++n) {
        const auto &row = rows[n];
        const QRect box(0, row.y - scroll, viewport()->width(), row.height);
        if (box.bottom() >= 0 && box.top() <= viewport()->height())
            paintRow(painter, row, box, n == hover && row.kind != Gap);
    }
}

void Sidebar::resizeEvent(QResizeEvent *)
{
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, qMax(0, bottom + 4 - viewport()->height()));
}

int Sidebar::rowAt(const QPoint &at) const
{
    const int y = at.y() + verticalScrollBar()->value();
    for (int n = 0; n < rows.size(); ++n)
        if (y >= rows[n].y && y < rows[n].y + rows[n].height)
            return rows[n].kind == Gap ? -1 : n;
    return -1;
}

void Sidebar::mousePressEvent(QMouseEvent *event)
{
    pressed = rowAt(event->pos());
}

void Sidebar::toggle(const Row &row)
{
    auto &p = Prefs::get();
    const auto flip = [](auto &set, const auto &key) { set.contains(key) ? void(set.remove(key)) : void(set.insert(key)); };
    if (row.kind == Bookmarks)
        flip(p.shutSections, QString("bookmarks"));
    else if (row.kind == Person)
        flip(p.shutSections, "discord" + row.client->key);
    else if (row.kind == FolderRow)
        p.folders[row.folder].open = !row.open;
    else if (row.kind == Category)
        flip(p.shutCategories, row.id);
    else
        flip(p.openGuilds, row.client->mark(row.id));
    p.later();
    rebuild();
}

void Sidebar::mouseReleaseEvent(QMouseEvent *event)
{
    const int at = rowAt(event->pos());
    if (at < 0 || at != pressed || event->button() == Qt::RightButton)
        return;
    const auto row = rows[at];
    const bool fresh = event->button() == Qt::MiddleButton || event->modifiers() & Qt::ControlModifier;
    if (row.kind == Notifications)
        emit opened("notifications", fresh);
    else if (row.kind == SignIn || (row.kind == Person && !row.client->known))
        emit opened("accounts", fresh);
    else if (row.kind == Direct || row.kind == ChannelRow)
        emit opened(Accounts::full(row.client, QString("channel:%1").arg(row.id)), fresh);
    else if (event->button() == Qt::LeftButton)
        toggle(row);
}

void Sidebar::mouseMoveEvent(QMouseEvent *event)
{
    const int at = rowAt(event->pos());
    if (at != hover) {
        hover = at;
        viewport()->update();
    }
}

void Sidebar::leaveEvent(QEvent *)
{
    hover = -1;
    viewport()->update();
}

void Sidebar::contextMenuEvent(QContextMenuEvent *event)
{
    const int at = rowAt(viewport()->mapFromGlobal(event->globalPos()));
    if (at >= 0)
        emit menuWanted(rows[at].client, rows[at].kind, rows[at].id, rows[at].folder, event->globalPos());
}

bool Sidebar::viewportEvent(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        const auto *help = static_cast<QHelpEvent *>(event);
        const int at = rowAt(help->pos());
        if (at < 0) {
            QToolTip::hideText();
            return true;
        }
        const auto &row = rows[at];
        auto tip = row.text;
        if (row.kind == ChannelRow)
            tip = row.client->store.guilds.value(row.client->store.channels.value(row.id).guild).name + " - " + row.client->store.title(row.id);
        if (!row.note.isEmpty())
            tip += "\n" + row.note;
        QToolTip::showText(help->globalPos(), tip.toHtmlEscaped().replace('\n', "<br>"), viewport());
        return true;
    }
    return QAbstractScrollArea::viewportEvent(event);
}
