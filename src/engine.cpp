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
    while (q.next()) {
        auto doc = QJsonDocument::fromJson(q.value(1).toByteArray());
        if (!doc.isObject()) {
            error = "Не удалось прочитать библиотеку";
            return;
        }
        data.insert(q.value(0).toString(), doc.object()["value"].toVariant());
    }
    const bool first = data.isEmpty();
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
    for (auto [key, v] : data.value("settings").toMap().asKeyValueRange())
        if (settings.contains(key))
            settings[key] = v;
    likes = data["likes"].toList();
    playlists = data["playlists"].toList();
    local = data["local_tracks"].toList();
    history = data["history"].toList();
    disliked = data["disliked"].toList();
    for (auto it : history.mid(0, 12))
        recent << it.toMap().value("track", it);
    volume = qBound(0., data.value("volume", 0.75).toDouble(), 1.);
    index = -1;
    connect(this, &Engine::shuffleChanged, this, [this] {
        played.clear();
        if (!current.isEmpty())
            played.insert(str(current));
        prefetchWave();
    });
    saver.setSingleShot(true);
    connect(&saver, &QTimer::timeout, this, &Engine::flush);
    refresh.setSingleShot(true);
    connect(&refresh, &QTimer::timeout, this, [this] { recommend(false); });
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
            {"history", history}, {"settings", settings},   {"volume", volume}};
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
        for (int i = int(queue.size()) - 1; i > index; --i)
            if (equivalent(queue[i]))
                queue.removeAt(i);
        emit queueChanged();
    }
    emit notice("Скрыто из рекомендаций");
    recommend(true);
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
    }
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
    for (auto item : history.mid(0, 12))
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
