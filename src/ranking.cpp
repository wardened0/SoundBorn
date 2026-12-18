#include "ranking.h"
#include <cmath>

namespace Music {
static QString plain(QString value) {
    static const QRegularExpression punctuation(R"([^\p{L}\p{N}]+)");
    return value.normalized(QString::NormalizationForm_KC)
        .toCaseFolded()
        .replace(punctuation, " ")
        .simplified();
}
QString normalize(QString value) {
    static const QHash<QString, QString> synonyms{{"hiphop", "hip hop"},
                                                  {"hip hop rap", "hip hop"},
                                                  {"rap", "hip hop"},
                                                  {"hiphoprap", "hip hop"},
                                                  {"рэп", "hip hop"},
                                                  {"хип хоп", "hip hop"},
                                                  {"r b soul", "r&b"},
                                                  {"rnb", "r&b"},
                                                  {"rhythm and blues", "r&b"},
                                                  {"r b", "r&b"},
                                                  {"drum bass", "drum and bass"},
                                                  {"dnb", "drum and bass"},
                                                  {"drum n bass", "drum and bass"},
                                                  {"drumbass", "drum and bass"},
                                                  {"d n b", "drum and bass"},
                                                  {"d b", "drum and bass"},
                                                  {"днб", "drum and bass"},
                                                  {"deephouse", "deep house"},
                                                  {"дип хаус", "deep house"},
                                                  {"хаус", "house"},
                                                  {"техно", "techno"},
                                                  {"hiphop rap", "hip hop"},
                                                  {"хипхоп", "hip hop"},
                                                  {"rbsoul", "r&b"},
                                                  {"jazz blues", "jazz"},
                                                  {"джаз", "jazz"},
                                                  {"классика", "classical"},
                                                  {"электроника", "electronic"},
                                                  {"рок", "rock"},
                                                  {"поп", "pop"},
                                                  {"other", ""},
                                                  {"music", ""},
                                                  {"unknown", ""}};
    value = plain(value);
    static const QRegularExpression noise(R"(^(?:free|prod|prod by|(?:19|20)\d\d)(?: |$))");
    if (noise.match(value).hasMatch())
        return {};
    return synonyms.value(value, value).left(60);
}
QStringList tags(const Map &t) {
    QStringList result;
    auto add = [&](QString tag) {
        QString s = normalize(tag);
        if (!s.isEmpty() && !result.contains(s))
            result << s;
    };
    add(str(t, "genre"));
    static const QRegularExpression words(R"tag("([^"]+)"|([^\s"]+))tag");
    auto it = words.globalMatch(str(t, "tag_list").left(512));
    while (it.hasNext() && result.size() < 5)
        add(it.next().captured());
    return result;
}
QString identity(const Map &t) {
    static const QRegularExpression label(R"(\s+(?:official (?:audio|video)|preview|snippet)$)");
    QString title = str(t, "title");
    if (title.isEmpty())
        title = QFileInfo(str(t, "path")).completeBaseName();
    const auto artist = artistKey(t);
    const auto split = title.indexOf(QRegularExpression(R"(\s+[-–—]\s+)"));
    if (split > 0 && !artist.isEmpty() && plain(title.left(split)) == artist)
        title = title.mid(split + 2).trimmed();
    title = plain(title).remove(label).trimmed();
    return title.isEmpty() || artist.isEmpty() ? "id:" + str(t) : "pair:" + artist + ":" + title;
}
QString artistKey(const Map &t) {
    auto artist = plain(str(t, "artist"));
    return artist == "неизвестный артист" || artist == "unknown artist" ? QString{} : artist;
}
List variants(const Map &match, const List &rows) {
    const auto key = identity(match);
    List exact, others;
    for (const auto &row : rows) {
        auto track = row.toMap();
        const bool same = key.startsWith("pair:") && identity(track) == key;
        track["exact"] = same;
        (same ? exact : others).append(track);
    }
    return exact + others;
}
bool matches(const Map &source, const Map &candidate) {
    const auto artist = artistKey(source);
    if (!artist.isEmpty() && artist == artistKey(candidate))
        return true;
    const auto labels = tags(candidate);
    for (const auto &tag : tags(source))
        if (labels.contains(tag))
            return true;
    return false;
}
void remember(QSet<QString> &seen, const List &tracks) {
    for (const auto &v : tracks) {
        auto t = v.toMap();
        seen << "id:" + str(t) << identity(t);
    }
}
QStringList Profile::styles() const {
    QStringList names = genres.keys();
    std::stable_sort(names.begin(), names.end(),
                     [this](const auto &a, const auto &b) { return genres.value(a) > genres.value(b); });
    return names.mid(0, 3);
}
void Profile::add(const Map &t, double weight) {
    remember(known, {t});
    if (weight <= 0)
        return;
    auto labels = tags(t);
    for (int i = 0; i < labels.size(); ++i)
        genres[labels[i]] += weight / (1. + 2. * i);
    auto artist = artistKey(t);
    if (!artist.isEmpty())
        artists[artist] += weight;
}
Profile Profile::build(const List &history, const List &likes, int days, qint64 now, unsigned seed,
                       const List &hidden) {
    Profile p;
    remember(p.known, hidden);
    const auto blocked = p.known;
    auto excluded = [&blocked](const Map &track) {
        return !blocked.isEmpty() && (blocked.contains("id:" + str(track)) || blocked.contains(identity(track)));
    };
    if (days != 3 && days != 30)
        days = 7;
    int recent = 0;
    for (const auto &v : history)
        if (now - v.toMap().value("at").toLongLong() < days * 86400 &&
            !excluded(v.toMap().value("track", v).toMap()))
            ++recent;
    if (recent < 5)
        days = 30;
    Q_UNUSED(seed);
    QList<QPair<double, Map>> scores;
    for (const auto &v : history) {
        const auto entry = v.toMap();
        auto t = entry.value("track", v).toMap();
        if (excluded(t))
            continue;
        double age = std::max(0., (now - entry.value("at").toLongLong()) / 86400.);
        const auto lastComplete = entry.value("completed_at").toLongLong();
        const double completeAge = std::max(0., (now - lastComplete) / 86400.);
        const double completed = lastComplete && completeAge < days
            ? (2.4 + .55 * qBound(0, entry.value("completed").toInt() - 1, 4))
                * std::exp(-completeAge / (days * .65))
            : 0.;
        double w = std::max(completed, age < days && entry.value("signal") != "skip"
            ? .22 * std::exp(-age / (days * .65)) : 0.);
        p.add(t, w);
        if (w && str(t, "path").isEmpty() && str(t).toLongLong() > 0)
            scores.append({w, t});
    }
    for (const auto &v : likes) {
        auto t = v.toMap();
        if (excluded(t))
            continue;
        const auto at = t.value("liked_at").toLongLong();
        const double age = std::max(0., (now - at) / 86400.);
        const double likeWeight = at ? 2. + 2. * std::exp(-age / 14.) : 2.;
        p.add(t, likeWeight);
        if (str(t, "path").isEmpty() && str(t).toLongLong() > 0)
            scores.append({likeWeight, t});
    }
    std::stable_sort(scores.begin(), scores.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    QSet<QString> selectedArtists;
    for (const auto &[weight, track] : scores) {
        const auto artist = artistKey(track);
        const auto artistId = str(track, "artist_id");
        if (weight < .3 || selectedArtists.contains(artist) || p.seeds.contains(str(track)) ||
            p.artistIds.contains(artistId))
            continue;
        selectedArtists.insert(artist);
        p.seeds << str(track);
        if (artistId.toLongLong() > 0)
            p.artistIds << artistId;
        if (p.seeds.size() == 30)
            break;
    }
    return p;
}
List Profile::rank(const List &candidates, const QHash<QString, double> &related, unsigned seed,
                   const List &shown, bool shuffle, bool waveOnly) const {
    struct Choice {
        Map track;
        double score;
        QString artist;
    };
    auto seen = known;
    remember(seen, shown);
    auto top = styles();
    QHash<QString, int> artistCounts;
    for (const auto &v : shown)
        ++artistCounts[artistKey(v.toMap())];
    QList<Choice> choices;
    QList<int> groups;
    QHash<QString, int> keys;
    auto root = [&groups](int i) {
        while (groups[i] != i) {
            groups[i] = groups[groups[i]];
            i = groups[i];
        }
        return i;
    };
    for (int i = 0; i < candidates.size(); ++i) {
        groups << i;
        const auto track = candidates[i].toMap();
        if (str(track).isEmpty())
            continue;
        for (const auto &key : {QString("id:") + str(track), identity(track)}) {
            const auto prior = keys.constFind(key);
            if (prior == keys.cend())
                keys.insert(key, i);
            else
                groups[root(i)] = root(*prior);
        }
    }
    struct Group {
        Map track;
        double affinity = 0;
        bool seen = false;
    };
    QList<Group> matches(candidates.size());
    for (int i = 0; i < candidates.size(); ++i) {
        const auto track = candidates[i].toMap();
        const auto id = str(track);
        if (id.isEmpty())
            continue;
        auto &match = matches[root(i)];
        const auto affinity = related.value(id);
        const bool full = str(track, "policy") != "SNIP";
        const bool previousFull = str(match.track, "policy") != "SNIP";
        if (match.track.isEmpty() || (full && !previousFull) ||
            (full == previousFull && affinity > related.value(str(match.track))))
            match.track = track;
        match.affinity = std::max(match.affinity, affinity);
        match.seen |= seen.contains("id:" + id) || seen.contains(identity(track));
    }
    for (const auto &match : std::as_const(matches)) {
        const auto &t = match.track;
        if (t.isEmpty() || match.seen)
            continue;
        const auto artist = artistKey(t);
        double similarity = 0;
        const auto labels = tags(t);
        for (int i = 0; i < top.size(); ++i)
            if (labels.contains(top[i]))
                similarity += 2. / (1. + i);
        if (waveOnly && (str(t, "policy") == "SNIP" ||
            (!similarity && !artists.contains(artist) && !artistIds.contains(str(t, "artist_id")) &&
             !(match.affinity > 0 && top.isEmpty()))))
            continue;
        double score = 1. + match.affinity * 5. + similarity +
                       std::min(3., artists.value(artist) * .65) +
                       .045 * std::log1p(std::max(0., t.value("likes").toDouble()));
        if (str(t, "policy") == "SNIP")
            score *= .6;
        choices.append({t, score, artist});
    }
    std::stable_sort(choices.begin(), choices.end(),
                     [](const auto &a, const auto &b) { return a.score > b.score; });
    if (choices.size() > 120)
        choices.resize(120);
    std::mt19937 rng(seed);
    List out;
    while (!choices.isEmpty()) {
        QList<int> eligible;
        for (int i = 0; i < choices.size(); ++i) {
            const auto &c = choices.at(i);
            if (c.artist.isEmpty() || artistCounts.value(c.artist) < 2) {
                eligible << i;
                if (eligible.size() == 8)
                    break;
            }
        }
        if (eligible.isEmpty())
            break;
        const bool discover = shuffle && (shown.size() + out.size()) % 10 == 9;
        const int pick = discover ? std::uniform_int_distribution<int>(0, int(eligible.size()) - 1)(rng) : 0;
        auto c = choices.takeAt(eligible[pick]);
        ++artistCounts[c.artist];
        out.append(c.track);
    }
    return out;
}
} // namespace Music
