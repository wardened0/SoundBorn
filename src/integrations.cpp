#include "engine.h"
#include <QtEndian>

// Discord desktop IPC uses little-endian opcode and JSON byte count.
class Presence final : public QObject {
    Engine &engine;
    QLocalSocket pipe;
    QTimer reconnect, debounce;
    QByteArray incoming;
    bool enabled = false;
    bool ready = false;
    bool usePlaying = false;
    QString lastActivity;
    QJsonValue lastSent{QJsonValue::Undefined};
    int endpoint = 0;
    qint64 lastStart = 0;

    void report(QString text) {
        if (engine.discordInfo != text) {
            engine.discordInfo = text;
            emit engine.discordInfoChanged();
        }
    }
    void send(quint32 opcode, const QByteArray &body) {
        QByteArray frame(8, Qt::Uninitialized);
        qToLittleEndian(opcode, frame.data());
        qToLittleEndian(quint32(body.size()), frame.data() + 4);
        pipe.write(frame + body);
        pipe.flush();
    }
    void publish() {
        if (!ready)
            return;
        QJsonValue activity(QJsonValue::Null);
        if (engine.playing && engine.settings.value("discord").toBool()) {
            auto title = str(engine.current, "title").trimmed().left(120);
            auto artist = str(engine.current, "artist").trimmed().left(120);
            if (title.size() < 2)
                title = "♪ " + title;
            QJsonObject data{{"details", title}};
            if (artist.size() >= 2)
                data.insert("state", artist);
            const auto now = QDateTime::currentMSecsSinceEpoch();
            lastStart = now - qMax(0, engine.position);
            data.insert("type", usePlaying ? 0 : 2);
            const qint64 start = lastStart / 1000;
            QJsonObject times{{"start", start}};
            if (engine.duration > 0)
                times.insert("end", start + (qint64(engine.duration) + 999) / 1000);
            data.insert("timestamps", times);
            data.insert("buttons", QJsonArray{QJsonObject{
                {"label", "Скачать приложение"},
                {"url", "https://github.com/wardened0/SoundBorn/releases/latest"}}});
            QJsonObject assets{{"large_text", "SoundBorn"}};
            const QUrl cover(str(engine.current, "artwork"));
            if (cover.scheme() == "https")
                assets.insert("large_image", cover.toString());
            else
                assets.insert("large_image","soundborn");
            assets.insert("small_image", "soundborn");
            assets.insert("small_text", "Слушает в SoundBorn");
            data.insert("assets", assets);
            activity = data;
        }
        if (activity == lastSent)
            return;
        lastSent = activity;
        QJsonObject args{{"pid", QCoreApplication::applicationPid()}, {"activity", activity}};
        QJsonObject msg{{"cmd", "SET_ACTIVITY"}, {"args", args},
                        {"nonce", QUuid::createUuid().toString(QUuid::Id128)}};
        lastActivity = activity.isObject() ? msg["nonce"].toString() : QString();
        send(1, QJsonDocument(msg).toJson(QJsonDocument::Compact));
    }
    void receive() {
        incoming += pipe.readAll();
        while (incoming.size() >= 8) {
            auto op = qFromLittleEndian<quint32>(incoming.constData());
            auto size = qFromLittleEndian<quint32>(incoming.constData() + 4);
            if (size > 1024 * 1024 || op == 2) {
                pipe.abort();
                return;
            }
            if (incoming.size() < 8 + size)
                return;
            auto body = incoming.mid(8, size);
            incoming.remove(0, 8 + size);
            if (op == 3)
                send(4, body);
            if (op != 1)
                continue;
            const auto response = QJsonDocument::fromJson(body).object();
            const auto event = response.value("evt").toString();
            if (event == "READY") {
                lastSent = QJsonValue::Undefined;
                ready = true;
                usePlaying = false;
                reconnect.stop();
                report("Discord подключён");
                publish();
            } else if (!lastActivity.isEmpty() && response["nonce"].toString() == lastActivity) {
                if (event == "ERROR")
                    lastSent = QJsonValue::Undefined;
                const auto data = response["data"].toObject();
                if (!usePlaying && (event == "ERROR" || (data.contains("type") && data["type"].toInt() != 2))) {
                    usePlaying = true;
                    report("Discord не принял «Слушает». Используем «Играет» с таймером.");
                    publish();
                } else if (event == "ERROR")
                    report("Discord отклонил запрос на показ активности.");
            }
        }
    }
    void configure() {
        const bool requested = engine.settings.value("discord").toBool();
        if (enabled == requested)
            return;
        enabled = requested;
        if (ready && !enabled)
            publish();
        ready = false;
        pipe.disconnectFromServer();
        reconnect.stop();
        if (!enabled) {
            report({});
            return;
        }
        endpoint = 0;
        reconnect.start(0);
    }
  public:
    explicit Presence(Engine &owner) : QObject(&owner), engine(owner) {
        reconnect.setSingleShot(true);
        debounce.setSingleShot(true);
        connect(&reconnect, &QTimer::timeout, this, [this] {
            if (!enabled || ready)
                return;
            pipe.abort();
            incoming.clear();
            report("Ожидание Discord");
#ifdef SOUNDBORN_TESTS
            const auto prefix = QCoreApplication::arguments().contains("--verify")
                ? "soundborn-test-" + QString::number(QCoreApplication::applicationPid()) + "-"
                : QString("discord-ipc-");
#else
            const QString prefix = "discord-ipc-";
#endif
            pipe.connectToServer(prefix + QString::number(endpoint));
            endpoint = (endpoint + 1) % 10;
            reconnect.start(pipe.state() == QLocalSocket::UnconnectedState ? (endpoint ? 250 : 12000) : 6000);
        });
        connect(&pipe, &QLocalSocket::connected, this, [this] {
            send(0, QJsonDocument(QJsonObject{{"v", 1}, {"client_id", "1582469189837258754"}}).toJson(QJsonDocument::Compact));
        });
        connect(&pipe, &QLocalSocket::disconnected, this, [this] {
            ready = false;
            if (enabled)
                reconnect.start(1500);
        });
        connect(&pipe, &QLocalSocket::readyRead, this, &Presence::receive);
        connect(&engine, &Engine::settingsChanged, this, &Presence::configure);
        connect(&engine, &Engine::currentChanged, this, [this] { debounce.start(350); });
        connect(&engine, &Engine::durationChanged, this, [this] { debounce.start(350); });
        connect(&engine, &Engine::positionChanged, this, [this] {
            if (engine.playing && qAbs(QDateTime::currentMSecsSinceEpoch() - engine.position - lastStart) > 900 && !debounce.isActive()) debounce.start(350);
        });
        connect(&engine, &Engine::playingChanged, this, [this] { debounce.start(350); });
        connect(&debounce, &QTimer::timeout, this, &Presence::publish);
        configure();
    }
    ~Presence() override { pipe.disconnect(this); }
};

void Engine::setupIntegrations() {
    new Presence(*this);
    if (!offline)
        QTimer::singleShot(1600, this, &Engine::checkUpdates);
}

void Engine::checkUpdates() {
    if (checking || downloading)
        return;
    SET(update, Map{});
    SET(checking, true);
    SET(updateInfo, QString("Проверяем обновления…"));
    QNetworkRequest req(QUrl("https://api.github.com/repos/wardened0/SoundBorn/releases/latest"));
    req.setRawHeader("User-Agent", "SoundBorn/" SOUNDBORN_VERSION);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    req.setTransferTimeout(10000);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    auto reply = net.get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        SET(checking, false);
        if (reply->error() != QNetworkReply::NoError) {
            SET(updateInfo, reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 404
                ? QString("Публичный релиз пока недоступен") : QString("Не удалось проверить обновления"));
            return;
        }
        readRelease(QJsonDocument::fromJson(reply->readAll()).object());
    });
}
