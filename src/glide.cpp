#include "glide.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QPlainTextEdit>
#include <QScreen>
#include <QScrollBar>
#include <QWheelEvent>
#include <cmath>

#include "prefs.h"

Glide::Glide(QObject *parent) : QObject(parent)
{
    timer.setTimerType(Qt::PreciseTimer);
    connect(&timer, &QTimer::timeout, this, &Glide::step);
}

bool Glide::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Polish) {
        if (auto *list = qobject_cast<QAbstractItemView *>(watched)) {
            list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
            list->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        }
        return false;
    }
    if (event->type() != QEvent::Wheel || !watched->isWidgetType())
        return false;
    auto *area = qobject_cast<QAbstractScrollArea *>(watched->parent());
    auto *wheel = static_cast<QWheelEvent *>(event);
    if (!area || area->viewport() != watched || qobject_cast<QPlainTextEdit *>(area) || wheel->modifiers() & Qt::ControlModifier)
        return false;
    const auto &p = Prefs::get();
    const bool exact = !wheel->pixelDelta().isNull();
    const QPointF turn = exact ? QPointF(wheel->pixelDelta()) : QPointF(wheel->angleDelta()) / 120;
    const bool across = std::abs(turn.x()) > std::abs(turn.y());
    auto *bar = across ? area->horizontalScrollBar() : area->verticalScrollBar();
    if (bar->maximum() <= bar->minimum())
        return false;
    double by = across ? turn.x() : turn.y();
    if (!exact) {
        const int lines = QApplication::wheelScrollLines();
        by *= lines < 1 || lines > 100 ? bar->pageStep() * 0.9 : qMin(lines * 40.0, bar->pageStep() * 0.9);
    }
    by *= p.scrollSpeed;
    if (p.invertWheel && area->inherits("ChatView"))
        by = -by;
    push(bar, -by, p.smoothScroll && !exact);
    event->accept();
    return true;
}

void Glide::push(QScrollBar *bar, double by, bool soft)
{
    Move *move = nullptr;
    for (auto &known : moves)
        if (known.bar == bar)
            move = &known;
    if (!move) {
        moves << Move{bar, double(bar->value()), double(bar->value()), bar->value()};
        move = &moves.last();
    }
    if ((move->to - move->at) * by < 0)
        move->to = move->at;
    move->to = qBound(double(bar->minimum()), move->to + by, double(bar->maximum()));
    if (!soft) {
        move->at = move->to;
        move->set = qRound(move->to);
        bar->setValue(move->set);
    }
    if (!timer.isActive()) {
        const double rate = bar->screen() ? bar->screen()->refreshRate() : 60;
        clock.start();
        timer.start(qBound(4, int(1000 / qMax(30.0, rate)), 16));
    }
}

void Glide::step()
{
    const double share = 1 - std::exp(-clock.restart() / 55.0);
    for (int n = int(moves.size()) - 1; n >= 0; --n) {
        auto now = moves[n];
        if (!now.bar) {
            moves.removeAt(n);
            continue;
        }
        const int pushed = now.bar->value() - now.set;
        now.to = qBound(double(now.bar->minimum()), now.to + pushed, double(now.bar->maximum()));
        now.at += pushed;
        now.at += (now.to - now.at) * share;
        const bool done = std::abs(now.to - now.at) < 0.6;
        now.set = qRound(done ? now.to : now.at);
        moves[n] = now;
        const auto bar = now.bar;
        bar->setValue(now.set);
        if (n < moves.size() && moves[n].bar == bar) {
            if (done)
                moves.removeAt(n);
            else if (bar)
                moves[n].set = qBound(bar->minimum(), now.set, bar->maximum());
        }
    }
    if (moves.isEmpty())
        timer.stop();
}
