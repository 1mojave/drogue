#pragma once

#include <QColor>
#include <QFont>
#include <QSet>
#include <QTextDocument>
#include <QTextFormat>
#include <functional>

#include "model.h"

namespace Markup {

enum Property { EmojiKey = QTextFormat::UserProperty + 1, EmojiSize, CodeBlock, Quote };
constexpr int EmojiObject = QTextFormat::UserObject + 1;

struct Style {
    QFont font, code;
    QColor text, dim, hidden;
    int emoji = 28;
    bool markdown = true;
    QSet<int> shown;
    std::function<QString(Id)> user = [](Id id) { return QString::number(id); };
    std::function<QString(Id)> channel = [](Id id) { return QString::number(id); };
    std::function<QString(Id)> role = [](Id id) { return QString::number(id); };
    std::function<int(QStringView)> unicode = [](QStringView) { return 0; };
};

void build(QTextDocument &doc, const QString &text, const Style &style);
QString plain(const QTextCursor &cursor);
QString flat(const QString &text, const Style &style);
QString when(qint64 seconds, QChar style);

}
