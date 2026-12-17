#include "engine.h"
#include <QSaveFile>

namespace {
bool allowed(const QUrl &url) {
    static const QStringList hosts{"github.com", "release-assets.githubusercontent.com",
                                   "objects.githubusercontent.com", "github-releases.githubusercontent.com"};
    return url.isValid() && url.scheme() == "https" && hosts.contains(url.host()) &&
           url.userInfo().isEmpty() && url.port(443) == 443 && !url.hasFragment();
}
QByteArray checksum(QByteArray data, const QString &name) {
    data = data.trimmed();
    if (data.size() != 64 && data.mid(64) != "  " + name.toUtf8())
        return {};
    auto hex = data.left(64).toLower();
    if (hex.size() != 64 || QByteArray::fromHex(hex).toHex() != hex)
        return {};
    return hex;
}
bool installed() {
#ifdef SOUNDBORN_TESTS
    if (QCoreApplication::arguments().contains("--release-test"))
        return true;
#endif
    return QFileInfo(QCoreApplication::applicationDirPath() + "/unins000.exe").isFile();
}
} // namespace

void Engine::readRelease(const QJsonObject &data) {
    SET(update, Map{});
    const auto tag = data.value("tag_name").toString();
    const auto match = QRegularExpression(R"(^v?([0-9]{1,6}\.[0-9]{1,6}\.[0-9]{1,6})$)").match(tag);
    if (!match.hasMatch() || data.value("draft").toBool() || data.value("prerelease").toBool()) {
        SET(updateInfo, QString("Нет подходящей стабильной версии"));
        return;
    }
    const auto version = match.captured(1);
    if (QVersionNumber::fromString(version) <=
        QVersionNumber::fromString(QCoreApplication::applicationVersion())) {
        SET(updateInfo, QString("Установлена актуальная версия"));
        return;
    }
    const QString base = "https://github.com/wardened0/SoundBorn/releases/";
    const QString stem = "SoundBorn-Setup-" + version + "-x64";
    Map release{{"version", version},
                {"notes", data.value("body").toString().left(4000)},
                {"url", base + "tag/" + tag}};
    for (auto entry : data.value("assets").toArray()) {
        auto asset = entry.toObject();
        auto name = asset.value("name").toString();
        auto link = asset.value("browser_download_url").toString();
        if (link != base + "download/" + tag + "/" + name || !allowed(QUrl(link)))
            continue;
        if (name == stem + ".exe") {
            release["exe"] = link;
            release["size"] = asset.value("size").toInteger();
            release["digest"] = asset.value("digest").toString();
        } else if (name == stem + ".sha256" || name == stem + ".exe.sha256")
            release["sum"] = link;
    }
    release["automatic"] = installed() && release.contains("exe") && release.contains("sum");
    SET(update, release);
    SET(updateProgress, 0);
    SET(updateInfo, QString("Доступна версия ") + version);
    emit updateAvailable();
}
void Engine::cancelDownload() {
    if (!downloading)
        return;
    ++downloadToken;
    if (downloadReply)
        downloadReply->abort();
    downloadReply = nullptr;
    SET(downloading, false);
    SET(updateProgress, 0);
    SET(updateInfo, QString("Загрузка отменена"));
}
void Engine::downloadUpdate() {
    if (downloading || checking || !installed() || !update.value("automatic").toBool())
        return;
    SET(downloading, true);
    SET(updateProgress, 0);
    SET(updateInfo, QString("Получаем контрольную сумму…"));
    getAsset({});
}
void Engine::getAsset(QByteArray expected) {
    const int token = ++downloadToken;
    const bool binary = !expected.isEmpty();
    const QUrl url(str(update, binary ? "exe" : "sum"), QUrl::StrictMode);
    const QString name = QUrl(str(update, "exe")).fileName();
    const QString folder = dir + "/updates";
    const QString path = folder + "/" + name;
    auto fail = [this](QString msg) {
        SET(downloading, false);
        SET(updateProgress, 0);
        SET(updateInfo, msg);
    };
    if (!allowed(url) || !QDir().mkpath(folder))
        return fail("Не удалось подготовить загрузку");
    struct Transfer {
        QCryptographicHash sha{QCryptographicHash::Sha256};
        QSaveFile file;
        QByteArray sum;
        qint64 size = 0;
        bool failed = false;
    };
    auto transfer = std::make_shared<Transfer>();
    if (binary) {
        transfer->file.setFileName(path);
        if (!transfer->file.open(QIODevice::WriteOnly))
            return fail("Не удалось создать файл обновления");
        SET(updateInfo, QString("Скачиваем установщик…"));
    }
    QNetworkRequest req(url);
    req.setRawHeader("User-Agent", "SoundBorn/" SOUNDBORN_VERSION);
    req.setTransferTimeout(30000);
    req.setMaximumRedirectsAllowed(5);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    req.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    auto reply = net.get(req);
    downloadReply = reply;
    reply->setReadBufferSize(512 * 1024);
    connect(reply, &QNetworkReply::redirected, reply, [reply](const QUrl &next) {
        if (allowed(next))
            reply->redirectAllowed();
        else
            reply->abort();
    });
    auto receive = [this, token, reply, transfer, binary] {
        if (token != downloadToken || transfer->failed || !reply->isOpen())
            return;
        auto bytes = reply->readAll();
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
            return;
        transfer->size += bytes.size();
        if (transfer->size > (binary ? 512LL * 1024 * 1024 : 4096LL) ||
            (binary && transfer->file.write(bytes) != bytes.size())) {
            transfer->failed = true;
            reply->abort();
            return;
        }
        if (binary)
            transfer->sha.addData(bytes);
        else
            transfer->sum += bytes;
    };
    connect(reply, &QNetworkReply::readyRead, this, receive);
    connect(reply, &QNetworkReply::downloadProgress, this, [this, binary, token](qint64 n, qint64 total) {
        if (token == downloadToken && binary && total > 0)
            SET(updateProgress, int(qMin(99LL, n * 100 / total)));
    });
    connect(reply, &QNetworkReply::finished, this, [=, this] {
        reply->deleteLater();
        if (token != downloadToken)
            return;
        downloadReply = nullptr;
        receive();
        if (transfer->failed || reply->error() != QNetworkReply::NoError || !allowed(reply->url()) ||
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200 || !transfer->size)
            return fail("Загрузка прервана. Проверьте сеть и свободное место.");
        if (!binary) {
            auto sum = checksum(transfer->sum, name);
            auto digest = str(update, "digest").toLatin1();
            if (sum.isEmpty() || (!digest.isEmpty() && digest != "sha256:" + sum))
                return fail("Неверная контрольная сумма релиза");
            return getAsset(sum);
        }
        qint64 size = update.value("size").toLongLong();
        if ((size > 0 && size != transfer->size) || transfer->sha.result().toHex() != expected)
            return fail("SHA-256 не совпадает. Установка отменена.");
        if (!transfer->file.commit())
            return fail("Не удалось сохранить установщик");
        SET(updateProgress, 100);
#ifdef SOUNDBORN_TESTS
        SET(downloading, false);
        SET(updateInfo, QString("verified"));
        return;
#endif
        flush();
        if (!error.isEmpty())
            return fail("Сначала сохраните библиотеку. Обновление отложено.");
        const auto appDir = QCoreApplication::applicationDirPath();
        if (!installed() ||
            !QProcess::startDetached(path,
                                     {"/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/SOUNDBORNUPDATE",
                                      "/DIR=" + QDir::toNativeSeparators(appDir)},
                                     folder))
            return fail("Не удалось запустить установщик");
        QCoreApplication::quit();
    });
}
#ifdef SOUNDBORN_TESTS
bool verifyUpdate(Engine &e) {
    const auto version = QString("%1.%2.%3").arg(SB_MAJOR).arg(SB_MINOR).arg(SB_PATCH + 1);
    const auto tag = "v" + version;
    const QString name = "SoundBorn-Setup-" + version + "-x64.exe";
    const QString base = "https://github.com/wardened0/SoundBorn/releases/download/" + tag + "/";
    auto asset = [&](QString n) { return QJsonObject{{"name", n}, {"browser_download_url", base + n}}; };
    auto hex = QCryptographicHash::hash("test", QCryptographicHash::Sha256).toHex();
    e.readRelease(
        {{"tag_name", tag}, {"assets", QJsonArray{asset(name), asset(name.chopped(4) + ".sha256")}}});
    if (!e.update.contains("exe") || !e.update.contains("sum") ||
        e.update.value("automatic").toBool() != installed())
        return false;
    auto bad = asset(name);
    bad.insert("browser_download_url", "https://github.com.evil.invalid/" + name);
    e.readRelease({{"tag_name", tag}, {"assets", QJsonArray{bad}}});
    return !e.update.contains("exe") && !allowed(QUrl("https://github.com.evil.invalid")) &&
           !allowed(QUrl("http://github.com")) && !allowed(QUrl("https://user@github.com")) &&
           allowed(QUrl("https://release-assets.githubusercontent.com/a")) &&
           checksum(hex + "  " + name.toUtf8() + "\r\n", name) == hex &&
           checksum(hex + "  fake.exe", name).isEmpty() && checksum("abc", name).isEmpty();
}
#endif
