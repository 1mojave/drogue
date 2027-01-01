#include <QApplication>
#include <QDir>
#include <QLockFile>
#include <QMessageBox>
#include <QPixmapCache>

#include "accounts.h"
#include "glide.h"
#include "media.h"
#include "theme.h"
#include "window.h"

int main(int count, char **words)
{
    QApplication app(count, words);
    QApplication::setApplicationName("Drogue");
    QApplication::setApplicationVersion(DROGUE_VERSION);
    QApplication::setDesktopFileName("drogue");
    QApplication::setWindowIcon(QIcon(":/icon.png"));
    QPixmapCache::setCacheLimit(40 << 10);

    if (!Prefs::adopt()) {
        QMessageBox::information(nullptr, "Drogue", "Close Pullcord first, then open Drogue again. It will bring over your settings and sign-in.");
        return 0;
    }
    auto &prefs = Prefs::get();
    prefs.load();
    applyTheme(prefs.theme);
    QDir().mkpath(Prefs::folder());
    QLockFile lock(Prefs::folder() + "/running.lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock(200)) {
        QMessageBox::information(nullptr, "Drogue", "Drogue is already running.");
        return 0;
    }
    Media::get().setup();
    app.installEventFilter(new Glide(&app));
    Journal::note("Application", "Started Drogue " DROGUE_VERSION);

    int result;
    {
        auto &accounts = Accounts::get();
        accounts.start([](const Client *client, Id channel) { return std::any_of(Window::all.begin(), Window::all.end(), [&](const Window *window) { return window->showing(client, channel); }); });
        Alerts alerts;
        QStringList places;
        int chosen = 0;
        if (prefs.restoreTabs) {
            places = prefs.tabs;
            chosen = prefs.tab;
            places.removeIf([&](const QString &place) { return !accounts.of(place) && Accounts::bare(place) != place; });
        }
        if (prefs.accountsOnLaunch && places.isEmpty())
            places << "accounts";
        auto *window = new Window(places, chosen, true);
        window->show();
        result = app.exec();
        for (auto *left : QList(Window::all))
            delete left;
        accounts.close();
        prefs.save();
    }
    return result;
}
