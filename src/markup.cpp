#include "markup.h"

#include <QDateTime>
#include <QLocale>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>

namespace {

using Markup::Style;

constexpr int Deepest = 12;

struct Writer {
    QTextCursor at;
    const Style &style;
    int spoilers = 0, depth = 0;

    void emoji(const QString &key, const QString &name, QTextCharFormat format)
    {
        format.setObjectType(Markup::EmojiObject);
        format.setProperty(Markup::EmojiKey, key);
        format.setProperty(Markup::EmojiSize, style.emoji);
        format.setVerticalAlignment(QTextCharFormat::AlignMiddle);
        format.setToolTip(name);
        at.insertText(QString(QChar::ObjectReplacementCharacter), format);
    }

    void mention(const QString &text, const QString &link, QTextCharFormat format)
    {
        format.setFontWeight(QFont::Bold);
        if (!link.isEmpty()) {
            format.setAnchor(true);
            format.setAnchorHref(link);
        }
        at.insertText(text, format);
    }

    void link(const QString &label, const QString &to, QTextCharFormat format)
    {
        format.setAnchor(true);
        format.setAnchorHref(to);
        format.setFontUnderline(true);
        if (label != to)
            format.setToolTip(to);
        at.insertText(label, format);
    }

    void code(const QString &text, QTextCharFormat format)
    {
        format.setFontFamilies(style.code.families());
        format.setFontFixedPitch(true);
        format.setFontPointSize(style.code.pointSizeF());
        at.insertText(text, format);
    }

    static QRegularExpressionMatch here(const QRegularExpression &pattern, const QString &text, qsizetype from)
    {
        return pattern.match(text, from, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
    }

    template <typename Flush>
    bool special(const QString &text, qsizetype &i, const QTextCharFormat &format, Flush flush)
    {
        static const QRegularExpression tag("<(?:(a?):(\\w+):(\\d+)|(@[!&]?|#)(\\d+)|t:(-?\\d+)(?::([tTdDfFRsS]))?|(https?://[^\\s<>]+))>");
        const auto m = here(tag, text, i);
        if (!m.hasMatch())
            return false;
        flush();
        if (!m.captured(3).isEmpty()) {
            emoji(m.captured(1) + ":" + m.captured(3), ":" + m.captured(2) + ":", format);
        } else if (!m.captured(5).isEmpty()) {
            const Id id = m.captured(5).toULongLong();
            if (m.captured(4) == "#")
                mention(style.channel(id), "channel:" + m.captured(5), format);
            else if (m.captured(4) == "@&")
                mention("@" + style.role(id), {}, format);
            else
                mention("@" + style.user(id), "user:" + m.captured(5), format);
        } else if (!m.captured(6).isEmpty()) {
            at.insertText(Markup::when(m.captured(6).toLongLong(), m.captured(7).isEmpty() ? QChar('f') : m.captured(7)[0]), format);
        } else {
            link(m.captured(8), m.captured(8), format);
        }
        i = m.capturedEnd();
        return true;
    }

    template <typename Flush>
    bool address(const QString &text, qsizetype &i, const QTextCharFormat &format, Flush flush)
    {
        static const QRegularExpression pattern("https?://[^\\s<]+");
        const auto m = here(pattern, text, i);
        if (!m.hasMatch() || format.isAnchor())
            return false;
        auto found = m.captured();
        while (!found.isEmpty() && (QString(".,:;\"'!?*_~|").contains(found.back()) || (found.back() == ')' && found.count(')') > found.count('('))))
            found.chop(1);
        if (found.size() < 9)
            return false;
        flush();
        link(found, found, format);
        i += found.size();
        return true;
    }

    static bool letter(const QString &text, qsizetype at)
    {
        return at >= 0 && at < text.size() && (text[at].isLetterOrNumber() || text[at] == '_');
    }

    static qsizetype closing(const QString &text, qsizetype from, QChar mark, bool pair)
    {
        const auto is = [&](qsizetype at) { return at < text.size() && text[at] == mark; };
        if (pair) {
            for (qsizetype n = from + 3; n + 1 < text.size(); ++n)
                if (is(n) && is(n + 1) && !((mark == '*' || mark == '_') && is(n + 2)))
                    return n;
            return -1;
        }
        if (mark == '*' ? from + 1 >= text.size() || text[from + 1].isSpace() : mark != '_' || letter(text, from - 1))
            return -1;
        for (qsizetype n = from + 1; n < text.size(); ++n) {
            if (!is(n))
                continue;
            if (is(n + 1)) {
                ++n;
                continue;
            }
            return n > from + 1 && (mark == '*' ? !text[n - 1].isSpace() : !letter(text, n + 1)) ? n : -1;
        }
        return -1;
    }

    template <typename Flush>
    bool wrapped(const QString &text, qsizetype &i, const QTextCharFormat &format, Flush flush)
    {
        const QChar mark = text[i];
        for (const bool pair : {true, false}) {
            if (pair && (i + 1 >= text.size() || text[i + 1] != mark))
                continue;
            const auto end = closing(text, i, mark, pair);
            if (end < 0)
                continue;
            const int width = pair ? 2 : 1;
            const auto content = text.mid(i + width, end - i - width);
            flush();
            auto inner = format;
            switch (pair ? mark.unicode() : 0) {
            case '*': inner.setFontWeight(QFont::Bold); break;
            case '_': inner.setFontUnderline(true); break;
            case '~': inner.setFontStrikeOut(true); break;
            case '|': {
                const int number = spoilers++;
                if (!style.shown.contains(number)) {
                    inner.setForeground(style.hidden);
                    inner.setBackground(style.hidden);
                    inner.setAnchor(true);
                    inner.setAnchorHref(QString("spoiler:%1").arg(number));
                    QString cover;
                    for (QChar hidden : content)
                        cover += hidden == '\n' ? QChar(QChar::LineSeparator) : QChar(0x2003);
                    at.insertText(cover, inner);
                    i = end + width;
                    return true;
                }
                inner.setBackground(QColor(128, 128, 128, 50));
                break;
            }
            default: inner.setFontItalic(true); break;
            }
            ++depth;
            inlines(content, inner);
            --depth;
            i = end + width;
            return true;
        }
        return false;
    }

    void inlines(const QString &text, const QTextCharFormat &format)
    {
        static const QRegularExpression named("\\[([^\\[\\]\\n]+)\\]\\(<?(https?://[^\\s()<>]+(?:\\([^\\s()]*\\))?[^\\s()<>]*)>?\\)");
        static const QString escapes = "\\*_~|`<>[]()#-.!:@";
        QString held;
        const auto flush = [&] {
            if (!held.isEmpty())
                at.insertText(held, format);
            held.clear();
        };
        for (qsizetype i = 0; i < text.size();) {
            const QChar c = text[i];
            if (style.markdown && c == '\\' && i + 1 < text.size() && escapes.contains(text[i + 1])) {
                held += text[i + 1];
                i += 2;
                continue;
            }
            if (c == '`') {
                const auto run = [&](qsizetype from) {
                    qsizetype n = from;
                    while (n < text.size() && text[n] == '`')
                        ++n;
                    return n - from;
                };
                const auto width = run(i);
                qsizetype end = text.indexOf('`', i + width);
                while (end >= 0 && run(end) != width)
                    end = text.indexOf('`', end + run(end));
                if (end >= 0) {
                    flush();
                    code(text.mid(i + width, end - i - width), format);
                    i = end + width;
                } else {
                    held += text.mid(i, width);
                    i += width;
                }
                continue;
            }
            if (c == '<' && special(text, i, format, flush))
                continue;
            if (c == 'h' && address(text, i, format, flush))
                continue;
            if (style.markdown && c == '[') {
                const auto m = here(named, text, i);
                if (m.hasMatch()) {
                    flush();
                    link(m.captured(1), m.captured(2), format);
                    i = m.capturedEnd();
                    continue;
                }
            }
            if (style.markdown && depth < Deepest && (c == '*' || c == '_' || c == '~' || c == '|') && wrapped(text, i, format, flush))
                continue;
            if (c == '@' && (QStringView(text).sliced(i).startsWith(u"@everyone") || QStringView(text).sliced(i).startsWith(u"@here"))) {
                const auto word = text[i + 1] == 'e' ? QString("@everyone") : QString("@here");
                flush();
                mention(word, {}, format);
                i += word.size();
                continue;
            }
            if (const int length = style.unicode(QStringView(text).sliced(i))) {
                flush();
                emoji("u" + text.mid(i, length), text.mid(i, length), format);
                i += length;
                continue;
            }
            held += c == '\n' ? QChar(QChar::LineSeparator) : c;
            ++i;
        }
        flush();
    }

    void block(const QTextBlockFormat &format, bool &first)
    {
        if (first)
            at.setBlockFormat(format);
        else
            at.insertBlock(format, QTextCharFormat());
        first = false;
    }

    QTextBlockFormat plainBlock(bool quoted) const
    {
        QTextBlockFormat format;
        if (quoted) {
            format.setLeftMargin(10);
            format.setProperty(Markup::Quote, true);
        }
        return format;
    }

    void lines(const QString &text, bool &first, bool quoted = false)
    {
        QTextCharFormat base;
        base.setForeground(style.text);
        if (!style.markdown) {
            block(plainBlock(false), first);
            inlines(text, base);
            return;
        }
        static const QRegularExpression heading("^(#{1,3}|-#) +(.+)$"), bullet("^( *)(?:[-*]|(\\d+)\\.) +(.+)$");
        const auto rows = text.split('\n');
        QStringList run;
        const auto flush = [&] {
            if (run.isEmpty())
                return;
            block(plainBlock(quoted), first);
            inlines(run.join('\n'), base);
            run.clear();
        };
        for (qsizetype n = 0; n < rows.size(); ++n) {
            const auto &row = rows[n];
            if (!quoted && row.startsWith(">>> ")) {
                flush();
                lines(QStringList(rows.mid(n)).join('\n').mid(4), first, true);
                return;
            }
            if (!quoted && row.startsWith("> ")) {
                flush();
                QStringList inside;
                for (; n < rows.size() && (rows[n].startsWith("> ") || rows[n] == ">"); ++n)
                    inside << rows[n].mid(2);
                --n;
                lines(inside.join('\n'), first, true);
                continue;
            }
            if (const auto m = heading.match(row); m.hasMatch()) {
                flush();
                block(plainBlock(quoted), first);
                auto format = base;
                const auto level = m.captured(1);
                if (level == "-#") {
                    format.setForeground(style.dim);
                    format.setFontPointSize(style.font.pointSizeF() * 0.85);
                } else {
                    format.setFontWeight(QFont::Bold);
                    format.setFontPointSize(style.font.pointSizeF() * (level.size() == 1 ? 1.5 : level.size() == 2 ? 1.28 : 1.1));
                }
                inlines(m.captured(2), format);
                continue;
            }
            if (const auto m = bullet.match(row); m.hasMatch()) {
                flush();
                auto format = plainBlock(quoted);
                format.setLeftMargin(format.leftMargin() + 14 + 12 * qMin(4, int(m.captured(1).size()) / 2));
                format.setTextIndent(-12);
                block(format, first);
                at.insertText(m.captured(2).isEmpty() ? QString(QChar(0x2022)) + "  " : m.captured(2) + ". ", base);
                inlines(m.captured(3), base);
                continue;
            }
            run << row;
        }
        flush();
    }

    void fence(const QString &language, const QString &body, bool &first)
    {
        QTextBlockFormat format;
        format.setProperty(Markup::CodeBlock, true);
        format.setLeftMargin(5);
        format.setRightMargin(5);
        QTextCharFormat letters;
        letters.setForeground(style.text);
        block(format, first);
        if (!language.isEmpty()) {
            auto label = letters;
            label.setForeground(style.dim);
            code(language, label);
            at.insertText(QString(QChar(QChar::LineSeparator)), letters);
        }
        code(QString(body).replace('\n', QChar(QChar::LineSeparator)), letters);
    }
};

}

void Markup::build(QTextDocument &doc, const QString &text, const Style &style)
{
    doc.clear();
    doc.setUndoRedoEnabled(false);
    doc.setDocumentMargin(0);
    doc.setDefaultFont(style.font);
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    doc.setDefaultTextOption(option);
    Writer writer{QTextCursor(&doc), style};
    bool first = true;
    qsizetype from = 0;
    const auto trimmed = [](QString part, bool start, bool end) {
        if (start && part.startsWith('\n'))
            part.remove(0, 1);
        if (end && part.endsWith('\n'))
            part.chop(1);
        return part;
    };
    static const QRegularExpression language("^[\\w+#.-]{1,24}$");
    for (qsizetype start = text.indexOf("```"); start >= 0;) {
        const auto end = text.indexOf("```", start + 3);
        if (end < 0)
            break;
        auto rows = text.mid(start + 3, end - start - 3).split('\n');
        const auto named = rows.size() > 1 && language.match(rows.first()).hasMatch() ? rows.takeFirst() : QString();
        while (!rows.isEmpty() && rows.first().trimmed().isEmpty())
            rows.removeFirst();
        while (!rows.isEmpty() && rows.last().trimmed().isEmpty())
            rows.removeLast();
        if (rows.isEmpty()) {
            start = end;
            continue;
        }
        const auto before = trimmed(text.mid(from, start - from), from > 0, true);
        if (!before.isEmpty())
            writer.lines(before, first);
        writer.fence(named, rows.join('\n'), first);
        from = end + 3;
        start = text.indexOf("```", from);
    }
    const auto rest = trimmed(text.mid(from), from > 0, false);
    if (!rest.isEmpty())
        writer.lines(rest, first);
}

QString Markup::plain(const QTextCursor &cursor)
{
    QString out;
    const int from = cursor.selectionStart(), to = cursor.selectionEnd();
    for (auto block = cursor.document()->findBlock(from); block.isValid() && block.position() < to; block = block.next()) {
        if (!out.isEmpty())
            out += '\n';
        for (auto part = block.begin(); !part.atEnd(); ++part) {
            const auto piece = part.fragment();
            const int start = qMax(from, piece.position()), end = qMin(to, piece.position() + piece.length());
            if (start >= end)
                continue;
            if (piece.charFormat().objectType() == EmojiObject)
                out += piece.charFormat().toolTip().repeated(end - start);
            else
                out += piece.text().mid(start - piece.position(), end - start).replace(QChar(QChar::LineSeparator), '\n');
        }
    }
    return out;
}

QString Markup::flat(const QString &text, const Style &style)
{
    QTextDocument doc;
    auto simple = style;
    simple.unicode = [](QStringView) { return 0; };
    build(doc, text, simple);
    QTextCursor all(&doc);
    all.select(QTextCursor::Document);
    return plain(all).simplified();
}

QString Markup::when(qint64 seconds, QChar style)
{
    const auto at = QDateTime::fromSecsSinceEpoch(seconds);
    const QLocale locale;
    switch (style.unicode()) {
    case 't': return locale.toString(at.time(), QLocale::ShortFormat);
    case 'T': return at.toString("HH:mm:ss");
    case 'd': return locale.toString(at.date(), QLocale::ShortFormat);
    case 'D': return locale.toString(at.date(), "d MMMM yyyy");
    case 'F': return locale.toString(at.date(), "dddd, d MMMM yyyy") + " " + locale.toString(at.time(), QLocale::ShortFormat);
    case 'R': {
        const qint64 away = QDateTime::currentDateTime().secsTo(at), size = qAbs(away);
        static const std::pair<qint64, const char *> units[] = {{31536000, "year"}, {2592000, "month"}, {86400, "day"}, {3600, "hour"}, {60, "minute"}, {1, "second"}};
        for (const auto &[length, name] : units)
            if (size >= length) {
                const auto count = size / length;
                const auto words = QString("%1 %2%3").arg(count).arg(name, count == 1 ? "" : "s");
                return away > 0 ? "in " + words : words + " ago";
            }
        return "now";
    }
    default: return locale.toString(at.date(), "d MMMM yyyy") + " " + locale.toString(at.time(), QLocale::ShortFormat);
    }
}
