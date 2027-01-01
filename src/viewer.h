#pragma once

#include <QAudioOutput>
#include <QLabel>
#include <QMediaPlayer>
#include <QPointer>
#include <QSlider>
#include <QToolButton>
#include <QVideoSink>

#include "media.h"
#include "model.h"

class Viewer : public QWidget {
    Q_OBJECT

public:
    static Viewer *open(QWidget *from, const QList<Picture> &pictures, int chosen);
    QMediaPlayer *playing() const { return player; }

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    Viewer(QWidget *window, const QList<Picture> &pictures);
    ~Viewer() override;
    void show(int index);
    void play(const QString &address);
    void fallBack();
    void stop();
    void toggle();
    void tell();
    void save();
    void browse();
    QRectF stage() const;
    QRectF place() const;
    QSizeF natural() const;
    QRect arrow(bool next) const;
    void zoomTo(double to, const QPointF &about);

    const QList<Picture> pictures;
    int current = -1;
    double zoom = 0;
    QPointF pan;
    QPoint pressed, last;
    bool moved = false, holding = false;
    QString problem;
    QPointer<Asset> asset, draft;
    QImage frame;
    QMediaPlayer *player = nullptr;
    QAudioOutput *sound = nullptr;
    QVideoSink *sink = nullptr;
    QByteArray bytes;
    QBuffer buffer;
    bool whole = false;
    QWidget *top, *bar;
    QLabel *name, *clock;
    QToolButton *start, *speaker;
    QSlider *seek, *volume;
    QPointer<QWidget> before;
};
