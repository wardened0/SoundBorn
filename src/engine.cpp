#include "engine.h"
#include "ranking.h"
#include <QGuiApplication>
#include <QClipboard>
#include <QDesktopServices>

static Map defaults() {
    return {{"scroll_speed", 85}, {"smooth_scroll", true}, {"history_days", 7},
            {"blur", 0}, {"brightness", 0}, {"saturation", 0}, {"ui_scale", 100},
            {"radius", 10}, {"card_size", 204}, {"reduce_motion", false}, {"mica", false},
            {"cover_accent", false}, {"custom_bg", ""}, {"custom_surface", ""}, {"custom_fg", ""},
            {"cards", false}, {"discord", false}, {"taste_genres", QStringList{}},
            {"theme", "graphite"},     {"accent", "#ff5500"},    {"caption_color", "#000000"},
            {"compact_rows", false},   {"show_plays", true},     {"wallpaper_path", ""},
            {"wallpaper_opacity", 42}, {"wallpaper_fit", false}, {"ui_transparency", 0},
            {"dim_strength", 28},      {"decorations", true},    {"glow", 40}};
}

Engine::Engine(QString path, QString legacy, bool off) : dir(path), offline(off) {
    QDir().mkpath(dir);
    db = QSqlDatabase::addDatabase("QSQLITE");
    db.setDatabaseName(dir + "/library.sqlite");
    db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=1500");
    if (!db.open()) {
        error = db.lastError().text();
        return;
    }
    QSqlQuery q(db);
    if (!q.exec("CREATE TABLE IF NOT EXISTS library (section TEXT PRIMARY KEY, payload BLOB NOT NULL)") ||
        !q.exec("SELECT section,payload FROM library")) {
        error = q.lastError().text();
        return;
    }
    Map data;
    QStringList damaged;
    const QStringList arrays{"likes", "disliked", "playlists", "local_tracks", "history"};
    while (q.next()) {
        const QString key = q.value(0).toString();
        auto doc = QJsonDocument::fromJson(q.value(1).toByteArray());
        const auto value = doc.object().value("value");
        if (value.isUndefined() || (arrays.contains(key) && !value.isArray()) ||
            (key == "settings" && !value.isObject()) || (key == "volume" && !value.isDouble())) {
            damaged << key;
            continue;
        }
        data.insert(key, value.toVariant());
    }
    if (q.lastError().isValid()) {
        error = q.lastError().text();
        return;
    }
    q.finish();
    if (!damaged.isEmpty()) {
        const QString backup = dir + "/library-recovery-" + QUuid::createUuid().toString(QUuid::Id128) + ".sqlite";
        q.prepare("VACUUM INTO ?");
        q.addBindValue(backup);
        const bool saved = q.exec();
        recoveryInfo = QString("Не удалось прочитать разделы %1. ").arg(damaged.join(", ")) +
            (saved ? "Резервная копия сохранена в " + QDir::toNativeSeparators(backup)
                   : QString("Не удалось создать копию. Сохранение отключено до перезапуска."));
        if (!saved)
            q.exec("PRAGMA query_only=ON");
    }
    const bool first = data.isEmpty() && damaged.isEmpty();
    if (first && QFile::exists(legacy)) {
        QFile f(legacy);
        if (!f.open(QIODevice::ReadOnly)) {
            error = "Не удалось открыть прежнюю библиотеку SoundBorn";
            return;
        }
        auto doc = QJsonDocument::fromJson(f.readAll());
        if (!doc.isObject()) {
            error = "Файл прежней библиотеки повреждён. Исходная библиотека не изменена.";
            return;
        }
        data = doc.toVariant().toMap();
    }
    settings = defaults();
    const auto savedSettings = data.value("settings").toMap();
    for (auto [key, v] : savedSettings.asKeyValueRange())
        if (settings.contains(key))
            settings[key] = v;
    likes = data["likes"].toList();
    playlists = data["playlists"].toList();
    for (auto &entry : playlists) {
        auto playlist = entry.toMap();
        auto rows = playlist.value("tracks").toList();
        for (auto &item : rows) {
            auto track = item.toMap();
            const auto id = str(track);
            if (track.contains("match_on_play") || str(track, "artist").trimmed().isEmpty() ||
                !(id.startsWith("youtube:") || id.startsWith("deezer:")))
                continue;
            track["match_on_play"] = true;
            track["unsupported"] = false;
            item = track;
        }
        playlist["tracks"] = rows;
        entry = playlist;
    }
    local = data["local_tracks"].toList();
    history = data["history"].toList();
    disliked = data["disliked"].toList();
    for (auto it : std::as_const(history))
        recent << it.toMap().value("track", it);
    volume = qBound(0., data.value("volume", 0.75).toDouble(), 1.);
    index = -1;
    connect(this, &Engine::shuffleChanged, this, [this] {
        trail.clear();
        played.clear();
        if (!current.isEmpty())
            played.insert(str(current));
        prefetchWave();
    });
    saver.setSingleShot(true);
    connect(&saver, &QTimer::timeout, this, &Engine::flush);
    refresh.setSingleShot(true);
    connect(&refresh, &QTimer::timeout, this, [this] {
        if (!wavePending)
            recommend(false);
    });
    connect(this, &Engine::waveStateChanged, this, &Engine::resumeWave, Qt::QueuedConnection);
    if (first) {
        dirty = {"likes", "playlists", "local_tracks", "history", "volume", "settings"};
        flush();
    }
    auto cache = new QNetworkDiskCache(&net);
    cache->setCacheDirectory(dir + "/net");
    cache->setMaximumCacheSize(24 * 1024 * 1024);
    net.setCache(cache);
    QFile auth(dir + "/client");
    if (auth.open(QIODevice::ReadOnly))
        client = QString::fromLatin1(auth.readAll()).trimmed();
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, this, [this] {
        finish(helper ? "Помощник распознавания не ответил" :
               fragmentUrl.isLocalFile() ? "Не удалось прочитать файл" : "Ошибка сети. Время ожидания истекло");
    });
    setupCapture();
    status = "Выберите источник звука";
    setupIntegrations();
    setupAppearance();
    if (!offline)
        QTimer::singleShot(0, this, [this] {
            charts("all-music");
            recommend(false);
        });
}
Engine::~Engine() {
    finishListening(false);
    cancelDownload();
    cancel();
    flush();
    audioThread.quit();
    audioThread.wait();
    const auto connection = db.connectionName();
    db.close();
    db = QSqlDatabase();
    QSqlDatabase::removeDatabase(connection);
}
void Engine::change(QString key) {
    dirty.insert(key);
    saver.start(420);
    if (!offline && (key == "history" || key == "likes" || key == "playlists"))
        if (!refresh.isActive())
            refresh.start(wave.isEmpty() ? 1400 : 240000);
}
void Engine::flush() {
    if (dirty.isEmpty())
        return;
    Map all{{"likes", likes}, {"disliked", disliked}, {"playlists", playlists}, {"local_tracks", local},
            {"history", history}, {"settings", settings}, {"volume", volume}};
    QSqlQuery q(db);
    bool ok = db.transaction() && q.prepare("INSERT OR REPLACE INTO library VALUES (?,?)");
    for (auto k : std::as_const(dirty)) {
        if (!ok)
            break;
        q.bindValue(0, k);
        q.bindValue(1, QJsonDocument(QJsonObject{{"value", QJsonValue::fromVariant(all[k])}})
                           .toJson(QJsonDocument::Compact));
        ok = q.exec();
    }
    if (ok && db.commit()) {
        dirty.clear();
        error.clear();
    }
    else {
        db.rollback();
        error = "Не удалось сохранить библиотеку";
        emit notice(error);
        saver.start(5000);
    }
}
void Engine::setting(QString key, QVariant v) {
    if (!settings.contains(key) || settings[key] == v)
        return;
    const auto period = settings.value("history_days");
    const auto taste = settings.value("taste_genres");
    settings[key] = v;
    settingsUpdated(period, taste);
}
void Engine::resetGroup(QStringList keys) {
    const auto period = settings.value("history_days");
    const auto taste = settings.value("taste_genres");
    auto base=defaults();
    for(const auto &key:keys)
        if(base.contains(key)) settings[key]=base.value(key);
    if(keys.contains("wallpaper_path")) setWallpaper({});
    settingsUpdated(period, taste);
}
void Engine::resetSettings() {
    const auto period = settings.value("history_days");
    const auto taste = settings.value("taste_genres");
    settings = defaults();
    setWallpaper({});
    settingsUpdated(period, taste);
}
void Engine::settingsUpdated(QVariant previousPeriod, QVariant previousTaste) {
    if (previousPeriod != settings.value("history_days") || previousTaste != settings.value("taste_genres"))
        recommend(true);
    emit settingsChanged();
    change("settings");
}
void Engine::like(Map t) {
    if (!t.contains("id"))
        return;
    const auto key = Music::identity(t);
    if (disliked.removeIf([&](const QVariant &v) {
            return str(v.toMap()) == str(t) || Music::identity(v.toMap()) == key;
        })) {
        change("disliked");
        SET(wavePending, true);
        if (Music::identity(hiddenTrack) == key)
            SET(canUndoHide, false);
        if (locate(likes, t) >= 0)
            return;
    }
    int row = locate(likes, t);
    if (row < 0) {
        t["liked_at"] = QDateTime::currentSecsSinceEpoch();
        likes.prepend(t);
    } else
        likes.removeAt(row);
    emit likesChanged();
    change("likes");
}
void Engine::dislike(Map track) {
    if (str(track).isEmpty())
        return;
    if (locate(disliked, track) < 0) {
        disliked.prepend(track);
        change("disliked");
    }
    const int liked = locate(likes, track);
    hiddenTrack = track;
    hiddenRow = locate(wave, track);
    hiddenRelatedRow = locate(relatedTrends, track);
    pendingBeforeHide = wavePending;
    cancelRefresh();
    hiddenLike = liked >= 0 ? likes.at(liked).toMap() : Map{};
    if (liked >= 0) {
        likes.removeAt(liked);
        emit likesChanged();
        change("likes");
    }
    const auto equivalent = [&track](const QVariant &entry) {
        const auto candidate = entry.toMap();
        return str(candidate) == str(track) || Music::identity(candidate) == Music::identity(track);
    };
    auto remove = [equivalent](List rows) {
        rows.removeIf(equivalent);
        return rows;
    };
    SET(wave, remove(wave));
    SET(relatedTrends, remove(relatedTrends));
    if (waveQueue) {
        int active = index;
        for (int i = int(queue.size()) - 1; i >= 0; --i)
            if (i != index && equivalent(queue[i])) {
                queue.removeAt(i);
                if (i < index)
                    --active;
            }
        SET(index, active);
        trail.removeIf(equivalent);
        emit queueChanged();
    }
    syncHidden();
    SET(wavePending, true);
    SET(canUndoHide, true);
    emit notice("Скрыто из рекомендаций");
    prefetchWave();
}
void Engine::undoHide() {
    if (!canUndoHide)
        return;
    SET(canUndoHide, false);
    const int row = locate(disliked, hiddenTrack);
    if (row >= 0) {
        disliked.removeAt(row);
        change("disliked");
    }
    if (!hiddenLike.isEmpty() && locate(likes, hiddenLike) < 0) {
        likes.prepend(hiddenLike);
        emit likesChanged();
        change("likes");
    }
    if (hiddenRow >= 0 && locate(wave, hiddenTrack) < 0) {
        wave.insert(qMin(hiddenRow, int(wave.size())), hiddenTrack);
        emit waveChanged();
        if (waveQueue && locate(queue, hiddenTrack) < 0) {
            queue.insert(qBound(index + 1, hiddenRow, int(queue.size())), hiddenTrack);
            emit queueChanged();
        }
    }
    if (hiddenRelatedRow >= 0 && locate(relatedTrends, hiddenTrack) < 0) {
        relatedTrends.insert(qMin(hiddenRelatedRow, int(relatedTrends.size())), hiddenTrack);
        emit relatedTrendsChanged();
        syncHidden();
    }
    SET(wavePending, pendingBeforeHide);
    emit notice("Трек снова доступен для рекомендаций");
}
void Engine::playlist(QString op, int row, QString name, Map track) {
    name = name.trimmed();
    if (op == "new" && !name.isEmpty()) {
        Map p{{"id", QUuid::createUuid().toString(QUuid::Id128)},
              {"name", name},
              {"tracks", track.isEmpty() ? List{} : List{track}}};
        playlists.append(p);
    } else if (row >= 0 && row < playlists.size()) {
        Map p = playlists[row].toMap();
        List tracks = p["tracks"].toList();
        if (op == "delete")
            playlists.removeAt(row);
        else {
            if (op == "rename" && !name.isEmpty())
                p["name"] = name;
            if (op == "add" || op == "remove") {
                int i = locate(tracks, track);
                if (op == "add") {
                    if (i >= 0) {
                        emit notice("Трек уже в плейлисте");
                        return;
                    }
                    tracks.append(track);
                    emit notice("Добавлено в «" + str(p, "name") + "»");
                } else if (i >= 0)
                    tracks.removeAt(i);
                p["tracks"] = tracks;
            }
            playlists[row] = p;
        }
    } else
        return;
    emit playlistsChanged();
    change("playlists");
}
void Engine::removeLocal(Map t) {
    int i = locate(local, t);
    if (i >= 0) {
        local.removeAt(i);
        emit localChanged();
        change("local_tracks");
        cleanCovers();
    }
}
void Engine::cleanCovers() {
    if (importing)
        return;
    QSet<QString> used;
    auto collect = [&](const List &items) {
        for (const auto &v : items)
            used.insert(str(v.toMap().value("track", v).toMap(), "artwork"));
    };
    collect(local);
    collect(likes);
    collect(history);
    collect(queue);
    collect(playNext);
    for (const auto &v : std::as_const(playlists))
        collect(v.toMap().value("tracks").toList());
    QDir folder(dir + "/covers");
    static const QRegularExpression cached("^[a-f0-9]{64}\\.jpg$");
    for (const auto &name : folder.entryList({"*.jpg"}, QDir::Files | QDir::NoSymLinks))
        if (cached.match(name).hasMatch() && !used.contains(folder.filePath(name)))
            folder.remove(name);
}
void Engine::record(QString signal) {
    if (current.isEmpty())
        return;
    Map entry;
    for (int i = 0; i < history.size(); i++) {
        auto item = history[i].toMap();
        if (str(item.value("track", item).toMap()) == str(current)) {
            entry = item;
            history.removeAt(i);
            break;
        }
    }
    const auto now = QDateTime::currentSecsSinceEpoch();
    entry["track"] = current;
    entry["at"] = now;
    entry["signal"] = signal;
    if (signal == "completed") {
        entry["completed"] = qMin(1000, entry.value("completed").toInt() + 1);
        entry["completed_at"] = now;
    }
    history.prepend(entry);
    if (history.size() > 240)
        history.resize(240);
    recent.clear();
    for (auto item : std::as_const(history))
        recent << item.toMap().value("track", item);
    emit recentChanged();
    change("history");
}
void Engine::copy(QString text) {
    QGuiApplication::clipboard()->setText(text);
    emit notice("Скопировано");
}
QUrl Engine::url(QString path) {
    if (path.isEmpty())
        return {};
    return QDir::isAbsolutePath(path) ? QUrl::fromLocalFile(path) : QUrl(path);
}
void Engine::reveal(QString path) {
    const QFileInfo file(path);
    if (!file.isFile()) {
        emit notice("Файл не найден");
        return;
    }
    if (!QProcess::startDetached(qEnvironmentVariable("WINDIR") + "/explorer.exe",
                                 {"/select,", QDir::toNativeSeparators(file.absoluteFilePath())}))
        QDesktopServices::openUrl(QUrl::fromLocalFile(file.absolutePath()));
}
