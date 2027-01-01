#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <functional>

#include "model.h"
#include "proto.h"

struct Upload {
    QString name;
    QByteArray bytes;
};

struct GifResult {
    QString url, src;
    int width = 0, height = 0;
};

class Client : public QObject {
    Q_OBJECT

public:
    enum State { Starting, SignedOut, Connecting, Online, Disconnected, Unreachable, Rejected, Helpless };
    using Done = std::function<void(const QJsonValue &)>;
    using Fail = std::function<void(const QString &)>;

    explicit Client(const QString &key = {}, QObject *parent = nullptr);
    ~Client() override;

    const QString key;
    Store store;
    std::function<bool(Id)> reading = [](Id) { return false; };
    State state = Starting;
    bool known = false, resting = false;
    QString statusText() const;
    bool signedIn() const { return session; }

    void start();
    void signIn();
    void signOut();
    void retire();
    void finish();
    static QString profile(const QString &key);
    QString mark(Id id) const { return (key.isEmpty() ? QString() : key + "/") + QString::number(id); }
    void connectNow();
    void disconnectNow();

    void call(const QByteArray &method, const QString &path, const QJsonValue &body = {}, Done done = {}, Fail fail = {}, const QList<Upload> &files = {});
    void history(Id channel, Id before = 0);
    void send(Id channel, const QString &text, Id reply, const QList<Upload> &files, Fail fail = {});
    void edit(Id channel, Id message, const QString &text);
    void remove(Id channel, Id message);
    void react(Id channel, Id message, const Emoji &emoji, bool add);
    void pin(Id channel, Id message, bool on);
    void typing(Id channel);
    void read(Id channel);
    void readMany(const QList<Id> &channels);
    void watch(Id channel, int last = 99);
    Profile profile(Id user);
    void press(const Message &message, const Press &press, const QStringList &values = {});
    void mute(Id guild, Id channel, bool on);
    void openDirect(Id user, std::function<void(Id)> done);
    void presence(const QString &status, bool away);
    void favorites(std::function<void(const QList<FavoriteGif> &)> done);
    void favorite(const FavoriteGif &gif, bool add);
    void gifs(const QString &query, std::function<void(const QList<GifResult> &)> done);
    void messages(const QString &path, std::function<void(const QList<Message> &)> done);

    QList<FavoriteGif> saved;
    bool savedLoaded = false;

    static QString explain(int status, const QJsonObject &body);
    static QString local(const char *name, const QString &scheme);

signals:
    void stateChanged();
    void ready();
    void listsChanged();
    void unreadChanged();
    void logChanged(Id channel);
    void messageAdded(const Message &message, bool alert);
    void rowsChanged(Id guild);
    void presenceChanged();
    void typingChanged(Id channel);
    void relationsChanged(Id added);
    void savedChanged();
    void profileChanged(Id user);
    void notice(const QString &text);

private:
    friend class Tests;
    struct Pending {
        QByteArray method;
        QString path;
        QJsonValue body;
        Done done;
        Fail fail;
        QList<Upload> files;
        int tries = 0;
    };

    void set(State next);
    void spawn();
    void stopped();
    void say(const QByteArray &line);
    void transmit(const QJsonObject &frame);
    void submit(Pending pending);
    void answer(const QJsonObject &o);
    void heard();
    void line(const QByteArray &text);
    void open();
    void frame(const QByteArray &text);
    void closed(int code);
    void retry();
    void beat();
    void dispatch(const QString &name, const QJsonObject &data);
    void refresh(QList<FavoriteGif> gifs);

    QProcess *helper = nullptr;
    QElapsedTimer spawned, opened;
    bool session = false, wanted = true, acknowledged = true, greeted = false, live = false, quitting = false;
    QHash<qint64, Pending> pending;
    qint64 counter = 0;
    QHash<Id, Profile> profiles;
    QTimer heart, again, acks;
    QSet<Id> ackQueue;
    QString sessionId, resumeUrl;
    qint64 sequence = -1;
    int failures = 0;
    Id watched = 0;
    int watchedLast = 0;
};
