#pragma once
#include "../src/ranking.h"
#include "../src/playback.h"
bool verifyPreview();
int verifyRank(Engine &engine) {
    List history, likes, candidates;
    auto make = [](int i, QString genre) -> Map {
        return {{"id", i},
                {"title", "Song " + QString::number(i)},
                {"artist", "Band " + QString::number(i)},
                {"genre", genre}};
    };
    for (int i = 1; i <= 8; ++i)
        history.append(Map{{"track", make(i, "pop")}, {"at", 3000000 - i * 60},
                           {"signal", i < 3 ? "brief" : "skip"}});
    history.append(Map{{"track", make(9, "DnB")}, {"at", 3000000}, {"completed_at", 3000000},
                       {"completed", 2}, {"signal", "completed"}});
    auto liked = make(10, "Hip-Hop & Rap");
    liked["tag_list"] = "\"drum and bass\" uk";
    liked["liked_at"] = 3000000;
    likes << liked;
    auto p = Music::Profile::build(history, likes, 7, 3000000, 123);
    if (p.styles().mid(0, 2) != QStringList{"drum and bass", "hip hop"} ||
        p.seeds != QStringList{"10", "9"} || p.genres.value("pop") >= .5)
        return 70;
    if (Music::Profile::build(history.mid(2, 6), {}, 3, 3000000, 2).genres.contains("pop"))
        return 71;
    for (int i = 0; i < 120; ++i)
        candidates.append(make(800 + i, i < 60 ? "pop" : i < 96 ? "drum & bass" : "rock"));
    auto a = p.rank(candidates, {}, 123).mid(0, 40);
    auto b = p.rank(candidates, {}, 567).mid(0, 40);
    if (a.size() != 40 || a.mid(0, 9) != b.mid(0, 9))
        return 72;
    Music::remember(p.known, a);
    Music::remember(p.known, b);
    auto c = p.rank(candidates, {}, 15);
    if (c.size() < 40)
        return 73;
    int relevant = 0;
    for (const auto &v : a.mid(0, 10)) {
        if (locate(c, v.toMap()) != -1)
            return 74;
        if (str(v.toMap(), "genre") == "drum & bass")
            ++relevant;
    }
    if (relevant < 9)
        return 75;
    auto preview = make(420, "rap");
    preview["title"] = "Intro (Preview)";
    preview["policy"] = "SNIP";
    auto full = preview;
    full["id"] = 421;
    full["title"] = "Intro";
    full["policy"] = "ALLOW";
    auto other = full;
    other["id"] = 422;
    other["artist"] = "Other";
    auto remix = full;
    remix["id"] = 423;
    remix["title"] = "Intro (Remix)";
    auto cover = full;
    cover["title"] = "Intro (Cover)";
    const auto versions = Music::variants(full, {cover, other, remix, full});
    if (str(versions.first().toMap()) != "421" ||
        std::count_if(versions.begin(), versions.end(), [](const QVariant &v) {
            return v.toMap().value("exact").toBool();
        }) != 1)
        return 97;
    const auto unique = p.rank({preview, full, other, remix}, {{"420", 4.}}, 11, {}, false);
    if (unique.size() != 3 || locate(unique, preview) >= 0 || str(unique.first().toMap()) != "421")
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
    if (Music::matches(make(100, "rock"), make(101, "pop")) ||
        !Music::matches(make(100, "Hip-Hop & Rap"), make(101, "rap")))
        return 81;
    auto hidden = make(701, "jazz");
    auto copy = hidden;
    copy["id"] = 702;
    auto filtered = Music::Profile::build(
        {Map{{"track", hidden}, {"at", 3000000}, {"completed_at", 3000000}}},
        {copy, make(703, "jazz")}, 7, 3000000, 1, {hidden});
    if (filtered.seeds != QStringList{"703"} || filtered.artists.contains("band 701") ||
        filtered.genres.value("jazz") != 2. || !filtered.rank({copy}, {}, 1).isEmpty())
        return 90;
    List strong;
    for (int i = 1; i <= 8; ++i)
        strong << make(i, "DnB");
    const auto reserve = Music::Profile::build({}, strong, 7, 3000000, 5);
    if (reserve.sources(1) != QStringList{"4", "5", "6"} ||
        !Music::tags(Map{{"tag_list", "free prod 2025"}}).isEmpty() ||
        Music::normalize("DrumBass") != Music::normalize("DnB"))
        return 95;
    preview["genre"] = "DnB";
    if (reserve.rank({preview, make(42, "pop"), make(43, "DnB"), make(44, "")},
                     {{"44", 4.}}, 4, {}, true, true).size() != 1)
        return 96;
    List queue;
    for (int i = 0; i < 4; ++i) {
        auto track = make(900 + i, "rock");
        track["path"] = QDir::temp().filePath(QString("soundborn-missing-%1.wav").arg(QUuid::createUuid().toString()));
        queue << track;
    }
    engine.play(queue, 0);
    engine.duration = 100000;
    engine.loading = false;
    engine.playing = true;
    for (int i = 1; i <= 90; ++i)
        emit engine.audio->progress(engine.sourceId, i * 1000);
    engine.step(1);
    if (engine.history.isEmpty() || engine.history.first().toMap().value("signal") != "completed")
        return 91;
    engine.duration = 100000;
    engine.loading = false;
    engine.playing = true;
    emit engine.audio->progress(engine.sourceId, 1000);
    engine.playbackUrl = QUrl("https://example.invalid/track.mp3");
    engine.seek(90000);
    engine.step(1);
    if (engine.history.first().toMap().value("signal") != "skip")
        return 92;
    engine.play(queue, 0);
    engine.shuffle = true;
    engine.enqueue(queue.last().toMap(), true);
    engine.step(1);
    if (str(engine.current) != "903")
        return 82;
    QSet<QString> visited{"900", "903"};
    for (int i = 0; i < 2; ++i) {
        engine.step(1);
        visited.insert(str(engine.current));
    }
    if (visited.size() != 4)
        return 93;
    engine.shuffle = false;
    engine.wave = List(400, queue.first());
    engine.waveState = "error";
    engine.offline = false;
    engine.retryWave();
    engine.offline = true;
    ++engine.waveToken;
    if (engine.waveState != "loading" || engine.wave.size() != 400)
        return 94;
    if (!engine.verifyWaveQueue(queue))
        return 87;
    engine.dislike(queue.last().toMap());
    if (engine.wave.size() != 3 || engine.queue.size() != 3)
        return 88;
    engine.local = queue;
    engine.findSimilar(queue.first().toMap(), true);
    if (engine.similar.size() != 3 || engine.sameFolder.size() != 3)
        return 89;
    engine.identify(QByteArray(44100 * 3, 0), 44100, 2);
    if (!engine.status.startsWith("Слишком короткий"))
        return 98;
    qInfo() << "probe top-10 matching tracks" << relevant << "feedback, duplicates, previews, local similarity and priority queue OK";
    return 0;
}
