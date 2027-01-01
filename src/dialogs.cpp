#include "dialogs.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFontDialog>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

#include "prefs.h"
#include "theme.h"

namespace {

QVBoxLayout *group(const QString &title, QVBoxLayout *into)
{
    auto *label = new QLabel(title);
    auto *frame = new QFrame;
    frame->setFrameShape(QFrame::StyledPanel);
    auto *inside = new QVBoxLayout(frame);
    inside->setContentsMargins(9, 9, 9, 9);
    inside->setSpacing(4);
    into->addWidget(label);
    into->addWidget(frame);
    into->addSpacing(4);
    return inside;
}

std::pair<QWidget *, QList<QVBoxLayout *>> sheet(int columns)
{
    auto *page = new QWidget;
    auto *row = new QHBoxLayout(page);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);
    QList<QVBoxLayout *> out;
    for (int n = 0; n < columns; ++n) {
        auto *column = new QVBoxLayout;
        column->setSpacing(4);
        row->addLayout(column, 1);
        out << column;
    }
    return {page, out};
}

QHBoxLayout *line(QVBoxLayout *into)
{
    auto *row = new QHBoxLayout;
    row->setSpacing(6);
    into->addLayout(row);
    return row;
}

}

Preferences::Preferences(QWidget *parent) : QDialog(parent)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle("Preferences");
    auto &p = Prefs::get();

    const auto check = [this, &p](QVBoxLayout *into, const QString &text, bool Prefs::*field) {
        auto *box = new QCheckBox(text);
        box->setChecked(p.*field);
        into->addWidget(box);
        savers << [box, field] { Prefs::get().*field = box->isChecked(); };
        return box;
    };
    const auto number = [this, &p](QVBoxLayout *into, const QString &text, int Prefs::*field, int low, int high, int usual) {
        auto *row = line(into);
        auto *spin = new QSpinBox;
        spin->setRange(low, high);
        spin->setValue(p.*field);
        auto *reset = new QPushButton("Reset");
        reset->setAutoDefault(false);
        reset->setEnabled(p.*field != usual);
        connect(spin, &QSpinBox::valueChanged, reset, [reset, usual](int now) { reset->setEnabled(now != usual); });
        connect(reset, &QPushButton::clicked, spin, [spin, usual] { spin->setValue(usual); });
        row->addWidget(new QLabel(text));
        row->addWidget(spin, 1);
        row->addWidget(reset, 1);
        savers << [spin, field] { Prefs::get().*field = spin->value(); };
        return spin;
    };
    const auto speed = [this, &p](QVBoxLayout *into, const QString &text, double Prefs::*field, const QString &suffix, int places) {
        auto *row = line(into);
        auto *spin = new QDoubleSpinBox;
        spin->setRange(0.1, 20);
        spin->setSingleStep(0.1);
        spin->setDecimals(places);
        spin->setSuffix(suffix);
        spin->setValue(p.*field);
        row->addWidget(new QLabel(text), 1);
        row->addWidget(spin);
        savers << [spin, field] { Prefs::get().*field = spin->value(); };
    };

    auto [general, g] = sheet(2);
    auto *display = group("Display Features", g[0]);
    check(display, "Show images in chat", &Prefs::images);
    check(display, "Show link previews in chat", &Prefs::previews);
    check(display, "Play moving GIFs", &Prefs::moveGifs);
    number(display, "Extra message spacing", &Prefs::spacing, 0, 40, 0);
    auto *tabs = group("Tabs", g[0]);
    check(tabs, "Show close button on tabs", &Prefs::closeButtons);
    check(tabs, "Extra highlighting on the active tab", &Prefs::tabHighlight);
    check(tabs, "Restore tabs from previous session", &Prefs::restoreTabs);
    check(tabs, "Always show Accounts tab on launch", &Prefs::accountsOnLaunch);
    check(tabs, "Avoid creating redundant tabs", &Prefs::reuseTabs);
    auto *scrolling = group("Scrolling", g[0]);
    check(scrolling, "High visibility chat scrollbar", &Prefs::wideScrollbar);
    check(scrolling, "Invert mouse drag on chat scrollbar", &Prefs::invertDrag);
    check(scrolling, "Invert scroll wheel in chat log", &Prefs::invertWheel);
    check(scrolling, "Auto-hide sidebar scrollbar", &Prefs::hideSidebarScrollbar);
    speed(scrolling, "Chat Scrolling Speed (Dragging)", &Prefs::dragSpeed, {}, 2);
    check(scrolling, "Smooth scrolling", &Prefs::smoothScroll);
    speed(scrolling, "Scrolling Speed (times your system's)", &Prefs::scrollSpeed, "x", 2);
    speed(scrolling, "Chat Scrolling Speed (Middle Click)", &Prefs::middleSpeed, "x", 1);
    g[0]->addStretch();

    auto *privacy = group("Privacy", g[1]);
    auto *row = line(privacy);
    auto *idle = new QComboBox;
    idle->addItems({"Automatic Idle Detection", "No Idle Detection"});
    idle->setCurrentIndex(p.autoIdle ? 0 : 1);
    row->addWidget(new QLabel("Idle Detection"));
    row->addWidget(idle, 1);
    row = line(privacy);
    auto *minutes = new QSpinBox;
    minutes->setRange(1, 240);
    minutes->setSuffix(" minutes");
    minutes->setValue(p.idleMinutes);
    minutes->setEnabled(p.autoIdle);
    connect(idle, &QComboBox::currentIndexChanged, minutes, [minutes](int at) { minutes->setEnabled(!at); });
    row->addWidget(new QLabel("Become idle after..."));
    row->addWidget(minutes, 1);
    savers << [idle, minutes] {
        Prefs::get().autoIdle = idle->currentIndex() == 0;
        Prefs::get().idleMinutes = minutes->value();
    };
    check(privacy, "Report typing status to servers", &Prefs::reportTyping);
    check(privacy, "Show when users are typing", &Prefs::showTyping);
    auto *windowing = group("Notifications & Windowing", g[1]);
    check(windowing, "Flash task manager for notifications", &Prefs::flash);
    auto *tray = check(windowing, "Show icon in system tray", &Prefs::tray);
    windowing->addWidget(new QLabel("Show tray icon popup messages..."));
    auto *popups = new QComboBox;
    popups->addItems({"...never", "...only if another program is focused", "...always"});
    popups->setCurrentIndex(p.popups);
    windowing->addWidget(popups);
    savers << [popups] { Prefs::get().popups = popups->currentIndex(); };
    auto *test = new QPushButton("Test Notification");
    test->setAutoDefault(false);
    connect(test, &QPushButton::clicked, this, &Preferences::testWanted);
    windowing->addWidget(test);
    auto *stay = check(windowing, "Stay running in system tray", &Prefs::stayInTray);
    const auto follow = [popups, test, stay](bool on) {
        for (QWidget *widget : std::initializer_list<QWidget *>{popups, test, stay})
            widget->setEnabled(on);
    };
    connect(tray, &QCheckBox::toggled, this, follow);
    follow(p.tray);
    auto *misc = group("Misc", g[1]);
    check(misc, "Use chat and tab icons as window icons", &Prefs::tabIcons);
    check(misc, "Show status bar", &Prefs::statusBar);
    check(misc, "Return creates new lines in code blocks", &Prefs::codeReturn);
    check(misc, "Absolutely minimize network data usage\n(Also prevents downloading images)", &Prefs::lowData);
    g[1]->addStretch();

    auto [discord, d] = sheet(2);
    auto *features = group("Display Features", d[0]);
    check(features, "Show nicknames in chat", &Prefs::nicknames);
    check(features, "Show tag numbers in chat and user list", &Prefs::tags);
    check(features, "Show user status indicators in chat", &Prefs::statusInChat);
    check(features, "Show bold, italic and other formatting", &Prefs::markdown);
    check(features, "Show avatars in chat", &Prefs::avatars);
    number(features, "Chat avatar size", &Prefs::avatarSize, 16, 128, 32);
    number(features, "Chat emoji size", &Prefs::emojiSize, 12, 128, 28);
    number(features, "Largest picture size", &Prefs::pictureSize, 80, 1200, 300);
    d[0]->addStretch();
    auto *alerts = group("Notifications", d[1]);
    check(alerts, "Notify on incoming friend requests", &Prefs::friendAlerts);
    auto *people = group("Profiles", d[1]);
    const QList<QCheckBox *> extras{check(people, "Show avatar decorations", &Prefs::decorations), check(people, "Show name colors", &Prefs::nameColors),
                                    check(people, "Show server tags", &Prefs::serverTags), check(people, "Show custom statuses", &Prefs::customStatus),
                                    check(people, "Load bio and pronouns in profiles", &Prefs::profileDetails)};
    auto *pair = line(people);
    for (const bool on : {false, true}) {
        auto *all = new QPushButton(on ? "Everything" : "Minimal");
        all->setAutoDefault(false);
        connect(all, &QPushButton::clicked, this, [extras, on] {
            for (auto *box : extras)
                box->setChecked(on);
        });
        pair->addWidget(all, 1);
    }
    d[1]->addStretch();

    const auto font = [this, &p](QVBoxLayout *into, const QString &name, QString Prefs::*field, bool Prefs::*smooth, std::function<QFont()> usual) {
        auto *top = line(into);
        auto *button = new QPushButton, *reset = new QPushButton("Reset");
        button->setAutoDefault(false);
        reset->setAutoDefault(false);
        button->setProperty("wanted", p.*field);
        const auto show = [button, usual] {
            const auto text = button->property("wanted").toString();
            QFont shown = usual();
            if (!text.isEmpty())
                shown.fromString(text);
            button->setFont(shown);
            button->setText(QString("%1, %2pt").arg(text.isEmpty() && shown.family() == QApplication::font().family() ? "System Default" : shown.family()).arg(shown.pointSize()));
        };
        show();
        connect(button, &QPushButton::clicked, this, [this, button, show] {
            bool ok = false;
            const auto chosen = QFontDialog::getFont(&ok, button->font(), this);
            if (!ok)
                return;
            button->setProperty("wanted", chosen.toString());
            show();
        });
        connect(reset, &QPushButton::clicked, this, [button, show] {
            button->setProperty("wanted", QString());
            show();
        });
        auto *label = new QLabel(name);
        label->setFixedWidth(84);
        top->addWidget(label);
        top->addWidget(button, 1);
        top->addWidget(reset);
        auto *under = line(into);
        under->addSpacing(90);
        auto *edges = new QCheckBox("Anti-aliasing");
        edges->setChecked(p.*smooth);
        under->addWidget(edges, 1);
        savers << [button, edges, field, smooth] {
            Prefs::get().*field = button->property("wanted").toString();
            Prefs::get().*smooth = edges->isChecked();
        };
    };
    auto [style, s] = sheet(1);
    auto *looks = group("Style", s[0]);
    row = line(looks);
    auto *theme = new QComboBox;
    for (const auto &name : themeNames())
        theme->addItem(name + (name == "Carbon" || name == "Stealth" ? " (Dark)" : " (Light)"), name);
    theme->setCurrentIndex(qMax(0, theme->findData(p.theme)));
    auto *label = new QLabel("Theme");
    label->setFixedWidth(84);
    row->addWidget(label);
    row->addWidget(theme, 1);
    savers << [theme] { Prefs::get().theme = theme->currentData().toString(); };
    const auto plain = [] { return QApplication::font(); };
    font(looks, "Chat Font", &Prefs::chatFont, &Prefs::chatSmooth, plain);
    font(looks, "Code Font", &Prefs::codeFont, &Prefs::codeSmooth, [] { return Prefs::get().code(); });
    font(looks, "Sidebar Font", &Prefs::sidebarFont, &Prefs::sidebarSmooth, plain);
    s[0]->addStretch();

    auto [proxy, x] = sheet(2);
    auto *net = group("Proxy (experimental)", x[0]);
    net->addWidget(new QLabel("Used for images only. Restart to apply.\nYour Discord connection follows the system proxy.\nPassword is saved in settings file."));
    auto *form = new QFormLayout;
    net->addLayout(form);
    auto *kind = new QComboBox;
    kind->addItems({"No Proxy", "SOCKS5", "HTTP"});
    kind->setCurrentIndex(p.proxyType);
    auto *host = new QLineEdit(p.proxyHost), *port = new QLineEdit(p.proxyPort ? QString::number(p.proxyPort) : ""), *user = new QLineEdit(p.proxyUser), *secret = new QLineEdit(p.proxyPassword);
    secret->setEchoMode(QLineEdit::Password);
    form->addRow("Type", kind);
    form->addRow("Host name", host);
    form->addRow("Port", port);
    form->addRow("User", user);
    form->addRow("Password", secret);
    const auto usable = [host, port, user, secret](int at) {
        for (auto *edit : {host, port, user, secret})
            edit->setEnabled(at > 0);
    };
    connect(kind, &QComboBox::currentIndexChanged, this, usable);
    usable(p.proxyType);
    savers << [kind, host, port, user, secret] {
        auto &p = Prefs::get();
        p.proxyType = kind->currentIndex();
        p.proxyHost = host->text().trimmed();
        p.proxyPort = port->text().toInt();
        p.proxyUser = user->text();
        p.proxyPassword = secret->text();
    };
    x[0]->addStretch();
    x[1]->addStretch();

    auto *side = new QListWidget;
    side->setFixedWidth(119);
    side->setIconSize(QSize(16, 16));
    side->setUniformItemSizes(true);
    auto *pages = new QStackedWidget;
    for (const auto &[symbol, name, page] : {std::tuple("cog", "General", general), std::tuple("discord", "Discord", discord), std::tuple("font", "Style", style), std::tuple("random", "Proxy", proxy)}) {
        auto *item = new QListWidgetItem(icon(symbol), name, side);
        item->setSizeHint(QSize(100, 26));
        pages->addWidget(page);
    }
    connect(side, &QListWidget::currentRowChanged, pages, &QStackedWidget::setCurrentIndex);
    side->setCurrentRow(0);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Apply);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        apply();
        close();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, &Preferences::apply);

    auto *bar = new QMenuBar;
    auto *file = bar->addMenu("&File");
    file->addAction("Apply", this, &Preferences::apply);
    file->addAction("Close", QKeySequence("Ctrl+W"), this, &QDialog::close);
    auto *whole = new QVBoxLayout(this);
    whole->setMenuBar(bar);
    auto *top = new QHBoxLayout;
    top->addWidget(side);
    top->addSpacing(4);
    top->addWidget(pages, 1);
    whole->addLayout(top);
    whole->addWidget(buttons);
    resize(775, sizeHint().height());
}

void Preferences::apply()
{
    for (const auto &save : savers)
        save();
    Prefs::get().save();
    applyTheme(Prefs::get().theme);
    emit Prefs::get().changed();
}
