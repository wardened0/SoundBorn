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
                                                  {"электроника", "electronic"},
                                                  {"рок", "rock"},
                                                  {"поп", "pop"},
                                                  {"other", ""},
                                                  {"music", ""},
                                                  {"unknown", ""}};
    value = plain(value);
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
    static const QRegularExpression brackets(R"(\([^)]*\)|\[[^\]]*\]|\{[^}]*\})");
    static const QRegularExpression credit(
        R"(\s+(?:feat(?:uring)?|ft|remix|edit|reupload|slowed|sped up|official|prod|remaster(?:ed)?)\b.*$)");
    static const QRegularExpression prefix(R"(^.+?\s+[-–—]\s+)");
    QString title = str(t, "title");
    if (title.isEmpty())
        title = QFileInfo(str(t, "path")).completeBaseName();
    title = plain(title.remove(brackets).remove(prefix)).remove(credit).trimmed();
    auto artist = plain(str(t, "artist"));
    if (!artist.isEmpty() && title.startsWith(artist + " "))
        title.remove(0, artist.size() + 1);
    return title.isEmpty() ? "id:" + str(t) : "title:" + title;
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
    if (!labels.isEmpty())
        genres[labels.first()] += weight;
    auto artist = plain(str(t, "artist"));
    if (!artist.isEmpty())
        artists[artist] += weight;
}
Profile Profile::build(const List &history, const List &likes, int days, qint64 now, unsigned seed) {
    Profile p;
    if (days != 3 && days != 30)
        days = 7;
    int recent = 0;
    for (const auto &v : history)
        if (now - v.toMap().value("at").toLongLong() < days * 86400)
            ++recent;
    if (recent < 5)
        days = 30;
    QList<QPair<double, QString>> scores;
    for (const auto &v : history) {
        const auto entry = v.toMap();
        auto t = entry.value("track", v).toMap();
        double age = std::max(0., (now - entry.value("at").toLongLong()) / 86400.);
        double w = age < days ? (1. + .14 * qBound(1, entry.value("count").toInt(), 12)) *
                                    std::exp(-age / (days * .65))
                              : 0.;
        p.add(t, w);
        if (w && str(t, "path").isEmpty() && str(t).toLongLong() > 0)
            scores.append({w, str(t)});
    }
    const double likeWeight = std::min(.12, .48 / std::max(1, int(likes.size())));
    for (const auto &v : likes) {
        auto t = v.toMap();
        p.add(t, likeWeight);
        if (scores.size() < 8 && str(t, "path").isEmpty() && str(t).toLongLong() > 0)
            scores.append({.001, str(t)});
    }
    std::stable_sort(scores.begin(), scores.end(), [](auto a, auto b) { return a.first > b.first; });
    for (auto s : scores)
        if (p.seeds.size() < 8 && !p.seeds.contains(s.second))
            p.seeds << s.second;
    std::mt19937 rng(seed);
    std::shuffle(p.seeds.begin(), p.seeds.end(), rng);
    p.seeds = p.seeds.mid(0, 3);
    return p;
}
List Profile::rank(const List &candidates, const QHash<QString, double> &related, unsigned seed,
                   const List &shown, bool shuffle) const {
    struct Choice {
        Map track;
        double score;
        int genre;
        QString artist;
    };
    auto seen = known;
    remember(seen, shown);
    auto top = styles();
    QHash<QString, int> artistCounts;
    for (const auto &v : shown)
        ++artistCounts[plain(str(v.toMap(), "artist"))];
    QList<Choice> choices;
    for (const auto &v : candidates) {
        auto t = v.toMap();
        if (str(t).isEmpty() || seen.contains("id:" + str(t)) || seen.contains(identity(t)))
            continue;
        seen << "id:" + str(t) << identity(t);
        const auto artist = plain(str(t, "artist"));
        int group = -1;
        const auto labels = tags(t);
        for (int i = 0; i < top.size(); ++i)
            if (labels.contains(top[i])) {
                group = i;
                break;
            }
        double score = 1. + related.value(str(t)) * 5. + (group >= 0 ? 2. : 0.) +
                       std::min(.65, artists.value(artist) * .35) +
                       .045 * std::log1p(std::max(0., t.value("likes").toDouble()));
        if (str(t, "policy") == "SNIP")
            score *= .6;
        choices.append({t, score, group, artist});
    }
    std::stable_sort(choices.begin(), choices.end(),
                     [](const auto &a, const auto &b) { return a.score > b.score; });
    if (choices.size() > 120)
        choices.resize(120);
    std::mt19937 rng(seed);
    if (shuffle) {
        // Exponential races sample without replacement, proportional to score.
        for (auto &c : choices)
            c.score = std::log(std::max(1e-10, std::generate_canonical<double, 32>(rng))) / c.score;
        std::sort(choices.begin(), choices.end(),
                  [](const auto &a, const auto &b) { return a.score > b.score; });
    }
    List out;
    static constexpr int order[]{0, 1, 0, 2, 0, 1, 0, 2, 1, 0};
    while (!choices.isEmpty()) {
        const int group = shuffle ? order[out.size() % 10] : -1;
        int first = -1;
        for (int i = 0; i < choices.size(); ++i) {
            const auto &c = choices.at(i);
            if (artistCounts.value(c.artist) >= 2)
                continue;
            if (first < 0)
                first = i;
            if (group < 0 || c.genre == group) {
                first = i;
                break;
            }
        }
        if (first < 0)
            break;
        auto c = choices.takeAt(first);
        ++artistCounts[c.artist];
        out.append(c.track);
    }
    return out;
}
} // namespace Music
