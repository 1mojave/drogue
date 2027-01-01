#include "media.h"

#include <QImageReader>
#include <QNetworkDiskCache>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QPainter>
#include <QRegularExpression>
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

QPixmap Asset::fitted(const QSize &pixels)
{
    const auto now = frame();
    if (moving() || now.isNull() || pixels.isEmpty() || (now.width() <= pixels.width() && now.height() <= pixels.height()))
        return now;
    const auto key = quint64(pixels.width()) << 32 | quint64(pixels.height());
    auto found = ready.find(key);
    if (found == ready.end()) {
        if (ready.size() > 5)
            ready.clear();
        found = ready.insert(key, QPixmap::fromImage(now.toImage().scaled(pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)));
    }
    return *found;
}

QPixmap Asset::round(int pixels)
{
    const auto key = quint64(1) << 63 | quint64(pixels);
    const auto found = ready.constFind(key);
    if (found != ready.constEnd() && !moving())
        return *found;
    const auto source = frame();
    if (source.isNull() || pixels < 1)
        return source;
    const int side = qMin(source.width(), source.height());
    auto image = source.toImage().copy((source.width() - side) / 2, (source.height() - side) / 2, side, side);
    image = image.scaled(pixels, pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QPixmap out(pixels, pixels);
    out.fill(Qt::transparent);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QBrush(image));
    painter.drawEllipse(QRectF(0, 0, pixels, pixels));
    painter.end();
    if (!moving()) {
        if (ready.size() > 5)
            ready.clear();
        ready.insert(key, out);
    }
    return out;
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

QNetworkRequest Media::request(const QString &url)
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
        auto *reply = net.get(request(asset->url));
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
    auto *reply = net.get(request(url));
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    connect(reply, &QNetworkReply::finished, owner, [reply, done] {
        done(reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray());
    });
}

static QRectF snapped(const QPainter &painter, const QRectF &box, double ratio)
{
    const auto shift = QPointF(painter.worldTransform().dx(), painter.worldTransform().dy());
    const auto at = [ratio](double value) { return std::round(value * ratio) / ratio; };
    const auto corner = box.topLeft() + shift;
    return {QPointF(at(corner.x()), at(corner.y())) - shift, QSizeF(qMax(1.0, std::round(box.width() * ratio)) / ratio, qMax(1.0, std::round(box.height() * ratio)) / ratio)};
}

void drawFitted(QPainter &painter, const QRectF &box, Asset *asset)
{
    const double ratio = painter.device()->devicePixelRatioF();
    const auto place = snapped(painter, box, ratio);
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawPixmap(place, asset->fitted(QSize(qRound(place.width() * ratio), qRound(place.height() * ratio))), QRectF());
    painter.restore();
}

void drawAvatar(QPainter &painter, const QRectF &box, const QString &url, const QColor &ring, QObject *viewer, const char *update)
{
    const double ratio = painter.device()->devicePixelRatioF();
    const auto place = snapped(painter, box, ratio);
    const int pixels = qRound(place.width() * ratio);
    static const QRegularExpression size("size=\\d+$");
    const auto sized = QString(url).replace(size, QString("size=%1").arg(pixels <= 32 ? 64 : pixels <= 64 ? 128 : 256));
    auto *asset = url.isEmpty() || Prefs::get().lowData ? nullptr : Media::get().load(sized);
    if (asset && viewer)
        QObject::connect(asset, SIGNAL(changed()), viewer, update, Qt::UniqueConnection);
    if (!asset || asset->state != Asset::Ready) {
        drawRing(painter, box, ring);
        return;
    }
    painter.drawPixmap(place, asset->round(pixels), QRectF());
}

void drawPerson(QPainter &painter, const QRectF &box, const User &user, const QColor &ring, QObject *viewer, const char *update)
{
    drawAvatar(painter, box, user.avatarUrl(), ring, viewer, update);
    const auto &p = Prefs::get();
    if (user.decoration.isEmpty() || !p.decorations || p.lowData || !p.images)
        return;
    auto *asset = Media::get().load(QString("https://cdn.discordapp.com/avatar-decoration-presets/%1.png?size=%2&passthrough=false").arg(user.decoration).arg(box.width() > 50 ? 256 : 128));
    if (viewer)
        QObject::connect(asset, SIGNAL(changed()), viewer, update, Qt::UniqueConnection);
    const double more = box.width() * 0.1;
    if (asset->state == Asset::Ready && !asset->size().isEmpty())
        drawFitted(painter, box.adjusted(-more, -more, more, more), asset);
}

QPen namePen(const User &user, const QColor &color, double left, double width)
{
    if (!Prefs::get().nameColors || user.colors.isEmpty())
        return color;
    QLinearGradient blend(left, 0, left + qMax(1.0, width), 0);
    for (int n = 0; n < user.colors.size(); ++n)
        blend.setColorAt(user.colors.size() > 1 ? double(n) / (user.colors.size() - 1) : 0, readable(user.colors[n]));
    return QPen(QBrush(blend), 1);
}

void drawName(QPainter &painter, const QRectF &box, const QString &text, const User &user, const QColor &color)
{
    painter.setPen(namePen(user, color, box.left(), qMin(box.width(), painter.fontMetrics().horizontalAdvance(text) * 1.0)));
    painter.drawText(box, Qt::AlignVCenter, painter.fontMetrics().elidedText(text, Qt::ElideRight, int(std::ceil(box.width()))));
    painter.setPen(color);
}

static QFont tagFont(const QPainter &painter)
{
    auto font = painter.font();
    font.setBold(true);
    font.setPointSizeF(font.pointSizeF() > 0 ? font.pointSizeF() * 0.8 : 7);
    return font;
}

double tagWidth(const QPainter &painter, const User &user)
{
    if (!Prefs::get().serverTags || user.guildTag.isEmpty())
        return 0;
    return std::ceil(QFontMetricsF(tagFont(painter)).horizontalAdvance(user.guildTag)) + (user.badge.isEmpty() ? 8 : 21);
}

void drawTag(QPainter &painter, double x, double middle, const User &user, QObject *viewer, const char *update)
{
    const double width = tagWidth(painter, user);
    if (width <= 0)
        return;
    const auto &l = look();
    painter.save();
    painter.setFont(tagFont(painter));
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF box(x, std::round(middle - 7), width, 15);
    painter.setPen(Qt::NoPen);
    painter.setBrush(l.raised);
    painter.drawRoundedRect(box, 3, 3);
    double left = box.left() + 4;
    if (!user.badge.isEmpty()) {
        if (!Prefs::get().lowData) {
            auto *asset = Media::get().load(QString("https://cdn.discordapp.com/guild-tag-badges/%1/%2.png?size=32").arg(user.tagGuild).arg(user.badge));
            if (viewer)
                QObject::connect(asset, SIGNAL(changed()), viewer, update, Qt::UniqueConnection);
            if (asset->state == Asset::Ready && !asset->size().isEmpty())
                drawFitted(painter, QRectF(left - 1, box.top() + 1.5, 12, 12), asset);
        }
        left += 13;
    }
    painter.setPen(l.text);
    painter.drawText(QRectF(left, box.top(), width, box.height()), Qt::AlignVCenter, user.guildTag);
    painter.restore();
}
