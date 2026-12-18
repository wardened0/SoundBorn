#pragma once
#include <QtEndian>

static int verifyPresence(Engine &engine, QGuiApplication &app) {
    auto server = new QLocalServer(&app);
    if (!server->listen("soundborn-test-" + QString::number(app.applicationPid()) + "-0"))
        return 41;
    QObject::connect(server, &QLocalServer::newConnection, &app, [&, server] {
        auto socket = server->nextPendingConnection();
        QObject::connect(socket, &QLocalSocket::readyRead, &app,
                         [&, socket, bytes = QByteArray(), step = 0]() mutable {
            bytes += socket->readAll();
            while (bytes.size() >= 8) {
                const auto size = qFromLittleEndian<quint32>(bytes.constData() + 4);
                if (bytes.size() < size + 8)
                    return;
                const auto data = bytes.mid(8, size);
                bytes.remove(0, size + 8);
                const auto json = QJsonDocument::fromJson(data).object();
                const auto activity = json["args"].toObject().value("activity");
                if (step == 0) {
                    if (json["client_id"].toString() != "1582469189837258754")
                        return app.exit(42);
                    QByteArray reply = R"({"evt":"READY"})";
                    QByteArray frame(8, 0);
                    qToLittleEndian<quint32>(1, frame.data());
                    qToLittleEndian<quint32>(reply.size(), frame.data() + 4);
                    socket->write(frame + reply);
                } else if (step == 1 || step == 3) {
                    if (!activity.isNull())
                        return app.exit(43);
                    engine.current = {{"title", step == 1 ? "First" : "Next"}, {"artist","Demo"},
                                      {"path","private.wav"}};
                    emit engine.currentChanged();
                    engine.duration = step == 1 ? 0 : 111000;
                    engine.position = 65000;
                    if (step == 3) {
                        engine.current.remove("path");
                        engine.current["artwork"] = "https://i1.sndcdn.com/demo.jpg";
                    }

                    QTimer::singleShot(650, &engine, [&engine] {
                        engine.playing = true;
                        emit engine.playingChanged();
                    });
                } else if (step == 2 || step == 4 || step == 5 || step == 6) {
                    const auto item = activity.toObject();
                    const auto times = item["timestamps"].toObject();
                    const auto start = times["start"].toInteger();
                    const auto button = item["buttons"].toArray().at(0).toObject();
                    if (item["type"].toInt(-1) != (step == 6 ? 0 : 2) ||
                        button["label"].toString() != "Скачать приложение" ||
                        button["url"].toString() != "https://github.com/wardened0/SoundBorn/releases/latest" ||
                        (step == 2 ? times.contains("end") : times["end"].toInteger() != start + 111))
                        return app.exit(49);
                    if (qAbs(QDateTime::currentSecsSinceEpoch() - start - (step >= 5 ? 81 : 65)) > 2 ||
                        (step == 4 && !data.contains("demo.jpg"))) return app.exit(48);
                    if (data.contains("private.wav") || activity.toObject().value("details").toString()
                        != (step == 2 ? "First" : "Next"))
                        return app.exit(44);
                    if (step == 2) {
                        engine.playing = false;
                        emit engine.playingChanged();
                    } else if (step == 4) {
                        engine.position = 81000;
                        emit engine.positionChanged();
                    } else if (step == 5) {
                        auto reply = QJsonDocument(QJsonObject{{"evt","ERROR"},{"nonce",json["nonce"]}}).toJson();
                        QByteArray frame(8, 0);
                        qToLittleEndian<quint32>(1, frame.data());
                        qToLittleEndian<quint32>(reply.size(), frame.data()+4);
                        socket->write(frame+reply);
                    } else
                        engine.setting("discord", false);
                } else
                    return app.exit(activity.isNull() ? 0 : 45);
                ++step;
            }
        });
    });
    engine.setting("discord", true);
    QTimer::singleShot(7000, &app, [&] { app.exit(46); });
    return app.exec();
}

