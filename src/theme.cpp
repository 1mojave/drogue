#include "theme.h"

#include <QApplication>
#include <QFile>
#include <QIconEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainterPath>
#include <QRegularExpression>
#include <QStyleFactory>

#include "phantomstyle.h"

static Look current;

const Look &look()
{
    return current;
}

QColor mix(const QColor &a, const QColor &b, double t)
{
    const auto at = [t](int x, int y) { return int(x + (y - x) * t + 0.5); };
    return {at(a.red(), b.red()), at(a.green(), b.green()), at(a.blue(), b.blue())};
}

QStringList themeNames()
{
    return {"Carbon", "Polar", "Stealth", "Sakura"};
}

void applyTheme(const QString &name)
{
    Look l;
    if (name == "Stealth")
        l = {0x1e1f20, 0x171819, 0x131316, 0xd4d1d0, 0xd3d2d0, 0x2d2c27};
    else if (name == "Polar")
        l = {0xdddde2, 0xfbfcfe, 0xeaeaee, 0x121218, 0x5a616f, 0xffffff};
    else if (name == "Sakura")
        l = {0xf8edf2, 0xfff7fc, 0xf2eaed, 0x181212, 0x9c769c, 0xffffff};
    else
        l = {0x3c3d40, 0x2e2f31, 0x29292b, 0xd0d1d4, 0xbfc7d5, 0x2d2c27};
    l.light = l.base.lightness() > 128;
    l.line = l.window.darker(l.light ? 112 : 143);
    l.edge = mix(l.base, Qt::black, l.light ? 0.08 : 0.13);
    l.raised = l.light ? l.window.darker(104) : mix(l.window, Qt::white, 0.075);
    l.hollow = mix(l.alternate, l.window, 0.42);
    l.dim = mix(l.text, l.base, 0.42);
    l.faint = mix(l.text, l.base, 0.82);
    l.shade = l.light ? QColor(0, 0, 0, 16) : QColor(0, 0, 0, 30);
    current = l;

    QPalette p;
    p.setColor(QPalette::Window, l.window);
    p.setColor(QPalette::WindowText, l.text);
    p.setColor(QPalette::Base, l.base);
    p.setColor(QPalette::AlternateBase, l.alternate);
    p.setColor(QPalette::ToolTipBase, l.window);
    p.setColor(QPalette::ToolTipText, l.text);
    p.setColor(QPalette::Text, l.text);
    p.setColor(QPalette::Button, l.raised);
    p.setColor(QPalette::ButtonText, l.text);
    p.setColor(QPalette::BrightText, l.light ? Qt::black : Qt::white);
    p.setColor(QPalette::Light, l.window.lighter(130));
    p.setColor(QPalette::Midlight, l.window.lighter(115));
    p.setColor(QPalette::Mid, l.window.darker(130));
    p.setColor(QPalette::Dark, l.window.darker(160));
    p.setColor(QPalette::Shadow, Qt::black);
    p.setColor(QPalette::Highlight, l.highlight);
    p.setColor(QPalette::HighlightedText, l.highlighted);
    p.setColor(QPalette::Link, l.text);
    p.setColor(QPalette::LinkVisited, l.text);
    p.setColor(QPalette::PlaceholderText, l.dim);
    const auto off = mix(l.text, l.window, 0.55);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::HighlightedText})
        p.setColor(QPalette::Disabled, role, off);
    p.setColor(QPalette::Disabled, QPalette::Highlight, mix(l.highlight, l.window, 0.6));
    if (!qobject_cast<PhantomStyle *>(qApp->style()))
        QApplication::setStyle(new PhantomStyle);
    QApplication::setPalette(p);
}

QColor readable(int color)
{
    const QColor c(QRgb(color) | 0xff000000);
    const double luma = 0.299 * c.red() + 0.587 * c.green() + 0.114 * c.blue();
    if (current.light && luma > 130)
        return mix(c, Qt::black, 0.45);
    if (!current.light && luma < 90)
        return mix(c, Qt::white, 0.45);
    return c;
}

QColor statusColor(const QString &status)
{
    if (status == "online")
        return 0x43b581;
    if (status == "idle")
        return 0xfaa61a;
    if (status == "dnd")
        return 0xf04747;
    return 0x808080;
}

static QPainterPath pathOf(const QString &text)
{
    static const QRegularExpression pattern("([MmZzLlHhVvCcSsQqTtAa])|([-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][-+]?\\d+)?)");
    QPainterPath path;
    QPointF at, start, handle;
    QChar kind, before;
    QList<double> n;
    const auto needs = [](QChar c) {
        switch (c.toLower().unicode()) {
        case 'm': case 'l': case 't': return 2;
        case 'h': case 'v': return 1;
        case 'c': return 6;
        case 's': case 'q': return 4;
        case 'a': return 7;
        default: return 0;
        }
    };
    const auto arc = [&](double rx, double ry, double turn, bool large, bool sweep, QPointF to) {
        if (at == to || rx == 0 || ry == 0) {
            path.lineTo(to);
            return;
        }
        QTransform spin;
        spin.rotate(-turn);
        const QPointF half = spin.map((at - to) / 2);
        const double fit = half.x() * half.x() / (rx * rx) + half.y() * half.y() / (ry * ry);
        if (fit > 1) {
            rx *= std::sqrt(fit);
            ry *= std::sqrt(fit);
        }
        const double a = rx * rx * half.y() * half.y() + ry * ry * half.x() * half.x();
        double f = std::sqrt(std::max(0.0, (rx * rx * ry * ry - a) / a));
        if (large == sweep)
            f = -f;
        const QPointF middle(f * rx * half.y() / ry, -f * ry * half.x() / rx);
        QTransform back;
        back.translate((at.x() + to.x()) / 2, (at.y() + to.y()) / 2);
        back.rotate(turn);
        const double from = std::atan2((half.y() - middle.y()) / ry, (half.x() - middle.x()) / rx);
        double span = std::atan2((-half.y() - middle.y()) / ry, (-half.x() - middle.x()) / rx) - from;
        if (sweep && span < 0)
            span += 2 * M_PI;
        if (!sweep && span > 0)
            span -= 2 * M_PI;
        const int parts = std::max(1, int(std::ceil(std::abs(span) / (M_PI / 2) - 1e-9)));
        const double step = span / parts, k = 4.0 / 3 * std::tan(step / 4);
        for (int i = 0; i < parts; ++i) {
            const double u = from + i * step, v = u + step;
            const auto put = [&](double x, double y) { return back.map(QPointF(middle.x() + rx * x, middle.y() + ry * y)); };
            path.cubicTo(put(std::cos(u) - k * std::sin(u), std::sin(u) + k * std::cos(u)), put(std::cos(v) + k * std::sin(v), std::sin(v) - k * std::cos(v)), put(std::cos(v), std::sin(v)));
        }
    };
    const auto run = [&] {
        const bool rel = kind.isLower();
        const QPointF o = rel ? at : QPointF();
        const auto point = [&](int i) { return o + QPointF(n[i], n[i + 1]); };
        const QPointF mirror = at * 2 - handle;
        QPointF to = at, next;
        switch (kind.toLower().unicode()) {
        case 'm':
            to = start = next = point(0);
            path.moveTo(to);
            kind = rel ? 'l' : 'L';
            break;
        case 'l': to = next = point(0); path.lineTo(to); break;
        case 'h': to = next = QPointF(o.x() + n[0], at.y()); path.lineTo(to); break;
        case 'v': to = next = QPointF(at.x(), o.y() + n[0]); path.lineTo(to); break;
        case 'c': next = point(2); to = point(4); path.cubicTo(point(0), next, to); break;
        case 's': next = point(0); to = point(2); path.cubicTo(QString("csCS").contains(before) ? mirror : at, next, to); break;
        case 'q': next = point(0); to = point(2); path.quadTo(next, to); break;
        case 't': next = QString("qtQT").contains(before) ? mirror : at; to = point(0); path.quadTo(next, to); break;
        case 'a': to = next = point(5); arc(std::abs(n[0]), std::abs(n[1]), n[2], n[3] != 0, n[4] != 0, to); break;
        default: break;
        }
        before = kind;
        at = to;
        handle = next;
        n.clear();
    };
    QString rest = text;
    static const QRegularExpression arcs("([aA])([^a-zA-Z]*)");
    for (auto match = arcs.match(rest); match.hasMatch(); match = arcs.match(rest, match.capturedEnd())) {
        static const QRegularExpression glued("([-+]?[\\d.]+[\\s,]*?[-+\\s,]?(?:\\d*\\.\\d+|\\d+)[\\s,]+[-+]?[\\d.]+[\\s,]+)([01])([01])(?=[-.\\d])");
        auto part = match.captured(2);
        const auto split = QString(part).replace(glued, "\\1\\2 \\3 ");
        if (split != part)
            rest.replace(match.capturedStart(2), match.capturedLength(2), split);
    }
    for (auto match = pattern.globalMatch(rest); match.hasNext();) {
        const auto m = match.next();
        if (m.hasCaptured(1)) {
            kind = m.captured(1)[0];
            n.clear();
            if (kind.toLower() == 'z') {
                path.closeSubpath();
                at = handle = start;
                before = kind;
            }
        } else {
            n << m.captured(2).toDouble();
            if (needs(kind) && n.size() == needs(kind))
                run();
        }
    }
    path.setFillRule(Qt::WindingFill);
    return path;
}

struct Shape {
    QSizeF size;
    QPainterPath path;
};

static const Shape &shape(const QString &name)
{
    static QHash<QString, Shape> shapes;
    if (shapes.isEmpty()) {
        QFile file(":/icons.json");
        if (!file.open(QIODevice::ReadOnly))
            qFatal("icons missing");
        const auto all = QJsonDocument::fromJson(file.readAll()).object();
        for (auto item = all.begin(); item != all.end(); ++item)
            shapes[item.key()] = {QSizeF(item.value()[0].toDouble(), item.value()[1].toDouble()), pathOf(item.value()[2].toString())};
    }
    return shapes[name];
}

void drawIcon(QPainter &painter, const QRectF &box, const QString &name, const QColor &color)
{
    const auto &found = shape(name);
    if (found.size.isEmpty())
        return;
    const double scale = qMin(box.width() / found.size.width(), box.height() / found.size.height());
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(box.center() - QPointF(found.size.width(), found.size.height()) * scale / 2);
    painter.scale(scale, scale);
    painter.fillPath(found.path, color);
    painter.restore();
}

class Engine : public QIconEngine {
public:
    explicit Engine(QString name) : name(std::move(name)) {}
    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State) override
    {
        const auto &l = look();
        const auto color = mode == QIcon::Disabled ? mix(l.text, l.window, 0.55) : mode == QIcon::Selected ? l.highlighted : l.text;
        drawIcon(*painter, rect, name, color);
    }
    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap out(size);
        out.fill(Qt::transparent);
        QPainter painter(&out);
        paint(&painter, QRect(QPoint(), size), mode, state);
        return out;
    }
    QIconEngine *clone() const override { return new Engine(name); }

private:
    QString name;
};

QIcon icon(const QString &name)
{
    return QIcon(new Engine(name));
}

void drawBadge(QPainter &painter, const QPointF &center, int count, bool inverted)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    auto font = painter.font();
    font.setBold(true);
    font.setPixelSize(11);
    painter.setFont(font);
    const auto text = count > 99 ? QString("99+") : QString::number(count);
    const double width = qMax(14.0, painter.fontMetrics().horizontalAdvance(text) + 7.0);
    const QRectF box(center.x() - width / 2, center.y() - 7, width, 14);
    painter.setPen(Qt::NoPen);
    painter.setBrush(inverted ? mix(look().highlight, look().base, 0.25) : look().text);
    painter.drawRoundedRect(box, 7, 7);
    painter.setPen(inverted ? look().highlighted : look().base);
    painter.drawText(box, Qt::AlignCenter, text);
    painter.restore();
}

void drawRing(QPainter &painter, const QRectF &box, const QColor &color)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const double width = box.width() * 0.115;
    painter.setPen(QPen(color, width));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(box.adjusted(width / 2 + 0.5, width / 2 + 0.5, -width / 2 - 0.5, -width / 2 - 0.5));
    painter.restore();
}
