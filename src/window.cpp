#include "window.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QStandardPaths>
#include <QSaveFile>
#include <QDir>
#include <QVBoxLayout>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include "dialogs.h"
#include "media.h"
#include "picker.h"
#include "theme.h"

QList<Window *> Window::all;

TabStrip::TabStrip(QList<Tab> &tabs, QWidget *parent) : QWidget(parent), tabs(tabs)
{
    setFixedHeight(33);
    setMouseTracking(true);
}

QRect TabStrip::plus() const
{
    return {width() - 19, 1, 19, 32};
}

QRect TabStrip::box(int index) const
{
    const int room = width() - 19, count = int(tabs.size());
    const int from = room * index / count, to = room * (index + 1) / count;
    return {from, 0, to - from, 33};
}

QRect TabStrip::cross(int index) const
{
    const auto area = box(index);
    return {area.right() - 19, 8, 18, 18};
}

int TabStrip::at(const QPoint &point) const
{
    for (int n = 0; n < tabs.size(); ++n)
        if (box(n).contains(point))
            return n;
    return -1;
}

void TabStrip::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto &l = look();
    painter.fillRect(rect(), l.window);
    for (int n = 0; n < tabs.size(); ++n) {
        const auto *page = tabs[n].page;
        const auto area = box(n);
        const bool on = n == current;
        if (!on)
            painter.fillRect(area, mix(l.window, l.base, 0.45));
        painter.fillRect(QRect(area.left(), 0, area.width(), 1), l.line);
        if (on)
            painter.fillRect(QRect(area.left(), 1, area.width(), 1), mix(l.window, Qt::white, 0.035));
        if (on && Prefs::get().tabHighlight)
            painter.fillRect(QRect(area.left(), 0, area.width(), 2), l.highlight);
        if (!on)
            painter.fillRect(QRect(area.left(), area.bottom(), area.width(), 1), l.line);
        if (n)
            painter.fillRect(QRect(area.left(), 1, 1, 32), l.line);
        int x = area.left() + 11;
        const int middle = area.top() + 17;
        if (!page->picture().isEmpty() || page->ring()) {
            drawAvatar(painter, QRectF(area.left() + 4, middle - 13, 26, 26), page->picture(), l.text, this, SLOT(update()));
            x = area.left() + 45;
        } else if (!page->symbol().isEmpty()) {
            drawIcon(painter, QRectF(area.left() + 4, middle - 13, 26, 26), page->symbol(), l.text);
            x = area.left() + 45;
        }
        painter.setPen(l.text);
        const int room = area.right() - x - (Prefs::get().closeButtons ? 24 : 6) - (page->badge() ? 26 : 0);
        const auto text = painter.fontMetrics().elidedText(page->title(), Qt::ElideRight, room);
        painter.drawText(QRect(x, area.top() + 1, room, 32), Qt::AlignVCenter, text);
        if (page->badge())
            drawBadge(painter, QPointF(x + painter.fontMetrics().horizontalAdvance(text) + 15, middle), page->badge());
        if (Prefs::get().closeButtons) {
            const auto button = cross(n);
            if (button.contains(mouse))
                painter.fillRect(button, l.raised);
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(l.text, 1.6));
            const QPointF c = QRectF(button).center() + QPointF(0.5, 0);
            painter.drawLine(c + QPointF(-4, -4), c + QPointF(4, 4));
            painter.drawLine(c + QPointF(-4, 4), c + QPointF(4, -4));
            painter.restore();
        }
    }
    const auto more = plus();
    painter.fillRect(more, more.contains(mouse) ? l.raised : mix(l.window, l.base, 0.45));
    painter.fillRect(QRect(more.left(), 0, 1, 33), l.line);
    painter.fillRect(QRect(more.left(), 32, more.width(), 1), l.line);
    const auto c = more.center();
    painter.fillRect(QRect(c.x() - 4, c.y(), 10, 2), l.text);
    painter.fillRect(QRect(c.x(), c.y() - 4, 2, 10), l.text);
}

void TabStrip::mousePressEvent(QMouseEvent *event)
{
    held = -1;
    const int index = at(event->pos());
    if (event->button() != Qt::LeftButton || index < 0 || (Prefs::get().closeButtons && cross(index).contains(event->pos())))
        return;
    held = index;
    emit chosen(index);
}

void TabStrip::mouseMoveEvent(QMouseEvent *event)
{
    mouse = event->pos();
    const int index = at(mouse);
    if (held >= 0 && event->buttons() & Qt::LeftButton && index >= 0 && index != held) {
        emit moved(held, index);
        held = index;
    }
    update();
}

void TabStrip::mouseReleaseEvent(QMouseEvent *event)
{
    held = -1;
    const int index = at(event->pos());
    if (event->button() == Qt::LeftButton && plus().contains(event->pos()))
        emit added();
    else if (index >= 0 && (event->button() == Qt::MiddleButton || (event->button() == Qt::LeftButton && Prefs::get().closeButtons && cross(index).contains(event->pos()))))
        emit closed(index);
}

void TabStrip::leaveEvent(QEvent *)
{
    mouse = {-1, -1};
    update();
}

void TabStrip::contextMenuEvent(QContextMenuEvent *event)
{
    emit menuWanted(at(event->pos()), event->globalPos());
}

void TabStrip::wheelEvent(QWheelEvent *event)
{
    const int next = current + (event->angleDelta().y() < 0 ? 1 : -1);
    if (next >= 0 && next < tabs.size())
        emit chosen(next);
}

NavBar::NavBar(QWidget *parent) : QWidget(parent)
{
    setFixedHeight(30);
    setMouseTracking(true);
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 1);
    row->addStretch();
}

void NavBar::show(Page *next, bool back, bool forward)
{
    canBack = back;
    canForward = forward;
    if (page != next) {
        page = next;
        delete tools;
        tools = new QWidget;
        auto *row = new QHBoxLayout(tools);
        row->setContentsMargins(0, 0, 2, 0);
        row->setSpacing(0);
        layout()->addWidget(tools);
        next->addTools(tools);
    }
    update();
}

void NavBar::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto &l = look();
    painter.fillRect(rect(), l.window);
    painter.fillRect(QRect(0, height() - 2, width(), 1), mix(l.window, Qt::white, 0.035));
    painter.fillRect(QRect(0, height() - 1, width(), 1), l.line);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto arrow = [&](double x, double side, bool on, bool hot) {
        painter.setPen(QPen(on ? hot ? QColor(l.light ? Qt::black : Qt::white) : l.text : mix(l.text, l.window, 0.55), 2));
        painter.drawPolyline(QPolygonF({QPointF(x + side, 8.5), QPointF(x - side, 15), QPointF(x + side, 21.5)}));
    };
    arrow(13.5, 3, canBack, hover == 1);
    arrow(38.5, -3, canForward, hover == 2);
    if (!page)
        return;
    painter.setPen(l.text);
    const int room = (tools ? tools->x() : width()) - 65;
    painter.drawText(QRect(55, 0, room, 29), Qt::AlignVCenter, painter.fontMetrics().elidedText(page->topic(), Qt::ElideRight, room));
}

void NavBar::mouseMoveEvent(QMouseEvent *event)
{
    hover = event->pos().x() < 26 ? 1 : event->pos().x() < 52 ? 2 : 0;
    update();
}

void NavBar::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && event->pos().x() < 52)
        emit stepped(event->pos().x() < 26);
}

bool NavBar::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip && page)
        setToolTip(mapFromGlobal(QCursor::pos()).x() > 52 ? page->topic() : QString());
    if (event->type() == QEvent::Leave) {
        hover = 0;
        update();
    }
    return QWidget::event(event);
}

StatusBar::StatusBar(QWidget *parent) : QWidget(parent)
{
    setFixedHeight(21);
    clear.setSingleShot(true);
    connect(&clear, &QTimer::timeout, this, [this] {
        text.clear();
        update();
    });
}

void StatusBar::say(const QString &next)
{
    text = next;
    clear.start(9000);
    update();
}

void StatusBar::paintEvent(QPaintEvent *)
{
    if (!client)
        return;
    QPainter painter(this);
    const auto &l = look();
    painter.fillRect(rect(), l.window);
    painter.fillRect(QRect(0, 0, width(), 1), l.line);
    painter.fillRect(QRect(split - 1, 0, 1, height()), l.line);
    const QRect left(0, 1, split - 1, 20), right(split + 8, 1, width() - split - 16, 20);
    painter.setPen(l.text);
    if (client->known) {
        drawAvatar(painter, QRectF(2, 3, 16, 16), client->store.me.avatarUrl(), l.text, this, SLOT(update()));
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(client->state == Client::Online ? statusColor(client->store.status(client->store.me.id)) : statusColor("offline"));
        painter.drawEllipse(QPointF(29, 11.5), 3, 3);
        painter.setPen(l.text);
        const auto name = client->store.me.display() + (client->state == Client::Connecting ? " (Connecting)" : client->state == Client::Online ? "" : " (Offline)");
        painter.drawText(left.adjusted(39, 0, -4, 0), Qt::AlignVCenter, painter.fontMetrics().elidedText(name, Qt::ElideRight, left.width() - 43));
    } else {
        painter.drawText(left.adjusted(8, 0, -4, 0), Qt::AlignVCenter, client->statusText());
    }
    const auto shown = client->state == Client::Rejected    ? QString("Discord ended this session. Open Accounts in the View menu and sign in again.")
                       : client->state == Client::Unreachable ? QString("Can't reach Discord. Trying again.")
                       : text.isEmpty()                      ? typing
                                                             : text;
    painter.drawText(right, Qt::AlignVCenter, painter.fontMetrics().elidedText(shown, Qt::ElideRight, right.width()));
}

void StatusBar::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->pos().x() < split && client && client->known)
        emit clicked();
}

Window::Window(const QStringList &places, int chosen, bool first) : first(first)
{
    all << this;
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle("Drogue");
    resize(1060, 680);
    auto *whole = new QWidget;
    auto *column = new QVBoxLayout(whole);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    split = new QSplitter;
    split->setHandleWidth(1);
    split->setChildrenCollapsible(false);
    sidebar = new Sidebar;
    sidebar->setMinimumWidth(90);
    split->addWidget(sidebar);
    auto *right = new QWidget;
    auto *stackColumn = new QVBoxLayout(right);
    stackColumn->setContentsMargins(0, 0, 0, 0);
    stackColumn->setSpacing(0);
    strip = new TabStrip(tabs);
    nav = new NavBar;
    stack = new QStackedWidget;
    stackColumn->addWidget(strip);
    stackColumn->addWidget(nav);
    stackColumn->addWidget(stack, 1);
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    column->addWidget(split, 1);
    status = new StatusBar;
    column->addWidget(status);
    setCentralWidget(whole);
    split->setSizes({Prefs::get().sidebarWidth - 1, 1100});

    sidebarLater.setSingleShot(true);
    sidebarLater.setInterval(40);
    connect(&sidebarLater, &QTimer::timeout, this, [this] {
        sidebar->alerts = NotificationsPage::count();
        sidebar->rebuild();
        fit();
        strip->update();
    });
    who = Accounts::get().all.first();
    status->client = who;
    for (auto *client : std::as_const(Accounts::get().all))
        attach(client);
    connect(&Accounts::get(), &Accounts::added, this, &Window::attach);
    connect(&Accounts::get(), &Accounts::removed, this, &Window::detach);
    connect(&Accounts::get(), &Accounts::renamed, this, [this] { refresh(); });
    connect(&Prefs::get(), &Prefs::bookmarksChanged, this, [this] { sidebarLater.start(); });
    connect(&Prefs::get(), &Prefs::changed, this, &Window::applyPrefs);
    connect(status, &StatusBar::clicked, this, [this] { deskOf(who)->statusMenu(status->mapToGlobal(QPoint(0, 0))); });

    connect(split, &QSplitter::splitterMoved, this, [this] {
        Prefs::get().sidebarWidth = split->sizes().value(0) + 1;
        Prefs::get().sidebarFits = false;
        status->split = Prefs::get().sidebarWidth;
        status->update();
        Prefs::get().later();
    });
    connect(sidebar, &Sidebar::opened, this, &Window::open);
    connect(sidebar, &Sidebar::menuWanted, this, [this](Client *client, int kind, Id id, int folder, const QPoint &at) {
        auto *desk = deskOf(client ? client : who);
        switch (kind) {
        case Sidebar::Bookmarks: desk->sectionMenu(true, at); break;
        case Sidebar::Person: desk->sectionMenu(false, at); break;
        case Sidebar::FolderRow: desk->folderMenu(folder, at); break;
        case Sidebar::Directs: desk->directsMenu(at); break;
        case Sidebar::Server: desk->serverMenu(id, at); break;
        case Sidebar::Direct:
        case Sidebar::ChannelRow: desk->channelMenu(id, folder, at); break;
        default: break;
        }
    });
    connect(strip, &TabStrip::chosen, this, &Window::select);
    connect(strip, &TabStrip::closed, this, &Window::closeTab);
    connect(strip, &TabStrip::added, this, [this] { addTab(""); });
    connect(strip, &TabStrip::moved, this, [this](int from, int to) {
        tabs.move(from, to);
        strip->current = to;
        strip->update();
        remember();
    });
    connect(strip, &TabStrip::menuWanted, this, &Window::tabMenu);
    connect(nav, &NavBar::stepped, this, &Window::step);

    for (const auto &place : places) {
        Tab tab;
        tab.page = make(place);
        tabs << tab;
    }
    if (tabs.isEmpty())
        tabs << Tab{make("accounts"), {}, {}};
    qApp->installEventFilter(this);
    applyPrefs();
    select(qBound(0, chosen, int(tabs.size()) - 1));
    if (first && !Prefs::get().geometry.isEmpty())
        restoreGeometry(Prefs::get().geometry);
}

void Window::attach(Client *client)
{
    const auto later = [this] { sidebarLater.start(); };
    connect(client, &Client::listsChanged, this, later);
    connect(client, &Client::unreadChanged, this, later);
    connect(client, &Client::presenceChanged, this, later);
    connect(client, &Client::relationsChanged, this, later);
    connect(client, &Client::stateChanged, this, [this] {
        status->update();
        menus();
        sidebarLater.start();
    });
    connect(client, &Client::ready, this, [this] {
        status->update();
        nav->renew();
        refresh();
    });
    connect(client, &Client::presenceChanged, status, qOverload<>(&QWidget::update));
    connect(client, &Client::notice, status, &StatusBar::say);
    sidebarLater.start();
}

void Window::detach(Client *client)
{
    client->disconnect(this);
    client->disconnect(status);
    const auto owned = [client](const QString &place) { return Accounts::owns(client, place); };
    if (who == client)
        who = Accounts::get().all.first();
    for (int n = int(tabs.size()) - 1; n >= 0; --n) {
        tabs[n].back.removeIf(owned);
        tabs[n].forward.removeIf(owned);
        if (&tabs[n].page->client != client)
            continue;
        if (tabs[n].page->shared())
            put(tabs[n], tabs[n].page->place);
        else
            closeTab(n);
    }
    gone.removeIf(owned);
    if (auto *desk = desks.take(client))
        desk->disconnect(this);
    select(qBound(0, strip->current, int(tabs.size()) - 1));
}

Desk *Window::deskOf(Client *client)
{
    auto *&desk = desks[client];
    if (!desk) {
        desk = new Desk(*client, this);
        connect(desk, &Desk::openWanted, this, [this, client](const QString &place, bool newTab) { open(Accounts::full(client, place), newTab); });
        connect(desk, &Desk::jumpWanted, this, [this, client](Id channel, Id message) {
            open(Accounts::full(client, QString("channel:%1").arg(channel)), false);
            if (auto *target = qobject_cast<ChannelPage *>(page()))
                target->jump(message);
        });
    }
    return desk;
}

void Window::fit()
{
    if (!Prefs::get().sidebarFits || !split->width())
        return;
    const int width = qBound(181, sidebar->wanted(), qMin(340, qMax(181, split->width() * 2 / 5)));
    if (width == split->sizes().value(0))
        return;
    split->setSizes({width, split->width() - width - split->handleWidth()});
    Prefs::get().sidebarWidth = split->sizes().value(0) + 1;
    status->split = Prefs::get().sidebarWidth;
    status->update();
}

Page *Window::page() const
{
    return tabs.value(strip->current).page;
}

Page *Window::make(const QString &place)
{
    auto *made = makePage(*deskOf(&Accounts::get().at(place)), Accounts::bare(place));
    stack->addWidget(made);
    connect(made, &Page::changed, this, [this, made] {
        strip->update();
        nav->update();
        if (made == page()) {
            status->typing = made->status();
            status->update();
        }
    });
    if (auto *list = qobject_cast<NotificationsPage *>(made)) {
        connect(list, &NotificationsPage::dismissed, this, [this] { sidebarLater.start(); });
        connect(list, &NotificationsPage::chosen, this, [this](const QString &place) { open(place, false); });
    }
    return made;
}

void Window::put(Tab &tab, const QString &place)
{
    auto *old = tab.page;
    tab.page = make(place);
    stack->removeWidget(old);
    old->hide();
    old->deleteLater();
}

void Window::open(const QString &place, bool newTab)
{
    if (!page() || place == page()->place)
        return;
    if (newTab || Prefs::get().reuseTabs)
        for (int n = 0; n < tabs.size() && !newTab; ++n)
            if (tabs[n].page->place == place) {
                select(n);
                return;
            }
    if (newTab) {
        addTab(place, strip->current + 1);
        return;
    }
    auto &tab = tabs[strip->current];
    if (!tab.page->place.isEmpty())
        tab.back << tab.page->place;
    tab.forward.clear();
    put(tab, place);
    select(strip->current);
}

void Window::addTab(const QString &place, int at)
{
    const int index = at < 0 ? int(tabs.size()) : at;
    tabs.insert(index, Tab{make(place), {}, {}});
    select(index);
    if (place.isEmpty())
        jumpBox();
}

void Window::closeTab(int index)
{
    if (index < 0 || index >= tabs.size())
        return;
    auto tab = tabs.takeAt(index);
    if (!tab.page->place.isEmpty())
        gone << tab.page->place;
    if (tabs.isEmpty())
        tabs << Tab{make(tab.page->place.isEmpty() ? "accounts" : ""), {}, {}};
    stack->removeWidget(tab.page);
    tab.page->hide();
    tab.page->deleteLater();
    select(qBound(0, strip->current > index ? strip->current - 1 : strip->current, int(tabs.size()) - 1));
}

void Window::reopen()
{
    if (!gone.isEmpty())
        addTab(gone.takeLast());
}

void Window::select(int index)
{
    if (index < 0 || index >= tabs.size())
        return;
    strip->current = index;
    stack->setCurrentWidget(page());
    refresh();
    remember();
    QTimer::singleShot(0, this, [this, shown = QPointer(page())] {
        if (shown && shown == page())
            shown->shown();
    });
}

void Window::step(bool back)
{
    auto &tab = tabs[strip->current];
    auto &from = back ? tab.back : tab.forward;
    auto &to = back ? tab.forward : tab.back;
    if (from.isEmpty())
        return;
    const auto place = from.takeLast();
    to << tab.page->place;
    put(tab, place);
    select(strip->current);
}

void Window::refresh()
{
    const auto &tab = tabs[strip->current];
    if (!tab.page->shared())
        who = &tab.page->client;
    status->client = who;
    sidebar->setCurrent(tab.page->place);
    nav->show(tab.page, !tab.back.isEmpty(), !tab.forward.isEmpty());
    status->typing = tab.page->status();
    status->update();
    strip->update();
    setWindowTitle(tab.page->title() + (Accounts::get().several() && !tab.page->shared() ? " - " + Accounts::name(who) : QString()) + " - Drogue");
    if (Prefs::get().tabIcons && !tab.page->symbol().isEmpty())
        setWindowIcon(icon(tab.page->symbol()));
    else
        setWindowIcon(QIcon(":/icon.png"));
    menus();
    sidebarLater.start();
}

void Window::menus()
{
    auto *bar = menuBar();
    bar->clear();
    auto *view = bar->addMenu("&View");
    view->addAction("New Tab", QKeySequence("Ctrl+T"), this, [this] { addTab(""); });
    view->addAction("Close Tab", QKeySequence("Ctrl+W"), this, [this] { closeTab(strip->current); });
    view->addAction("Reopen Tab", QKeySequence("Ctrl+Shift+T"), this, &Window::reopen)->setEnabled(!gone.isEmpty());
    view->addAction("New Window", QKeySequence("Ctrl+N"), this, [this] { (new Window({page()->place}, 0, false))->show(); });
    view->addSeparator();
    view->addAction("Previous Tab", QKeySequence("Ctrl+Shift+Tab"), this, [this] { select((strip->current + int(tabs.size()) - 1) % int(tabs.size())); });
    view->addAction("Next Tab", QKeySequence("Ctrl+Tab"), this, [this] { select((strip->current + 1) % int(tabs.size())); });
    view->addAction("Go Back", QKeySequence("Alt+Left"), this, [this] { step(true); })->setEnabled(!tabs[strip->current].back.isEmpty());
    view->addAction("Go Forward", QKeySequence("Alt+Right"), this, [this] { step(false); })->setEnabled(!tabs[strip->current].forward.isEmpty());
    view->addAction("Go to...", QKeySequence("Ctrl+K"), this, &Window::jumpBox);
    view->addSeparator();
    view->addAction("Accounts", QKeySequence("Ctrl+Shift+Y"), this, [this] { open("accounts", false); });
    view->addAction("Notifications", QKeySequence("Ctrl+D"), this, [this] { open("notifications", false); });
    view->addAction("Bookmarks", deskOf(who), &Desk::manageBookmarks);
    view->addAction("Event Log", QKeySequence("Ctrl+L"), this, [this] { open("log", false); });
    view->addAction("Preferences...", this, [this] {
        auto *dialog = new Preferences(this);
        connect(dialog, &Preferences::testWanted, this, [this] { notify("Test Notification", "Notifications work.", "notifications"); });
        dialog->show();
    });
    view->addSeparator();
    const auto flag = [&](const QString &name, bool Prefs::*field, const QKeySequence &keys = {}) {
        auto *action = view->addAction(name);
        action->setShortcut(keys);
        action->setCheckable(true);
        action->setChecked(Prefs::get().*field);
        connect(action, &QAction::toggled, this, [field](bool on) {
            Prefs::get().*field = on;
            Prefs::get().later();
            QTimer::singleShot(0, &Prefs::get(), &Prefs::changed);
        });
    };
    flag("Show Sidebar", &Prefs::sidebar, QKeySequence("Alt+0"));
    flag("Show Status Bar", &Prefs::statusBar);
    if (page()->discord())
        deskOf(who)->fillDiscord(bar->addMenu(Accounts::name(who).replace('&', "&&")));
    if (!page()->menuName().isEmpty()) {
        auto *own = bar->addMenu(page()->menuName());
        page()->fillMenu(own);
        connect(own, &QMenu::aboutToShow, this, [this, own, shown = QPointer(page())] {
            if (!shown)
                return;
            own->clear();
            shown->fillMenu(own);
        });
    }
    auto *tools = bar->addMenu("&Tools");
    tools->addAction("Mark All As Read", this, [this] {
        for (auto *client : std::as_const(Accounts::get().all)) {
            auto every = client->store.directMessages();
            for (Id guild : client->store.orderedGuilds())
                every << client->store.textChannels(guild);
            client->readMany(every);
        }
    });
    auto *help = bar->addMenu("&Help");
    help->addAction("About Qt", qApp, &QApplication::aboutQt);
    help->addAction("About Drogue", this, [this] {
        QMessageBox::about(this, "About Drogue", "<b>Drogue " DROGUE_VERSION "</b><p>A Discord client in the style of Ripcord.</p><p>Uses Qt, the Phantom style by Andrew Richards, Font Awesome icons and Twemoji graphics.</p><p>Not affiliated with Discord or with the makers of Ripcord.</p>");
    });
#ifdef Q_OS_LINUX
    if (const auto image = qEnvironmentVariable("APPIMAGE"); !image.isEmpty())
        help->addAction("Add to Applications Menu", this, [this, image] {
            const auto share = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
            QDir().mkpath(share + "/applications");
            QDir().mkpath(share + "/icons/hicolor/256x256/apps");
            auto path = image;
            path.replace('\\', "\\\\").replace('"', "\\\"").replace('$', "\\$").replace('`', "\\`").replace('%', "%%");
            QSaveFile entry(share + "/applications/drogue.desktop");
            const auto text = "[Desktop Entry]\nType=Application\nName=Drogue\nComment=Discord client in the style of Ripcord\nExec=\"" + path + "\"\nIcon=drogue\nTerminal=false\nCategories=Network;InstantMessaging;\nStartupWMClass=drogue\n";
            const bool good = QPixmap(":/icon.png").scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(share + "/icons/hicolor/256x256/apps/drogue.png")
                && entry.open(QIODevice::WriteOnly) && entry.write(text.toUtf8()) > 0 && entry.commit();
            if (QFile old(share + "/applications/pullcord.desktop"); good && old.open(QIODevice::ReadOnly) && old.readAll().contains("Name=Pullcord")) {
                old.remove();
                QFile::remove(share + "/icons/hicolor/256x256/apps/pullcord.png");
            }
            status->say(good ? "Added to your applications menu. Restart Drogue to see its icon." : "Couldn't add Drogue to your applications menu.");
        });
#endif
    help->addSeparator();
    help->addAction("Version " DROGUE_VERSION)->setEnabled(false);
}

void Window::jumpBox()
{
    auto *box = new JumpBox(this);
    connect(box, &JumpBox::chosen, this, &Window::open);
    const auto corner = stack->mapToGlobal(QPoint(0, stack->height() - box->height()));
    box->move(corner);
    box->show();
}

void Window::tabMenu(int index, const QPoint &at)
{
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction("New Tab", this, [this] { addTab(""); });
    const auto place = tabs.value(index).page ? tabs[index].page->place : QString();
    menu->addAction("Duplicate Tab", this, [this, index, place] { addTab(place, index + 1); })->setEnabled(index >= 0);
    menu->addAction("Move to New Window", this, [this, index, place] {
        (new Window({place}, 0, false))->show();
        closeTab(index);
    })->setEnabled(index >= 0 && tabs.size() > 1);
    menu->addSeparator();
    menu->addAction("Close Tab", this, [this, index] { closeTab(index); })->setEnabled(index >= 0);
    menu->addAction("Close Other Tabs", this, [this, index] {
        for (int n = int(tabs.size()) - 1; n >= 0; --n)
            if (n != index)
                closeTab(n);
    })->setEnabled(index >= 0 && tabs.size() > 1);
    auto *again = menu->addAction("Reopen Tab", this, &Window::reopen);
    again->setShortcut(QKeySequence("Ctrl+Shift+T"));
    again->setEnabled(!gone.isEmpty());
    menu->popup(at);
}

void Window::applyPrefs()
{
    const auto &p = Prefs::get();
    sidebar->setVisible(p.sidebar);
    status->setVisible(p.statusBar);
    status->split = p.sidebar ? p.sidebarWidth : 181;
    sidebarLater.start();
    strip->update();
    nav->update();
    update();
    if (page())
        refresh();
}

QStringList Window::places() const
{
    QStringList out;
    for (const auto &tab : tabs)
        out << tab.page->place;
    return out;
}

void Window::remember()
{
    if (!first)
        return;
    auto &p = Prefs::get();
    p.tabs = places();
    p.tab = strip->current;
    p.later();
}

bool Window::showing(const Client *client, Id channel) const
{
    const auto *shown = qobject_cast<ChannelPage *>(page());
    return shown && &shown->client == client && shown->channel == channel && shown->reading();
}

void Window::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::ActivationChange && isActiveWindow())
        if (auto *shown = qobject_cast<ChannelPage *>(page()); shown && shown->reading())
            shown->client.read(shown->channel);
}

void Window::mouseReleaseEvent(QMouseEvent *event)
{
    QMainWindow::mouseReleaseEvent(event);
}

bool Window::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonRelease) {
        const auto button = static_cast<QMouseEvent *>(event)->button();
        const auto *widget = qobject_cast<QWidget *>(watched);
        if (widget && widget->window() == this && (button == Qt::BackButton || button == Qt::ForwardButton)) {
            step(button == Qt::BackButton);
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void Window::closeEvent(QCloseEvent *event)
{
    auto &p = Prefs::get();
    if (first) {
        p.geometry = saveGeometry();
        remember();
        p.save();
    }
    if (first && p.tray && p.stayInTray && QSystemTrayIcon::isSystemTrayAvailable() && !qApp->property("quitting").toBool()) {
        hide();
        event->ignore();
        return;
    }
    all.removeAll(this);
    QMainWindow::closeEvent(event);
    if (first)
        for (auto *other : QList(all))
            other->close();
}

void Window::notify(const QString &title, const QString &text, const QString &place)
{
    if (auto *alerts = qApp->findChild<Alerts *>())
        alerts->show(title, text, place);
}

qint64 idleMillis()
{
#ifdef Q_OS_WIN
    LASTINPUTINFO info{sizeof(info), 0};
    return GetLastInputInfo(&info) ? qint64(GetTickCount() - info.dwTime) : 0;
#else
    return -1;
#endif
}

Alerts::Alerts() : QObject(qApp)
{
    for (auto *client : std::as_const(Accounts::get().all))
        attach(client);
    connect(&Accounts::get(), &Accounts::added, this, &Alerts::attach);
    connect(&Accounts::get(), &Accounts::removed, this, [this](Client *client) {
        client->disconnect(this);
        NotificationsPage::entries.removeIf([](const NotificationsPage::Entry &entry) { return !Accounts::get().of(entry.place); });
    });
    connect(&Prefs::get(), &Prefs::changed, this, &Alerts::setup);
    still.start();
    watch.setInterval(5000);
    connect(&watch, &QTimer::timeout, this, &Alerts::active);
    watch.start();
    setup();
}

void Alerts::attach(Client *client)
{
    connect(client, &Client::messageAdded, this, [this, client](const Message &message, bool loud) {
        const auto &p = Prefs::get();
        const auto &store = client->store;
        if (!loud || p.ignored.contains(message.author.id) || store.status(store.me.id) == "dnd")
            return;
        const auto place = store.channels.value(message.channel);
        const auto who = store.name(place.guild, message.author.id);
        const auto to = Accounts::get().several() ? " (" + Accounts::name(client) + ")" : QString();
        const auto where = (place.isDm() && place.type == 1 ? who : who + " in " + store.title(place.id)) + to;
        const auto said = !message.system.isEmpty() ? message.system : message.content.isEmpty() ? Part::words(message.parts) : message.content;
        auto text = plainText(store, place.guild, said);
        if (text.isEmpty())
            text = message.attachments.isEmpty() ? "Sent a message" : "Sent a file";
        const auto target = Accounts::full(client, QString("channel:%1").arg(place.id));
        if (store.mentionsMe(message) && place.guild) {
            NotificationsPage::entries.prepend({where + ": " + text, "Open " + store.title(place.id), target, message.id, nullptr});
            if (NotificationsPage::entries.size() > 50)
                NotificationsPage::entries.removeLast();
            for (auto *list : QApplication::allWidgets())
                if (auto *page = qobject_cast<NotificationsPage *>(list))
                    page->rebuild();
            emit client->unreadChanged();
        }
        show(where, text, target);
    });
    connect(client, &Client::relationsChanged, this, [this, client](Id added) {
        if (!added || !Prefs::get().friendAlerts)
            return;
        NotificationsPage::hidden.remove(client);
        show("Friend request", client->store.name(0, added) + " wants to be your friend", Accounts::full(client, "friends"));
    });
    connect(client, &Client::stateChanged, this, [client] {
        const auto wanted = Prefs::get().account(client->key).presence;
        if (client->state == Client::Online && !wanted.isEmpty() && wanted != client->store.status(client->store.me.id))
            client->presence(wanted, false);
    });
}

void Alerts::active()
{
    const auto &p = Prefs::get();
    if (QCursor::pos() != pointer) {
        pointer = QCursor::pos();
        still.restart();
    }
    const qint64 system = idleMillis(), quiet = system >= 0 ? system : still.elapsed();
    const bool idle = p.autoIdle && quiet > p.idleMinutes * 60000ll;
    for (auto *client : std::as_const(Accounts::get().all)) {
        const auto chosen = Prefs::get().account(client->key).presence;
        if (idle == client->resting || (!chosen.isEmpty() && chosen != "online") || client->state != Client::Online)
            continue;
        client->resting = idle;
        client->presence(idle ? "idle" : "online", idle);
    }
}

void Alerts::setup()
{
    const auto &p = Prefs::get();
    QApplication::setQuitOnLastWindowClosed(!(p.tray && p.stayInTray));
    if (!p.tray) {
        delete tray;
        tray = nullptr;
        return;
    }
    if (tray)
        return;
    tray = new QSystemTrayIcon(QIcon(":/icon.png"), this);
    tray->setToolTip("Drogue");
    auto *menu = new QMenu(Window::all.value(0));
    const auto raise = [] {
        if (auto *window = Window::all.value(0)) {
            window->show();
            window->setWindowState(window->windowState() & ~Qt::WindowMinimized);
            window->raise();
            window->activateWindow();
        }
    };
    menu->addAction("Open Chat Window", this, raise);
    menu->addAction("Quit Drogue", this, [] {
        qApp->setProperty("quitting", true);
        for (auto *window : QList(Window::all))
            window->close();
        QApplication::quit();
    });
    tray->setContextMenu(menu);
    connect(tray, &QSystemTrayIcon::activated, this, [raise](QSystemTrayIcon::ActivationReason why) {
        if (why == QSystemTrayIcon::Trigger)
            raise();
    });
    connect(tray, &QSystemTrayIcon::messageClicked, this, [this, raise] {
        raise();
        if (auto *window = Window::all.value(0); window && !place.isEmpty())
            window->open(place, false);
    });
    tray->show();
}

void Alerts::show(const QString &title, const QString &text, const QString &where)
{
    const auto &p = Prefs::get();
    const bool focused = QApplication::activeWindow();
    if (p.flash && !focused)
        if (auto *window = Window::all.value(0))
            QApplication::alert(window);
    if (tray && (p.popups == 2 || (p.popups == 1 && !focused))) {
        place = where;
        tray->showMessage(title, text.left(200), QIcon(":/icon.png"));
    }
}
