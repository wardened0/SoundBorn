#pragma once
#include "../src/ranking.h"
#include "../src/playback.h"
bool verifyPreview();
static int checkProfile(Engine &engine, QGuiApplication &app, const QString &profile) {
    const bool rare = profile == "garage";
    const bool sparse = profile == "sparse";
    const auto genre = rare ? QString("future garage") : QString("deep house");
    if (rare || sparse) {
        engine.likes.clear();
        const QStringList ids = rare ? QStringList{"1186425253", "429998739", "321938821"} :
                                       QStringList{"2009864339", "2172031980", "1689059976", "1648666581", "2287063994"};
        const QStringList names = rare ? QStringList{"shibíre", "Nistou", "Raiky-G"} :
                                         QStringList{"Hà Duy Kane", "QUOCVIET", "Anh Thang", "Kyoto Lounge Music", "Rene Various"};
        for (int i = 0; i < ids.size(); ++i)
            engine.likes << Map{{"id", ids[i]}, {"artist", names[i]}, {"title", ids[i]},
                                {"genre", sparse ? QString{} : genre}};
    }
    List sample;
    int row = 0;
    bool decoded = false;
    QElapsedTimer elapsed;
    QTimer poll;
    QObject::connect(&engine, &Engine::decodedBuffer, &poll, [&] { decoded = true; });
    QObject::connect(&poll, &QTimer::timeout, &app, [&] {
        if (sample.isEmpty()) {
            if (engine.waveState == "error")
                return app.exit(41);
            if (engine.waveState == "loading" || engine.waveState.isEmpty())
                return;
            if (engine.wave.size() < 50 && engine.waveState == "ready") {
                engine.appendWave();
                return;
            }
            if (engine.wave.size() < 50) {
                qInfo() << "probe short" << engine.wave.size();
                return app.exit(42);
            }
            sample = engine.wave.mid(0, 10) + engine.wave.mid(40, 10);
        }
        if (!elapsed.isValid()) {
            decoded = false;
            elapsed.start();
            engine.play(sample, row);
        } else if (decoded || elapsed.elapsed() > 12000) {
            const auto track = sample.at(row).toMap();
            qInfo() << "probe sample" << (row < 10 ? row + 1 : row + 31)
                    << (decoded ? Music::tags(track).contains(genre) ? "tag" : "other" : "unavailable");
            elapsed.invalidate();
            if (++row == 20)
                app.exit(0);
        }
    });
    poll.start(100);
    QTimer::singleShot(290000, &app, [&] { app.exit(43); });
    return app.exec();
}

static int checkDevices(Engine &engine) {
    int errors = 0;
    for (QString mode : {"desktop", "mic"}) {
        const auto devices = mode == "mic" ? engine.microphones : engine.outputs;
        for (const auto &v : devices) {
            auto device = v.toMap();
            engine.recognize(mode, str(device));
            QEventLoop loop;
            QTimer::singleShot(450, &loop, &QEventLoop::quit);
            loop.exec();
            qInfo() << "probe device" << mode << str(device, "name") << engine.status;
            if (!engine.busy || engine.captureDevice != str(device, "name"))
                ++errors;
            engine.cancel();
            if (engine.busy || !engine.captureDevice.isEmpty() || engine.signalLevel)
                return 116;
        }
        engine.recognize(mode, "YWJzZW50");
        if (engine.busy)
            return 117;
    }
    return errors ? 118 : 0;
}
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
    for (int i = 0; i < 8; ++i)
        engine.countInterval(0, 10000);
    if (engine.covered != 10000)
        return 106;
    engine.countInterval(9000, 23000);
    engine.countInterval(25000, 30000);
    engine.countInterval(22000, 25000);
    if (engine.covered != 30000)
        return 107;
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
    engine.play(queue, 2);
    visited = {"902"};
    for (int i = 0; i < 3; ++i) {
        emit engine.audio->ended(engine.sourceId);
        visited.insert(str(engine.current));
    }
    const int last = engine.sourceId;
    emit engine.audio->ended(last);
    if (visited.size() != 4 || engine.wantPlay || engine.sourceId != last + 1)
        return 101;
    engine.repeat = 1;
    emit engine.audio->ended(engine.sourceId);
    if (engine.played.size() != 1)
        return 102;
    engine.repeat = 0;
    engine.play(queue, 2);
    engine.jump(0);
    engine.step(-1);
    if (str(engine.current) != "902")
        return 103;
    engine.current = queue.first().toMap();
    engine.recognize("current", "");
    engine.current = queue.last().toMap();
    engine.retryFragment(8);
    if (engine.retryTrack != queue.first().toMap() || !engine.retrySource.contains("Song 900"))
        return 104;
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
    engine.shuffle = true;
    engine.playWave(2);
    engine.dislike(queue.first().toMap());
    if (engine.index != 1 || str(engine.current) != "902" || locate(engine.queue, queue.first().toMap()) >= 0)
        return 105;
    engine.undoHide();
    if (locate(engine.wave, queue.first().toMap()) < 0 || locate(engine.disliked, queue.first().toMap()) >= 0)
        return 108;
    engine.shuffle = false;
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

static int checkRecognition(Engine &engine, const QString &root) {
    engine.fixture = [](QString, QUrlQuery, Result done) {
        done(Map{{"ready", List{Map{{"id", 1}, {"artist", "Artist"}, {"title", "Song"}}}}}, {});
    };
    int launched = 0;
    QObject monitor;
    QObject::connect(&engine, &Engine::statusChanged, &monitor, [&] {
        if (engine.status.startsWith("Ищем совпадение"))
            ++launched;
    });
    auto run = [&](QString response, int seconds, bool cancel = false) {
        launched = 0;
        engine.setProperty("testHelper", response);
        const auto file = root + "/two-channels.wav";
        engine.recognize("file", QUrl::fromLocalFile(file).toString(), seconds);
        QElapsedTimer clock;
        clock.start();
        while (engine.busy && clock.elapsed() < 22000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
            if (cancel && launched && engine.busy)
                engine.cancel();
            QThread::msleep(5);
        }
        qInfo() << "probe recognition" << seconds << launched << engine.status << clock.elapsed();
        return !engine.busy;
    };
    QFile f(root + "/two-channels.wav");
    if (!f.open(QIODevice::WriteOnly))
        return 110;
    QDataStream out(&f);
    out.setByteOrder(QDataStream::LittleEndian);
    constexpr int bytes = 44100 * 4 * 15 + 44100 * 2;
    out.writeRawData("RIFF", 4);
    out << quint32(bytes+36);
    out.writeRawData("WAVEfmt ", 8);
    out << quint32(16) << quint16(1) << quint16(2) << quint32(44100) << quint32(176400) << quint16(4) << quint16(16);
    out.writeRawData("data", 4);
    out << quint32(bytes);
    for (int i = 0; i < bytes/4; ++i)
        out << qint16(i % 100 < 50 ? 1600 : -1600) << qint16(0);
    f.close();
    if (!run("match", 15) || launched != 1 || str(engine.match, "title") != "Song" || engine.found.size() != 1)
        return 111;
    if (!run("miss", 8) || launched != 2 || !engine.status.startsWith("Совпадений нет"))
        return 112;
    if (!run("network", 0) || launched != 1 || !engine.status.startsWith("Ошибка сети"))
        return 113;
    if (!run("invalid", 0) || launched != 1 || !engine.status.startsWith("Сбой помощника"))
        return 114;
    if (!run("delay", 0, true) || launched != 1 || !engine.match.isEmpty() || engine.status != "Выберите источник звука")
        return 115;
    return 0;
}
