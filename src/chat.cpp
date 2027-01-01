#include "chat.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextDocumentFragment>
#include <QToolTip>
#include <QUrlQuery>

#include "emoji.h"
#include "media.h"
#include "prefs.h"
#include "theme.h"

constexpr int Strip = 14;
constexpr double WidestPicture = 400, TallestPicture = 400;

QSizeF EmojiPainter::intrinsicSize(QTextDocument *, int, const QTextFormat &format)
{
    const double size = format.property(Markup::EmojiSize).toDouble();
    return {size + 1, size};
}

void drawGlyph(QPainter &painter, const QRectF &box, const QString &key, QWidget *viewer)
{
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    if (key.startsWith('u')) {
        if (const auto *glyph = EmojiSet::find(key.mid(1)))
            painter.drawPixmap(box, EmojiSet::pixmap(*glyph, qRound(box.width())), QRectF());
    } else {
        const Emoji emoji{key.section(':', 1).toULongLong(), {}, key.startsWith('a') && Prefs::get().moveGifs};
        auto *asset = Media::get().load(emoji.url());
        QObject::connect(asset, SIGNAL(changed()), viewer, SLOT(update()), Qt::UniqueConnection);
        if (asset->state == Asset::Ready) {
            const auto size = QSizeF(asset->size()).scaled(box.size(), Qt::KeepAspectRatio);
            painter.drawPixmap(QRectF(box.center() - QPointF(size.width(), size.height()) / 2, size), asset->frame(), QRectF());
        }
    }
    painter.restore();
}

void EmojiPainter::drawObject(QPainter *painter, const QRectF &box, QTextDocument *, int, const QTextFormat &format)
{
    drawGlyph(*painter, box.adjusted(0, 0, -1, 0), format.property(Markup::EmojiKey).toString(), view);
}

Markup::Style chatStyle(const Store &store, Id guild)
{
    const auto &p = Prefs::get();
    const auto &l = look();
    Markup::Style style;
    style.font = p.chat();
    style.code = p.code();
    style.text = l.text;
    style.dim = l.dim;
    style.hidden = mix(l.base, l.text, 0.3);
    style.emoji = p.emojiSize;
    style.markdown = p.markdown;
    style.user = [&store, guild](Id id) { return store.name(guild, id); };
    style.channel = [&store](Id id) { return store.channels.contains(id) ? store.title(id) : QString("#unknown"); };
    style.role = [&store, guild](Id id) {
        for (const auto &role : store.guilds.value(guild).roles)
            if (role.id == id)
                return role.name;
        return QString("unknown role");
    };
    style.unicode = [](QStringView text) {
        int length = 0;
        return EmojiSet::match(text, length) ? length : 0;
    };
    return style;
}

QString plainText(const Store &store, Id guild, const QString &text)
{
    return Markup::flat(text, chatStyle(store, guild));
}

ChatView::ChatView(Client &client, QWidget *parent) : QAbstractScrollArea(parent), client(client), emoji(new EmojiPainter(viewport()))
{
    setFrameShape(QFrame::NoFrame);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFocusPolicy(Qt::ClickFocus);
    viewport()->setMouseTracking(true);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    glide.setInterval(16);
    connect(&glide, &QTimer::timeout, this, [this] {
        const int away = last.y() - pressed.y();
        if (qAbs(away) > 4)
            verticalScrollBar()->setValue(verticalScrollBar()->value() + int(away * 0.2 * Prefs::get().middleSpeed));
    });
}

ChatView::~ChatView() = default;

static bool same(const Message &a, const Message &b)
{
    const auto embeds = [](const Message &m) {
        QString out;
        for (const auto &e : m.embeds)
            out += e.type + e.title + e.description + e.image.url + e.thumbnail.url + e.video.url + '|';
        return out;
    };
    const auto chips = [](const Message &m) {
        QString out;
        for (const auto &r : m.reactions)
            out += QString("%1%2%3%4|").arg(r.count).arg(r.me).arg(r.emoji.id).arg(r.emoji.name);
        return out;
    };
    return a.content == b.content && a.edited == b.edited && a.pinned == b.pinned && a.attachments.size() == b.attachments.size() && embeds(a) == embeds(b) && chips(a) == chips(b);
}

bool ChatView::starts(const Message &before, const Message &now) const
{
    return before.author.id != now.author.id || before.channel != now.channel || now.isReply() || !now.system.isEmpty() || !before.system.isEmpty()
        || millisOf(now.id) - millisOf(before.id) > 7 * 60000;
}

void ChatView::setMessages(const QList<Message> &messages, bool jumps)
{
    this->jumps = jumps;
    std::unordered_map<Id, std::unique_ptr<Item>> old;
    for (auto &item : items)
        old[item->message.id] = std::move(item);
    items.clear();
    const Message *before = nullptr;
    for (const auto &message : messages) {
        if (Prefs::get().ignored.contains(message.author.id))
            continue;
        const bool head = jumps || !before || starts(*before, message);
        before = &message;
        auto found = old.find(message.id);
        std::unique_ptr<Item> item;
        if (found != old.end())
            item = std::move(found->second);
        if (!item) {
            item = std::make_unique<Item>();
            item->message = message;
        } else if (!same(item->message, message)) {
            item->message = message;
            item->laid = false;
        }
        if (item->head != head) {
            item->head = head;
            item->laid = false;
        }
        items.push_back(std::move(item));
    }
    if (picked && !message(picked))
        picked = 0;
    arrange(true);
}

void ChatView::setChannel(Id id)
{
    if (id != channel) {
        items.clear();
        picked = 0;
        from = to = {};
        sticking = true;
    }
    channel = id;
    guild = client.store.channels.value(id).guild;
    setMessages(client.store.logs.value(id).messages);
}

void ChatView::refresh()
{
    for (auto &item : items)
        item->laid = false;
    arrange(true);
}

void ChatView::setNote(const QString &text)
{
    if (note != text) {
        note = text;
        viewport()->update();
    }
}

const Message *ChatView::message(Id id) const
{
    for (const auto &item : items)
        if (item->message.id == id)
            return &item->message;
    return nullptr;
}

void ChatView::setTextTool(bool on)
{
    selecting = on;
    from = to = {};
    viewport()->setCursor(on ? Qt::IBeamCursor : Qt::ArrowCursor);
    viewport()->update();
}

bool ChatView::atBottom() const
{
    return verticalScrollBar()->value() >= verticalScrollBar()->maximum() - 4;
}

void ChatView::toBottom()
{
    sticking = true;
    verticalScrollBar()->setValue(verticalScrollBar()->maximum());
}

void ChatView::arrange(bool keep)
{
    const int old = verticalScrollBar()->value();
    Id anchor = 0;
    double offset = 0;
    if (keep && !sticking) {
        for (const auto &item : items)
            if (item->laid && item->top + item->height > old) {
                anchor = item->message.id;
                offset = item->top - old;
                break;
            }
    }
    settling = true;
    lineHeight = QFontMetricsF(Prefs::get().chat()).height();
    for (auto &item : items)
        if (!item->laid)
            lay(*item);
    place();
    if (sticking) {
        verticalScrollBar()->setValue(verticalScrollBar()->maximum());
    } else if (anchor) {
        for (const auto &item : items)
            if (item->message.id == anchor)
                verticalScrollBar()->setValue(qRound(item->top - offset));
    }
    settling = false;
    viewport()->update();
}

void ChatView::place()
{
    double y = 0;
    for (auto &item : items) {
        item->top = y;
        y += item->height;
    }
    const int room = viewport()->height();
    const double gap = jumps ? 0 : qMax(0.0, room - y);
    if (gap > 0)
        for (auto &item : items)
            item->top += gap;
    verticalScrollBar()->setPageStep(room);
    verticalScrollBar()->setSingleStep(40);
    verticalScrollBar()->setRange(0, qMax(0, int(std::ceil(y)) - room));
}

static QString stamp(Id id)
{
    const auto at = QDateTime::fromMSecsSinceEpoch(millisOf(id));
    const QLocale locale;
    return locale.toString(at.time(), QLocale::ShortFormat) + "  " + locale.toString(at.date(), QLocale::ShortFormat);
}

static QString sizeText(qint64 bytes)
{
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

static QString shrunk(const Picture &picture, const QSizeF &box, double ratio)
{
    const QUrl url(picture.url);
    const auto host = url.host();
    const bool gif = url.path().endsWith(".gif", Qt::CaseInsensitive);
    if (gif || picture.video || !(host == "media.discordapp.net" || (host.startsWith("images-ext-") && host.endsWith(".discordapp.net"))))
        return picture.url;
    if (picture.width <= box.width() * ratio)
        return picture.url;
    auto small = url;
    QUrlQuery query(url);
    query.addQueryItem("width", QString::number(qRound(box.width() * ratio)));
    query.addQueryItem("height", QString::number(qRound(box.height() * ratio)));
    small.setQuery(query);
    return small.toString(QUrl::FullyEncoded);
}

double ChatView::layMedia(QList<Media> &list, const Picture &picture, const QString &label, double x, double y, double widest, bool hidden)
{
    QSizeF size(picture.width, picture.height);
    if (size.isEmpty())
        size = {300, 200};
    const QSizeF room(qMin(widest, WidestPicture), TallestPicture);
    if (size.width() > room.width() || size.height() > room.height())
        size.scale(room, Qt::KeepAspectRatio);
    size = QSizeF(qMax(16.0, std::round(size.width())), qMax(16.0, std::round(size.height())));
    auto shown = picture;
    shown.url = shrunk(picture, size, devicePixelRatioF());
    list << Media{QRectF(QPointF(x, y), size), shown, label, hidden};
    return y + size.height();
}

static std::unique_ptr<QTextDocument> document(EmojiPainter *emoji)
{
    auto doc = std::make_unique<QTextDocument>();
    doc->documentLayout()->registerHandler(Markup::EmojiObject, emoji);
    return doc;
}

void ChatView::lay(Item &item)
{
    const auto &p = Prefs::get();
    const auto &m = item.message;
    const Id home = guild ? guild : client.store.channels.value(m.channel).guild;
    auto style = chatStyle(client.store, home);
    style.shown = item.shown;
    const double left = p.avatars ? 9 + p.avatarSize : 6, right = viewport()->width() - Strip - 4, room = qMax(60.0, right - left);
    item.media.clear();
    item.cards.clear();
    item.chips.clear();
    item.text.reset();
    item.reply = item.avatar = item.name = item.go = {};
    double y = 0;
    if (jumps) {
        const auto place = client.store.channels.value(m.channel);
        item.place = (place.guild ? client.store.guilds.value(place.guild).name + " - " : QString()) + client.store.title(m.channel);
        item.go = QRectF(viewport()->width() - 52, 3, 32, 24);
        y = 29;
    }
    if (item.head) {
        y += 4 + p.spacing;
        item.author = client.store.users.contains(m.author.id) ? client.store.name(home, m.author.id) : m.author.display();
        if (p.avatars)
            item.avatar = QRectF(3, y, p.avatarSize, p.avatarSize);
        auto bold = style.font;
        bold.setBold(true);
        item.name = QRectF(left, y, QFontMetricsF(bold).horizontalAdvance(item.author), lineHeight);
        y += lineHeight;
    } else {
        y += 1 + p.spacing;
    }
    if (m.isReply()) {
        item.replyName = m.replyAuthor.id ? client.store.name(home, m.replyAuthor.id) : QString();
        item.replyLine = Markup::flat(m.replyText, style);
        item.reply = QRectF(left, y, room, lineHeight);
        y += lineHeight;
    }
    QString body = m.content;
    if (!m.system.isEmpty())
        body = (m.type == 7 || m.content.isEmpty()) ? m.system : m.system + " " + m.content;
    if (!body.isEmpty()) {
        item.text = document(emoji);
        Markup::build(*item.text, body, style);
        QTextCursor end(item.text.get());
        if (!m.system.isEmpty()) {
            QTextCharFormat quiet;
            quiet.setForeground(look().dim);
            quiet.setFontItalic(true);
            end.select(QTextCursor::Document);
            end.mergeCharFormat(quiet);
        }
        if (m.edited) {
            end.movePosition(QTextCursor::End);
            QTextCharFormat quiet;
            quiet.setForeground(look().faint);
            quiet.setFontPointSize(style.font.pointSizeF() * 0.85);
            end.insertText("  (edited)", quiet);
        }
        item.text->setTextWidth(room);
        item.textAt = {left, y};
        y += item.text->size().height();
    }
    for (const auto &sticker : m.stickers)
        y = layMedia(item.media, {QString("https://media.discordapp.net/stickers/%1.%2?size=160").arg(sticker.id).arg(sticker.animated ? "png" : "json"), {}, 128, 128}, sticker.name, left, y + 2, room, false);
    for (const auto &file : m.attachments) {
        if (p.images && !p.lowData && file.isImage()) {
            y = layMedia(item.media, {file.proxy.isEmpty() ? file.url : file.proxy, file.url, file.width, file.height}, file.name, left, y, room, file.spoiler() && !item.opened) + 2;
        } else if (p.images && !p.lowData && file.isVideo()) {
            auto poster = QUrl(file.proxy.isEmpty() ? file.url : file.proxy);
            QUrlQuery query(poster);
            query.addQueryItem("format", "webp");
            poster.setQuery(query);
            y = layMedia(item.media, {poster.toString(QUrl::FullyEncoded), file.url, file.width, file.height}, "video", left, y, room, file.spoiler() && !item.opened) + 2;
        } else {
            Card card;
            card.text = document(emoji);
            QTextCursor at(card.text.get());
            card.text->setDocumentMargin(0);
            card.text->setDefaultFont(style.font);
            QTextCharFormat link, quiet;
            link.setForeground(look().text);
            link.setAnchor(true);
            link.setAnchorHref(file.url);
            link.setFontUnderline(true);
            quiet.setForeground(look().dim);
            at.insertText(file.name, link);
            at.insertText("  " + sizeText(file.size), quiet);
            const double width = qMin(room - 5, card.text->idealWidth() + 11);
            card.text->setTextWidth(width - 10);
            card.at = {left + 10, y + 8};
            card.box = QRectF(left + 5, y + 3, width, card.text->size().height() + 10);
            y = card.box.bottom() + 3;
            item.cards.push_back(std::move(card));
        }
    }
    for (const auto &e : m.embeds) {
        if (!p.previews)
            break;
        const bool pictures = p.images && !p.lowData;
        if (e.type == "gifv" && !e.video.url.isEmpty() && pictures) {
            auto clip = e.video;
            clip.link = e.url;
            y = layMedia(item.media, clip, e.title, left, y + 2, room, false) + 2;
            continue;
        }
        if (e.type == "image" && pictures) {
            auto shown = e.thumbnail.url.isEmpty() ? e.image : e.thumbnail;
            shown.link = e.url;
            y = layMedia(item.media, shown, e.title, left, y + 2, room, false) + 2;
            continue;
        }
        Card card;
        card.color = e.color;
        card.text = document(emoji);
        card.text->setDocumentMargin(0);
        card.text->setDefaultFont(style.font);
        QTextOption option;
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        card.text->setDefaultTextOption(option);
        QTextCursor at(card.text.get());
        bool first = true;
        const auto add = [&](const QString &text, bool strong, bool quiet, const QString &link = {}) {
            if (text.isEmpty())
                return;
            QTextDocument part;
            Markup::build(part, text, style);
            QTextCursor all(&part);
            all.select(QTextCursor::Document);
            QTextCharFormat format;
            if (strong)
                format.setFontWeight(QFont::Bold);
            if (quiet)
                format.setForeground(look().dim);
            if (!link.isEmpty()) {
                format.setAnchor(true);
                format.setAnchorHref(link);
            }
            all.mergeCharFormat(format);
            if (!first)
                at.insertBlock(QTextBlockFormat(), QTextCharFormat());
            first = false;
            at.insertFragment(QTextDocumentFragment(&part));
        };
        add(e.provider, false, true);
        add(e.author, true, false);
        add(e.title, true, false, e.url);
        add(e.description, false, false);
        for (const auto &[name, value] : e.fields) {
            add(name, true, false);
            add(value, false, false);
        }
        add(e.footer, false, true);
        const double widest = qMin(room - 10, 420.0);
        const double width = qBound(qMin(290.0, widest), card.text->idealWidth() + 11, widest);
        card.text->setTextWidth(width - 10);
        const double top = y + 5;
        double inner = top + 5;
        card.at = {left + 10, inner};
        inner += first ? lineHeight : card.text->size().height();
        if (pictures) {
            auto shown = !e.image.url.isEmpty() ? e.image : e.thumbnail;
            shown.link = e.url.isEmpty() ? shown.link : e.url;
            if (!shown.url.isEmpty()) {
                if (e.image.url.isEmpty() && e.type != "video") {
                    const double scale = qMin(1.0, 120.0 / qMax(1, qMax(shown.width, shown.height)));
                    shown.width = qRound(shown.width * scale);
                    shown.height = qRound(shown.height * scale);
                }
                inner = layMedia(card.media, shown, e.type == "video" ? "video" : QString(), left + 10, inner + 4, width - 10, false);
            }
        }
        card.box = QRectF(left + 5, top, width, inner + 5 - top);
        y = card.box.bottom() + 5;
        item.cards.push_back(std::move(card));
    }
    if (!m.reactions.isEmpty()) {
        double x = left;
        y += 2;
        auto small = style.font;
        const QFontMetricsF metrics(small);
        for (const auto &reaction : m.reactions) {
            const double width = 36 + metrics.horizontalAdvance(QString::number(reaction.count));
            if (x + width > right && x > left) {
                x = left;
                y += 23;
            }
            item.chips << Chip{QRectF(x, y, std::round(width), 20), reaction};
            x += std::round(width) + 4;
        }
        y += 22;
    }
    if (item.head && p.avatars)
        y = qMax(y, item.avatar.bottom());
    item.height = std::ceil(y + 3);
    item.laid = true;
}

int ChatView::itemAt(double y) const
{
    const auto found = std::upper_bound(items.begin(), items.end(), y, [](double y, const auto &item) { return y < item->top; });
    const int at = int(found - items.begin()) - 1;
    return at >= 0 && y < items[at]->top + items[at]->height ? at : -1;
}

void ChatView::paintDoc(QPainter &painter, QTextDocument &doc, QPointF at, int item, int part)
{
    auto *layout = doc.documentLayout();
    for (auto block = doc.begin(); block.isValid(); block = block.next()) {
        const auto box = layout->blockBoundingRect(block).translated(at);
        if (block.blockFormat().boolProperty(Markup::CodeBlock)) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(look().alternate);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.drawRoundedRect(QRectF(at.x(), box.top(), doc.textWidth(), box.height()), 3, 3);
        } else if (block.blockFormat().boolProperty(Markup::Quote)) {
            painter.fillRect(QRectF(at.x() + 1, box.top() + 1, 3, box.height() - 2), look().raised);
        }
    }
    QAbstractTextDocumentLayout::PaintContext context;
    context.palette = palette();
    context.palette.setColor(QPalette::Text, look().text);
    if (selecting && from.item >= 0 && from != to) {
        const auto [start, end] = std::minmax(from, to);
        const Spot here{item, part, 0};
        const bool inside = std::tie(here.item, here.part) >= std::tie(start.item, start.part) && std::tie(here.item, here.part) <= std::tie(end.item, end.part);
        if (inside) {
            QTextCursor cursor(&doc);
            const bool opens = start.item == item && start.part == part, closes = end.item == item && end.part == part;
            const int last = doc.characterCount() - 1;
            cursor.setPosition(opens ? qMin(start.position, last) : 0);
            cursor.setPosition(closes ? qMin(end.position, last) : last, QTextCursor::KeepAnchor);
            QAbstractTextDocumentLayout::Selection selection;
            selection.cursor = cursor;
            selection.format.setBackground(look().highlight);
            selection.format.setForeground(look().highlighted);
            context.selections << selection;
        }
    }
    painter.save();
    painter.translate(at);
    layout->draw(&painter, context);
    painter.restore();
}

void ChatView::paintMedia(QPainter &painter, const Media &media)
{
    if (media.hidden) {
        painter.fillRect(media.box, look().window);
        painter.setPen(look().text);
        painter.drawText(media.box, Qt::AlignCenter, "Spoiler");
        return;
    }
    auto *asset = ::Media::get().load(media.picture.url, media.picture.video);
    connect(asset, SIGNAL(changed()), viewport(), SLOT(update()), Qt::UniqueConnection);
    const auto picture = asset->state == Asset::Ready ? asset->frame() : QPixmap();
    if (picture.isNull()) {
        painter.fillRect(media.box, look().alternate);
        painter.setPen(look().dim);
        painter.drawText(media.box, Qt::AlignCenter | Qt::TextWordWrap, asset->state == Asset::Failed ? "Couldn't load image" : "");
    } else {
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const auto size = QSizeF(picture.size()).scaled(media.box.size(), Qt::KeepAspectRatio);
        painter.drawPixmap(QRectF(media.box.topLeft(), size), picture, QRectF());
    }
    if (media.label == "video") {
        painter.setRenderHint(QPainter::Antialiasing);
        const auto middle = media.box.center();
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0, 0, 0, 150));
        painter.drawEllipse(middle, 22, 22);
        painter.setBrush(Qt::white);
        painter.drawPolygon(QPolygonF({middle + QPointF(-6, -10), middle + QPointF(-6, 10), middle + QPointF(11, 0)}));
    }
}

void ChatView::paintItem(QPainter &painter, Item &item, int index)
{
    const auto &l = look();
    const auto &p = Prefs::get();
    const auto &m = item.message;
    const double edge = viewport()->width() - Strip, left = p.avatars ? 9 + p.avatarSize : 6;
    const Id home = guild ? guild : client.store.channels.value(m.channel).guild;
    const double top = item.avatar.isNull() ? item.name.top() : item.avatar.top();
    if (jumps) {
        painter.fillRect(QRectF(0, 0, viewport()->width(), 29), l.alternate);
        painter.setPen(l.text);
        painter.drawText(QRectF(26, 0, viewport()->width() - 80, 29), Qt::AlignVCenter, item.place);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(l.line);
        painter.setBrush(l.raised);
        painter.drawRoundedRect(item.go.adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
        painter.setPen(l.text);
        painter.drawText(item.go, Qt::AlignCenter, "Go");
        painter.setRenderHint(QPainter::Antialiasing, false);
    } else if (item.head && index > 0) {
        painter.fillRect(QRectF(0, 0, edge, 1), l.edge);
    }
    if (!jumps && client.store.mentionsMe(m) && m.author.id != client.store.me.id)
        painter.fillRect(QRectF(0, 1, 2, item.height - 1), l.highlight);
    if (item.head) {
        if (p.avatars) {
            const auto box = item.avatar.adjusted(0, 0, 0, 0);
            const auto url = m.author.avatarUrl(p.avatarSize > 32 ? 128 : 64);
            auto *asset = ::Media::get().load(url);
            if (asset->state == Asset::Ready && !p.lowData)
                drawAvatar(painter, box.adjusted(2, 2, -2, -2), url, l.text, viewport(), SLOT(update()));
            else {
                connect(asset, SIGNAL(changed()), viewport(), SLOT(update()), Qt::UniqueConnection);
                drawRing(painter, box.adjusted(3, 3, -3, -3), l.text);
            }
        }
        auto font = painter.font();
        const auto normal = font;
        font.setBold(true);
        painter.setFont(font);
        const int color = client.store.color(home, m.author.id);
        painter.setPen(color ? readable(color) : l.text);
        double x = item.name.left();
        painter.drawText(QRectF(x, top, edge - x, lineHeight), Qt::AlignVCenter, item.author);
        x += item.name.width() + 5;
        if (p.statusInChat) {
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(statusColor(client.store.status(m.author.id)));
            painter.drawEllipse(QPointF(x + 3, top + lineHeight / 2 + 1), 3, 3);
            painter.setRenderHint(QPainter::Antialiasing, false);
            x += 11;
        }
        painter.setPen(l.dim);
        if (m.author.bot) {
            painter.drawText(QRectF(x, top, 60, lineHeight), Qt::AlignVCenter, "BOT");
            x += painter.fontMetrics().horizontalAdvance("BOT") + 5;
        }
        painter.setFont(normal);
        if (p.tags)
            painter.drawText(QRectF(x, top, edge - x, lineHeight), Qt::AlignVCenter, m.author.tag());
        painter.setPen(l.faint);
        painter.drawText(QRectF(left, top, edge - 4 - left, lineHeight), Qt::AlignVCenter | Qt::AlignRight, stamp(m.id));
    }
    if (!item.reply.isNull()) {
        auto font = painter.font();
        const auto normal = font;
        font.setBold(true);
        painter.setFont(font);
        painter.setPen(l.dim);
        const auto name = item.replyName.isEmpty() ? QString(">") : "> " + item.replyName;
        painter.drawText(item.reply, Qt::AlignVCenter, name);
        const double used = painter.fontMetrics().horizontalAdvance(name) + 10;
        painter.setFont(normal);
        const auto rest = item.reply.adjusted(used, 0, 0, 0);
        painter.drawText(rest, Qt::AlignVCenter, painter.fontMetrics().elidedText(item.replyLine, Qt::ElideRight, int(rest.width())));
    }
    if (item.text)
        paintDoc(painter, *item.text, item.textAt, index, 0);
    for (const auto &media : item.media)
        paintMedia(painter, media);
    int part = 0;
    for (const auto &card : item.cards) {
        ++part;
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(l.window);
        painter.drawRoundedRect(card.box, 3, 3);
        painter.setRenderHint(QPainter::Antialiasing, false);
        paintDoc(painter, *card.text, card.at, index, part);
        for (const auto &media : card.media)
            paintMedia(painter, media);
    }
    for (const auto &chip : item.chips) {
        painter.fillRect(chip.box, l.window);
        if (chip.reaction.me) {
            painter.setPen(l.highlight);
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(chip.box.adjusted(0, 0, -1, -1));
        }
        const auto &e = chip.reaction.emoji;
        drawGlyph(painter, QRectF(chip.box.left() + 1, chip.box.top() + 1, 18, 18), e.id ? QString("%1:%2").arg(e.animated ? "a" : "").arg(e.id) : "u" + e.name, viewport());
        painter.setPen(chip.reaction.me ? l.text : l.dim);
        painter.drawText(chip.box.adjusted(22, 0, -4, 0), Qt::AlignCenter, QString::number(chip.reaction.count));
    }
    if (picked == m.id && !selecting && !jumps) {
        const double start = item.head ? item.name.bottom() : 0;
        QPen pen(l.text, 1, Qt::CustomDashLine);
        pen.setDashPattern({3, 2});
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(QRectF(left - 1, start, edge - left, item.height - start - 1));
    }
}

void ChatView::paintEvent(QPaintEvent *)
{
    QPainter painter(viewport());
    const auto &l = look();
    painter.fillRect(viewport()->rect(), l.base);
    painter.setFont(Prefs::get().chat());
    const int scroll = verticalScrollBar()->value(), bottom = scroll + viewport()->height();
    const double strip = viewport()->width() - Strip;
    if (!note.isEmpty() && items.empty()) {
        painter.setPen(l.dim);
        painter.drawText(viewport()->rect().adjusted(20, 20, -20, -20), Qt::AlignCenter | Qt::TextWordWrap, note);
    }
    for (int at = qMax(0, itemAt(scroll)); at < int(items.size()); ++at) {
        auto &item = *items[at];
        if (item.top > bottom)
            break;
        painter.save();
        painter.translate(0, std::round(item.top) - scroll);
        paintItem(painter, item, at);
        painter.restore();
    }
    painter.fillRect(QRectF(strip, 0, 1, viewport()->height()), l.edge);
    const auto *bar = verticalScrollBar();
    if (bar->maximum() > 0 && (Prefs::get().wideScrollbar || dragging || last.x() >= strip)) {
        const double whole = bar->maximum() + bar->pageStep(), height = viewport()->height();
        const double size = qMax(24.0, height * bar->pageStep() / whole), y = (height - size) * bar->value() / bar->maximum();
        painter.fillRect(QRectF(strip + 2, y + 1, Strip - 3, size - 2), Prefs::get().wideScrollbar ? l.highlight : l.raised);
    }
}

void ChatView::resizeEvent(QResizeEvent *event)
{
    if (event->size().width() != event->oldSize().width())
        for (auto &item : items)
            item->laid = false;
    arrange(true);
}

void ChatView::scrollContentsBy(int, int)
{
    viewport()->update();
    if (settling)
        return;
    sticking = atBottom();
    if (sticking)
        emit reachedBottom();
    if (verticalScrollBar()->value() < 600)
        emit wantsOlder();
}

ChatView::Hit ChatView::hit(const QPoint &at)
{
    Hit out;
    const double y = at.y() + verticalScrollBar()->value();
    out.item = itemAt(y);
    if (out.item < 0 || at.x() >= viewport()->width() - Strip + (jumps ? Strip : 0))
        return out;
    const auto &item = *items[out.item];
    const QPointF here(at.x(), y - std::round(item.top));
    const auto words = [&](QTextDocument &doc, const QPointF &origin) {
        const int position = doc.documentLayout()->hitTest(here - origin, Qt::ExactHit);
        if (position < 0)
            return;
        QTextCursor cursor(&doc);
        cursor.setPosition(qMin(position + 1, doc.characterCount() - 1));
        out.link = cursor.charFormat().anchorHref();
        out.tip = cursor.charFormat().toolTip();
    };
    if (item.avatar.contains(here) || item.name.contains(here)) {
        out.user = item.message.author.id;
        out.tip = item.message.author.tag();
        return out;
    }
    out.reply = item.reply.contains(here);
    out.go = jumps && item.go.contains(here);
    for (int n = 0; n < item.chips.size(); ++n)
        if (item.chips[n].box.contains(here)) {
            out.chip = n;
            out.tip = item.chips[n].reaction.emoji.name;
        }
    const auto pictures = [&](const QList<Media> &list, int card) {
        for (int n = 0; n < list.size(); ++n)
            if (list[n].box.contains(here)) {
                out.media = n;
                out.card = card;
                out.picture = list[n].picture;
                out.tip = list[n].label == "video" ? QString() : list[n].label;
            }
    };
    pictures(item.media, -1);
    if (out.media >= 0 || out.chip >= 0)
        return out;
    if (item.text)
        words(*item.text, item.textAt);
    for (int n = 0; n < int(item.cards.size()); ++n)
        if (item.cards[n].box.contains(here)) {
            pictures(item.cards[n].media, n);
            if (out.media < 0)
                words(*item.cards[n].text, item.cards[n].at);
        }
    return out;
}

ChatView::Spot ChatView::spot(const QPoint &at)
{
    if (items.empty())
        return {};
    const double y = at.y() + verticalScrollBar()->value();
    int index = itemAt(y);
    if (index < 0)
        index = y < items.front()->top ? 0 : int(items.size()) - 1;
    const auto &item = *items[index];
    const QPointF here(at.x(), y - std::round(item.top));
    Spot out{index, 0, 0};
    const auto locate = [&](QTextDocument &doc, const QPointF &origin, int part) {
        out.part = part;
        out.position = qMax(0, doc.documentLayout()->hitTest(here - origin, Qt::FuzzyHit));
    };
    if (item.text)
        locate(*item.text, item.textAt, 0);
    for (int n = 0; n < int(item.cards.size()); ++n)
        if (here.y() >= item.cards[n].box.top())
            locate(*item.cards[n].text, item.cards[n].at, n + 1);
    return out;
}

QString ChatView::selectedText() const
{
    if (from.item < 0 || from == to)
        return {};
    const auto [start, end] = std::minmax(from, to);
    QStringList out;
    for (int index = start.item; index <= end.item && index < int(items.size()); ++index) {
        const auto &item = *items[index];
        for (int part = 0; part <= int(item.cards.size()); ++part) {
            auto *doc = part ? item.cards[part - 1].text.get() : item.text.get();
            if (!doc || (index == start.item && part < start.part) || (index == end.item && part > end.part))
                continue;
            QTextCursor cursor(doc);
            const int last = doc->characterCount() - 1;
            cursor.setPosition(index == start.item && part == start.part ? qMin(start.position, last) : 0);
            cursor.setPosition(index == end.item && part == end.part ? qMin(end.position, last) : last, QTextCursor::KeepAnchor);
            const auto text = Markup::plain(cursor);
            if (start.item != end.item && !part && item.head)
                out << item.author + ":";
            if (!text.isEmpty())
                out << text;
        }
    }
    return out.join('\n');
}

bool ChatView::copy()
{
    auto text = selecting ? selectedText() : QString();
    if (text.isEmpty() && !selecting && picked)
        if (const auto *m = message(picked))
            text = m->content;
    if (text.isEmpty())
        return false;
    QApplication::clipboard()->setText(text);
    return true;
}

void ChatView::act(const Hit &hit, const QPoint &at)
{
    auto &item = *items[hit.item];
    if (hit.user) {
        emit userMenuWanted(hit.user, viewport()->mapToGlobal(at));
    } else if (hit.go || hit.reply) {
        emit openWanted(hit.go ? item.message.id : item.message.replyId);
    } else if (hit.chip >= 0) {
        const auto &reaction = item.chips[hit.chip].reaction;
        client.react(item.message.channel, item.message.id, reaction.emoji, !reaction.me);
    } else if (hit.media >= 0) {
        const auto &media = hit.card < 0 ? item.media[hit.media] : item.cards[hit.card].media[hit.media];
        if (media.hidden) {
            item.opened = true;
            item.laid = false;
            arrange(true);
        } else {
            const auto link = media.picture.link.isEmpty() ? media.picture.url : media.picture.link;
            if (link.startsWith("https://") || link.startsWith("http://"))
                QDesktopServices::openUrl(QUrl(link));
        }
    } else if (hit.link.startsWith("spoiler:")) {
        item.shown << hit.link.mid(8).toInt();
        item.laid = false;
        arrange(true);
    } else if (hit.link.startsWith("user:")) {
        emit userMenuWanted(hit.link.mid(5).toULongLong(), viewport()->mapToGlobal(at));
    } else if (hit.link.startsWith("channel:")) {
        emit channelWanted(hit.link.mid(8).toULongLong());
    } else if (hit.link.startsWith("https://") || hit.link.startsWith("http://")) {
        QDesktopServices::openUrl(QUrl(hit.link));
    }
}

void ChatView::mousePressEvent(QMouseEvent *event)
{
    pressed = last = event->pos();
    moved = false;
    if (event->button() == Qt::MiddleButton) {
        middle = true;
        glide.start();
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;
    if (pressed.x() >= viewport()->width() - Strip && !jumps) {
        dragging = true;
        viewport()->setCursor(Qt::SizeVerCursor);
        return;
    }
    if (selecting) {
        from = to = spot(pressed);
        viewport()->update();
        return;
    }
    const int at = itemAt(pressed.y() + verticalScrollBar()->value());
    picked = at >= 0 ? items[at]->message.id : 0;
    viewport()->update();
}

void ChatView::mouseMoveEvent(QMouseEvent *event)
{
    const auto before = last;
    last = event->pos();
    if (dragging) {
        const double by = (last.y() - before.y()) * Prefs::get().dragSpeed * (Prefs::get().invertDrag ? -1 : 1);
        verticalScrollBar()->setValue(verticalScrollBar()->value() + qRound(by));
        return;
    }
    if (event->buttons() & Qt::LeftButton && selecting) {
        moved = moved || (last - pressed).manhattanLength() > 3;
        to = spot(last);
        if (last.y() < 0 || last.y() > viewport()->height())
            verticalScrollBar()->setValue(verticalScrollBar()->value() + (last.y() < 0 ? -20 : 20));
        viewport()->update();
        return;
    }
    const int strip = viewport()->width() - Strip;
    if ((before.x() >= strip) != (last.x() >= strip))
        viewport()->update();
    const auto found = hit(last);
    const bool hand = !found.link.isEmpty() || found.user || found.chip >= 0 || found.media >= 0 || found.reply || found.go;
    viewport()->setCursor(hand ? Qt::PointingHandCursor : selecting ? Qt::IBeamCursor : Qt::ArrowCursor);
}

void ChatView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::MiddleButton) {
        middle = false;
        glide.stop();
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;
    if (dragging) {
        dragging = false;
        viewport()->setCursor(Qt::ArrowCursor);
        viewport()->update();
        return;
    }
    if (selecting && moved)
        return;
    const auto found = hit(event->pos());
    if (found.item >= 0 && (event->pos() - pressed).manhattanLength() < 6)
        act(found, event->pos());
}

void ChatView::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (!selecting || event->button() != Qt::LeftButton) {
        mousePressEvent(event);
        return;
    }
    const auto at = spot(event->pos());
    if (at.item < 0)
        return;
    const auto &item = *items[at.item];
    auto *doc = at.part ? item.cards[at.part - 1].text.get() : item.text.get();
    if (!doc)
        return;
    QTextCursor cursor(doc);
    cursor.setPosition(qMin(at.position, doc->characterCount() - 1));
    cursor.select(QTextCursor::WordUnderCursor);
    from = {at.item, at.part, cursor.selectionStart()};
    to = {at.item, at.part, cursor.selectionEnd()};
    moved = true;
    viewport()->update();
}

void ChatView::contextMenuEvent(QContextMenuEvent *event)
{
    const auto found = hit(event->pos());
    if (found.item < 0)
        return;
    const Id id = items[found.item]->message.id;
    if (!selecting)
        picked = id;
    viewport()->update();
    if (found.user)
        emit userMenuWanted(found.user, event->globalPos());
    else
        emit menuWanted(id, event->globalPos(), found.link, found.picture);
}

void ChatView::wheelEvent(QWheelEvent *event)
{
    const auto &p = Prefs::get();
    const double by = event->pixelDelta().isNull() ? event->angleDelta().y() * p.wheelSpeed * 1.5 : event->pixelDelta().y();
    verticalScrollBar()->setValue(verticalScrollBar()->value() - qRound(p.invertWheel ? -by : by));
    event->accept();
}

void ChatView::keyPressEvent(QKeyEvent *event)
{
    auto *bar = verticalScrollBar();
    if (event->matches(QKeySequence::Copy)) {
        copy();
    } else if (event->key() == Qt::Key_PageUp || event->key() == Qt::Key_PageDown) {
        bar->setValue(bar->value() + (event->key() == Qt::Key_PageUp ? -1 : 1) * bar->pageStep() * 9 / 10);
    } else if (event->key() == Qt::Key_Home) {
        bar->setValue(0);
    } else if (event->key() == Qt::Key_End) {
        toBottom();
    } else if (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) {
        step(event->key() == Qt::Key_Up ? -1 : 1);
    } else {
        emit typed(event);
    }
}

void ChatView::step(int by)
{
    if (items.empty())
        return;
    int at = by < 0 ? int(items.size()) : -1;
    for (int n = 0; n < int(items.size()); ++n)
        if (items[n]->message.id == picked)
            at = n;
    at = qBound(0, at + by, int(items.size()) - 1);
    select(items[at]->message.id);
}

void ChatView::select(Id id)
{
    picked = id;
    for (const auto &item : items)
        if (item->message.id == id) {
            auto *bar = verticalScrollBar();
            if (item->top < bar->value())
                bar->setValue(int(item->top) - 20);
            else if (item->top + item->height > bar->value() + bar->pageStep())
                bar->setValue(int(item->top + item->height) - bar->pageStep() + 20);
        }
    viewport()->update();
}

bool ChatView::viewportEvent(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        const auto *help = static_cast<QHelpEvent *>(event);
        const auto found = hit(help->pos());
        const auto tip = !found.tip.isEmpty() ? found.tip : found.link.startsWith("http") ? found.link : QString();
        if (tip.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(help->globalPos(), tip.toHtmlEscaped(), viewport());
        return true;
    }
    if (event->type() == QEvent::Leave) {
        last = {};
        viewport()->update();
    }
    return QAbstractScrollArea::viewportEvent(event);
}
