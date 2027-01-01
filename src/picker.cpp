#include "picker.h"
#include "accounts.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QToolTip>
#include <QVBoxLayout>

#include "chat.h"
#include "emoji.h"
#include "media.h"
#include "prefs.h"
#include "theme.h"

constexpr int Cell = 28, Title = 24;

static QString keyOf(const Emoji &emoji)
{
    return emoji.id ? QString("%1:%2").arg(emoji.animated ? "a" : "").arg(emoji.id) : "u" + emoji.name;
}

static void settle(QWidget *popup, QPoint corner)
{
    const auto room = (QApplication::screenAt(corner) ? QApplication::screenAt(corner) : QApplication::primaryScreen())->availableGeometry();
    corner.setX(qBound(room.left(), corner.x(), room.right() - popup->width()));
    corner.setY(qBound(room.top(), corner.y(), room.bottom() - popup->height()));
    popup->move(corner);
    popup->show();
}

EmojiGrid::EmojiGrid(Client &client, Id guild, QWidget *parent) : QAbstractScrollArea(parent), client(client), guild(guild)
{
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    verticalScrollBar()->setSingleStep(Cell);
    viewport()->setMouseTracking(true);
    filter({});
}

void EmojiGrid::filter(const QString &text)
{
    groups.clear();
    const auto wanted = text.trimmed().toLower().remove(':');
    if (wanted.isEmpty()) {
        Group recent{"Recent", {}};
        for (const auto &key : Prefs::get().recentEmoji) {
            if (key.startsWith('u'))
                recent.items << Emoji{0, key.mid(1)};
            else if (key.count(':') == 2)
                recent.items << Emoji{key.section(':', 1, 1).toULongLong(), key.section(':', 2), key.startsWith('a')};
        }
        if (!recent.items.isEmpty())
            groups << recent;
    }
    auto servers = client.store.orderedGuilds();
    if (servers.removeAll(guild))
        servers.prepend(guild);
    for (Id id : servers) {
        Group group{client.store.guilds[id].name, {}};
        for (const auto &emoji : client.store.guilds[id].emojis)
            if (emoji.name.contains(wanted, Qt::CaseInsensitive))
                group.items << emoji;
        if (!group.items.isEmpty())
            groups << group;
    }
    Group unicode{"Unicode", {}};
    for (const auto &glyph : EmojiSet::all())
        for (const auto &name : glyph.names)
            if (name.contains(wanted)) {
                unicode.items << Emoji{0, glyph.text};
                break;
            }
    if (!unicode.items.isEmpty())
        groups << unicode;
    verticalScrollBar()->setValue(0);
    arrange();
}

Emoji EmojiGrid::first() const
{
    return groups.isEmpty() ? Emoji() : groups.first().items.first();
}

void EmojiGrid::arrange()
{
    const int across = qMax(1, viewport()->width() / Cell);
    int y = 0;
    for (auto &group : groups) {
        group.y = y;
        y += Title + int((group.items.size() + across - 1) / across) * Cell;
    }
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, qMax(0, y - viewport()->height()));
    viewport()->update();
}

const Emoji *EmojiGrid::at(const QPoint &point) const
{
    const int across = qMax(1, viewport()->width() / Cell), y = point.y() + verticalScrollBar()->value(), column = point.x() / Cell;
    if (point.x() < 0 || column >= across)
        return nullptr;
    for (const auto &group : groups) {
        const int inside = y - group.y - Title;
        if (inside < 0)
            continue;
        const int index = inside / Cell * across + column;
        if (index < group.items.size() && inside / Cell < (group.items.size() + across - 1) / across)
            return &group.items[index];
    }
    return nullptr;
}

void EmojiGrid::paintEvent(QPaintEvent *)
{
    QPainter painter(viewport());
    painter.fillRect(viewport()->rect(), look().window);
    const int across = qMax(1, viewport()->width() / Cell), scroll = verticalScrollBar()->value();
    for (const auto &group : groups) {
        const int top = group.y - scroll;
        painter.setPen(look().text);
        painter.drawText(QRect(0, top, viewport()->width(), Title - 5), Qt::AlignVCenter, group.title);
        painter.fillRect(QRect(0, top + Title - 4, viewport()->width(), 1), look().line);
        for (int n = 0; n < group.items.size(); ++n) {
            const QRect box(n % across * Cell, top + Title + n / across * Cell, Cell, Cell);
            if (box.bottom() < 0)
                continue;
            if (box.top() > viewport()->height())
                break;
            if (box.contains(mouse))
                painter.fillRect(box, look().highlight);
            drawGlyph(painter, box.adjusted(2, 2, -2, -2), keyOf(group.items[n]), viewport());
        }
    }
}

void EmojiGrid::mouseMoveEvent(QMouseEvent *event)
{
    mouse = event->pos();
    viewport()->update();
}

void EmojiGrid::mouseReleaseEvent(QMouseEvent *event)
{
    if (const auto *emoji = at(event->pos()))
        emit chosen(*emoji);
}

bool EmojiGrid::viewportEvent(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        const auto *help = static_cast<QHelpEvent *>(event);
        const auto *emoji = at(help->pos());
        const auto *glyph = emoji && !emoji->id ? EmojiSet::find(emoji->name) : nullptr;
        if (emoji)
            QToolTip::showText(help->globalPos(), ":" + (glyph ? glyph->names.value(0) : emoji->name) + ":", viewport());
        else
            QToolTip::hideText();
        return true;
    }
    return QAbstractScrollArea::viewportEvent(event);
}

EmojiPicker::EmojiPicker(Client &client, Id guild, QWidget *parent) : QFrame(parent, Qt::Popup)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setFixedSize(338, 308);
    search = new QLineEdit;
    grid = new EmojiGrid(client, guild, this);
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(4, 5, 4, 4);
    column->setSpacing(6);
    column->addWidget(search);
    column->addWidget(grid);
    setFocusProxy(search);
    connect(search, &QLineEdit::textChanged, grid, &EmojiGrid::filter);
    const auto choose = [this](const Emoji &emoji) {
        if (emoji.name.isEmpty())
            return;
        auto &recent = Prefs::get().recentEmoji;
        const auto key = emoji.id ? QString("%1:%2:%3").arg(emoji.animated ? "a" : "").arg(emoji.id).arg(emoji.name) : "u" + emoji.name;
        recent.removeAll(key);
        recent.prepend(key);
        recent = recent.mid(0, 22);
        Prefs::get().later();
        emit chosen(emoji);
        close();
    };
    connect(grid, &EmojiGrid::chosen, this, choose);
    connect(search, &QLineEdit::returnPressed, this, [this, choose] { choose(grid->first()); });
}

void EmojiPicker::openAt(const QPoint &corner, bool above)
{
    settle(this, above ? corner - QPoint(0, height()) : corner);
    search->setFocus();
}

GifGrid::GifGrid(Client &client, QWidget *parent) : QAbstractScrollArea(parent), client(client)
{
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    verticalScrollBar()->setSingleStep(40);
    viewport()->setMouseTracking(true);
}

void GifGrid::show(const QList<Entry> &next, const QString &text)
{
    entries = next;
    note = text;
    hover = -1;
    arrange();
}

void GifGrid::arrange()
{
    boxes.clear();
    const int width = (viewport()->width() - 4) / 2;
    int y[2] = {0, 0};
    for (const auto &entry : entries) {
        const int side = y[0] <= y[1] ? 0 : 1;
        const int height = entry.width > 0 ? qBound(40, width * entry.height / entry.width, 260) : width * 3 / 4;
        boxes << QRect(side * (width + 4), y[side], width, height);
        y[side] += height + 4;
    }
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, qMax(0, qMax(y[0], y[1]) - viewport()->height()));
    viewport()->update();
}

int GifGrid::at(const QPoint &point) const
{
    for (int n = 0; n < boxes.size(); ++n)
        if (boxes[n].contains(point + QPoint(0, verticalScrollBar()->value())))
            return n;
    return -1;
}

QRect GifGrid::star(int index) const
{
    const auto box = boxes[index].translated(0, -verticalScrollBar()->value());
    return {box.right() - 25, box.top() + 3, 22, 22};
}

static bool isSaved(const Client &client, const QString &url)
{
    return std::any_of(client.saved.begin(), client.saved.end(), [&](const FavoriteGif &gif) { return gif.url == url; });
}

void GifGrid::paintEvent(QPaintEvent *)
{
    QPainter painter(viewport());
    painter.fillRect(viewport()->rect(), look().window);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    if (entries.isEmpty()) {
        painter.setPen(look().dim);
        painter.drawText(viewport()->rect().adjusted(10, 10, -10, -10), Qt::AlignCenter | Qt::TextWordWrap, note);
    }
    for (int n = 0; n < entries.size(); ++n) {
        const auto box = boxes[n].translated(0, -verticalScrollBar()->value());
        if (box.bottom() < 0 || box.top() > viewport()->height())
            continue;
        auto *asset = Media::get().load(entries[n].src, entries[n].video);
        connect(asset, SIGNAL(changed()), viewport(), SLOT(update()), Qt::UniqueConnection);
        const auto picture = asset->state == Asset::Ready ? asset->frame() : QPixmap();
        painter.fillRect(box, look().alternate);
        if (!picture.isNull()) {
            const auto size = QSizeF(picture.size()).scaled(box.size(), Qt::KeepAspectRatioByExpanding);
            painter.save();
            painter.setClipRect(box);
            painter.drawPixmap(QRectF(QRectF(box).center() - QPointF(size.width(), size.height()) / 2, size), picture, QRectF());
            painter.restore();
        } else if (asset->state == Asset::Failed) {
            painter.setPen(look().dim);
            painter.drawText(box, Qt::AlignCenter, "Unavailable");
        }
        if (n == hover) {
            painter.setPen(QPen(look().highlight, 2));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(box.adjusted(1, 1, -1, -1));
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(0, 0, 0, 150));
            painter.drawRoundedRect(star(n), 4, 4);
            drawIcon(painter, star(n).adjusted(4, 4, -4, -4), "star", isSaved(client, entries[n].url) ? QColor(0xfaa61a) : Qt::white);
        }
    }
}

void GifGrid::mouseMoveEvent(QMouseEvent *event)
{
    const int now = at(event->pos());
    if (now == hover)
        return;
    hover = now;
    viewport()->setCursor(now >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    viewport()->update();
}

void GifGrid::leaveEvent(QEvent *)
{
    hover = -1;
    viewport()->update();
}

void GifGrid::mouseReleaseEvent(QMouseEvent *event)
{
    const int index = at(event->pos());
    if (index < 0)
        return;
    const auto entry = entries[index];
    if (star(index).contains(event->pos()))
        client.favorite({entry.url, entry.src, entry.video, entry.width, entry.height}, !isSaved(client, entry.url));
    else
        emit chosen(entry.url);
}

GifPicker::GifPicker(Client &client, QWidget *parent) : QFrame(parent, Qt::Popup), client(client)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setFixedSize(420, 440);
    search = new QLineEdit;
    search->setPlaceholderText("Search Tenor, or leave empty for your favorite GIFs");
    grid = new GifGrid(client, this);
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(4, 5, 4, 4);
    column->setSpacing(6);
    column->addWidget(search);
    column->addWidget(grid);
    setFocusProxy(search);
    wait.setSingleShot(true);
    wait.setInterval(350);
    connect(search, &QLineEdit::textChanged, &wait, qOverload<>(&QTimer::start));
    connect(&wait, &QTimer::timeout, this, [this] {
        const auto text = search->text().trimmed();
        const int number = ++asked;
        if (text.isEmpty()) {
            showSaved();
            return;
        }
        this->client.gifs(text, [self = QPointer(this), number](const QList<GifResult> &found) {
            if (!self || number != self->asked)
                return;
            QList<GifGrid::Entry> entries;
            for (const auto &gif : found)
                entries << GifGrid::Entry{gif.url, gif.src, true, gif.width, gif.height};
            self->grid->show(entries, "Nothing found");
        });
    });
    connect(&client, &Client::savedChanged, this, [this] {
        if (search->text().trimmed().isEmpty())
            showSaved();
        grid->viewport()->update();
    });
    connect(grid, &GifGrid::chosen, this, [this](const QString &url) {
        emit chosen(url);
        close();
    });
    showSaved();
    client.favorites({});
}

void GifPicker::showSaved()
{
    QList<GifGrid::Entry> entries;
    for (const auto &gif : client.saved)
        entries << GifGrid::Entry{gif.url, gif.src, gif.video, gif.width, gif.height};
    grid->show(entries, client.savedLoaded ? "You have no favorite GIFs yet. Search for one and press its star." : "Loading your favorite GIFs");
}

void GifPicker::openAt(const QPoint &corner)
{
    settle(this, corner);
    search->setFocus();
}

class JumpDelegate : public QStyledItemDelegate {
public:
    explicit JumpDelegate(QObject *parent) : QStyledItemDelegate(parent) {}
    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return {100, 20}; }
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const auto &l = look();
        const bool on = option.state & QStyle::State_Selected;
        if (on) {
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setPen(Qt::NoPen);
            painter->setBrush(l.highlight);
            painter->drawRoundedRect(option.rect, 2, 2);
        }
        const auto color = on ? l.highlighted : l.text;
        const auto box = option.rect;
        const auto image = index.data(Qt::UserRole + 1).toString();
        const auto symbol = index.data(Qt::UserRole + 2).toString();
        if (!symbol.isEmpty())
            drawIcon(*painter, QRectF(box.left() + 4, box.top() + 3, 14, 14), symbol, color);
        else if (!image.isEmpty())
            drawAvatar(*painter, QRectF(box.left() + 3, box.top() + 2, 16, 16), image, color, const_cast<QWidget *>(option.widget), SLOT(update()));
        painter->setPen(color);
        const auto side = index.data(Qt::UserRole + 3).toString();
        const int badge = index.data(Qt::UserRole + 4).toInt();
        int right = box.right() - 4;
        if (badge) {
            drawBadge(*painter, QPointF(right - 8, box.center().y() + 1), badge, on);
            right -= 22;
        }
        const auto &metrics = painter->fontMetrics();
        const int spare = right - box.left() - 36 - metrics.horizontalAdvance(index.data().toString());
        const auto shownSide = spare < 30 ? QString() : metrics.elidedText(side, Qt::ElideRight, spare);
        const int sideWidth = metrics.horizontalAdvance(shownSide);
        painter->drawText(QRect(box.left(), box.top(), right - box.left(), box.height()), Qt::AlignVCenter | Qt::AlignRight, shownSide);
        const int room = right - box.left() - 30 - sideWidth;
        painter->drawText(QRect(box.left() + 24, box.top(), room, box.height()), Qt::AlignVCenter, painter->fontMetrics().elidedText(index.data().toString(), Qt::ElideRight, room));
    }
};

JumpBox::JumpBox(QWidget *parent) : QFrame(parent, Qt::Popup)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setFixedSize(380, 300);
    search = new QLineEdit;
    list = new QListWidget;
    list->setFrameShape(QFrame::NoFrame);
    list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    list->setFocusPolicy(Qt::NoFocus);
    list->setItemDelegate(new JumpDelegate(this));
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    column->addWidget(search);
    column->addWidget(list);
    setFocusProxy(search);
    search->installEventFilter(this);
    connect(search, &QLineEdit::textChanged, this, &JumpBox::fill);
    connect(list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        emit chosen(item->data(Qt::UserRole).toString(), QApplication::keyboardModifiers() & Qt::ControlModifier);
        close();
    });
    fill({});
    search->setFocus();
}

void JumpBox::fill(const QString &text)
{
    struct Found {
        int score;
        Id last;
        QString name, place, side, image, symbol;
        int badge;
    };
    QList<Found> found;
    const auto wanted = text.trimmed().toLower();
    const auto consider = [&](const QString &name, const QString &place, const QString &side, const QString &image, const QString &symbol, int badge, Id last, bool fresh) {
        const auto plain = name.toLower();
        const auto bare = plain.startsWith('#') ? plain.mid(1) : plain;
        int score = 0;
        if (!wanted.isEmpty()) {
            if (bare == wanted || plain == wanted)
                score = 5;
            else if (bare.startsWith(wanted) || plain.startsWith(wanted))
                score = 4;
            else if (plain.contains(wanted))
                score = 3;
            else {
                int at = 0;
                for (QChar letter : plain)
                    at += at < wanted.size() && letter == wanted[at];
                if (at < wanted.size())
                    return;
                score = 1;
            }
        }
        if (wanted.isEmpty())
            score = badge ? 3 : fresh ? 2 : 1;
        found << Found{score, last, name, place, side, image, symbol, badge};
    };
    const bool several = Accounts::get().several();
    for (const auto *client : std::as_const(Accounts::get().all)) {
        const auto &store = client->store;
        const auto owner = several ? Accounts::name(client) : QString();
        const auto at = [&](Id id) { return Accounts::full(client, QString("channel:%1").arg(id)); };
        for (Id id : store.directMessages()) {
            const auto channel = store.channels[id];
            const auto image = channel.recipients.size() == 1 ? store.users.value(channel.recipients[0]).avatarUrl() : QString();
            consider(store.title(id), at(id), owner, image, {}, store.badge(id), channel.last, store.unread(id));
        }
        for (Id guild : store.orderedGuilds())
            for (Id id : store.textChannels(guild))
                consider(store.title(id), at(id), store.guilds[guild].name + (several ? " - " + owner : QString()), {}, {}, store.badge(id), store.channels[id].last, store.unread(id));
        if (!wanted.isEmpty() && client->known) {
            consider("Discord Friends", Accounts::full(client, "friends"), owner, {}, "book", 0, 0, false);
            consider("Mentions", Accounts::full(client, "mentions"), owner, {}, "at", 0, 0, false);
        }
    }
    if (!wanted.isEmpty()) {
        consider("Notifications", "notifications", {}, {}, "bell", 0, 0, false);
        consider("Accounts", "accounts", {}, {}, "user", 0, 0, false);
    }
    std::stable_sort(found.begin(), found.end(), [](const Found &a, const Found &b) { return std::pair(a.score, a.last) > std::pair(b.score, b.last); });
    list->clear();
    for (const auto &entry : found.mid(0, 60)) {
        auto *item = new QListWidgetItem(entry.name, list);
        item->setData(Qt::UserRole, entry.place);
        item->setData(Qt::UserRole + 1, entry.image);
        item->setData(Qt::UserRole + 2, entry.symbol);
        item->setData(Qt::UserRole + 3, entry.side);
        item->setData(Qt::UserRole + 4, entry.badge);
    }
    list->setCurrentRow(0);
}

bool JumpBox::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        const int row = list->currentRow();
        switch (key->key()) {
        case Qt::Key_Down: list->setCurrentRow(qMin(row + 1, list->count() - 1)); return true;
        case Qt::Key_Up: list->setCurrentRow(qMax(row - 1, 0)); return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            if (auto *item = list->currentItem()) {
                const auto place = item->data(Qt::UserRole).toString();
                const bool fresh = key->modifiers() & Qt::ControlModifier;
                close();
                emit chosen(place, fresh);
            }
            return true;
        default: break;
        }
    }
    return QFrame::eventFilter(watched, event);
}
