#pragma once

#include <QBuffer>
#include <QElapsedTimer>
#include <QMediaPlayer>
#include <QMovie>
#include <QHash>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QObject>
#include <QPen>
#include <QPixmap>
#include <QVideoSink>
#include <functional>

#include "model.h"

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
    QPixmap fitted(const QSize &pixels);
    QPixmap round(int pixels);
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
    QHash<quint64, QPixmap> ready;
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
    static QNetworkRequest request(const QString &url);
    QNetworkAccessManager net;

private:
    Media();
    void next();
    QHash<QString, Asset *> assets;
    QList<Asset *> queue;
    int running = 0;
    qint64 clock = 0;
    QHash<Asset *, qint64> used;
};

void drawFitted(QPainter &painter, const QRectF &box, Asset *asset);
void drawAvatar(QPainter &painter, const QRectF &box, const QString &url, const QColor &ring, QObject *viewer, const char *update);
void drawPerson(QPainter &painter, const QRectF &box, const User &user, const QColor &ring, QObject *viewer, const char *update);
QPen namePen(const User &user, const QColor &color, double left, double width);
void drawName(QPainter &painter, const QRectF &box, const QString &text, const User &user, const QColor &color);
double tagWidth(const QPainter &painter, const User &user);
void drawTag(QPainter &painter, double x, double middle, const User &user, QObject *viewer, const char *update);
