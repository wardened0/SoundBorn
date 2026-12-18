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
    if (!ref.isNull()) {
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
            auto art = covers + "/" + hash + ".jpg";
            if (!QFile::exists(art) && bytes.size() < 20000000) {
                auto image = QImage::fromData(reinterpret_cast<const uchar *>(bytes.data()), bytes.size());
                if (!image.isNull())
                    image.scaled(512, 512, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                        .save(art, "JPEG", 88);
            }
            if (QFile::exists(art))
                t["artwork"] = art;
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
        if (!rows.isEmpty()) {
            local += rows;
            change("local_tracks");
            emit localChanged();
        }
        SET(importing, false);
        emit notice(QString("Добавлено треков: %1").arg(rows.size()));
    });
    QString covers = dir + "/covers";
    QDir().mkpath(covers);
    QSet<QString> known;
    for (auto it : std::as_const(local))
        known.insert(QDir::fromNativeSeparators(str(it.toMap(), "path")).toLower());
    watch->setFuture(QtConcurrent::run([paths, covers, known]() mutable {
        List out;
        auto extensions = QString("mp3 m4a mp4 aac flac wav ogg oga opus wma aiff aif ape").split(' ');
        auto add = [&](QFileInfo info) {
            if (!info.isFile() || !extensions.contains(info.suffix().toLower()))
                return;
            auto p = info.absoluteFilePath();
            if (known.contains(p.toLower()))
                return;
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
        else if (repeat == 2)
            selectTrack(index);
        else if (index + 1 < queue.size() || repeat == 1 || (shuffle && queue.size() > 1))
            advance(1);
        else {
            // Replay from the original beginning after a seek into an HLS playlist.
            ++sourceId;
            SET(wantPlay, false);
            playbackUrl.clear();
            SET(position, 0);
            autoSkips = 0;
        }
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
            if (!unavailable.contains(str(queue[row].toMap())))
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
void Engine::finishListening(bool ended) {
    if (listened > 0 && ended && (duration <= 0 ||
        listened >= (qint64(duration) * 8 / 10 - qMin(250, duration / 10))))
        record("completed");
    else if (listened > 0 && !started)
        record("skip");
    started = false;
    listened = 0;
}
void Engine::play(List items, int row) {
    if (row < 0 || row >= items.size())
        return;
    waveQueue = false;
    played.clear();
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
void Engine::selectTrack(int row) {
    if (row < 0 || row >= queue.size())
        return;
    finishListening(false);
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
    if (direction > 0 && duration > 0 && qint64(listened) * 5 >= qint64(duration) * 4)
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
        played = {str(current)};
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
    if (index < 0) {
        selectTrack(direction < 0 ? n - 1 : 0);
        return;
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
