#include "proto.h"

#include <algorithm>

namespace {

constexpr quint32 Favorites = 2;

struct Field {
    quint32 number;
    int wire;
    quint64 value = 0;
    QByteArray bytes;
};

using Fields = QList<Field>;

bool readNumber(QByteArrayView &data, quint64 &out)
{
    out = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        if (data.isEmpty())
            return false;
        const auto byte = quint8(data.front());
        data = data.sliced(1);
        out |= quint64(byte & 0x7f) << shift;
        if (!(byte & 0x80))
            return true;
    }
    return false;
}

std::optional<Fields> parse(QByteArrayView data)
{
    Fields out;
    while (!data.isEmpty()) {
        quint64 key, size;
        if (!readNumber(data, key))
            return {};
        Field field{quint32(key >> 3), int(key & 7)};
        switch (field.wire) {
        case 0:
            if (!readNumber(data, field.value))
                return {};
            out << field;
            continue;
        case 1: size = 8; break;
        case 2:
            if (!readNumber(data, size))
                return {};
            break;
        case 5: size = 4; break;
        default: return {};
        }
        if (size > quint64(data.size()))
            return {};
        field.bytes = data.first(qsizetype(size)).toByteArray();
        data = data.sliced(qsizetype(size));
        out << field;
    }
    return out;
}

void writeNumber(QByteArray &out, quint64 value)
{
    while (value >= 0x80) {
        out += char(quint8(value) | 0x80);
        value >>= 7;
    }
    out += char(value);
}

QByteArray write(const Fields &fields)
{
    QByteArray out;
    for (const auto &field : fields) {
        writeNumber(out, quint64(field.number) << 3 | quint64(field.wire));
        if (field.wire == 0)
            writeNumber(out, field.value);
        if (field.wire == 2)
            writeNumber(out, quint64(field.bytes.size()));
        out += field.bytes;
    }
    return out;
}

const Field *last(const Fields &fields, quint32 number, int wire)
{
    for (auto field = fields.rbegin(); field != fields.rend(); ++field)
        if (field->number == number && field->wire == wire)
            return &*field;
    return nullptr;
}

QByteArray bytes(const Fields &fields, quint32 number)
{
    const auto *field = last(fields, number, 2);
    return field ? field->bytes : QByteArray();
}

quint64 number(const Fields &fields, quint32 which)
{
    const auto *field = last(fields, which, 0);
    return field ? field->value : 0;
}

void put(Fields &fields, quint32 number, const QByteArray &bytes)
{
    for (auto field = fields.rbegin(); field != fields.rend(); ++field)
        if (field->number == number && field->wire == 2) {
            field->bytes = bytes;
            return;
        }
    fields << Field{number, 2, 0, bytes};
}

}

std::optional<QList<FavoriteGif>> Proto::favorites(const QByteArray &settings)
{
    const auto root = parse(settings);
    if (!root)
        return {};
    const auto section = parse(bytes(*root, Favorites));
    if (!section)
        return {};
    QList<FavoriteGif> out;
    for (const auto &field : *section) {
        if (field.number != 1 || field.wire != 2)
            continue;
        const auto entry = parse(field.bytes);
        if (!entry)
            return {};
        const auto detail = parse(bytes(*entry, 2));
        if (!detail)
            return {};
        out << FavoriteGif{QString::fromUtf8(bytes(*entry, 1)), QString::fromUtf8(bytes(*detail, 2)), number(*detail, 1) == 2,
                           int(number(*detail, 3)), int(number(*detail, 4)), quint32(number(*detail, 5))};
    }
    std::stable_sort(out.begin(), out.end(), [](auto &a, auto &b) { return a.order > b.order; });
    return out;
}

std::optional<QByteArray> Proto::withFavorite(const QByteArray &settings, const FavoriteGif &gif, bool add)
{
    const auto known = favorites(settings);
    auto root = parse(settings);
    if (!known || !root)
        return {};
    quint32 next = 1;
    for (const auto &item : *known)
        next = std::max(next, item.order + 1);
    auto section = parse(bytes(*root, Favorites));
    if (!section)
        return {};
    section->removeIf([&](const Field &field) {
        const auto entry = field.number == 1 && field.wire == 2 ? parse(field.bytes) : std::nullopt;
        return entry && QString::fromUtf8(bytes(*entry, 1)) == gif.url;
    });
    if (add) {
        const auto detail = write({{1, 0, gif.video ? 2u : 1u}, {2, 2, 0, gif.src.toUtf8()}, {3, 0, quint64(gif.width)}, {4, 0, quint64(gif.height)}, {5, 0, next}});
        *section << Field{1, 2, 0, write({{1, 2, 0, gif.url.toUtf8()}, {2, 2, 0, detail}})};
    }
    put(*root, Favorites, write(*section));
    return write(*root);
}
