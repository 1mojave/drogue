#include "accounts.h"

#include <QDir>
#include <QRegularExpression>

#include "prefs.h"

static const QRegularExpression &front()
{
    static const QRegularExpression pattern("^(\\d+)/");
    return pattern;
}

Accounts &Accounts::get()
{
    static auto *accounts = new Accounts;
    return *accounts;
}

QString Accounts::bare(const QString &place)
{
    return QString(place).remove(front());
}

bool Accounts::shared(const QString &place)
{
    return place.isEmpty() || place == "accounts" || place == "notifications" || place == "log";
}

bool Accounts::owns(const Client *client, const QString &place)
{
    return !shared(place) && front().match(place).captured(1) == client->key;
}

QString Accounts::full(const Client *client, const QString &place)
{
    return shared(place) || client->key.isEmpty() ? place : client->key + "/" + place;
}

Client *Accounts::of(const QString &place) const
{
    const auto key = front().match(place).captured(1);
    for (auto *client : all)
        if (client->key == key)
            return client;
    return nullptr;
}

Client &Accounts::at(const QString &place) const
{
    auto *found = of(place);
    return found ? *found : *all.first();
}

bool Accounts::used(const Client *client)
{
    return client->signedIn() || client->known || Prefs::get().account(client->key).user;
}

bool Accounts::several() const
{
    return std::count_if(all.begin(), all.end(), used) > 1;
}

QString Accounts::name(const Client *client)
{
    const auto name = client->known ? client->store.me.username : Prefs::get().account(client->key).name;
    return name.isEmpty() ? QString("New account") : name;
}

QString Accounts::avatar(const Client *client)
{
    if (client->known)
        return client->store.me.avatarUrl();
    const auto &saved = Prefs::get().account(client->key);
    User user;
    user.id = saved.user;
    user.avatar = saved.avatar;
    return saved.user ? user.avatarUrl() : QString();
}

Client *Accounts::make(const QString &key)
{
    auto *client = new Client(key, this);
    client->reading = [this, client](Id channel) { return reading && reading(client, channel); };
    all << client;
    const auto learn = [this, client] {
        if (!client->known)
            return;
        for (auto *other : std::as_const(all))
            if (other != client && other->known && other->store.me.id == client->store.me.id) {
                const auto name = client->store.me.username;
                QMetaObject::invokeMethod(this, [this, client, other, name] {
                    if (!all.contains(client) || !all.contains(other))
                        return;
                    remove(client);
                    emit other->notice(name + " is already signed in.");
                }, Qt::QueuedConnection);
                return;
            }
        auto &saved = Prefs::get().account(client->key);
        const auto &me = client->store.me;
        if (saved.user == me.id && saved.name == me.username && saved.avatar == me.avatar)
            return;
        saved.user = me.id;
        saved.name = me.username;
        saved.avatar = me.avatar;
        Prefs::get().save();
        emit renamed();
    };
    connect(client, &Client::ready, this, learn);
    connect(client, &Client::stateChanged, this, learn);
    return client;
}

void Accounts::start(std::function<bool(const Client *, Id)> ask)
{
    reading = std::move(ask);
    auto &p = Prefs::get();
    for (const auto &key : QStringList(p.leaving))
        if (QDir folder(Client::profile(key)); !folder.exists() || folder.removeRecursively())
            p.leaving.removeAll(key);
    p.accounts.removeIf([](const Account &account) { return !account.user && !account.key.isEmpty(); });
    for (const auto &account : QList<Account>(p.accounts))
        if (account.user || p.accounts.size() == 1)
            make(account.key);
    if (all.isEmpty())
        make({});
    for (auto *client : std::as_const(all))
        client->start();
}

void Accounts::close()
{
    for (auto *client : std::as_const(all))
        client->finish();
    qDeleteAll(findChildren<Client *>(Qt::FindDirectChildrenOnly));
    all.clear();
}

void Accounts::add()
{
    for (auto *client : std::as_const(all))
        if (!used(client)) {
            client->signIn();
            return;
        }
    const auto &p = Prefs::get();
    int number = 2;
    const auto taken = [&](const QString &key) { return p.leaving.contains(key) || std::any_of(all.begin(), all.end(), [&](auto *client) { return client->key == key; }); };
    while (taken(QString::number(number)))
        ++number;
    auto *client = make(QString::number(number));
    emit added(client);
    client->signIn();
}

void Accounts::remove(Client *client)
{
    auto &p = Prefs::get();
    for (auto &folder : p.folders)
        folder.items.removeIf([&](const QString &item) { return owns(client, item); });
    p.openGuilds.removeIf([&](const QString &item) { return owns(client, item); });
    p.accounts.removeIf([&](const Account &account) { return account.key == client->key; });
    if (all.size() == 1) {
        client->signOut();
    } else {
        p.leaving << client->key;
        all.removeOne(client);
        emit removed(client);
        client->retire();
    }
    p.save();
    emit renamed();
    emit p.bookmarksChanged();
}
