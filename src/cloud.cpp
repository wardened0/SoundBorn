#include "ranking.h"
#include "engine.h"
#ifdef SOUNDBORN_TESTS
#include "playback.h"
#endif
#include <QDesktopServices>
#include <QProcess>
#include <QFutureWatcher>
#include <cmath>
#include <QtConcurrent>

static QString audioRoute(Map raw) {
    QString hls;
    for (const auto &item : raw["media"].toMap()["transcodings"].toList()) {
        auto m = item.toMap();
        auto protocol = str(m["format"].toMap(), "protocol");
        auto url = str(m, "url");
        if (url.isEmpty() || (str(raw, "policy") == "SNIP" && m.contains("snipped") && !m.value("snipped").toBool()))
            continue;
        // Use only the authorization returned with this transcoding, including previews.
        const auto authorization = str(raw, "track_authorization");
        if (!authorization.isEmpty()) {
            QUrl target(url);
            QUrlQuery query(target);
            if (!query.hasQueryItem("track_authorization"))
                query.addQueryItem("track_authorization", QUrl::toPercentEncoding(authorization));
            target.setQuery(query);
            url = target.toString(QUrl::FullyEncoded);
        }
        if (protocol == "progressive")
            return url;
        if (protocol == "hls" && hls.isEmpty())
            hls = url;
    }
    return hls;
}

static Map trackResponse(const QByteArray &bytes, bool expectTracks) {
    const auto doc = QJsonDocument::fromJson(bytes);
    if (expectTracks && doc.isArray())
        return Map{{"collection", doc.array().toVariantList()}};
    if (expectTracks && !doc.object().value("collection").isArray())
        return {};
    return doc.object().toVariantMap();
}

static QString serviceError(int code) {
    if (code == 429)
        return "Слишком много запросов (429). Повторите позже";
    if (code == 403 || code == 451)
        return QString("Доступ ограничен сервисом или регионом (%1)").arg(code);
    return code ? QString("Ошибка SoundCloud (%1)").arg(code)
                : "Нет доступа к SoundCloud. Проверьте подключение";
}

#ifdef SOUNDBORN_TESTS
bool verifyPreview() {
    Map tc{{"format", Map{{"protocol", "hls"}}}, {"url", "https://api-v2.soundcloud.com/preview?x=3"}};
    Map raw{{"id", 42},
            {"policy", "SNIP"},
            {"track_authorization", "a+/=b&c"},
            {"media", Map{{"transcodings", List{tc}}}}};
    QUrlQuery query{QUrl(audioRoute(raw))};
    const auto row = tracks(Map{{"collection", List{raw}}}).first().toMap();
    tc["format"] = Map{{"protocol", "cbc-encrypted-hls"}};
    raw["policy"] = "ALLOW";
    raw["media"] = Map{{"transcodings", List{tc}}};
    const auto unsupported = tracks(Map{{"collection", List{raw}}}).first().toMap();
    raw["media"] = Map{};
    const auto empty = tracks(Map{{"collection", List{raw}}}).first().toMap();
    return empty.value("unsupported").toBool() && serviceError(429).contains("429") &&
           serviceError(451).contains("регион") &&
           tracks(trackResponse(R"([{"id":123}])", true)).size() == 1 &&
           tracks(trackResponse(R"({"collection":[{"id":123}]})", true)).size() == 1 &&
           trackResponse("{}", true).isEmpty() && query.queryItemValue("track_authorization", QUrl::FullyDecoded) == "a+/=b&c" &&
           query.queryItemValue("x") == "3" && str(row, "policy") == "SNIP" &&
           !row.contains("track_authorization") && unsupported.value("unsupported").toBool();
}
#endif

List tracks(Map data) {
    if (data.contains("ready"))
        return data["ready"].toList();
    List out;
    QHash<QString, int> ids;
    for (const auto &item : data.value("collection").toList()) {
        auto raw = item.toMap().value("track", item).toMap();
        if (str(raw).isEmpty() || str(raw, "policy") == "BLOCK" ||
            !raw.value("streamable", true).toBool())
            continue;
        const auto existing = ids.value(str(raw), -1);
        if (existing >= 0 && (str(raw, "policy") == "SNIP" ||
                              str(out[existing].toMap(), "policy") != "SNIP"))
            continue;
        Map user = raw["user"].toMap();
        QString image = str(raw, "artwork_url");
        if (image.isEmpty())
            image = str(user, "avatar_url");
        image.replace("-large.", "-t300x300.");
        Map t{{"id", raw["id"]},
              {"title", raw["title"]},
              {"artist", user["username"]},
              {"artist_id", user["id"]},
              {"genre", raw["genre"]},
              {"tag_list", raw["tag_list"]},
              {"artwork", image},
              {"duration", raw["duration"]},
              {"permalink", raw["permalink_url"]},
              {"plays", raw["playback_count"]},
              {"likes", raw["likes_count"]},
              {"policy", raw["policy"]},
              {"waveform_url", raw["waveform_url"]}};
        const auto creditedArtist = str(raw.value("publisher_metadata").toMap(), "artist");
        if (!creditedArtist.isEmpty())
            t["credited_artist"] = creditedArtist;
        if (raw.contains("media") && audioRoute(raw).isEmpty())
            t["unsupported"] = true;
        if (existing >= 0)
            out[existing] = t;
        else {
            ids.insert(str(raw), int(out.size()));
            out.append(t);
        }
    }
    return out;
}

void Engine::network(QUrl u, std::function<void(QByteArray, int)> cb) {
    QNetworkRequest r(u);
    r.setRawHeader(
        "User-Agent",
        "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/131.0.0.0 Safari/537.36");
    r.setRawHeader("Origin", "https://soundcloud.com");
    r.setRawHeader("Referer", "https://soundcloud.com/");
    r.setTransferTimeout(16000);
    if (u.host() == "wave.sndcdn.com")
        r.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::PreferCache);
    auto reply = net.get(r);
    connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > 12 * 1024 * 1024)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [reply, cb] {
        int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply->deleteLater();
        // An interrupted download can still carry the original HTTP 200 header.
        if (reply->error() != QNetworkReply::NoError)
            cb({}, code >= 400 ? code : 0);
        else
            cb(reply->readAll(), code);
    });
}
void Engine::authorized(QString id) {
    client = id;
    if (!id.isEmpty()) {
        QSaveFile f(dir + "/client");
        if (f.open(QIODevice::WriteOnly)) {
            f.write(id.toLatin1());
            f.commit();
        }
    }
    const auto list = std::exchange(pending, {});
    for (auto &cb : list)
        cb(!id.isEmpty());
}
void Engine::asset(QStringList urls) {
    if (urls.isEmpty()) {
        authorized("");
        return;
    }
    auto u = urls.takeFirst();
    network(u, [this, urls](QByteArray data, int) {
        static const QRegularExpression key(R"xx(client_id\s*[:=]\s*["']?([a-zA-Z0-9]{32}))xx");
        auto m = key.match(QString::fromUtf8(data));
        if (m.hasMatch())
            authorized(m.captured(1));
        else
            asset(urls);
    });
}
void Engine::authorize(std::function<void(bool)> cb) {
    if (!client.isEmpty()) {
        cb(true);
        return;
    }
    pending.append(cb);
    if (pending.size() > 1)
        return;
    accessError = "Нет доступа к SoundCloud. Проверьте подключение";
    network(QUrl("https://soundcloud.com/"), [this](QByteArray body, int status) {
        if (status == 200)
            accessError = "SoundCloud не предоставил идентификатор клиента. Попробуйте позже.";
        QRegularExpression rx(R"xx(<script[^>]+src="([^"]+)")xx");
        QString html = QString::fromUtf8(body);
        auto it = rx.globalMatch(html);
        QStringList urls;
        while (it.hasNext() && urls.size() < 32) {
            auto u = QUrl("https://soundcloud.com/").resolved(QUrl(it.next().captured(1)));
            if (u.scheme() == "https" && (u.host().endsWith(".sndcdn.com") || u.host() == "soundcloud.com"))
                urls << u.toString();
        }
        asset(urls);
    });
}
void Engine::request(QString route, QUrlQuery params, Result cb, bool retry) {
#ifdef SOUNDBORN_TESTS
    if (fixture) {
        fixture(route, params, cb);
        return;
    }
#endif
    authorize([=, this](bool ok) {
        if (!ok) {
            cb({}, accessError);
            return;
        }
        QUrl u(route.startsWith("/") ? "https://api-v2.soundcloud.com" + route : route);
        if (u.scheme() != "https" ||
            !(u.host() == "soundcloud.com" || u.host().endsWith(".soundcloud.com"))) {
            cb({}, "Неизвестный адрес потока");
            return;
        }
        QUrlQuery query(u);
        for (auto pair : params.queryItems(QUrl::FullyEncoded))
            query.addQueryItem(pair.first, pair.second);
        QString used = client;
        query.addQueryItem("client_id", used);
        u.setQuery(query);
        network(u, [=, this](QByteArray bytes, int code) {
            if (retry && (code == 401 || code == 403)) {
                if (client == used)
                    client.clear();
                request(route, params, cb, false);
                return;
            }
            if (code != 200) {
                cb({}, serviceError(code));
            return;
            }
            // Avoid parsing large search and recommendation payloads on the render path.
            using Batch = QPair<Map, QHash<QString, QString>>;
            auto w = new QFutureWatcher<Batch>(this);
            connect(w, &QFutureWatcher<Batch>::finished, this, [this, w, cb] {
                auto batch = w->result();
                w->deleteLater();
                if (routes.size() > 1200)
                    routes.clear();
                routes.insert(batch.second);
                cb(batch.first, batch.first.isEmpty() ? QString("Некорректный ответ SoundCloud") : QString());
            });
            const bool expectTracks =
                route.endsWith("/tracks") || route == "/charts" || route.endsWith("/related");
            w->setFuture(QtConcurrent::run([bytes, expectTracks] {
                Batch batch;
                batch.first = trackResponse(bytes, expectTracks);
            if (batch.first.contains("collection")) {
                    for (const auto &item : batch.first.value("collection").toList()) {
                        auto raw = item.toMap().value("track", item).toMap();
                        auto path = audioRoute(raw);
                        if (!path.isEmpty() && str(raw, "policy") != "SNIP")
                            batch.second.insert(str(raw), path);
                    }
                    const QUrlQuery cursor(QUrl(str(batch.first, "next_href")));
                bool ok = false;
                const int next = cursor.queryItemValue("offset").toInt(&ok);
                batch.first = Map{{"ready", tracks(batch.first)}, {"next", ok ? next : -1}};
                }
                return batch;
            }));
        });
    });
}

void Engine::prepare(Map t) {
    if (offline || str(t).isEmpty() || !str(t, "path").isEmpty() || resolving.size() > 1)
        return;
    stream(t, [this](QUrl url, QString err) {
        if (err.isEmpty())
            cachePlaylist(url);
    });
}

void Engine::stream(Map t, Stream cb) {
    auto id = str(t);
    if (!str(t, "path").isEmpty()) {
        auto path = str(t, "path");
        if (QFileInfo::exists(path))
            cb(QUrl::fromLocalFile(path), {});
        else
            cb({}, "Файл не найден");
        return;
    }
    if (streams.value(id).first > QDateTime::currentSecsSinceEpoch()) {
        cb(streams[id].second, {});
        return;
    }
    resolving[id].append(cb);
    if (resolving[id].size() > 1)
        return;
    auto done = [this, id](QUrl url, QString error) {
        auto calls = resolving.take(id);
        for (auto &callback : calls)
            callback(url, error);
    };
    if (t.value("match_on_play").toBool()) {
        const auto key = Music::identity(t);
        const auto query = str(t, "artist") + " " + str(t, "title");
        request("/search/tracks", {{"q", QUrl::toPercentEncoding(query.left(240))}, {"limit", "30"}},
                [this, t, key, id, done](Map data, QString error) {
            if (!error.isEmpty()) {
                done({}, error);
                return;
            }
            const auto length = t.value("duration").toLongLong();
            for (const auto &row : tracks(data)) {
                auto candidate = row.toMap();
                if (candidate.value("unsupported").toBool() || str(candidate, "policy") != "ALLOW")
                    continue;
                if (!str(candidate, "credited_artist").isEmpty())
                    candidate["artist"] = candidate.value("credited_artist");
                const auto actual = candidate.value("duration").toLongLong();
                if (!key.startsWith("pair:") || Music::identity(candidate) != key ||
                    (length > 0 && (actual <= 0 || qAbs(length - actual) > 4000)))
                    continue;
                stream(candidate, [this, id, done](QUrl url, QString error) {
                    if (error.isEmpty())
                        streams.insert(id, {QDateTime::currentSecsSinceEpoch() + 450, url});
                    done(url, error);
                });
                return;
            }
            done({}, "В SoundCloud нет точного совпадения. Оригинал доступен по ссылке в меню трека.");
        });
        return;
    }
    const auto route = routes.value(id);
    if (route.isEmpty()) {
        getStream(id, {}, done);
        return;
    }
    // A cached transcoding can expire while a track stays in a playlist.
    // Refresh its metadata once, keeping all concurrent listeners together.
    getStream(id, route, [this, id, done](QUrl url, QString error) {
        if (error.isEmpty())
            done(url, {});
        else
            getStream(id, {}, done);
    });
}
void Engine::getStream(QString id, QString route, Stream cb) {
    if (route.isEmpty()) {
        request("/tracks/" + id, {}, [=, this](Map raw, QString err) {
            auto path = audioRoute(raw);
            if (path.isEmpty()) {
                cb({}, err.isEmpty() ? QString("Трек недоступен") : err);
                return;
            }
            routes.insert(id, path);
            getStream(id, path, cb);
        });
        return;
    }
    request(route, {}, [=, this](Map reply, QString e) {
        QUrl u(str(reply, "url"));
        if (u.scheme() != "https" || !u.userInfo().isEmpty() ||
            !(u.host().endsWith(".soundcloud.cloud") || u.host().endsWith(".sndcdn.com") ||
              u.host().endsWith(".soundcloud.com"))) {
            if (routes.value(id) == route)
                routes.remove(id);
            cb({}, e.isEmpty() ? QString("Поток недоступен") : e);
            return;
        }
        if (streams.size() > 100)
            streams.clear();
        streams.insert(id, {QDateTime::currentSecsSinceEpoch() + 450, u});
        cb(u, {});
    });
}
struct TrackPage {
    struct Source {
        QString route, query;
        int offset = 0;
    };
    QList<Source> sources;
    List rows, pending;
    QSet<QString> seen;
    QString key, genre;
    Music::Profile profile;
    Map localSeed;
    qint64 expires = 0;
    int requests = 0;
    bool fallback = false;

    void collect(const List &batch) {
        for (const auto &v : batch) {
            const auto t = v.toMap();
            if (seen.contains(str(t)) || (!genre.isEmpty() && !Music::tags(t).contains(genre)))
                continue;
            pending << v;
            seen.insert(str(t));
        }
    }
};

void Engine::pageState(QString kind, QString state, QString error) {
    auto p = pages.value(kind);
    if (!p)
        return;
    QString info = error;
    if (info.isEmpty() && state == "loading" && p->rows.isEmpty())
        info = "Загружаем треки…";
    if (kind == "search") {
        SET(results, p->rows);
        SET(searchInfo, info.isEmpty() ? QString("Найдено треков: %1").arg(results.size()) : info);
    } else if (kind == "trends") {
        SET(trends, p->rows);
        if (info.isEmpty())
            info = p->fallback ? "Популярная музыка · поиск" :
                   p->genre.isEmpty() ? "Чарт SoundCloud" : "Подборка по жанру · " + p->genre;
        SET(trendInfo, info);
    } else if (kind == "similar") {
        SET(similar, p->rows);
        SET(similarInfo, !info.isEmpty() ? info : similar.isEmpty() ? QString("Похожих треков пока нет")
                                                                  : QString("Похожих треков: %1").arg(similar.size()));
    } else {
        SET(relatedTrends, p->rows);
    }
    pageStates[kind] = state;
    emit pageStatesChanged();
}

void Engine::invalidateSearch() {
    pages.remove("search");
    pageStates.remove("search");
    emit pageStatesChanged();
}

void Engine::search(QString query) {
    invalidateSearch();
    query = query.trimmed();
    if (query.size() < 2) {
        SET(results, List{});
        SET(searchInfo, QString("Введите название трека или имя артиста"));
        return;
    }
    startPage("search", query);
}

void Engine::charts(QString genre) {
    startPage("trends", genre);
}

void Engine::startPage(QString kind, QString key, bool force) {
    const auto cacheKey = kind + "/" + key.toCaseFolded();
    auto hit = pageCache.value(cacheKey);
    if (!force && hit && hit->expires > QDateTime::currentSecsSinceEpoch()) {
        pages[kind] = std::make_shared<TrackPage>(*hit);
        pageState(kind, hit->sources.isEmpty() && hit->pending.isEmpty() ? "end" : "ready");
        return;
    }
    auto p = std::make_shared<TrackPage>();
    p->key = cacheKey;
    if (kind == "trends" && key == "all-music")
        p->sources.append(TrackPage::Source{"/charts", {}});
    else {
        const auto term = kind == "trends" && key.startsWith("style:") ? key.mid(6) : key;
        if (kind == "trends")
            p->genre = Music::normalize(term);
        p->sources.append(TrackPage::Source{"/search/tracks", term});
        if (kind == "search")
            p->sources.append(TrackPage::Source{"/youtube/search", term});
    }
    pages[kind] = p;
    pageState(kind, "loading");
    fillPage(kind);
}

void Engine::loadMore(QString kind) {
    auto p = pages.value(kind);
    const auto state = str(pageStates, kind);
    if (!p || (state != "ready" && state != "error" && state != "more"))
        return;
    p->requests = 0;
    pageState(kind, "loading");
    fillPage(kind);
}

void Engine::playPage(QString kind, int row) {
    auto p = pages.value(kind);
    if (!p || row < 0 || row >= p->rows.size())
        return;
    play(p->rows, row);
    playingPage = p;
}

void Engine::openOriginal(Map track) {
    QUrl u(str(track, "permalink"));
    if (u.scheme() == "https" && u.userInfo().isEmpty() && (u.host() == "soundcloud.com" || u.host().endsWith(".soundcloud.com") ||
        u.host() == "youtu.be" || u.host() == "youtube.com" || u.host().endsWith(".youtube.com") ||
        u.host() == "www.deezer.com" || u.host() == "open.spotify.com" || u.host() == "music.yandex.ru"))
        QDesktopServices::openUrl(u);
    else
        emit notice("Нет ссылки на оригинал");
}

void Engine::importSoundCloudTracks(Map playlist, List loaded, int offset) {
    const auto entries = playlist.value("tracks").toList();
    const int limit = int(qMin(qsizetype(1000), entries.size()));
    for (; offset < limit; ) {
        const int end = qMin(offset + 50, limit);
        const auto batch = entries.mid(offset, end - offset);
        QStringList missing;
        QHash<QString, QVariant> byId;
        for (const auto &item : batch) {
            const auto raw = item.toMap();
            const auto id = str(raw);
            if (!str(raw, "title").isEmpty()) {
                const auto normalized = tracks(Map{{"collection", List{item}}});
                if (!normalized.isEmpty())
                    byId.insert(id, normalized.first());
            } else if (id.toLongLong() > 0 && !missing.contains(id)) {
                missing << id;
            }
        }
        auto append = [batch](List &rows, const QHash<QString, QVariant> &tracksById) {
            for (const auto &item : batch) {
                const auto track = tracksById.value(str(item.toMap()));
                if (track.isValid()) {
                    auto row = track.toMap();
                    row["provider"] = "SoundCloud";
                    rows << row;
                }
            }
        };
        if (missing.isEmpty()) {
            append(loaded, byId);
            offset = end;
            continue;
        }
        request("/tracks", {{"ids", missing.join(',')}},
                [this, playlist, loaded, byId, append, end](Map data, QString error) mutable {
            if (!error.isEmpty()) {
                SET(playlistImportError, error);
                SET(playlistImporting, false);
                return;
            }
            for (const auto &item : tracks(data))
                byId.insert(str(item.toMap()), item);
            append(loaded, byId);
            importSoundCloudTracks(playlist, loaded, end);
        });
        return;
    }
    QSet<QString> ids;
    loaded.removeIf([&](const QVariant &item) {
        const auto id = str(item.toMap());
        if (ids.contains(id))
            return true;
        ids.insert(id);
        return false;
    });
    playlist["provider"] = "SoundCloud";
    playlist["limited"] = qMax(entries.size(), playlist.value("track_count").toLongLong()) > limit;
    saveImportedPlaylist(playlist, loaded);
}

void Engine::fillPage(QString kind) {
    auto p = pages.value(kind);
    if (p->pending.size() >= 40 || p->sources.isEmpty() || p->requests >= 5) {
        const auto added = p->pending.mid(0, 40);
        p->pending.remove(0, added.size());
        const bool first = p->rows.isEmpty();
        p->rows += added;
        if (playingPage.lock() == p && !added.isEmpty()) {
            for (const auto &v : added)
                if (!v.toMap().value("unsupported").toBool() && locate(queue, v.toMap()) < 0 && locate(playNext, v.toMap()) < 0)
                    queue << v;
            emit queueChanged();
        }
        if (first && !p->rows.isEmpty() && !p->key.isEmpty()) {
            if (!pageCache.contains(p->key) && pageCache.size() >= 128)
                pageCache.erase(std::min_element(pageCache.begin(), pageCache.end(),
                    [](const auto &a, const auto &b) { return a->expires < b->expires; }));
            p->expires = QDateTime::currentSecsSinceEpoch() +
                         (kind == "similar" ? 1800 : kind == "trends" ? 900 : 240);
            pageCache[p->key] = std::make_shared<TrackPage>(*p);
        }
        pageState(kind, p->sources.isEmpty() && p->pending.isEmpty() ? "end" :
                        added.isEmpty() ? "more" : "ready");
        return;
    }
    const auto src = p->sources.first();
    ++p->requests;
    if (src.route == "/youtube/search") {
        p->sources.removeFirst();
#ifdef SOUNDBORN_TESTS
        if (fixture) {
            fixture(src.route, QUrlQuery{{"q", QUrl::toPercentEncoding(src.query)}},
                    [this, p, kind](Map data, QString error) {
                if (pages.value(kind) != p)
                    return;
                if (!error.isEmpty()) {
                    pageState(kind, p->rows.isEmpty() ? "error" : "end", p->rows.isEmpty() ? error : QString{});
                    return;
                }
                p->collect(tracks(data));
                fillPage(kind);
            });
            return;
        }
#endif
        auto watcher = new QFutureWatcher<bool>(this);
        connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, p, kind, query = src.query] {
            const bool valid = watcher->result();
            watcher->deleteLater();
            if (pages.value(kind) != p) return;
            if (!valid) { pageState(kind, p->rows.isEmpty() ? "error" : "end", p->rows.isEmpty() ? "Помощник поиска не прошёл проверку" : QString{}); return; }
            auto process = new QProcess(this);
            process->setWorkingDirectory(QCoreApplication::applicationDirPath() + "/Recognizer");
            QTimer::singleShot(30000, process, [process] { if (process->state() != QProcess::NotRunning) process->kill(); });
            connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
                    [this, process, p, kind](int code, QProcess::ExitStatus exit) {
                const auto bytes = process->readAllStandardOutput(); process->deleteLater();
                if (pages.value(kind) != p) return;
                List rows;
                if (code == 0 && exit == QProcess::NormalExit) {
                    for (const auto &v : QJsonDocument::fromJson(bytes).array()) {
                        const auto t = v.toObject(); const QUrl url(t.value("url").toString()); const auto id = t.value("id").toString();
                        if (id.isEmpty() || url.scheme() != "https" ||
                            (url.host() != "youtube.com" && url.host() != "www.youtube.com" && url.host() != "youtu.be")) continue;
                        rows << Map{{"id", "youtube:" + id}, {"title", t.value("title").toString()},
                            {"artist", t.value("artist").toString()}, {"duration", t.value("duration").toInt() * 1000},
                            {"artwork", t.value("artwork").toString()}, {"permalink", url.toString()},
                            {"provider", "YouTube"}, {"unsupported", true}};
                    }
                }
                p->collect(rows); fillPage(kind);
            });
            process->start(QCoreApplication::applicationDirPath() + "/Recognizer/Recognizer.exe", {"search"});
            if (process->waitForStarted(2000)) { process->write(query.toUtf8()); process->closeWriteChannel(); }
            else { process->deleteLater(); if (pages.value(kind) == p) pageState(kind, p->rows.isEmpty() ? "error" : "end", p->rows.isEmpty() ? "Не удалось запустить помощник поиска" : QString{}); }
        });
        watcher->setFuture(QtConcurrent::run(verifyRecognizer)); return;
    }
    QUrlQuery q{{"limit", "40"}, {"linked_partitioning", "1"}};
    if (src.offset)
        q.addQueryItem("offset", QString::number(src.offset));
    if (src.route == "/charts") {
        q.addQueryItem("genre", "soundcloud:genres:all-music");
        q.addQueryItem("kind", "trending");
    } else if (!src.query.isEmpty())
        q.addQueryItem("q", QUrl::toPercentEncoding(src.query));
    request(src.route, q, [=, this](Map raw, QString error) {
        if (pages.value(kind) != p)
            return;
        if (!error.isEmpty()) {
            if (src.route == "/charts" && !src.offset && error.contains("404")) {
                p->fallback = true;
                p->sources.first() = {"/search/tracks", "popular music"};
                fillPage(kind);
            } else if (src.route.endsWith("/related") && error.contains("404")) {
                p->sources.removeFirst();
                fillPage(kind);
            } else {
                pageState(kind, "error", error);
            }
            return;
        }
        auto rows = tracks(raw);
        p->sources.removeFirst();
        const int next = raw.value("next", -1).toInt();
        if (next > src.offset && !rows.isEmpty())
            p->sources.append(TrackPage::Source{src.route, src.query, next});
        if (kind == "similar" || kind == "related") {
            QHash<QString, double> neighbors;
            if (src.route.endsWith("/related")) {
                int n = 0;
                for (const auto &v : rows)
                    neighbors[str(v.toMap())] = 3. - n++ * .05;
            } else if (!p->localSeed.isEmpty())
                rows.removeIf([&](const QVariant &v) { return !Music::matches(p->localSeed, v.toMap()); });
            if (kind == "related") {
                filterHidden(rows);
                rows.removeIf([](const QVariant &v) { return v.toMap().value("unsupported").toBool(); });
            }
            rows = p->profile.rank(rows, neighbors, 0, p->rows + p->pending, false, kind == "related");
        }
        p->collect(rows);
        fillPage(kind);
    });
}
struct WaveSession {
    Music::Profile profile;
    QStringList searchArtists;
    QHash<QString, double> neighbors;
    List candidates, pool, similar;
    int emptyPages = 0, requests = 0;
    QString key, label;
    unsigned seed = 0;
    int jobs = 0, page = 0;
    bool wantMore = false;
    bool initialized = false;
    bool automatic = false;
    QString error;
    bool canFetch() const {
        return !profile.sources(page).isEmpty() ||
               (emptyPages < 3 && (!profile.genres.isEmpty() || !searchArtists.isEmpty()));
    }
    bool hasMore() const { return !pool.isEmpty() || canFetch(); }
    bool needsBatch() const { return pool.size() < 40 && requests < 6 && canFetch(); }
};

void Engine::resetRelated(List rows) {
    auto p = std::make_shared<TrackPage>();
    pages["related"] = p;
    if (session) {
        p->profile = session->profile;
        for (const auto &id : p->profile.sources(0)) {
            const auto cached = relatedCache.value(id);
            const int next = cached.second.value("next", 0).toInt();
            if (next > 0 || !cached.first)
                p->sources.append(TrackPage::Source{"/tracks/" + id + "/related", {}, qMax(0, next)});
        }
    }
    p->collect(rows);
    p->rows = p->pending.mid(0, 40);
    p->pending = p->pending.mid(40);
    pageState("related", p->sources.isEmpty() && p->pending.isEmpty() ? "end" : "ready");
}
void Engine::related(QString id, bool force, Result done) {
    auto entry = relatedCache.value(id);
    if (!force && entry.first > QDateTime::currentSecsSinceEpoch()) {
        done(entry.second, {});
        return;
    }
    request("/tracks/" + id + "/related", {{"limit", "40"}, {"linked_partitioning", "1"}}, [this, id, done](Map data, QString err) {
        if (err.isEmpty()) {
            if (relatedCache.size() >= 128)
                relatedCache.erase(std::min_element(relatedCache.begin(), relatedCache.end(),
                                                    [](auto a, auto b) { return a.first < b.first; }));
            relatedCache[id] = {QDateTime::currentSecsSinceEpoch() + 1800, data};
        }
        done(data, err);
    });
}

void Engine::filterHidden(List &rows) const {
    if (disliked.isEmpty())
        return;
    QSet<QString> keys;
    Music::remember(keys, disliked);
    rows.removeIf([&](const QVariant &value) {
        const auto track = value.toMap();
        return keys.contains("id:" + str(track)) || keys.contains(Music::identity(track));
    });
}
void Engine::cancelRefresh() {
    if (wave.isEmpty() || waveState != "loading" || (session && session->initialized))
        return;
    ++waveToken;
    session = std::exchange(previousSession, {});
    SET(waveState, session && session->hasMore() ? QString("ready") : QString("end"));
    if (session)
        SET(reason, session->label);
}
void Engine::syncHidden() {
    if (session)
        filterHidden(session->pool);
    if (auto p = pages.value("related")) {
        filterHidden(p->pending);
        p->rows = relatedTrends;
    }
}
void Engine::recommend(bool force) {
    if (offline)
        return;
    if (!force && browsingWave && !wave.isEmpty()) {
        refresh.start(5000);
        return;
    }
    refresh.stop();
    SET(wavePending, false);
    SET(canUndoHide, false);
    const int token = ++waveToken;
    if (session && session->initialized && !session->jobs)
        previousSession = session;
    session.reset();
    SET(waveState, QString("loading"));
    const auto now = QDateTime::currentSecsSinceEpoch();
    const int days = settings.value("history_days").toInt();
    const QString file = dir + "/wave.json";
    const auto seed = QRandomGenerator::global()->generate();
    // Only the latest request may update the UI. Serialize cache operations to keep writes in order.
    waveIO.setMaxThreadCount(1);
    auto task = QtConcurrent::run(&waveIO, [log = history, favorites = likes, hidden = disliked,
                                         taste = settings.value("taste_genres").toStringList(), days, now, file, seed] {
        auto p = std::make_shared<WaveSession>();
        p->seed = seed;
        p->profile = Music::Profile::build(log, favorites, days, now, seed, hidden);
        for (const auto &label : taste.mid(0, 3)) {
            const auto genre = Music::normalize(label);
            if (!genre.isEmpty())
                p->profile.genres[genre] += 3.;
        }
        p->key = QString::fromLatin1(
            QCryptographicHash::hash(
                QJsonDocument::fromVariant(List{3, log, favorites, days, hidden, taste}).toJson(QJsonDocument::Compact),
                QCryptographicHash::Sha256)
                .toHex());
        QFile f(file);
        Map cache;
        if (f.open(QIODevice::ReadOnly) && f.size() < 6000000)
            cache = QJsonDocument::fromJson(f.readAll()).object().toVariantMap();
        return qMakePair(p, cache);
    });
    task.then(this, [=, this](QPair<std::shared_ptr<WaveSession>, Map> result) {
        if (token != waveToken)
            return;
        auto p = result.first;
        p->automatic = !force;
        const Map &cache = result.second;
        SET(genres, p->profile.styles());
        SET(needsTaste, genres.isEmpty() && p->profile.seeds.isEmpty() && p->profile.artists.isEmpty());
        p->label = genres.isEmpty() ? QString("В вашем стиле") : "В вашем стиле  ·  " + genres.join("  /  ");
        if (genres.isEmpty()) {
            auto artists = p->profile.artists.keys();
            std::stable_sort(artists.begin(), artists.end(), [p](const auto &a, const auto &b) {
                return p->profile.artists.value(a) > p->profile.artists.value(b);
            });
            p->searchArtists = artists.mid(0, 2);
        }
        const bool restoring = wave.isEmpty();
        if (restoring) {
            QSet<QString> hidden;
            Music::remember(hidden, disliked);
            const auto visibleRows = [&hidden](List rows) {
                rows.removeIf([&hidden](const QVariant &entry) {
                    const auto track = entry.toMap();
                    return str(track, "policy") == "SNIP" || track.value("unsupported").toBool() ||
                           hidden.contains("id:" + str(track)) ||
                           hidden.contains(Music::identity(track));
                });
                return rows;
            };
            const auto savedRows = visibleRows(cache.value("rows").toList());
            SET(wave, savedRows.mid(0, 40));
            p->pool = savedRows.mid(40) + visibleRows(cache.value("pool").toList());
            SET(relatedTrends, visibleRows(cache.value("related").toList()));
            for (auto v : cache.value("previous").toList())
                olderWave.insert(v.toString());
        }
        if (!force && restoring && !wave.isEmpty() && str(cache, "key") == p->key &&
            cache.value("time").toLongLong() + 900 > now) {
            session = p;
            resetRelated(relatedTrends);
            p->profile.known.unite(olderWave);
            p->page = qMax(1, cache.value("page").toInt());
            p->initialized = true;
            previousSession.reset();
            SET(reason, p->label);
            SET(waveState, p->hasMore() ? QString("ready") : QString("end"));
            return;
        }
        if (genres.isEmpty() && p->profile.seeds.isEmpty() && p->searchArtists.isEmpty()) {
            pages.remove("related");
            pageStates.remove("related");
            emit pageStatesChanged();
            SET(wave, List{});
            SET(relatedTrends, List{});
            SET(reason, QString("Выберите пару любимых жанров или поставьте лайк исполнителю"));
            SET(waveState, QString("end"));
            return;
        }
        p->pool.clear();
        session = p;
        p->profile.known.unite(olderWave);
        Music::remember(p->profile.known, wave);
        SET(reason, QString("Подбираем треки в вашем стиле…"));
        fetchWave();
    });
}

void Engine::fetchWave() {
    auto p = session;
    if (!p || p->jobs)
        return;
    p->error.clear();
    SET(waveState, QString("loading"));
    const bool first = !p->initialized;
    const auto styles = p->profile.styles();
    const auto terms = styles + p->searchArtists;
    const auto ids = p->profile.sources(p->page);
    const auto artistId = p->profile.artistIds.value(p->page);
    const int token = waveToken;
    p->jobs = int(ids.size() + terms.size() + !artistId.isEmpty());
    if (!p->jobs) {
        SET(waveState, QString("end"));
        return;
    }
    auto receive = [this, token, p, first](Map data, QString error, bool neighbor) {
        if (p != session || token != waveToken)
            return;
        if (!error.isEmpty())
            p->error = error;
        int n = 0;
        for (auto v : tracks(data)) {
            if (v.toMap().value("unsupported").toBool())
                continue;
            if (neighbor)
                p->neighbors[str(v.toMap())] += 1. / (1. + n++ / 12.);
            p->candidates.append(v);
        }
        if (--p->jobs)
            return;
        p->jobs = 1;
        auto batch = std::exchange(p->candidates, {});
        auto ranked = QtConcurrent::run([p, batch, shown = first ? p->pool : wave + p->pool, first] {
            auto pool = p->profile.rank(batch, p->neighbors, p->seed + p->page, shown, true, true);
            List similar;
            if (first) {
                for (auto v : batch)
                    if (p->neighbors.contains(str(v.toMap())))
                        similar << v;
                similar = p->profile.rank(similar, p->neighbors, p->seed, p->similar, false, true);
            }
            return qMakePair(pool, similar);
        });
        ranked.then(this, [this, p, token, first](QPair<List, List> result) {
            if (token != waveToken || p != session)
                return;
            p->jobs = 0;
            filterHidden(result.first);
            filterHidden(result.second);
            if (result.first.isEmpty() && !p->error.isEmpty()) {
                SET(reason, p->error);
                SET(waveState, QString("error"));
                return;
            }
            ++p->page;
            ++p->requests;
            p->emptyPages = result.first.isEmpty() ? p->emptyPages + 1 : 0;
            p->pool += result.first;
            p->similar += result.second;
            if (p->needsBatch())
                fetchWave();
            else if (p->pool.isEmpty()) {
                if (first)
                    SET(reason, QString("Пока нет новых совпадений"));
                SET(waveState, QString("end"));
            } else if (first)
                showWave(p->pool, std::exchange(p->similar, {}));
            else
                appendWave();
        });
    };
    for (const auto &id : ids)
        related(id, false, [receive](Map d, QString e) { receive(d, e.contains("(404)") ? QString{} : e, true); });
    if (!artistId.isEmpty())
        request("/users/" + artistId + "/tracks", {{"limit", "10"}}, [receive, artistId](Map data, QString e) {
            auto rows = tracks(data);
            rows.removeIf([&](const QVariant &v) { return str(v.toMap(), "artist_id") != artistId; });
            receive(Map{{"ready", rows}}, e.contains("(404)") ? QString{} : e, false);
        });
    for (const auto &term : terms) {
        const int offset = p->page * 60;
        request("/search/tracks",
                {{"q", QUrl::toPercentEncoding(term)}, {"limit", "60"}, {"offset", QString::number(offset)}},
                [receive](Map d, QString e) { receive(d, e, false); });
    }
}
void Engine::showWave(List rows, List related) {
    if (session->automatic && browsingWave && !wave.isEmpty()) {
        cancelRefresh();
        refresh.start(5000);
        return;
    }
    if (scrollingWave && !wave.isEmpty()) {
        QTimer::singleShot(350, this, [this, token = waveToken, rows, related] {
            if (token == waveToken)
                showWave(rows, related);
        });
        return;
    }
    olderWave.clear();
    previousSession.reset();
    filterHidden(rows);
    filterHidden(related);
    session->initialized = true;
    session->requests = 0;
    Music::remember(olderWave, wave);
    session->pool = rows.mid(40);
    if (waveQueue && index >= 0) {
        List nextQueue;
        for (int i = 0; i < queue.size(); ++i)
            if (i != index && (shuffle ? played.contains(str(queue.at(i).toMap())) : i < index))
                nextQueue << queue.at(i);
        const int active = nextQueue.size();
        nextQueue << current;
        for (auto v : rows.mid(0, 40))
            if (locate(nextQueue, v.toMap()) < 0 && locate(playNext, v.toMap()) < 0)
                nextQueue << v;
        queue = nextQueue;
        SET(index, active);
        emit queueChanged();
    }
    SET(wave, rows.mid(0, 40));
    resetRelated(related);
    SET(reason, session->label);
    SET(waveState, session->hasMore() ? QString("ready") : QString("end"));
    saveWave();
    resumeWave();
    prefetchWave();
}
void Engine::saveWave() {
    auto p = session;
    if (!p)
        return;
    auto saved = QtConcurrent::run(&waveIO, [file = dir + "/wave.json", key = p->key, rows = wave,
                                             neighbors = relatedTrends, pool = p->pool, page = p->page,
                                             previous = olderWave.values()] {
        Map cache{{"key", key},   {"time", QDateTime::currentSecsSinceEpoch()},
                  {"rows", rows}, {"related", neighbors},
                  {"pool", pool}, {"previous", previous}, {"page", page}};
        QSaveFile out(file);
        if (out.open(QIODevice::WriteOnly)) {
            auto bytes = QJsonDocument::fromVariant(cache).toJson(QJsonDocument::Compact);
            if (out.write(bytes) == bytes.size())
                out.commit();
        }
    });
}
void Engine::retryWave() {
    if (waveState != "error")
        return;
    if (session && session->initialized && session->wantMore)
        appendWave();
    else
        recommend(true);
}
void Engine::appendWave() {
    auto p = session;
    if (!p || !p->initialized || p->jobs || waveState == "end")
        return;
    p->wantMore = p->needsBatch();
    if (!p->wantMore) {
        if (p->pool.isEmpty()) {
            SET(waveState, QString("end"));
            return;
        }
        p->requests = 0;
        SET(waveState, QString("loading"));
        const int count = 40;
        auto added = p->pool.mid(0, count);
        p->pool = p->pool.mid(count);
        SET(wave, wave + added);
        if (waveQueue) {
            for (const auto &track : added)
                if (locate(queue, track.toMap()) < 0 && locate(playNext, track.toMap()) < 0)
                    queue << track;
            emit queueChanged();
        }
        SET(reason, p->label);
        SET(waveState, p->hasMore() ? QString("ready") : QString("end"));
        saveWave();
        resumeWave();
    } else {
        fetchWave();
    }
}
void Engine::findSimilar(Map t, bool force) {
    const auto id = str(t);
    const bool localFile = !str(t, "path").isEmpty() || id.toLongLong() <= 0;
    List folder;
    if (localFile && !str(t, "path").isEmpty()) {
        const auto directory = QFileInfo(str(t, "path")).absolutePath();
        for (const auto &v : local) {
            const auto track = v.toMap();
            if (str(track) != id && QFileInfo(str(track, "path")).absolutePath() == directory)
                folder << v;
        }
    }
    SET(sameFolder, folder);
    const auto key = "similar/" + id;
    auto hit = pageCache.value(key);
    if (!localFile && !force && hit && hit->expires > QDateTime::currentSecsSinceEpoch()) {
        pages["similar"] = std::make_shared<TrackPage>(*hit);
        pageState("similar", hit->sources.isEmpty() && hit->pending.isEmpty() ? "end" : "ready");
        return;
    }
    auto p = std::make_shared<TrackPage>();
    pages["similar"] = p;
    p->profile.add(t, 1.);
    pageState("similar", "loading");
    auto supplement = [=, this](Map data, QString err) {
        if (pages.value("similar") != p)
            return;
        auto candidates = tracks(data);
        QHash<QString, double> neighbors;
        int n = 0;
        for (const auto &v : candidates)
            neighbors[str(v.toMap())] = 3. - n++ * .05;
        QStringList queries = Music::tags(t).mid(0, 2);
        if (localFile) {
            p->localSeed = t;
            if (!Music::artistKey(t).isEmpty())
                queries.prepend(str(t, "artist"));
            for (const auto &v : local)
                if (Music::matches(t, v.toMap()))
                    candidates << v;
        } else {
            p->key = key;
            const int next = data.value("next", -1).toInt();
            if (next > 0 || !err.isEmpty())
                p->sources.append(TrackPage::Source{"/tracks/" + id + "/related", {}, qMax(0, next)});
        }
        p->collect(p->profile.rank(candidates, neighbors, 0, {}, false));
        if (!offline && (localFile || p->pending.size() < 12))
            for (const auto &term : queries)
                p->sources.append(TrackPage::Source{"/search/tracks", term,
                    force ? int(QRandomGenerator::global()->bounded(80)) : 0});
        if (!err.isEmpty() && !err.contains("404"))
            pageState("similar", "error", err);
        else
            fillPage("similar");
    };
    if (localFile)
        supplement({}, {});
    else
        related(id, force, supplement);
}

#ifdef SOUNDBORN_TESTS
bool Engine::verifyWaveQueue(const List &items) {
    session = std::make_shared<WaveSession>();
    session->initialized = true;
    session->page = 10;
    session->pool = items.mid(3);
    SET(wave, items.mid(0, 3));
    SET(waveState, QString("ready"));
    playWave(0);
    if (queue != items || wave != items)
        return false;
    session->pool = items.mid(3);
    SET(wave, items.mid(0, 3));
    session->wantMore = true;
    SET(waveState, QString("error"));
    retryWave();
    if (wave != items || queue != items || waveState != "end")
        return false;
    enqueue(items.last().toMap(), true);
    showWave(items.mid(1, 2), {});
    if (queue != items.mid(0, 3) || playNext != items.mid(3) || current != items.first().toMap())
        return false;
    SET(wave, items.mid(0, 3));
    playWave(2);
    session->jobs = 1;
    SET(waveState, QString("loading"));
    emit audio->ended(sourceId);
    if (!waitingForWave)
        return false;
    session->jobs = 0;
    session->pool = items.mid(3);
    appendWave();
    if (waitingForWave || index != 3)
        return false;
    playWave(3);
    SET(waveState, QString("loading"));
    emit audio->ended(sourceId);
    toggle();
    SET(waveState, QString("end"));
    resumeWave();
    if (waitingForWave || wantPlay || index != 3)
        return false;
    playWave(0);
    return wave == items && queue == items;
}
#endif
