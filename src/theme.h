#pragma once

#include <QColor>
#include <QIcon>
#include <QPainter>
#include <QPalette>

struct Look {
    QColor window, base, alternate, text, highlight, highlighted, line, edge, raised, hollow, dim, faint, shade;
    bool light = false;
};

const Look &look();
void applyTheme(const QString &name);
QStringList themeNames();
QColor mix(const QColor &a, const QColor &b, double t);
QColor readable(int color);
QColor statusColor(const QString &status);

void drawIcon(QPainter &painter, const QRectF &box, const QString &name, const QColor &color);
QIcon icon(const QString &name);
void drawBadge(QPainter &painter, const QPointF &center, int count, bool inverted = false);
void drawRing(QPainter &painter, const QRectF &box, const QColor &color);
