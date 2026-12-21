#include "engine.h"
#include "playback.h"
#include <QtConcurrent>
#include <QImage>
#include <fileref.h>
#include <tag.h>
#include <audioproperties.h>

static QString text(const TagLib::String &s) { return QString::fromStdWString(s.toWString()).trimmed(); }
static Map localTrack(QString path, QString covers) {
    auto hash = QCryptographicHash::hash(path.toLower().toUtf8(), QCryptographicHash::Sha256).toHex();
    Map t{{"id", -hash.left(12).toLongLong(nullptr, 16)}, {"path", path}, {"duration", 0}};
    auto wide = QDir::toNativeSeparators(path).toStdWString();
    TagLib::FileRef ref(wide.c_str(), true, TagLib::AudioProperties::Fast);
    if (ref.isNull() || !ref.audioProperties() || ref.audioProperties()->lengthInMilliseconds() <= 0)
        return {};
    {
        if (auto tag = ref.tag()) {
            t["title"] = text(tag->title());
            t["artist"] = text(tag->artist());
            t["album"] = text(tag->album());
            t["genre"] = text(tag->genre());
        }
        if (auto info = ref.audioProperties())
            t["duration"] = info->lengthInMilliseconds();
        auto pics = ref.complexProperties("PICTURE");
        if (!pics.isEmpty()) {
            auto bytes = pics.front()["data"].toByteVector();
            if (bytes.size() > 0 && bytes.size() < 20000000) {
                const auto version = QCryptographicHash::hash(QByteArrayView(bytes.data(), bytes.size()),
                                                               QCryptographicHash::Sha256).toHex();
                const auto art = covers + "/" + version + ".jpg";
                if (!QFile::exists(art)) {
                    auto image = QImage::fromData(reinterpret_cast<const uchar *>(bytes.data()), bytes.size());
                    if (!image.isNull())
                        image.scaled(512, 512, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                            .save(art, "JPEG", 88);
                }
                if (QFile::exists(art))
                    t["artwork"] = art;
            }
        }
    }
    auto name = QFileInfo(path).completeBaseName();
    if (str(t, "title").isEmpty()) {
        auto split = name.indexOf(" - ");
        if (split > 0) {
            if (str(t, "artist").isEmpty())
                t["artist"] = name.left(split);
            name = name.mid(split + 3);
        }
        t["title"] = name;
    }
    if (str(t, "artist").isEmpty())
        t["artist"] = "Неизвестный артист";
    return t;
}
void Engine::importFiles(List paths) {
    if (importing) {
        emit notice("Импорт уже идёт. Дождитесь его завершения.");
        return;
    }
    if (paths.isEmpty())
        return;
    SET(importing, true);
    auto watch = new QFutureWatcher<List>(this);
    connect(watch, &QFutureWatcher<List>::finished, this, [this, watch] {
        auto rows = watch->result();
        watch->deleteLater();
        int added = 0, updated = 0, skipped = 0;
        QHash<QString, int> existing;
        for (int i = 0; i < local.size(); ++i)
            existing.insert(str(local.at(i).toMap()), i);
        for (const auto &row : std::as_const(rows)) {
            const auto t = row.toMap();
            if (t.isEmpty()) {
                ++skipped;
                continue;
            }
            const int index = existing.value(str(t), -1);
            if (index >= 0) {
                if (local.at(index) == row) {
                    ++skipped;
                    continue;
                }
                local[index] = row;
                ++updated;
            } else {
                local.append(row);
                ++added;
            }
        }
        if (added || updated) {
            change("local_tracks");
            emit localChanged();
        }
        SET(importing, false);
        cleanCovers();
        emit notice(QString("Добавлено: %1 · Обновлено: %2 · Пропущено: %3").arg(added).arg(updated).arg(skipped));
    });
    QString covers = dir + "/covers";
    QDir().mkpath(covers);
    watch->setFuture(QtConcurrent::run([paths, covers] {
        QSet<QString> known;
        List out;
        auto extensions = QString("mp3 m4a mp4 aac flac wav ogg oga opus wma aiff aif ape").split(' ');
        auto add = [&](QFileInfo info) {
            if (!extensions.contains(info.suffix().toLower()))
                return;
            auto p = info.absoluteFilePath();
            if (!info.isFile() || known.contains(p.toLower())) {
                out.append(Map{});
                return;
            }
            known.insert(p.toLower());
            out.append(localTrack(p, covers));
        };
        for (auto entry : paths) {
            auto u = entry.toUrl();
            auto p = u.isLocalFile() ? u.toLocalFile() : entry.toString();
            if (QFileInfo(p).isDir()) {
                QDirIterator it(p, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
                while (it.hasNext())
                    add(it.nextFileInfo());
            } else
                add(QFileInfo(p));
        }
        return out;
    }));
}
void Engine::setupAudio() {
    audio = new Playback(sourceId);
    audio->moveToThread(&audioThread);
    connect(&audioThread, &QThread::finished, audio, &QObject::deleteLater);
    connect(audio, &Playback::state, this, [this](int id, bool on) {
        if (id == sourceId)
            SET(playing, on);
    });
    connect(audio, &Playback::decoded, this, [this](int id) {
        if (id == sourceId)
            emit decodedBuffer();
    });
    connect(audio, &Playback::length, this, [this](int id, int ms) {
        if (id == sourceId)
            SET(duration, ms);
    });
    connect(audio, &Playback::ready, this, [this](int id, int ms) {
        if (id != sourceId)
            return;
        SET(position, ms);
        SET(loading, false);
        seekWatch.stop();
        // Recovery can start several seconds before the requested position.
        lastSeek = ms;
        if (wantPlay)
            seekWatch.start(ms > 0 && !fallback && !activeManifest.isEmpty() ? 4200 : 15000);
    });
    connect(audio, &Playback::progress, this, [this](int id, int ms) {
        if (id != sourceId || loading)
            return;
        // Count actual playback across pauses. A seek never counts as listening.
        const int delta = ms - position;
        if (playing && delta > 0 && delta < 1500) {
            listened += delta;
            countInterval(position, ms);
            if (listened >= 1000 && autoSkips > 0) {
                autoSkips = 0;
                unavailable.clear();
            }
            if (!started && listened >= (duration > 0 ? qBound(500, duration / 2, 10000) : 10000)) {
                started = true;
                record("brief");
            }
        }
        SET(position, ms);
        if (lastSeek >= 0 && ms > lastSeek + 180) {
            lastSeek = -1;
            seekWatch.stop();
        }
    });
    connect(audio, &Playback::ended, this, [this](int id) {
        if (id != sourceId)
            return;
        seekWatch.stop();
        SET(loading, false);
        SET(playing, false);
        finishListening(true);
        unavailable.clear();
        autoSkips = 5;
        if (!playNext.isEmpty())
            advance(1);
        else if (repeat == 2) {
            List active{current};
            if (waveQueue)
                filterHidden(active);
            if (!active.isEmpty())
                selectTrack(index);
            else
                advance(1);
        } else
            advance(1);
    });
    connect(audio, &Playback::failed, this, [this](int id, const QString &msg) {
        if (id == sourceId)
            playbackError(msg);
    });
    seekDelay.setSingleShot(true);
    connect(&seekDelay, &QTimer::timeout, this, &Engine::applySeek);
    seekWatch.setSingleShot(true);
    connect(&seekWatch, &QTimer::timeout, this, [this] {
        if (loading || fallback || activeManifest.isEmpty()) {
            playbackError("Не удалось загрузить фрагмент. Попробуйте ещё раз.");
        } else if (wantPlay && lastSeek >= 0) {
            // One recovery attempt at the fragment boundary if exact seeking stopped decoding.
            fallback = true;
            pendingSeek = lastSeek;
            applySeek();
        }
    });
    audioThread.start();
}
void Engine::playbackError(QString message) {
    seekWatch.stop();
    seekDelay.stop();
    if (!retried && str(current, "path").isEmpty() && !current.isEmpty()) {
        retried = true;
        streams.remove(str(current));
        routes.remove(str(current));
        manifests.remove(playbackUrl);
        startTrack(position);
        return;
    }
    ++sourceId;
    QMetaObject::invokeMethod(audio, &Playback::clear, Qt::QueuedConnection);
    playbackUrl.clear();
    pendingSeek = -1;
    SET(loading, false);
    SET(playing, false);
    SET(wantPlay, false);
    skipUnavailable(message);
}
void Engine::skipUnavailable(QString message) {
    started = false;
    listened = 0;
    QList<int> playable;
    if (autoSkips > 0) {
        unavailable.insert(str(current));
        const int n = int(queue.size());
        const int count = repeat == 1 || shuffle ? n - 1 : n - index - 1;
        for (int step = 1; step <= count; ++step) {
            const int row = (index + step) % n;
            const auto id = str(queue[row].toMap());
            if (!unavailable.contains(id) && (!shuffle || repeat == 1 || !played.contains(id)))
                playable << row;
        }
    }
    if (autoSkips > 0 && (!playNext.isEmpty() || !playable.isEmpty())) {
        --autoSkips;
        emit notice("Трек недоступен. Пропускаем…");
        const int row = playable.isEmpty() ? -1 : shuffle ? shuffledRow(playable) : playable.first();
        const int token = playToken;
        QTimer::singleShot(0, this, [this, token, row] {
            if (token != playToken)
                return;
            if (!playNext.isEmpty())
                advance(1);
            else
                selectTrack(row);
        });
        return;
    }
    autoSkips = 0;
    unavailable.clear();
    emit notice(message.left(120));
}
void Engine::countInterval(int start, int end) {
    auto it = intervals.lowerBound(start);
    if (it != intervals.begin() && std::prev(it).value() >= start)
        --it;
    while (it != intervals.end() && it.key() <= end) {
        start = qMin(start, it.key());
        end = qMax(end, it.value());
        covered -= it.value() - it.key();
        it = intervals.erase(it);
    }
    intervals.insert(start, end);
    covered += end - start;
}
void Engine::finishListening(bool ended) {
    if (listened > 0 && ended && (duration <= 0 ||
        covered >= (qint64(duration) * 8 / 10 - qMin(250, duration / 10))))
        record("completed");
    else if (listened > 0 && !started)
        record("skip");
    started = false;
    listened = 0;
    intervals.clear();
    covered = 0;
}
void Engine::play(List items, int row) {
    if (row < 0 || row >= items.size())
        return;
    if (items.at(row).toMap().value("unsupported").toBool()) {
        openOriginal(items.at(row).toMap());
        return;
    }
    playingPage.reset();
    for (int i = int(items.size()) - 1; i >= 0; --i)
        if (items.at(i).toMap().value("unsupported").toBool()) {
            items.removeAt(i);
            if (i < row)
                --row;
        }
    waveQueue = false;
    played.clear();
    trail.clear();
    SET(playNext, List{});
    queue = items;
    emit queueChanged();
    jump(row);
}
void Engine::playWave(int row) {
    if (row < 0 || row >= wave.size())
        return;
    play(wave, row);
    waveQueue = true;
    prefetchWave();
}
void Engine::jump(int row) {
    autoSkips = 0;
    unavailable.clear();
    selectTrack(row);
}
void Engine::selectTrack(int row, bool back) {
    if (row < 0 || row >= queue.size())
        return;
    SET(waitingForWave, false);
    if (shuffle && !back && !played.isEmpty() && str(current) != str(queue.at(row).toMap())) {
        trail << current;
        if (trail.size() > queue.size())
            trail.removeFirst();
    }
    finishListening(false);
    if (waveQueue && index >= 0 && row != index && !disliked.isEmpty()) {
        List active{current};
        filterHidden(active);
        if (active.isEmpty()) {
            queue.removeAt(index);
            if (index < row)
                --row;
            emit queueChanged();
        }
    }
    SET(index, row);
    SET(current, queue[row].toMap());
    if (!shuffle)
        played.clear();
    played.insert(str(current));
    retried = false;
    started = false;
    listened = 0;
    SET(wantPlay, true);
    startTrack();
    prefetchWave();
}
void Engine::startTrack(int resumeAt) {
    if (!audio)
        setupAudio();
    const int token = ++playToken;
    ++sourceId;
    seekDelay.stop();
    seekWatch.stop();
    activeManifest.clear();
    playbackUrl.clear();
    pendingSeek = resumeAt;
    lastSeek = -1;
    fallback = false;
    QMetaObject::invokeMethod(audio, &Playback::clear, Qt::QueuedConnection);
    SET(playing, false);
    SET(loading, true);
    SET(position, resumeAt);
    SET(duration, current.value("duration").toInt());
    SET(peaks, List{});
    stream(current, [this, token](QUrl u, QString err) {
        if (token != playToken)
            return;
        if (!err.isEmpty()) {
            pendingSeek = -1;
            SET(loading, false);
            SET(wantPlay, false);
            skipUnavailable(err);
            return;
        }
        playbackUrl = u;
        cachePlaylist(u);
        applySeek();
    });
    QUrl w(str(current, "waveform_url"));
    if (w.host() == "wave.sndcdn.com" && w.scheme() == "https")
        network(w, [this, token](QByteArray data, int) {
            if (token != playToken)
                return;
            auto samples = QJsonDocument::fromJson(data).object()["samples"].toArray();
            List points;
            for (auto v : samples)
                points << v.toDouble();
            SET(peaks, points);
        });
}
void Engine::enqueue(Map t, bool next) {
    if (t.isEmpty())
        return;
    if (next) {
        playNext.prepend(t);
        emit playNextChanged();
    } else
        queue.append(t);
    emit queueChanged();
    emit notice(next ? "Трек будет следующим" : "Добавлено в очередь");
}
void Engine::toggle() {
    if (waitingForWave) {
        finishQueue();
        return;
    }
    if (index < 0 && (!queue.isEmpty() || !playNext.isEmpty())) {
        step(1);
        return;
    }
    if (!audio || current.isEmpty())
        return;
    if (playbackUrl.isEmpty() && !loading) {
        jump(index);
        return;
    }
    SET(wantPlay, !wantPlay);
    if (pendingSeek >= 0)
        return; // load() will use the latest requested state.
    QMetaObject::invokeMethod(audio, &Playback::setPlaying, Qt::QueuedConnection, wantPlay);
    if (!loading) {
        if (!wantPlay)
            seekWatch.stop();
        else if (lastSeek >= 0)
            seekWatch.start(lastSeek > 0 && !fallback && !activeManifest.isEmpty() ? 4200 : 15000);
    }
}
void Engine::step(int direction) {
    if (direction > 0 && duration > 0 && qint64(covered) * 5 >= qint64(duration) * 4)
        finishListening(true);
    autoSkips = 0;
    unavailable.clear();
    advance(direction);
}
QList<int> Engine::unplayedRows() const {
    QList<int> rows;
    QSet<QString> seen = played;
    for (int i = 0; i < queue.size(); ++i) {
        const auto id = str(queue.at(i).toMap());
        if (!seen.contains(id)) {
            rows << i;
            seen.insert(id);
        }
    }
    return rows;
}
int Engine::shuffledRow(const QList<int> &rows) {
    auto options = unplayedRows();
    options.removeIf([this](int i) { return unavailable.contains(str(queue.at(i).toMap())); });
    if (options.isEmpty()) {
        if (repeat != 1)
            return -1;
        played.clear();
        for (int i : rows)
            if (str(queue.at(i).toMap()) != str(current))
                options << i;
    }
    return options.isEmpty() ? rows.first() : options.at(QRandomGenerator::global()->bounded(int(options.size())));
}
void Engine::prefetchWave() {
    if (waveQueue && waveState == "ready" && (shuffle ? unplayedRows().size() : queue.size() - index - 1) <= 2)
        appendWave();
}
void Engine::finishQueue() {
    ++sourceId;
    ++playToken;
    seekDelay.stop();
    seekWatch.stop();
    pendingSeek = -1;
    SET(loading, false);
    SET(playing, false);
    SET(waitingForWave, false);
    SET(wantPlay, false);
    playbackUrl.clear();
    SET(position, 0);
    autoSkips = 0;
    // A manual Next at the last row can arrive while audio is still playing.
    if (audio)
        QMetaObject::invokeMethod(audio, &Playback::clear, Qt::QueuedConnection);
}
void Engine::resumeWave() {
    if (waitingForWave && waveQueue && waveState != "loading") {
        SET(waitingForWave, false);
        advance(1);
    }
}
void Engine::advance(int direction) {
    if (direction > 0 && !playNext.isEmpty()) {
        queue.insert(index + 1, playNext.takeFirst());
        emit playNextChanged();
        emit queueChanged();
        selectTrack(index + 1);
        return;
    }
    int n = int(queue.size());
    if (!n)
        return;
    if (direction < 0 && position > 4000) {
        seek(0);
        return;
    }
    if (direction < 0 && shuffle) {
        while (!trail.isEmpty()) {
            const int prior = locate(queue, trail.takeLast());
            if (prior >= 0) {
                selectTrack(prior, true);
                return;
            }
        }
        seek(0);
        return;
    }
    if (index < 0) {
        selectTrack(direction < 0 ? n - 1 : 0);
        return;
    }
    if (direction > 0 && (shuffle ? unplayedRows().isEmpty() : index + 1 >= n)) {
        if (waveQueue && (waveState == "loading" || waveState == "ready")) {
            if (playing || loading) {
                finishListening(false);
                finishQueue();
            }
            SET(waitingForWave, true);
            SET(wantPlay, true);
            prefetchWave();
            return;
        }
        List active{current};
        if (waveQueue && n == 1)
            filterHidden(active);
        if (repeat != 1 || active.isEmpty()) {
            finishListening(false);
            finishQueue();
            return;
        }
    }
    int row = (index + n + direction) % n;
    if (direction > 0 && shuffle && n > 1) {
        QList<int> rows;
        for (int i = 0; i < n; ++i)
            if (i != index)
                rows << i;
        row = shuffledRow(rows);
    }
    selectTrack(row);
}
void Engine::cachePlaylist(QUrl u) {
    if (!u.path().endsWith(".m3u8") || manifests.contains(u) || manifestJobs.contains(u))
        return;
    manifestJobs.insert(u);
    network(u, [this, u](QByteArray data, int code) {
        manifestJobs.remove(u);
        if (code == 200 && canSlicePlaylist(data))
            manifests.insert(u, new QByteArray(data));
        if (playbackUrl == u)
            applySeek();
    });
}
void Engine::applySeek() {
    if (pendingSeek < 0 || seekDelay.isActive() || playbackUrl.isEmpty())
        return;
    if (activeManifest.isEmpty()) {
        if (const auto cached = manifests.object(playbackUrl))
            activeManifest = *cached;
        else if (pendingSeek > 0 && manifestJobs.contains(playbackUrl))
            return;
    }
    const int target = std::exchange(pendingSeek, -1);
    lastSeek = target;
    SET(loading, true);
    SET(playing, false);
    seekWatch.start(20000);
    QMetaObject::invokeMethod(audio, &Playback::load, Qt::QueuedConnection, ++sourceId, playbackUrl,
                              activeManifest, target, !fallback, wantPlay, float(volume));
}
void Engine::seek(int ms) {
    if (!audio || duration < 1)
        return;
    const int target = qBound(0, ms, qMax(0, duration - 100));
    if (playbackUrl.isEmpty() && !loading) {
        retried = false;
        startTrack(target);
        return;
    }
    // Invalidate queued notifications immediately. Only the last click in a burst
    // should open a new network source, even if a previous load is still finishing.
    ++sourceId;
    seekWatch.stop();
    fallback = false;
    if (pendingSeek < 0 && !playbackUrl.isLocalFile())
        QMetaObject::invokeMethod(audio, &Playback::setPlaying, Qt::QueuedConnection, false);
    pendingSeek = target;
    SET(position, target);
    SET(loading, true);
    SET(playing, false);
    if (playbackUrl.isLocalFile())
        applySeek();
    else
        seekDelay.start(150);
}
void Engine::loudness(double v) {
    SET(volume, qBound(0., v, 1.));
    if (audio)
        QMetaObject::invokeMethod(audio, &Playback::setVolume, Qt::QueuedConnection, float(volume));
    change("volume");
}
