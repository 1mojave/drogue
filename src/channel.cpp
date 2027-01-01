#include "channel.h"

#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QLineEdit>
#include <QLocale>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>
#include <QHelpEvent>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>

#include "emoji.h"
#include "media.h"
#include "picker.h"
#include "theme.h"

constexpr int Longest = 2000;
constexpr qint64 HeaviestUpload = 500ll << 20;

QHash<QString, QString> ChannelPage::drafts;

InputBox::InputBox(Client &client, Id channel, QWidget *parent) : QTextEdit(parent), client(client), channel(channel)
{
    setFrameShape(QFrame::NoFrame);
    setAcceptRichText(false);
    setFont(Prefs::get().chat());
    document()->setDocumentMargin(3);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    popup = new QListWidget(parent);
    popup->setFocusPolicy(Qt::NoFocus);
    popup->setIconSize(QSize(16, 16));
    popup->hide();
    connect(popup, &QListWidget::itemClicked, this, &InputBox::accept);
    connect(this, &QTextEdit::textChanged, this, [this] {
        fit();
        suggest();
        if (!toPlainText().isEmpty())
            emit typing();
    });
    connect(document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged, this, &InputBox::fit);
    fit();
}

void InputBox::fit()
{
    const int wanted = qBound(24, int(document()->size().height()), 220);
    setVerticalScrollBarPolicy(document()->size().height() > 220 ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff);
    if (height() != wanted)
        setFixedHeight(wanted);
}

QString InputBox::message() const
{
    return toPlainText();
}

void InputBox::setMessage(const QString &text)
{
    setPlainText(text);
    moveCursor(QTextCursor::End);
}

QString InputBox::outgoing(const Client &client, Id channel, const QString &text)
{
    static const QRegularExpression names(":(\\w{2,}):(?!\\d)");
    const auto &store = client.store;
    const Id home = store.channels.value(channel).guild;
    QString out;
    qsizetype from = 0;
    for (auto it = names.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        if (m.capturedStart() > 0 && (text[m.capturedStart() - 1] == '<' || text[m.capturedStart() - 1] == 'a'))
            continue;
        QString swap;
        auto guilds = store.orderedGuilds();
        if (guilds.removeAll(home))
            guilds.prepend(home);
        for (Id id : guilds) {
            for (const auto &emoji : store.guilds[id].emojis)
                if (emoji.name == m.captured(1)) {
                    swap = QString("<%1:%2:%3>").arg(emoji.animated ? "a" : "", emoji.name).arg(emoji.id);
                    break;
                }
            if (!swap.isEmpty())
                break;
        }
        if (swap.isEmpty())
            if (const auto *glyph = EmojiSet::named(m.captured(1)))
                swap = glyph->text;
        if (swap.isEmpty())
            continue;
        out += text.mid(from, m.capturedStart() - from) + swap;
        from = m.capturedEnd();
    }
    out += text.mid(from);
    static const QRegularExpression people("(?<![\\w<])@([^\\s@#<>]{2,32})(#\\d{4})?");
    QString named;
    from = 0;
    for (auto it = people.globalMatch(out); it.hasNext();) {
        const auto m = it.next();
        const auto wanted = m.captured(1);
        if (wanted == "everyone" || wanted == "here")
            continue;
        Id found = 0;
        const auto place = store.channels.value(channel);
        for (const auto &user : store.users) {
            if (user.username.compare(wanted, Qt::CaseInsensitive))
                continue;
            const bool present = home ? store.members.contains({home, user.id}) : place.recipients.contains(user.id) || user.id == store.me.id;
            if (present) {
                found = user.id;
                break;
            }
        }
        if (!found)
            continue;
        named += out.mid(from, m.capturedStart() - from) + QString("<@%1>").arg(found);
        from = m.capturedEnd();
    }
    out = named + out.mid(from);
    static const QRegularExpression places("(?<![\\w<&])#([\\w-]{1,100})");
    QString linked;
    from = 0;
    for (auto it = places.globalMatch(out); home && it.hasNext();) {
        const auto m = it.next();
        for (Id id : store.textChannels(home))
            if (store.channels[id].name == m.captured(1)) {
                linked += out.mid(from, m.capturedStart() - from) + QString("<#%1>").arg(id);
                from = m.capturedEnd();
                break;
            }
    }
    return linked + out.mid(from);
}

void InputBox::insertEmoji(const Emoji &emoji)
{
    insertPlainText(emoji.id ? ":" + emoji.name + ": " : emoji.name);
    setFocus();
}

void InputBox::suggest()
{
    const auto cursor = textCursor();
    const auto before = toPlainText().left(cursor.position());
    static const QRegularExpression pattern("(?:^|\\s)([@#:])([^\\s@#:]{1,32})$");
    const auto m = pattern.match(before);
    popup->clear();
    if (!m.hasMatch() || !hasFocus()) {
        popup->hide();
        return;
    }
    wordStart = int(m.capturedStart(1));
    const auto word = m.captured(2);
    const auto &store = client.store;
    const Id guild = store.channels.value(channel).guild;
    const auto add = [&](const QString &label, const QString &insert, const QIcon &picture = {}) {
        auto *item = new QListWidgetItem(picture, label, popup);
        item->setData(Qt::UserRole, insert);
    };
    if (m.captured(1) == "@") {
        QList<std::pair<int, Id>> found;
        const auto consider = [&](Id id) {
            const auto user = store.users.value(id);
            const auto shown = store.name(guild, id);
            if (shown.startsWith(word, Qt::CaseInsensitive) || user.username.startsWith(word, Qt::CaseInsensitive))
                found << std::pair(0, id);
            else if (shown.contains(word, Qt::CaseInsensitive))
                found << std::pair(1, id);
        };
        if (guild) {
            for (auto member = store.members.begin(); member != store.members.end(); ++member)
                if (member.key().first == guild)
                    consider(member.key().second);
        } else {
            for (Id id : store.channels.value(channel).recipients)
                consider(id);
        }
        std::sort(found.begin(), found.end());
        for (const auto &entry : found.mid(0, 8)) {
            const auto user = store.users.value(entry.second);
            add(store.name(guild, entry.second) + "  " + user.tag(), "@" + user.username + " ");
        }
    } else if (m.captured(1) == "#" && guild) {
        for (Id id : store.textChannels(guild))
            if (store.channels[id].name.contains(word, Qt::CaseInsensitive) && popup->count() < 8)
                add(store.title(id), store.title(id) + " ");
    } else if (m.captured(1) == ":" && word.size() > 1) {
        for (Id id : store.orderedGuilds())
            for (const auto &emoji : store.guilds[id].emojis)
                if (emoji.name.contains(word, Qt::CaseInsensitive) && popup->count() < 5)
                    add(":" + emoji.name + ":", ":" + emoji.name + ": ");
        for (const auto &glyph : EmojiSet::all())
            for (const auto &name : glyph.names)
                if (name.startsWith(word.toLower()) && popup->count() < 8) {
                    add(":" + name + ":", glyph.text, QIcon(EmojiSet::pixmap(glyph, 16)));
                    break;
                }
    }
    if (!popup->count()) {
        popup->hide();
        return;
    }
    popup->setCurrentRow(0);
    const int height = popup->sizeHintForRow(0) * popup->count() + 4;
    popup->setGeometry(4, geometry().top() - height - 2, 300, height);
    popup->show();
    popup->raise();
}

void InputBox::accept()
{
    const auto *item = popup->currentItem();
    if (!item)
        return;
    const auto text = item->data(Qt::UserRole).toString();
    popup->hide();
    auto cursor = textCursor();
    const int end = cursor.position();
    cursor.setPosition(wordStart);
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    cursor.insertText(text);
    setTextCursor(cursor);
    popup->hide();
}

void InputBox::keyPressEvent(QKeyEvent *event)
{
    if (popup->isVisible()) {
        switch (event->key()) {
        case Qt::Key_Down: popup->setCurrentRow((popup->currentRow() + 1) % popup->count()); return;
        case Qt::Key_Up: popup->setCurrentRow((popup->currentRow() + popup->count() - 1) % popup->count()); return;
        case Qt::Key_Tab:
        case Qt::Key_Return:
        case Qt::Key_Enter: accept(); return;
        case Qt::Key_Escape: popup->hide(); return;
        default: break;
        }
    }
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        const auto before = toPlainText().left(textCursor().position());
        const bool inside = Prefs::get().codeReturn && before.count("```") % 2;
        if (event->modifiers() & (Qt::ShiftModifier | Qt::AltModifier) || inside)
            insertPlainText("\n");
        else
            emit sent();
        return;
    }
    if (event->key() == Qt::Key_Escape) {
        emit escaped();
        return;
    }
    if (event->key() == Qt::Key_Up && toPlainText().isEmpty()) {
        emit editLast();
        return;
    }
    if (event->key() == Qt::Key_PageUp || event->key() == Qt::Key_PageDown) {
        emit step(event->key() == Qt::Key_PageUp ? -1 : 1);
        return;
    }
    QTextEdit::keyPressEvent(event);
}

void InputBox::focusOutEvent(QFocusEvent *event)
{
    QTextEdit::focusOutEvent(event);
    popup->hide();
}

bool InputBox::canInsertFromMimeData(const QMimeData *data) const
{
    return data->hasImage() || data->hasUrls() || QTextEdit::canInsertFromMimeData(data);
}

static QList<Upload> readFiles(const QStringList &paths, QString &problem)
{
    QList<Upload> out;
    qint64 total = 0;
    for (const auto &path : paths) {
        QFile file(path);
        total += file.size();
        if (total > HeaviestUpload) {
            problem = "These files are larger than 500 MB together, which is more than Discord accepts.";
            return {};
        }
        if (QFileInfo(path).isFile() && file.open(QIODevice::ReadOnly))
            out << Upload{QFileInfo(path).fileName(), file.readAll()};
        else
            problem = "Couldn't read " + QFileInfo(path).fileName();
    }
    return out;
}

void InputBox::insertFromMimeData(const QMimeData *data)
{
    QStringList paths;
    for (const auto &url : data->urls())
        if (url.isLocalFile())
            paths << url.toLocalFile();
    if (!paths.isEmpty()) {
        QString problem;
        const auto files = readFiles(paths, problem);
        if (!problem.isEmpty())
            emit client.notice(problem);
        if (!files.isEmpty())
            emit dropped(files);
    } else if (data->hasImage() && !data->hasText()) {
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        qvariant_cast<QImage>(data->imageData()).save(&buffer, "PNG");
        emit dropped({{"image.png", bytes}});
    } else {
        insertPlainText(data->text());
    }
}

UsersList::UsersList(Desk &desk, Id channel, QWidget *parent) : QAbstractScrollArea(parent), desk(desk), channel(channel)
{
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setViewportMargins(0, 26, 0, 0);
    setFocusPolicy(Qt::NoFocus);
    options = new QToolButton(this);
    options->setIcon(icon("image"));
    options->setIconSize(QSize(16, 16));
    options->setFixedSize(25, 25);
    options->setPopupMode(QToolButton::InstantPopup);
    options->setFocusPolicy(Qt::NoFocus);
    auto *menu = new QMenu(options);
    auto *pictures = menu->addAction("Show Avatars");
    pictures->setCheckable(true);
    pictures->setChecked(Prefs::get().userAvatars);
    connect(pictures, &QAction::toggled, this, [this](bool on) {
        Prefs::get().userAvatars = on;
        Prefs::get().later();
        viewport()->update();
    });
    options->setMenu(menu);
    rebuild();
}

void UsersList::rebuild()
{
    const auto &store = desk.client.store;
    const auto place = store.channels.value(channel);
    people.clear();
    if (place.guild) {
        for (const auto &row : store.rows.value(place.guild))
            if (row.user)
                people << row.user;
    } else {
        people = place.recipients;
        if (!people.contains(store.me.id))
            people.prepend(store.me.id);
    }
    if (Prefs::get().usersFit) {
        const QFontMetrics metrics(Prefs::get().side());
        int most = 0;
        for (const Id id : std::as_const(people)) {
            const auto tag = Prefs::get().serverTags ? store.users.value(id).guildTag : QString();
            most = qMax(most, metrics.horizontalAdvance(label(id)) + (tag.isEmpty() ? 0 : metrics.horizontalAdvance(tag) + 26));
        }
        emit wanted(most + 46 + verticalScrollBar()->sizeHint().width());
    }
    verticalScrollBar()->setSingleStep(20);
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, qMax(0, int(people.size()) * 20 + 4 - viewport()->height()));
    viewport()->update();
}

QString UsersList::label(Id user) const
{
    const auto &store = desk.client.store;
    const auto name = store.name(store.channels.value(channel).guild, user);
    return Prefs::get().tags ? name + " " + store.users.value(user).tag() : name;
}

bool UsersList::viewportEvent(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        const auto *help = static_cast<QHelpEvent *>(event);
        const auto &store = desk.client.store;
        if (const Id id = at(help->pos())) {
            auto tip = label(id) + "\n" + store.users.value(id).tag();
            if (Prefs::get().customStatus && store.notes.contains(id))
                tip += "\n" + store.notes.value(id);
            QToolTip::showText(help->globalPos(), tip.toHtmlEscaped().replace('\n', "<br>"), viewport());
        } else {
            QToolTip::hideText();
        }
        return true;
    }
    return QAbstractScrollArea::viewportEvent(event);
}

void UsersList::resizeEvent(QResizeEvent *)
{
    options->move(width() - 25, 0);
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, qMax(0, int(people.size()) * 20 + 4 - viewport()->height()));
}

void UsersList::scrollContentsBy(int, int)
{
    desk.client.watch(channel, (verticalScrollBar()->value() + viewport()->height()) / 20 + 20);
    viewport()->update();
}

Id UsersList::at(const QPoint &point) const
{
    return people.value((point.y() + verticalScrollBar()->value()) / 20);
}

void UsersList::paintEvent(QPaintEvent *)
{
    QPainter painter(viewport());
    const auto &l = look();
    const auto &store = desk.client.store;
    const Id guild = store.channels.value(channel).guild;
    painter.fillRect(viewport()->rect(), l.base);
    painter.setFont(Prefs::get().side());
    painter.setRenderHint(QPainter::Antialiasing);
    const int scroll = verticalScrollBar()->value();
    const bool pictures = Prefs::get().userAvatars;
    for (int n = scroll / 20; n < people.size() && n * 20 - scroll < viewport()->height(); ++n) {
        const Id id = people[n];
        const QRect box(0, n * 20 - scroll, viewport()->width(), 20);
        const int color = store.color(guild, id);
        const bool on = id == picked;
        if (on)
            painter.fillRect(box, l.highlight);
        if (color)
            painter.fillRect(QRect(1, box.top(), 2, 20), readable(color));
        const auto person = store.users.value(id);
        int x = 5;
        if (pictures) {
            drawPerson(painter, QRectF(x, box.top() + 2, 16, 16), person, on ? l.highlighted : l.text, viewport(), SLOT(update()));
            x += 21;
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(statusColor(store.status(id)));
        painter.drawEllipse(QPointF(x + 4, box.top() + 10), 3, 3);
        x += 11;
        const auto name = label(id);
        const double tag = tagWidth(painter, person), room = qMax(20.0, box.width() - x - 4 - (tag ? tag + 5 : 0));
        const double used = qMin(room, double(painter.fontMetrics().horizontalAdvance(name) + 1));
        drawName(painter, QRectF(x, box.top(), used, 20), name, on || color ? User() : person, on ? l.highlighted : color ? readable(color) : l.text);
        double next = x + used + 5;
        drawTag(painter, next, box.top() + 10, person, viewport(), SLOT(update()));
        next += tag ? tag + 5 : 0;
        if (const auto said = store.notes.value(id); Prefs::get().customStatus && !said.isEmpty() && box.width() - next > 40) {
            painter.setPen(on ? l.highlighted : l.dim);
            painter.drawText(QRectF(next, box.top(), box.width() - next - 4, 20), Qt::AlignVCenter, painter.fontMetrics().elidedText(said, Qt::ElideRight, int(box.width() - next - 4)));
        }
    }
}

void UsersList::mousePressEvent(QMouseEvent *event)
{
    picked = at(event->pos());
    viewport()->update();
}

void UsersList::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (const Id id = at(event->pos()); id && id != desk.client.store.me.id)
        desk.client.openDirect(id, [this](Id place) { emit desk.openWanted(QString("channel:%1").arg(place), false); });
}

void UsersList::contextMenuEvent(QContextMenuEvent *event)
{
    if (const Id id = at(viewport()->mapFromGlobal(event->globalPos())))
        desk.userMenu(id, desk.client.store.channels.value(channel).guild, channel, event->globalPos());
}

class Line : public QWidget {
public:
    Line() { setFixedHeight(1); }

protected:
    void paintEvent(QPaintEvent *) override { QPainter(this).fillRect(rect(), look().edge); }
};

ChannelPage::ChannelPage(Desk &desk, Id channel) : Page(desk, QString("channel:%1").arg(channel)), channel(channel)
{
    auto *left = new QWidget;
    auto *column = new QVBoxLayout(left);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    view = new ChatView(client);
    column->addWidget(view, 1);
    column->addWidget(new Line);
    note = new QWidget;
    note->setBackgroundRole(QPalette::AlternateBase);
    note->setAutoFillBackground(true);
    auto *row = new QHBoxLayout(note);
    row->setContentsMargins(6, 1, 2, 1);
    noteText = new QLabel;
    noteText->setTextFormat(Qt::PlainText);
    noteText->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    row->addWidget(noteText, 1);
    auto *close = new QToolButton;
    close->setIcon(icon("times"));
    close->setAutoRaise(true);
    close->setFixedSize(20, 20);
    connect(close, &QToolButton::clicked, this, &ChannelPage::cancel);
    row->addWidget(close);
    note->hide();
    column->addWidget(note);
    input = new InputBox(client, channel, left);
    column->addWidget(input);
    setFocusProxy(input);

    split = new QSplitter;
    split->setHandleWidth(1);
    split->setChildrenCollapsible(false);
    split->addWidget(left);
    users = new UsersList(desk, channel, split);
    split->addWidget(users);
    split->setStretchFactor(0, 1);
    users->setMinimumWidth(90);
    users->setVisible(Prefs::get().users && !client.store.channels.value(channel).isDm());
    auto *whole = new QHBoxLayout(this);
    whole->setContentsMargins(0, 0, 0, 0);
    whole->addWidget(split);
    QTimer::singleShot(0, this, [this] { split->setSizes({split->width() - Prefs::get().usersWidth - 1, Prefs::get().usersWidth}); });
    connect(split, &QSplitter::splitterMoved, this, [this] {
        Prefs::get().usersWidth = split->sizes().value(1);
        Prefs::get().usersFit = false;
        Prefs::get().later();
    });
    connect(users, &UsersList::wanted, this, [this](int width) {
        width = qMin(width, 280);
        if (width <= Prefs::get().usersWidth)
            return;
        Prefs::get().usersWidth = width;
        Prefs::get().later();
        if (split->width() > width + 200)
            split->setSizes({split->width() - width - 1, width});
    });

    connect(input, &InputBox::sent, this, &ChannelPage::send);
    connect(input, &InputBox::escaped, this, [this] {
        if (note->isVisible()) {
            cancel();
        } else {
            view->toBottom();
            client.read(this->channel);
        }
    });
    connect(input, &InputBox::editLast, this, [this] {
        const auto &messages = client.store.logs.value(this->channel).messages;
        for (auto m = messages.rbegin(); m != messages.rend(); ++m)
            if (m->author.id == client.store.me.id && m->system.isEmpty()) {
                edit(m->id);
                return;
            }
    });
    connect(input, &InputBox::dropped, this, &ChannelPage::upload);
    connect(input, &InputBox::step, this, [this](int by) { view->verticalScrollBar()->setValue(view->verticalScrollBar()->value() + by * view->viewport()->height() * 9 / 10); });
    connect(input, &InputBox::typing, this, [this] {
        if (editing || (typed.isValid() && typed.elapsed() < 8000))
            return;
        typed.start();
        client.typing(this->channel);
    });
    connect(view, &ChatView::typed, this, [this](QKeyEvent *event) {
        if (event->text().isEmpty() || event->modifiers() & (Qt::ControlModifier | Qt::AltModifier))
            return;
        input->setFocus();
        QCoreApplication::sendEvent(input, event);
    });
    connect(view, &ChatView::wantsOlder, this, [this] {
        const auto &log = client.store.logs.value(this->channel);
        if (log.loaded && !log.loading && !log.complete && !log.messages.isEmpty())
            client.history(this->channel, log.messages.first().id);
    });
    connect(view, &ChatView::reachedBottom, this, [this] {
        if (reading())
            client.read(this->channel);
    });
    connect(view, &ChatView::openWanted, this, &ChannelPage::jump);
    connect(view, &ChatView::channelWanted, this, [this](Id id) { emit this->desk.openWanted(QString("channel:%1").arg(id), false); });
    connect(view, &ChatView::userMenuWanted, this, [this](Id user, const QPoint &at) { this->desk.userMenu(user, client.store.channels.value(this->channel).guild, this->channel, at); });
    connect(view, &ChatView::menuWanted, this, [this](Id id, const QPoint &at, const QString &link, const Picture &picture) {
        if (const auto *m = view->message(id))
            this->desk.messageMenu(*m, link, picture, at);
    });
    connect(&desk, &Desk::replyWanted, this, [this](Id place, Id message) {
        if (place == this->channel && isVisible())
            reply(message);
    });
    connect(&desk, &Desk::editWanted, this, [this](Id place, Id message) {
        if (place == this->channel && isVisible())
            edit(message);
    });
    connect(&client, &Client::logChanged, this, [this](Id id) {
        if (id == this->channel)
            load();
    });
    connect(&client, &Client::messageAdded, this, [this](const Message &message, bool) {
        if (message.channel == this->channel)
            load();
    });
    connect(&client, &Client::typingChanged, this, [this](Id id) {
        if (id != this->channel)
            return;
        emit changed();
        QTimer::singleShot(9500, this, &Page::changed);
    });
    connect(&client, &Client::rowsChanged, this, [this](Id guild) {
        if (guild == client.store.channels.value(this->channel).guild)
            users->rebuild();
    });
    connect(&client, &Client::presenceChanged, users->viewport(), qOverload<>(&QWidget::update));
    connect(&client, &Client::listsChanged, this, [this] {
        emit changed();
        if (client.store.channels.value(this->channel).isDm())
            users->rebuild();
    });
    connect(&client, &Client::ready, this, [this] {
        if (!client.known)
            return;
        client.store.logs[this->channel].loaded = false;
        client.history(this->channel);
        users->rebuild();
        input->setEnabled(client.store.canSend(this->channel));
        if (isVisible())
            client.watch(this->channel);
    });
    connect(&Prefs::get(), &Prefs::changed, this, [this] {
        input->setFont(Prefs::get().chat());
        view->refresh();
        load();
    });

    input->setMessage(drafts.value(this->place));
    if (client.known)
        input->setEnabled(client.store.canSend(channel));
    if (client.known && !client.store.channels.contains(channel))
        view->setNote("This channel isn't available.");
    else
        view->setNote("Loading");
    if (!client.store.logs.value(channel).loaded && client.known)
        client.history(channel);
    load();
}

ChannelPage::~ChannelPage()
{
    if (!editing)
        drafts[place] = input->message();
}

QString ChannelPage::picture() const
{
    const auto place = client.store.channels.value(channel);
    return place.type == 1 && !place.recipients.isEmpty() ? client.store.users.value(place.recipients[0]).avatarUrl() : QString();
}

void ChannelPage::load()
{
    const auto &log = client.store.logs[channel];
    view->setChannel(channel);
    if (log.loaded)
        view->setNote("No messages yet");
    if (wanted && log.loaded) {
        if (log.find(wanted) >= 0) {
            view->select(std::exchange(wanted, 0));
        } else if (!log.complete && !log.loading && !log.messages.isEmpty() && log.messages.first().id > wanted && ++reach < 20) {
            client.history(channel, log.messages.first().id);
        } else if (!log.loading) {
            wanted = 0;
            emit client.notice("That message is too far back to show here.");
        }
    }
    if (log.loaded && reading())
        client.read(channel);
}

void ChannelPage::shown()
{
    client.watch(channel);
    if (reading())
        client.read(channel);
    if (view->textTool())
        view->setFocus();
    else
        input->setFocus();
}

bool ChannelPage::reading() const
{
    return isVisible() && window()->isActiveWindow() && view->atBottom();
}

QString ChannelPage::status() const
{
    if (!Prefs::get().showTyping)
        return {};
    const auto names = client.store.typingNames(channel);
    switch (names.size()) {
    case 0: return {};
    case 1: return names[0] + " is typing";
    case 2: return names[0] + " and " + names[1] + " are typing";
    case 3: return QString("%1, %2, and %3 are typing").arg(names[0], names[1], names[2]);
    default: return names.size() > 8 ? QString("Many users are typing") : QString("%1 users are typing").arg(names.size());
    }
}

void ChannelPage::jump(Id message)
{
    wanted = message;
    reach = 0;
    load();
}

void ChannelPage::showBar(const QString &text)
{
    noteText->setText(text);
    note->show();
    input->setFocus();
}

void ChannelPage::reply(Id message)
{
    const auto *m = view->message(message);
    if (!m)
        return;
    if (editing)
        cancel();
    replyTo = message;
    const Id guild = client.store.channels.value(channel).guild;
    showBar("Replying to " + client.store.name(guild, m->author.id) + "   " + plainText(client.store, guild, m->content));
}

void ChannelPage::edit(Id message)
{
    const auto *m = view->message(message);
    if (!m || m->author.id != client.store.me.id)
        return;
    if (!editing)
        drafts[place] = input->message();
    editing = message;
    replyTo = 0;
    input->setMessage(m->content);
    view->select(message);
    showBar("Editing your message");
}

void ChannelPage::cancel()
{
    note->hide();
    replyTo = 0;
    if (std::exchange(editing, 0))
        input->setMessage(drafts.take(place));
    input->setFocus();
}

void ChannelPage::send()
{
    const auto raw = input->message().trimmed();
    if (editing) {
        if (!raw.isEmpty() && raw.size() <= Longest) {
            client.edit(channel, editing, InputBox::outgoing(client, channel, raw));
            cancel();
        }
        return;
    }
    if (raw.isEmpty())
        return;
    const auto text = InputBox::outgoing(client, channel, raw);
    if (text.size() > Longest) {
        emit client.notice(QString("Messages are limited to %1 characters. This message is %2 characters.").arg(Longest).arg(text.size()));
        return;
    }
    const Id answering = std::exchange(replyTo, 0);
    note->hide();
    input->clear();
    typed.invalidate();
    view->toBottom();
    client.send(channel, text, answering, {}, [self = QPointer(this), raw](const QString &) {
        if (self && self->input->message().isEmpty())
            self->input->setMessage(raw);
    });
}

void ChannelPage::upload(const QList<Upload> &files)
{
    QDialog dialog(window());
    dialog.setWindowTitle("Upload");
    auto *column = new QVBoxLayout(&dialog);
    QPixmap picture;
    if (files.size() == 1 && picture.loadFromData(files[0].bytes)) {
        auto *label = new QLabel;
        label->setPixmap(picture.width() > 360 || picture.height() > 260 ? picture.scaled(360, 260, Qt::KeepAspectRatio, Qt::SmoothTransformation) : picture);
        label->setAlignment(Qt::AlignCenter);
        column->addWidget(label);
    }
    for (const auto &file : files) {
        auto *label = new QLabel(file.name + "   " + QLocale().formattedDataSize(file.bytes.size()));
        label->setTextFormat(Qt::PlainText);
        column->addWidget(label);
    }
    auto *text = new QLineEdit(input->message());
    text->setPlaceholderText("Message");
    column->addWidget(text);
    auto *spoiler = new QCheckBox("Mark as spoiler");
    column->addWidget(spoiler);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    buttons->addButton("Upload", QDialogButtonBox::AcceptRole);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    column->addWidget(buttons);
    text->setFocus();
    if (dialog.exec() != QDialog::Accepted)
        return;
    auto sending = files;
    if (spoiler->isChecked())
        for (auto &file : sending)
            file.name.prepend("SPOILER_");
    input->clear();
    const Id answering = std::exchange(replyTo, 0);
    note->hide();
    view->toBottom();
    client.send(channel, InputBox::outgoing(client, channel, text->text()), answering, sending);
}

void ChannelPage::chooseFiles()
{
    QString problem;
    const auto files = readFiles(QFileDialog::getOpenFileNames(window(), "Upload"), problem);
    if (!problem.isEmpty())
        emit client.notice(problem);
    if (!files.isEmpty())
        upload(files);
}

void ChannelPage::setTool(bool text)
{
    view->setTextTool(text);
    if (arrow)
        arrow->setChecked(!text);
    if (caret)
        caret->setChecked(text);
}

void ChannelPage::openEmoji()
{
    auto *picker = new EmojiPicker(client, client.store.channels.value(channel).guild, window());
    connect(picker, &EmojiPicker::chosen, input, &InputBox::insertEmoji);
    picker->openAt(emojiButton ? emojiButton->mapToGlobal(QPoint(-280, 26)) : mapToGlobal(QPoint(20, 20)), false);
}

void ChannelPage::openGifs()
{
    auto *picker = new GifPicker(client, window());
    connect(picker, &GifPicker::chosen, this, [this](const QString &url) {
        client.send(channel, url, std::exchange(replyTo, 0), {});
        note->hide();
        view->toBottom();
    });
    picker->openAt(gifButton ? gifButton->mapToGlobal(QPoint(-380, 26)) : mapToGlobal(QPoint(20, 20)));
}

void ChannelPage::openPins()
{
    auto *frame = new QFrame(window(), Qt::Popup);
    frame->setAttribute(Qt::WA_DeleteOnClose);
    frame->setFixedSize(460, 420);
    auto *page = new MessagesPage(desk, QString("pins:%1").arg(channel));
    auto *column = new QVBoxLayout(frame);
    column->setContentsMargins(0, 0, 0, 0);
    column->addWidget(page);
    connect(&desk, &Desk::jumpWanted, frame, &QWidget::close);
    const auto corner = pinButton ? pinButton->mapToGlobal(QPoint(-400, 26)) : mapToGlobal(QPoint(20, 20));
    frame->move(corner);
    frame->show();
}

void ChannelPage::search()
{
    bool ok = false;
    const auto words = QInputDialog::getText(window(), "Search", "Search messages in " + (client.store.channels.value(channel).guild ? client.store.guilds.value(client.store.channels.value(channel).guild).name : title()), QLineEdit::Normal, {}, &ok).trimmed();
    if (ok && !words.isEmpty())
        emit desk.openWanted(QString("search:%1:%2").arg(channel).arg(words), true);
}

Message ChannelPage::pickedMessage() const
{
    const auto *m = view->message(view->selected());
    return m ? *m : Message();
}

void ChannelPage::fillMenu(QMenu *menu)
{
    const auto place = client.store.channels.value(channel);
    const auto picked = pickedMessage();
    auto *first = menu->addAction(icon("mouse-pointer"), "Arrow Tool", this, [this] { setTool(false); });
    auto *second = menu->addAction(icon("i-cursor"), "Text Selection Tool", this, [this] { setTool(true); });
    first->setCheckable(true);
    second->setCheckable(true);
    (view->textTool() ? second : first)->setChecked(true);
    menu->addSeparator();
    menu->addAction("Channel Properties", QKeySequence("Ctrl+I"), this, [this] { desk.properties(channel); })->setEnabled(place.guild);
    menu->addAction("Invite...", this, [this] { desk.invite(channel); })->setEnabled(place.guild && client.store.can(channel, Perm::Invite));
    menu->addAction("Search...", QKeySequence("Ctrl+F"), this, &ChannelPage::search);
    menu->addAction("&Pinned Messages", this, &ChannelPage::openPins);
    menu->addAction("&Users List", QKeySequence("Ctrl+U"), this, [this] {
        users->setVisible(!users->isVisible());
        if (!client.store.channels.value(channel).isDm()) {
            Prefs::get().users = users->isVisible();
            Prefs::get().later();
        }
        if (usersButton)
            usersButton->setChecked(users->isVisible());
    });
    menu->addAction("Emoji", QKeySequence("Ctrl+Shift+E"), this, &ChannelPage::openEmoji);
    menu->addAction("GIFs", QKeySequence("Ctrl+Shift+G"), this, &ChannelPage::openGifs);
    menu->addAction("Edit Selected Message", QKeySequence("Ctrl+E"), this, [this] { edit(view->selected()); })->setEnabled(picked.id && picked.author.id == client.store.me.id);
    menu->addAction("Reply to Selected Message", QKeySequence("Ctrl+R"), this, [this] { reply(view->selected()); })->setEnabled(picked.id);
    menu->addAction("Upload File", this, &ChannelPage::chooseFiles)->setEnabled(input->isEnabled());
}

void ChannelPage::addTools(QWidget *bar)
{
    divider(bar);
    arrow = tool("mouse-pointer", "Arrow Tool", bar);
    caret = tool("i-cursor", "Text Selection Tool", bar);
    arrow->setCheckable(true);
    caret->setCheckable(true);
    setTool(view->textTool());
    connect(arrow, &QToolButton::clicked, this, [this] { setTool(false); });
    connect(caret, &QToolButton::clicked, this, [this] { setTool(true); });
    divider(bar);
    const auto place = client.store.channels.value(channel);
    auto *gear = tool("cog", "Channel Properties", bar), *plus = tool("plus", "Invite", bar);
    gear->setEnabled(place.guild);
    plus->setEnabled(place.guild && client.store.can(channel, Perm::Invite));
    connect(gear, &QToolButton::clicked, this, [this] { desk.properties(channel); });
    connect(plus, &QToolButton::clicked, this, [this] { desk.invite(channel); });
    connect(tool("search", "Search", bar), &QToolButton::clicked, this, &ChannelPage::search);
    auto *send = tool("share-square", "Upload File", bar);
    send->setEnabled(input->isEnabled());
    connect(send, &QToolButton::clicked, this, &ChannelPage::chooseFiles);
    pinButton = tool("thumbtack", "Pinned Messages", bar);
    connect(pinButton, &QToolButton::clicked, this, &ChannelPage::openPins);
    connect(tool("at", "Mentions", bar), &QToolButton::clicked, this, [this] { emit desk.openWanted("mentions", false); });
    gifButton = tool("image", "GIFs", bar);
    connect(gifButton, &QToolButton::clicked, this, &ChannelPage::openGifs);
    emojiButton = tool("coffee", "Emoji", bar);
    connect(emojiButton, &QToolButton::clicked, this, &ChannelPage::openEmoji);
    usersButton = tool("users", "Users List", bar);
    usersButton->setCheckable(true);
    usersButton->setChecked(!users->isHidden());
    connect(usersButton, &QToolButton::clicked, this, [this](bool on) {
        users->setVisible(on);
        if (!client.store.channels.value(channel).isDm()) {
            Prefs::get().users = on;
            Prefs::get().later();
        }
    });
}
