#pragma once

#include "client.h"

class Accounts : public QObject {
    Q_OBJECT

public:
    static Accounts &get();
    QList<Client *> all;
    void start(std::function<bool(const Client *, Id)> reading);
    void close();
    void add();
    void remove(Client *client);
    Client *of(const QString &place) const;
    Client &at(const QString &place) const;
    bool several() const;
    static bool used(const Client *client);
    static QString name(const Client *client);
    static QString avatar(const Client *client);
    static QString bare(const QString &place);
    static QString full(const Client *client, const QString &place);
    static bool shared(const QString &place);
    static bool owns(const Client *client, const QString &place);

signals:
    void added(Client *client);
    void removed(Client *client);
    void renamed();

private:
    Accounts() = default;
    Client *make(const QString &key);
    std::function<bool(const Client *, Id)> reading;
};
