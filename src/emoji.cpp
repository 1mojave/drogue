#include "emoji.h"

#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPixmapCache>

namespace {

struct Set {
    QList<Glyph> glyphs;
    QHash<QString, Glyph> byText, byName;
    qsizetype longest = 0;
};

QString textOf(const QString &codes)
{
    QString out;
    for (const auto &code : codes.split('-', Qt::SkipEmptyParts))
        out += QChar::fromUcs4(code.toUInt(nullptr, 16));
    return out;
}

const Set &set()
{
    static const Set made = [] {
        Set s;
        QFile file(":/emoji.json");
        if (!file.open(QIODevice::ReadOnly))
            return s;
        for (const auto &row : QJsonDocument::fromJson(file.readAll()).array()) {
            Glyph glyph{textOf(row[0].toString()), row[2].toString(), {}, row[3].toInt(), row[4].toInt()};
            for (const QJsonValue name : row[1].toArray())
                glyph.names << name.toString();
            const auto add = [&](const QString &text, const Glyph &to) {
                if (!text.isEmpty()) {
                    s.byText.insert(text, to);
                    s.longest = qMax(s.longest, text.size());
                }
            };
            add(glyph.text, glyph);
            add(textOf(row[5].toString()), glyph);
            for (const QJsonValue skin : row[6].toArray()) {
                auto other = glyph;
                other.text = textOf(skin[0].toString());
                other.x = skin[1].toInt();
                other.y = skin[2].toInt();
                add(other.text, other);
            }
            for (const auto &name : glyph.names)
                s.byName.insert(name, glyph);
            if (glyph.category != "Component")
                s.glyphs << glyph;
        }
        return s;
    }();
    return made;
}

}

const QList<Glyph> &EmojiSet::all()
{
    return set().glyphs;
}

const Glyph *EmojiSet::find(const QString &text)
{
    const auto found = set().byText.constFind(text);
    if (found != set().byText.constEnd())
        return &*found;
    const auto bare = set().byText.constFind(QString(text).remove(QChar(0xfe0f)));
    return bare != set().byText.constEnd() ? &*bare : nullptr;
}

const Glyph *EmojiSet::named(const QString &name)
{
    const auto found = set().byName.constFind(name);
    return found != set().byName.constEnd() ? &*found : nullptr;
}

const Glyph *EmojiSet::match(QStringView text, int &length)
{
    if (text.isEmpty() || text[0].unicode() < 0x23 || (text[0].isLetter() && text[0].unicode() < 0x2000))
        return nullptr;
    for (qsizetype size = qMin(set().longest, text.size()); size > 0; --size) {
        const auto found = set().byText.constFind(text.first(size).toString());
        if (found == set().byText.constEnd())
            continue;
        if (size == 1 && text[0].unicode() < 0x2000)
            return nullptr;
        length = int(size);
        if (text.size() > size && text[size].unicode() == 0xfe0f)
            ++length;
        return &*found;
    }
    return nullptr;
}

QPixmap EmojiSet::pixmap(const Glyph &glyph, int size)
{
    static const QImage sheet(":/emoji.png");
    const double ratio = qGuiApp->devicePixelRatio();
    const auto key = QString("emoji:%1:%2:%3:%4").arg(glyph.x).arg(glyph.y).arg(size).arg(ratio);
    QPixmap out;
    if (!QPixmapCache::find(key, &out)) {
        const int real = qRound(size * ratio);
        out = QPixmap::fromImage(sheet.copy(glyph.x * 66 + 1, glyph.y * 66 + 1, 64, 64).convertToFormat(QImage::Format_ARGB32_Premultiplied).scaled(real, real, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        out.setDevicePixelRatio(ratio);
        QPixmapCache::insert(key, out);
    }
    return out;
}
