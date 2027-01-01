#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <optional>

struct FavoriteGif {
    QString url, src;
    bool video = false;
    int width = 0, height = 0;
    quint32 order = 0;
    bool operator==(const FavoriteGif &) const = default;
};

namespace Proto {
std::optional<QList<FavoriteGif>> favorites(const QByteArray &settings);
std::optional<QByteArray> withFavorite(const QByteArray &settings, const FavoriteGif &gif, bool add);
}
