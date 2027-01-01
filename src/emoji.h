#pragma once

#include <QHash>
#include <QList>
#include <QPixmap>
#include <QStringList>

struct Glyph {
    QString text, category;
    QStringList names;
    int x = 0, y = 0;
};

namespace EmojiSet {
const QList<Glyph> &all();
const Glyph *find(const QString &text);
const Glyph *named(const QString &name);
const Glyph *match(QStringView text, int &length);
QPixmap pixmap(const Glyph &glyph, int size);
}
