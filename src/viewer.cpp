#include "viewer.h"

#include <QAudioDevice>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMediaDevices>
#include <QMenu>
#include <QNetworkReply>
#include <QPainter>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStyle>
#include <QTimer>
#include <QUrl>
#include <QVideoFrame>

#include "prefs.h"
#include "theme.h"

constexpr int Bar = 34;

class Track : public QSlider {
public:
    Track() : QSlider(Qt::Horizontal) { setFocusPolicy(Qt::NoFocus); }

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton)
            return;
        setSliderDown(true);
        mouseMoveEvent(event);
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (isSliderDown())
            setSliderPosition(QStyle::sliderValueFromPosition(minimum(), maximum(), event->pos().x() - 5, qMax(1, width() - 10)));
    }
    void mouseReleaseEvent(QMouseEvent *) override { setSliderDown(false); }
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        const double room = width() - 10, at = maximum() > minimum() ? room * (sliderPosition() - minimum()) / (maximum() - minimum()) : 0, middle = height() / 2.0;
        painter.setBrush(look().base);
        painter.drawRoundedRect(QRectF(5, middle - 2, room, 4), 2, 2);
        painter.setBrush(look().text);
        painter.drawRoundedRect(QRectF(5, middle - 2, at, 4), 2, 2);
        painter.drawEllipse(QPointF(5 + at, middle), 5, 5);
    }
};

static QString lasting(qint64 millis)
{
    const qint64 all = millis / 1000, hours = all / 3600;
    const auto rest = QString("%1:%2").arg(all / 60 % 60, hours ? 2 : 1, 10, QChar('0')).arg(all % 60, 2, 10, QChar('0'));
    return hours ? QString("%1:%2").arg(hours).arg(rest) : rest;
}

Viewer *Viewer::open(QWidget *from, const QList<Picture> &pictures, int chosen)
{
    auto *window = from->window();
    while (window->windowType() == Qt::Popup && window->parentWidget()) {
        auto *below = window->parentWidget()->window();
        window->close();
        window = below;
    }
    auto *viewer = new Viewer(window, pictures);
    viewer->show(chosen);
    return viewer;
}

Viewer::Viewer(QWidget *window, const QList<Picture> &pictures) : QWidget(window), pictures(pictures), before(window->focusWidget())
{
    setAttribute(Qt::WA_DeleteOnClose);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    const auto button = [this](const QString &symbol, const QString &text, QWidget *into) {
        auto *made = new QToolButton(into);
        made->setAutoRaise(true);
        made->setFocusPolicy(Qt::NoFocus);
        made->setToolTip(text);
        made->setIcon(icon(symbol));
        made->setIconSize(QSize(16, 16));
        made->setFixedSize(28, 26);
        into->layout()->addWidget(made);
        return made;
    };
    const auto row = [this] {
        auto *made = new QWidget(this);
        made->setAutoFillBackground(true);
        made->setBackgroundRole(QPalette::Window);
        auto *layout = new QHBoxLayout(made);
        layout->setContentsMargins(8, 0, 6, 0);
        layout->setSpacing(4);
        return made;
    };
    top = row();
    name = new QLabel;
    name->setTextFormat(Qt::PlainText);
    name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    static_cast<QHBoxLayout *>(top->layout())->addWidget(name, 1);
    connect(button("download", "Save As", top), &QToolButton::clicked, this, &Viewer::save);
    connect(button("external-link-alt", "Open in Web Browser", top), &QToolButton::clicked, this, &Viewer::browse);
    connect(button("times", "Close", top), &QToolButton::clicked, this, &QWidget::close);
    bar = row();
    start = button("pause", "Play or Pause", bar);
    connect(start, &QToolButton::clicked, this, &Viewer::toggle);
    seek = new Track;
    static_cast<QHBoxLayout *>(bar->layout())->addWidget(seek, 1);
    clock = new QLabel;
    bar->layout()->addWidget(clock);
    speaker = button("volume-up", "Mute", bar);
    volume = new Track;
    volume->setRange(0, 100);
    volume->setFixedWidth(90);
    volume->setValue(Prefs::get().volume);
    bar->layout()->addWidget(volume);
    connect(seek, &QSlider::sliderMoved, this, [this](int to) {
        if (player)
            player->setPosition(to);
    });
    connect(volume, &QSlider::valueChanged, this, [this](int to) {
        Prefs::get().volume = to;
        Prefs::get().later();
        if (sound) {
            sound->setVolume(float(QAudio::convertVolume(to / 100.0, QAudio::LogarithmicVolumeScale, QAudio::LinearVolumeScale)));
            sound->setMuted(false);
        }
        tell();
    });
    connect(speaker, &QToolButton::clicked, this, [this] {
        if (sound)
            sound->setMuted(!sound->isMuted());
        tell();
    });
    window->installEventFilter(this);
    setGeometry(window->rect());
    QWidget::show();
    raise();
    setFocus();
}

Viewer::~Viewer()
{
    stop();
    if (before)
        before->setFocus();
}

void Viewer::stop()
{
    if (player) {
        player->disconnect(this);
        player->stop();
        player->deleteLater();
    }
    if (sink) {
        sink->disconnect(this);
        sink->deleteLater();
    }
    if (sound)
        sound->deleteLater();
    player = nullptr;
    sink = nullptr;
    sound = nullptr;
    buffer.close();
    bytes.clear();
    whole = false;
}

void Viewer::show(int index)
{
    if (index < 0 || index >= pictures.size() || index == current)
        return;
    stop();
    for (auto *old : {asset.data(), draft.data()})
        if (old)
            old->disconnect(this);
    current = index;
    zoom = 0;
    pan = {};
    problem.clear();
    frame = {};
    asset = nullptr;
    draft = nullptr;
    const auto &picture = pictures[index];
    const auto file = QUrl(picture.link.isEmpty() ? picture.full : picture.link).fileName();
    name->setText((pictures.size() > 1 ? QString("%1 of %2   ").arg(index + 1).arg(pictures.size()) : QString()) + file);
    bar->setVisible(picture.clip);
    if (!picture.url.isEmpty() && !picture.video) {
        draft = Media::get().load(picture.url);
        connect(draft, &Asset::changed, this, qOverload<>(&QWidget::update));
    }
    if (picture.clip) {
        play(picture.full);
    } else {
        asset = Media::get().load(picture.full, picture.video);
        connect(asset, &Asset::changed, this, qOverload<>(&QWidget::update));
    }
    update();
}

void Viewer::play(const QString &address)
{
    if (!Media::allowed(address)) {
        problem = "This address isn't secure, so Pullcord won't play it.";
        return;
    }
    player = new QMediaPlayer(this);
    sink = new QVideoSink(this);
    sound = new QAudioOutput(QMediaDevices::defaultAudioOutput(), this);
    sound->setVolume(float(QAudio::convertVolume(Prefs::get().volume / 100.0, QAudio::LogarithmicVolumeScale, QAudio::LinearVolumeScale)));
    player->setAudioOutput(sound);
    player->setVideoSink(sink);
    connect(sink, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &next) {
        if (const auto image = next.toImage(); !image.isNull()) {
            frame = image;
            update();
        }
    });
    connect(player, &QMediaPlayer::playbackStateChanged, this, &Viewer::tell);
    connect(player, &QMediaPlayer::durationChanged, this, [this](qint64 length) {
        seek->setRange(0, int(length));
        tell();
    });
    connect(player, &QMediaPlayer::positionChanged, this, [this](qint64 at) {
        if (!seek->isSliderDown())
            seek->setValue(int(at));
        tell();
    });
    connect(player, &QMediaPlayer::mediaStatusChanged, this, qOverload<>(&QWidget::update));
    connect(player, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString &why) {
        Journal::note("Images", "A video could not be played: " + why, "Warning");
        QTimer::singleShot(0, this, &Viewer::fallBack);
    });
    if (Prefs::get().proxyType)
        QTimer::singleShot(0, this, &Viewer::fallBack);
    else
        player->setSource(QUrl(address));
    player->play();
    tell();
}

void Viewer::fallBack()
{
    if (!player)
        return;
    if (whole) {
        problem = "This file couldn't be played. Use the browser button to open it there.";
        update();
        return;
    }
    whole = true;
    const int asked = current;
    Media::get().fetch(pictures[current].full, this, [this, asked](const QByteArray &got) {
        if (asked != current || !player)
            return;
        if (got.isEmpty()) {
            problem = "This file couldn't be downloaded.";
            update();
            return;
        }
        bytes = got;
        buffer.setData(bytes);
        buffer.open(QIODevice::ReadOnly);
        player->setSourceDevice(&buffer, QUrl("file:///" + QUrl(pictures[current].full).fileName()));
        player->play();
    });
}

void Viewer::toggle()
{
    if (!player)
        return;
    if (player->playbackState() == QMediaPlayer::PlayingState)
        player->pause();
    else
        player->play();
}

void Viewer::tell()
{
    const bool on = player && player->playbackState() == QMediaPlayer::PlayingState;
    start->setIcon(icon(on ? "pause" : "play"));
    speaker->setIcon(icon(sound && (sound->isMuted() || !volume->value()) ? "volume-off" : "volume-up"));
    clock->setText(player ? lasting(seek->isSliderDown() ? seek->sliderPosition() : player->position()) + " / " + lasting(player->duration()) : QString());
}

void Viewer::save()
{
    const auto &picture = pictures[current];
    const auto folder = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    const auto path = QFileDialog::getSaveFileName(this, "Save As", folder + "/" + QFileInfo(QUrl(picture.link.isEmpty() ? picture.full : picture.link).path()).fileName());
    if (path.isEmpty())
        return;
    Media::get().fetch(picture.full, this, [this, path](const QByteArray &got) {
        QSaveFile file(path);
        const bool good = !got.isEmpty() && file.open(QIODevice::WriteOnly) && file.write(got) == got.size() && file.commit();
        name->setText(good ? "Saved to " + path : QString("Couldn't save this file."));
    });
}

void Viewer::browse()
{
    const auto &picture = pictures[current];
    const auto link = picture.link.isEmpty() ? picture.full : picture.link;
    if (link.startsWith("https://") || link.startsWith("http://"))
        QDesktopServices::openUrl(QUrl(link));
}

QRectF Viewer::stage() const
{
    return QRectF(0, Bar, width(), height() - Bar - (bar->isHidden() ? 0 : Bar));
}

QSizeF Viewer::natural() const
{
    if (!frame.isNull())
        return frame.size();
    if (asset && asset->state == Asset::Ready && !asset->size().isEmpty())
        return asset->size();
    const QSizeF told(pictures[current].width, pictures[current].height);
    return told.isEmpty() && draft && draft->state == Asset::Ready ? QSizeF(draft->size()) : told;
}

QRectF Viewer::place() const
{
    const auto size = natural();
    const auto room = stage().adjusted(12, 12, -12, -12);
    if (size.isEmpty())
        return {};
    const double ratio = devicePixelRatioF(), fit = qMin(room.width() / size.width(), room.height() / size.height());
    const double usual = qMin(fit, pictures[current].clip || pictures[current].video ? qMax(1.0, 2 / ratio) : 1.0);
    const auto shown = size * (zoom > 0 ? zoom : usual);
    return {room.center() - QPointF(shown.width(), shown.height()) / 2 + pan, shown};
}

void Viewer::zoomTo(double to, const QPointF &about)
{
    const auto old = place();
    if (old.isEmpty())
        return;
    const QPointF share((about.x() - old.x()) / old.width(), (about.y() - old.y()) / old.height());
    zoom = qBound(0.05, to, 12.0);
    const auto now = place();
    pan += about - (now.topLeft() + QPointF(share.x() * now.width(), share.y() * now.height()));
    update();
}

QRect Viewer::arrow(bool next) const
{
    const auto room = stage().toRect();
    return {next ? room.right() - 51 : 8, room.center().y() - 30, 44, 60};
}

void Viewer::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    const auto &l = look();
    auto shade = mix(l.base, Qt::black, l.light ? 0.1 : 0.45);
    shade.setAlpha(242);
    painter.fillRect(rect(), shade);
    painter.setClipRect(stage());
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const auto box = place();
    const bool sharp = asset && asset->state == Asset::Ready && !asset->size().isEmpty();
    if (!frame.isNull())
        painter.drawImage(box, frame);
    else if (sharp && zoom <= 0)
        drawFitted(painter, box, asset);
    else if (sharp)
        painter.drawPixmap(box, asset->frame(), QRectF());
    else if (draft && draft->state == Asset::Ready && !draft->size().isEmpty())
        painter.drawPixmap(box, draft->frame(), QRectF());
    if (asset && asset->state == Asset::Ready && !sharp)
        asset->frame();
    auto note = problem;
    if (note.isEmpty() && asset && asset->state == Asset::Failed)
        note = "This picture couldn't be loaded.";
    if (note.isEmpty() && asset && asset->state == Asset::Loading && !(draft && draft->state == Asset::Ready))
        note = "Loading";
    if (note.isEmpty() && player && frame.isNull())
        note = player->hasAudio() && !player->hasVideo() && player->duration() > 0 ? name->text() : QString("Loading");
    if (!note.isEmpty()) {
        const auto size = QSizeF(painter.fontMetrics().horizontalAdvance(note) + 28, 32);
        const QRectF back(stage().center() - QPointF(size.width(), size.height()) / 2, size);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(l.window);
        painter.drawRoundedRect(back, 4, 4);
        painter.setPen(l.text);
        painter.drawText(back, Qt::AlignCenter, note);
    }
    painter.setRenderHint(QPainter::Antialiasing);
    for (const bool next : {false, true}) {
        if (next ? current + 1 >= pictures.size() : current < 1)
            continue;
        const QRectF spot = arrow(next);
        painter.setPen(Qt::NoPen);
        painter.setBrush(spot.contains(last) ? l.raised : l.window);
        painter.drawRoundedRect(spot, 4, 4);
        painter.setPen(QPen(l.text, 2.5));
        const double side = next ? -5 : 5;
        painter.drawPolyline(QPolygonF({spot.center() + QPointF(side, -10), spot.center() + QPointF(-side, 0), spot.center() + QPointF(side, 10)}));
    }
}

void Viewer::resizeEvent(QResizeEvent *)
{
    top->setGeometry(0, 0, width(), Bar);
    bar->setGeometry(0, height() - Bar, width(), Bar);
}

bool Viewer::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == parentWidget() && event->type() == QEvent::Resize)
        setGeometry(parentWidget()->rect());
    return QWidget::eventFilter(watched, event);
}

void Viewer::mousePressEvent(QMouseEvent *event)
{
    pressed = last = event->pos();
    moved = false;
    holding = event->button() == Qt::LeftButton;
}

void Viewer::mouseMoveEvent(QMouseEvent *event)
{
    const auto by = event->pos() - last;
    last = event->pos();
    if (holding && (last - pressed).manhattanLength() > 5)
        moved = true;
    if (holding && moved && !pictures[current].clip)
        pan += by;
    update();
}

void Viewer::mouseReleaseEvent(QMouseEvent *event)
{
    holding = false;
    if (event->button() != Qt::LeftButton || moved)
        return;
    const auto at = event->pos();
    if (current > 0 && arrow(false).contains(at))
        show(current - 1);
    else if (current + 1 < pictures.size() && arrow(true).contains(at))
        show(current + 1);
    else if (!place().contains(at) && !(pictures[current].clip && frame.isNull()))
        close();
    else if (pictures[current].clip)
        toggle();
    else if (zoom > 0) {
        zoom = 0;
        pan = {};
        update();
    } else {
        zoomTo(qMax(1.0, place().width() / qMax(1.0, natural().width()) * 2), at);
    }
}

void Viewer::wheelEvent(QWheelEvent *event)
{
    event->accept();
    const double turn = event->angleDelta().y() / 120.0;
    if (pictures[current].clip) {
        volume->setValue(volume->value() + int(turn * 5));
        return;
    }
    const auto size = natural();
    if (!size.isEmpty())
        zoomTo(place().width() / size.width() * std::pow(1.2, turn), event->position());
}

void Viewer::keyPressEvent(QKeyEvent *event)
{
    const auto jump = [this](int by) { player->setPosition(qBound(qint64(0), player->position() + by, player->duration())); };
    switch (event->key()) {
    case Qt::Key_Escape: close(); break;
    case Qt::Key_Space: toggle(); break;
    case Qt::Key_Left: player && pictures.size() == 1 ? jump(-5000) : show(current - 1); break;
    case Qt::Key_Right: player && pictures.size() == 1 ? jump(5000) : show(current + 1); break;
    default: break;
    }
}

void Viewer::contextMenuEvent(QContextMenuEvent *event)
{
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(icon("download"), "Save As...", this, &Viewer::save);
    menu->addAction(icon("external-link-alt"), "Open in Web Browser", this, &Viewer::browse);
    menu->popup(event->globalPos());
}
