#include "media.h"

#include <QImageReader>
#include <QNetworkDiskCache>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QUrl>
#include <QVideoFrame>

#include "client.h"
#include "prefs.h"
#include "theme.h"

constexpr int Idle = 1500;
constexpr qint64 Largest = 64 << 20;

Asset::Asset(QString url, bool video) : url(std::move(url)), video(video) {}

void Asset::finish(const QByteArray &bytes)
{
    data = bytes;
    if (video) {
        state = Ready;
        play();
        emit changed();
        return;
    }
    buffer.setData(data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    const bool animated = reader.supportsAnimation() && reader.imageCount() != 1;
    const auto wanted = reader.size();
    if (wanted.width() > 4096 || wanted.height() > 4096)
        reader.setScaledSize(wanted.scaled(4096, 4096, Qt::KeepAspectRatio));
    still = QPixmap::fromImage(reader.read());
    natural = still.size();
    if (still.isNull()) {
        fail();
        return;
    }
    state = Ready;
    if (animated && Prefs::get().moveGifs) {
        buffer.seek(0);
        movie = new QMovie(&buffer, {}, this);
        connect(movie, &QMovie::frameChanged, this, [this] {
            if (seen.isValid() && seen.elapsed() > Idle)
                movie->setPaused(true);
            else
                emit changed();
        });
        connect(movie, &QMovie::finished, movie, &QMovie::start);
        movie->start();
    } else {
        buffer.close();
        data.clear();
    }
    emit changed();
}

void Asset::fail()
{
    state = Failed;
    data.clear();
    emit changed();
}

void Asset::play()
{
    if (player || data.isEmpty())
        return;
    buffer.close();
    buffer.setData(data);
    buffer.open(QIODevice::ReadOnly);
    sink = new QVideoSink(this);
    player = new QMediaPlayer(this);
    player->setVideoSink(sink);
    player->setLoops(QMediaPlayer::Infinite);
    connect(sink, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &frame) {
        if (seen.isValid() && seen.elapsed() > Idle) {
            QTimer::singleShot(0, this, &Asset::rest);
            return;
        }
        const auto image = frame.toImage();
        if (image.isNull())
            return;
        still = QPixmap::fromImage(image);
        natural = still.size();
        emit changed();
        if (!Prefs::get().moveGifs)
            QTimer::singleShot(0, this, &Asset::rest);
    });
    connect(player, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString &why) {
        Journal::note("Images", "A video could not be played: " + why, "Warning");
        if (still.isNull())
            QTimer::singleShot(0, this, [this] { rest(); fail(); });
    });
    player->setSourceDevice(&buffer, QUrl("file:///" + QUrl(url).fileName()));
    player->play();
}

void Asset::rest()
{
    if (!player)
        return;
    player->disconnect(this);
    sink->disconnect(this);
    player->stop();
    player->deleteLater();
    sink->deleteLater();
    player = nullptr;
    sink = nullptr;
}

QPixmap Asset::frame()
{
    seen.restart();
    if (movie) {
        if (movie->state() == QMovie::Paused)
            movie->setPaused(false);
        const auto now = movie->currentPixmap();
        return now.isNull() ? still : now;
    }
    if (video && !player && state == Ready && Prefs::get().moveGifs)
        play();
    return still;
}

Media::Media()
{
    auto *cache = new QNetworkDiskCache(this);
    cache->setCacheDirectory(Prefs::dataFolder() + "/images");
    cache->setMaximumCacheSize(300 << 20);
    net.setCache(cache);
}

Media &Media::get()
{
    static auto *media = new Media;
    return *media;
}

void Media::setup()
{
    const auto &p = Prefs::get();
    if (p.proxyType && !p.proxyHost.isEmpty())
        QNetworkProxy::setApplicationProxy(QNetworkProxy(p.proxyType == 1 ? QNetworkProxy::Socks5Proxy : QNetworkProxy::HttpProxy, p.proxyHost, quint16(p.proxyPort), p.proxyUser, p.proxyPassword));
}

static QNetworkRequest requestFor(const QString &url)
{
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::UserAgentHeader, "Pullcord/" PULLCORD_VERSION);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::PreferCache);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(60000);
    return request;
}

bool Media::allowed(const QString &url)
{
    const auto test = Client::local("PULLCORD_SITE", "http");
    return url.startsWith("https://") || (!test.isEmpty() && url.startsWith(test + "/"));
}

Asset *Media::load(const QString &url, bool video)
{
    const auto key = (video ? "v" : "i") + url;
    auto *&asset = assets[key];
    if (!asset) {
        asset = new Asset(url, video);
        if (!allowed(url) || Prefs::get().lowData) {
            asset->state = Asset::Failed;
        } else {
            queue << asset;
            QTimer::singleShot(0, this, &Media::next);
        }
        if (assets.size() > 600) {
            QList<std::pair<qint64, QString>> old;
            for (auto item = assets.begin(); item != assets.end(); ++item)
                if (item.value() != asset && item.value()->state != Asset::Loading)
                    old << std::pair(used.value(item.value()), item.key());
            std::sort(old.begin(), old.end());
            for (int n = 0; n < old.size() && n < 200; ++n) {
                auto *gone = assets.take(old[n].second);
                used.remove(gone);
                gone->deleteLater();
            }
        }
    }
    auto *found = assets[key];
    used[found] = ++clock;
    return found;
}

void Media::next()
{
    while (running < 8 && !queue.isEmpty()) {
        auto *asset = queue.takeFirst();
        ++running;
        auto *reply = net.get(requestFor(asset->url));
        connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 got, qint64) {
            if (got > Largest)
                reply->abort();
        });
        connect(reply, &QNetworkReply::finished, this, [this, asset, reply] {
            --running;
            reply->deleteLater();
            if (reply->error() == QNetworkReply::NoError) {
                asset->finish(reply->readAll());
            } else {
                Journal::note("Images", QString("An image could not be downloaded (%1)").arg(int(reply->error())), "Warning");
                asset->fail();
            }
            next();
        });
    }
}

void Media::fetch(const QString &url, QObject *owner, std::function<void(const QByteArray &)> done)
{
    if (!allowed(url))
        return;
    auto *reply = net.get(requestFor(url));
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    connect(reply, &QNetworkReply::finished, owner, [reply, done] {
        done(reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray());
    });
}

void drawAvatar(QPainter &painter, const QRectF &box, const QString &url, const QColor &ring, QObject *viewer, const char *update)
{
    auto *asset = url.isEmpty() || Prefs::get().lowData ? nullptr : Media::get().load(url);
    if (asset && viewer)
        QObject::connect(asset, SIGNAL(changed()), viewer, update, Qt::UniqueConnection);
    if (!asset || asset->state != Asset::Ready) {
        drawRing(painter, box, ring);
        return;
    }
    painter.save();
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    QPainterPath circle;
    circle.addEllipse(box);
    painter.setClipPath(circle);
    painter.drawPixmap(box, asset->frame(), QRectF());
    painter.restore();
}
