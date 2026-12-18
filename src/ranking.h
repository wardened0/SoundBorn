#pragma once
#include "engine.h"
#include <random>

namespace Music {
QString normalize(QString value);
QString identity(const Map &track);
List variants(const Map &match, const List &rows);
QStringList tags(const Map &track);
QString artistKey(const Map &track);
bool matches(const Map &source, const Map &candidate);
void remember(QSet<QString> &seen, const List &tracks);

struct Profile {
    QMap<QString, double> genres, artists;
    QStringList seeds, artistIds;
    QStringList sources(int page) const { return seeds.mid(page * 3, 3); }
    QSet<QString> known;
    QStringList styles() const;
    void add(const Map &track, double weight);
    static Profile build(const List &history, const List &likes, int days, qint64 now, unsigned seed,
                         const List &hidden = {});
    List rank(const List &candidates, const QHash<QString, double> &related, unsigned seed,
              const List &shown = {}, bool shuffle = true, bool waveOnly = false) const;
};
} // namespace Music
