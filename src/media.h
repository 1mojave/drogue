#pragma once

#include <QBuffer>
#include <QElapsedTimer>
#include <QMediaPlayer>
#include <QMovie>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPixmap>
#include <QVideoSink>
#include <functional>

class Asset : public QObject {
    Q_OBJECT

public:
    enum State { Loading, Ready, Failed };
    Asset(QString url, bool video);
    const QString url;
    const bool video;
    State state = Loading;
    QSize size() const { return natural; }
    QPixmap frame();
    bool moving() const { return movie || video; }
    void finish(const QByteArray &bytes);
    void fail();
    void rest();

signals:
    void changed();

private:
    void play();
    QSize natural;
    QPixmap still;
    QByteArray data;
    QBuffer buffer;
    QMovie *movie = nullptr;
    QMediaPlayer *player = nullptr;
    QVideoSink *sink = nullptr;
    QElapsedTimer seen;
};

class Media : public QObject {
    Q_OBJECT

public:
    static Media &get();
    Asset *load(const QString &url, bool video = false);
    void fetch(const QString &url, QObject *owner, std::function<void(const QByteArray &)> done);
    void setup();
    static bool allowed(const QString &url);

private:
    Media();
    void next();
    QNetworkAccessManager net;
    QHash<QString, Asset *> assets;
    QList<Asset *> queue;
    int running = 0;
    qint64 clock = 0;
    QHash<Asset *, qint64> used;
};

void drawAvatar(QPainter &painter, const QRectF &box, const QString &url, const QColor &ring, QObject *viewer, const char *update);
