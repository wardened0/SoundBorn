#pragma once
#include "engine.h"
#include <random>

namespace Music {
QString normalize(QString value);
QString identity(const Map &track);
QStringList tags(const Map &track);
QString artistKey(const Map &track);
bool matches(const Map &source, const Map &candidate);
void remember(QSet<QString> &seen, const List &tracks);

struct Profile {
    QMap<QString, double> genres, artists;
    QStringList seeds;
    QSet<QString> known;
    QStringList styles() const;
    void add(const Map &track, double weight);
    static Profile build(const List &history, const List &likes, int days, qint64 now, unsigned seed);
    List rank(const List &candidates, const QHash<QString, double> &related, unsigned seed,
              const List &shown = {}, bool shuffle = true) const;
};
} // namespace Music
