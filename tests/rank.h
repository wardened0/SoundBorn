#pragma once
#include "../src/ranking.h"
bool verifyPreview();
static int verifyRank() {
    List history, likes, candidates;
    auto make = [](int i, QString genre) -> Map {
        return {{"id", i},
                {"title", "Song " + QString::number(i)},
                {"artist", "Band " + QString::number(i)},
                {"genre", genre}};
    };
    for (int i = 1; i <= 8; ++i)
        history.append(Map{{"track", make(i, i <= 4   ? "Hip-Hop & Rap"
                                             : i <= 7 ? "DnB"
                                                      : "rock")},
                           {"at", 3000000 - i * 60}});
    history.append(Map{{"track", make(9, "pop")}, {"at", 1100000}});
    for (int i = 10; i < 310; ++i)
        likes.append(make(i, "classical"));
    auto p = Music::Profile::build(history, likes, 7, 3000000, 123);
    if (p.styles() != QStringList{"hip hop", "drum and bass", "rock"} || p.seeds.size() != 3 ||
        p.genres.contains("pop"))
        return 70;
    if (!Music::Profile::build(history.mid(8), {}, 3, 3000000, 2).genres.contains("pop"))
        return 71;
    for (int i = 0; i < 120; ++i)
        candidates.append(make(800 + i, i < 60 ? "rap" : i < 96 ? "drum & bass" : "rock"));
    auto a = p.rank(candidates, {}, 123).mid(0, 40);
    auto b = p.rank(candidates, {}, 567).mid(0, 40);
    if (a.size() != 40 || a == b)
        return 72;
    Music::remember(p.known, a);
    Music::remember(p.known, b);
    auto c = p.rank(candidates, {}, 15);
    if (c.size() < 40)
        return 73;
    int hip = 0;
    for (auto v : a) {
        if (locate(c, v.toMap()) != -1)
            return 74;
        if (str(v.toMap(), "genre") == "rap")
            ++hip;
    }
    if (hip != 20)
        return 75;
    auto remix = make(420, "rap");
    remix["title"] = "Other - Song 1 (Remix) feat. D";
    if (!p.rank({remix}, {}, 11).isEmpty())
        return 76;
    List album;
    for (int i = 0; i < 10; ++i) {
        auto t = make(500 + i, "rock");
        t["artist"] = "One";
        album << t;
    }
    if (p.rank(album, {}, 123).size() != 2)
        return 77;
    if (!verifyPreview())
        return 78;
    qInfo() << "probe rank, rotation, quotas, deduplication, preview OK";
    return 0;
}
