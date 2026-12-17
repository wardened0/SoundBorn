#include "ranking.h"
#include "engine.h"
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

#ifdef SOUNDBORN_TESTS
bool verifyPreview() {
    Map tc{{"format", Map{{"protocol", "hls"}}}, {"url", "https://api-v2.soundcloud.com/preview?x=3"}};
    Map raw{{"id", 42},
            {"policy", "SNIP"},
            {"track_authorization", "a+/=b&c"},
            {"media", Map{{"transcodings", List{tc}}}}};
    QUrlQuery query{QUrl(audioRoute(raw))};
    const auto row = tracks(Map{{"collection", List{raw}}}).first().toMap();
    return query.queryItemValue("track_authorization", QUrl::FullyDecoded) == "a+/=b&c" &&
           query.queryItemValue("x") == "3" && str(row, "policy") == "SNIP" &&
           !row.contains("track_authorization");
}
#endif

List tracks(Map data) {
    if (data.contains("ready"))
        return data["ready"].toList();
    List out;
    QSet<QString> ids;
    for (const auto &item : data.value("collection").toList()) {
        auto raw = item.toMap().value("track", item).toMap();
        if (str(raw).isEmpty() || ids.contains(str(raw)) || str(raw, "policy") == "BLOCK" ||
            !raw.value("streamable", true).toBool())
            continue;
        ids.insert(str(raw));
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
        out.append(t);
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
                cb({}, code ? QString("Ошибка SoundCloud (%1)").arg(code)
                            : "Нет доступа к SoundCloud. Проверьте подключение");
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
                route == "/search/tracks" || route == "/charts" || route.endsWith("/related");
            w->setFuture(QtConcurrent::run([bytes, expectTracks] {
                Batch batch;
                const auto object = QJsonDocument::fromJson(bytes).object();
                if (expectTracks && !object.value("collection").isArray())
                    return batch;
                batch.first = object.toVariantMap();
                if (batch.first.contains("collection")) {
                    for (const auto &item : batch.first.value("collection").toList()) {
                        auto raw = item.toMap().value("track", item).toMap();
                        auto path = audioRoute(raw);
                        if (!path.isEmpty())
                            batch.second.insert(str(raw), path);
                    }
                    batch.first = Map{{"ready", tracks(batch.first)}};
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
void Engine::search(QString query) {
    int token = ++searchToken;
    query = query.trimmed();
    if (query.size() < 2) {
        SET(results, List{});
        SET(searchInfo, QString("Введите название трека или имя артиста"));
        return;
    }
    auto key = query.toCaseFolded();
    auto hit = searches.value(key);
    if (hit.first > QDateTime::currentSecsSinceEpoch()) {
        SET(results, hit.second);
        SET(searchInfo, QString("Найдено треков: %1").arg(results.size()));
        return;
    }
    SET(results, List{});
    SET(searchInfo, QString("Ищем…"));
    request("/search/tracks", {{"q", QUrl::toPercentEncoding(query)}, {"limit", "50"}},
            [this, token, key](Map raw, QString err) {
                if (token != searchToken)
                    return;
                SET(results, tracks(raw));
                if (err.isEmpty()) {
                    if (searches.size() >= 24)
                        searches.erase(
                            std::min_element(searches.begin(), searches.end(),
                                             [](const auto &a, const auto &b) { return a.first < b.first; }));
                    searches.insert(key, {QDateTime::currentSecsSinceEpoch() + 240, results});
                }
                SET(searchInfo, err.isEmpty() ? QString("Найдено треков: %1").arg(results.size()) : err);
            });
}
void Engine::charts(QString genre) {
    int token = ++genreToken;
    if (genreCache.value(genre).first > QDateTime::currentSecsSinceEpoch()) {
        SET(trends, genreCache[genre].second);
        SET(trendInfo, QString());
        return;
    }
    SET(trendInfo, QString("Загружаем тренды…"));
    const bool personal = genre.startsWith("style:");
    QUrlQuery params{{"limit", "50"}};
    if (personal)
        params.addQueryItem("q", QUrl::toPercentEncoding(genre.mid(6)));
    else {
        params.addQueryItem("genre", "soundcloud:genres:" + genre);
        params.addQueryItem("kind", "trending");
    }
    auto finish = [=, this](Map raw, QString err) {
        if (token != genreToken)
            return;
        auto rows = tracks(raw);
        if (!rows.isEmpty())
            genreCache[genre] = {QDateTime::currentSecsSinceEpoch() + 900, rows};
        if (err.isEmpty())
            SET(trends, rows);
        SET(trendInfo, err);
    };
    request(personal ? "/search/tracks" : "/charts", params, [=, this](Map raw, QString err) {
        if (token != genreToken)
            return;
        if (!personal && err.contains("404")) {
            static const QHash<QString, QString> names{{"hiphoprap", "hip hop rap"},
                                                       {"alternativerock", "alternative rock"},
                                                       {"rbsoul", "r&b soul"},
                                                       {"jazzblues", "jazz blues"},
                                                       {"all-music", "popular music"}};
            QUrlQuery fallback{{"limit", "50"}, {"q", names.value(genre, genre)}};
            request("/search/tracks", fallback, [=, this](Map result, QString error) {
                finish(result, error);
                if (token == genreToken && error.isEmpty())
                    SET(trendInfo, QString("Подборка по жанру — чарты временно недоступны"));
            });
        } else
            finish(raw, err);
    });
}
struct WaveSession {
    Music::Profile profile;
    QHash<QString, double> neighbors;
    List candidates, pool;
    QString key, label;
    unsigned seed = 0;
    int jobs = 0, page = 0;
    bool wantMore = false;
    QString error;
};

void Engine::related(QString id, bool force, Result done) {
    auto entry = relatedCache.value(id);
    if (!force && entry.first > QDateTime::currentSecsSinceEpoch()) {
        done(Map{{"ready", entry.second}}, {});
        return;
    }
    request("/tracks/" + id + "/related", {{"limit", "40"}}, [this, id, done](Map data, QString err) {
        if (err.isEmpty()) {
            if (relatedCache.size() >= 128)
                relatedCache.erase(std::min_element(relatedCache.begin(), relatedCache.end(),
                                                    [](auto a, auto b) { return a.first < b.first; }));
            relatedCache[id] = {QDateTime::currentSecsSinceEpoch() + 1800, tracks(data)};
        }
        done(data, err);
    });
}

void Engine::recommend(bool force) {
    if (offline)
        return;
    refresh.stop();
    const int token = ++waveToken;
    const auto now = QDateTime::currentSecsSinceEpoch();
    const int days = settings.value("history_days").toInt();
    const QString file = dir + "/wave.json";
    const auto seed = QRandomGenerator::global()->generate();
    // Only the latest request may update the UI. Serialize cache operations to keep writes in order.
    waveIO.setMaxThreadCount(1);
    auto task = QtConcurrent::run(&waveIO, [log = history, favorites = likes, days, now, file, seed] {
        auto p = std::make_shared<WaveSession>();
        p->seed = seed;
        p->profile = Music::Profile::build(log, favorites, days, now, seed);
        p->key = QString::fromLatin1(
            QCryptographicHash::hash(
                QJsonDocument::fromVariant(List{log, favorites, days}).toJson(QJsonDocument::Compact),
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
        const Map &cache = result.second;
        SET(genres, p->profile.styles());
        p->label = genres.isEmpty() ? QString("В вашем стиле") : "В вашем стиле  ·  " + genres.join("  /  ");
        if (wave.isEmpty()) {
            SET(wave, cache.value("rows").toList());
            SET(relatedTrends, cache.value("related").toList());
            for (auto v : cache.value("previous").toList())
                olderWave.insert(v.toString());
        }
        if (!force && !wave.isEmpty() && str(cache, "key") == p->key &&
            cache.value("time").toLongLong() + 900 > now) {
            session = p;
            p->profile.known.unite(olderWave);
            p->pool = cache.value("pool").toList();
            p->page = 1;
            SET(reason, p->label);
            return;
        }
        if (genres.isEmpty() && p->profile.seeds.isEmpty()) {
            SET(reason, QString("Послушайте трек 10 секунд или поставьте лайк"));
            return;
        }
        session = p;
        p->profile.known.unite(olderWave);
        Music::remember(p->profile.known, wave);
        SET(reason, QString("Подбираем треки в вашем стиле…"));
        fetchWave();
    });
}

void Engine::fetchWave() {
    auto p = session;
    if (!p || p->jobs || p->page >= 10)
        return;
    p->error.clear();
    const bool first = p->page == 0;
    const auto styles = p->profile.styles();
    const auto ids = first ? p->profile.seeds : QStringList{};
    const int token = waveToken;
    p->jobs = int(ids.size() + styles.size() * (first ? 2 : 1));
    if (!p->jobs)
        return;
    auto receive = [this, token, p, first](Map data, QString error, bool neighbor) {
        if (p != session || token != waveToken)
            return;
        if (!error.isEmpty() && !error.contains("404"))
            p->error = error;
        int n = 0;
        for (auto v : tracks(data)) {
            if (neighbor)
                p->neighbors[str(v.toMap())] += 1. / (1. + n++ / 12.);
            p->candidates.append(v);
        }
        if (--p->jobs)
            return;
        p->jobs = 1;
        auto batch = std::exchange(p->candidates, {});
        auto ranked = QtConcurrent::run([p, batch, shown = first ? List{} : wave + p->pool, first] {
            auto pool = p->profile.rank(batch, p->neighbors, p->seed + p->page, shown);
            List similar;
            if (first) {
                for (auto v : batch)
                    if (p->neighbors.contains(str(v.toMap())))
                        similar << v;
                similar = p->profile.rank(similar, p->neighbors, p->seed, {}, false).mid(0, 40);
            }
            return qMakePair(pool, similar);
        });
        ranked.then(this, [this, p, token, first](QPair<List, List> result) {
            if (token != waveToken || p != session)
                return;
            p->jobs = 0;
            ++p->page;
            if (first) {
                if (result.first.isEmpty()) {
                    SET(reason, p->error.isEmpty()
                                    ? QString("Новых совпадений пока нет. Обновите подборку позже.")
                                    : p->error);
                    session.reset();
                    return;
                }
                olderWave.clear();
                Music::remember(olderWave, wave);
                p->pool = result.first.mid(40);
                SET(wave, result.first.mid(0, 40));
                SET(relatedTrends, result.second.isEmpty() ? wave : result.second);
                SET(reason, p->label);
                saveWave();
            } else {
                p->pool += result.first;
                if (p->wantMore && !p->pool.isEmpty())
                    appendWave();
                else if (p->pool.isEmpty() && !p->error.isEmpty())
                    SET(reason, p->error);
            }
        });
    };
    for (const auto &id : ids)
        related(id, false, [receive](Map d, QString e) { receive(d, e, true); });
    static const QHash<QString, QString> chartIds{{"hip hop", "hiphoprap"},
                                                  {"r&b", "rbsoul"},
                                                  {"rock", "alternativerock"},
                                                  {"drum and bass", "drumbass"},
                                                  {"deep house", "deephouse"}};
    for (const auto &style : styles) {
        auto deliver = [receive](Map d, QString e) { receive(d, e, false); };
        if (first) {
            QString slug = chartIds.value(style, QString(style).remove(' '));
            request("/charts",
                    {{"kind", "trending"}, {"genre", "soundcloud:genres:" + slug}, {"limit", "40"}}, deliver);
        }
        int offset = QRandomGenerator::global()->bounded(0, 120) + p->page * 100;
        request("/search/tracks",
                {{"q", QUrl::toPercentEncoding(style)}, {"limit", "60"}, {"offset", QString::number(offset)}},
                deliver);
    }
}
void Engine::saveWave() {
    auto p = session;
    if (!p)
        return;
    auto saved = QtConcurrent::run(&waveIO, [file = dir + "/wave.json", key = p->key, rows = wave,
                                             neighbors = relatedTrends, pool = p->pool,
                                             previous = olderWave.values()] {
        Map cache{{"key", key},   {"time", QDateTime::currentSecsSinceEpoch()},
                  {"rows", rows}, {"related", neighbors},
                  {"pool", pool}, {"previous", previous}};
        QSaveFile out(file);
        if (out.open(QIODevice::WriteOnly)) {
            auto bytes = QJsonDocument::fromVariant(cache).toJson(QJsonDocument::Compact);
            if (out.write(bytes) == bytes.size())
                out.commit();
        }
    });
}
void Engine::appendWave() {
    auto p = session;
    if (!p || !p->page || wave.size() >= 400)
        return;
    p->wantMore = p->pool.isEmpty();
    if (!p->wantMore) {
        List next = wave + p->pool.mid(0, 40);
        p->pool = p->pool.mid(40);
        SET(wave, next);
        SET(reason, p->label);
        saveWave();
    }
    if (p->pool.size() < 50 && !p->jobs)
        fetchWave();
}
void Engine::findSimilar(Map t, bool force) {
    const int token = ++similarToken;
    const auto id = str(t);
    const auto cache = similarCache.value(id);
    if (!force && cache.first > QDateTime::currentSecsSinceEpoch()) {
        SET(similar, cache.second);
        SET(similarInfo, QString("Похожих треков: %1").arg(similar.size()));
        return;
    }
    if (!force)
        SET(similar, List{});
    SET(similarInfo, QString("Ищем похожую музыку…"));
    Music::Profile profile;
    profile.add(t, 1.);
    QStringList queries = Music::tags(t).mid(0, 2);
    const bool localFile = !str(t, "path").isEmpty() || id.toLongLong() <= 0;
    if (localFile && queries.isEmpty()) {
        auto artist = str(t, "artist").trimmed();
        if (artist.isEmpty() || artist == "Неизвестный артист") {
            auto base = QFileInfo(str(t, "path")).completeBaseName();
            artist = base.contains(" - ") ? base.section(" - ", 0, 0).trimmed() : QString();
        }
        if (!artist.isEmpty())
            queries << artist;
        if (!genres.isEmpty())
            queries << genres.first();
        if (queries.isEmpty())
            queries << "popular music";
    }
    auto supplement = [=, this](Map data, QString err) {
        if (token != similarToken)
            return;
        auto batch = std::make_shared<WaveSession>();
        batch->candidates = tracks(data);
        batch->error = err;
        int n = 0;
        for (auto v : batch->candidates)
            batch->neighbors[str(v.toMap())] = 3. - n++ * .05;
        if (localFile) {
            for (auto v : local) {
                const auto track = v.toMap();
                if (QFileInfo(str(track, "path")).absolutePath() == QFileInfo(str(t, "path")).absolutePath())
                    batch->neighbors[str(track)] = .5;
                batch->candidates.append(track);
            }
        }
        auto finish = [=, this](Map more, QString error) {
            if (token != similarToken)
                return;
            batch->candidates += tracks(more);
            if (!error.isEmpty())
                batch->error = error;
            if (--batch->jobs)
                return;
            auto list = profile.rank(batch->candidates, batch->neighbors, 0, {}, false).mid(0, 40);
            if (!list.isEmpty()) {
                if (similarCache.size() >= 96)
                    similarCache.erase(similarCache.begin());
                similarCache[id] = {QDateTime::currentSecsSinceEpoch() + 1800, list};
                SET(similar, list);
            }
            SET(similarInfo, !list.isEmpty()          ? QString("Похожих треков: %1").arg(list.size())
                             : batch->error.isEmpty() ? QString("Похожих треков пока нет")
                                                      : batch->error);
        };
        bool enough =
            !localFile && profile.rank(batch->candidates, batch->neighbors, 0, {}, false).size() >= 12;
        batch->jobs = enough ? 1 : 1 + int(queries.size());
        finish({}, {});
        if (!enough)
            for (auto term : queries) {
                QUrlQuery q{{"q", QUrl::toPercentEncoding(term)}, {"limit", "40"}};
                if (force)
                    q.addQueryItem("offset", QString::number(QRandomGenerator::global()->bounded(80)));
                request("/search/tracks", q, finish);
            }
    };
    if (localFile)
        supplement({}, {});
    else
        related(id, force, supplement);
}
