#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>

class QScrollBar;

class Glide : public QObject {
    Q_OBJECT

public:
    explicit Glide(QObject *parent);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Move {
        QPointer<QScrollBar> bar;
        double at = 0, to = 0;
        int set = 0;
    };
    void push(QScrollBar *bar, double by, bool soft);
    void step();
    QList<Move> moves;
    QTimer timer;
    QElapsedTimer clock;
};
