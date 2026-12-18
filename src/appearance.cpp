#include "engine.h"
#include <QImageReader>
#include <QScreen>
#include <QCursor>
#include <QGuiApplication>
#include <QPixmap>
#include <QtConcurrent>
#include <QtEndian>

namespace {
const QStringList colorKeys{"accent", "caption_color", "custom_bg", "custom_surface", "custom_fg"};
bool validColor(QString name) { return QRegularExpression("^#[0-9a-fA-F]{6}$").match(name).hasMatch(); }
QString wallpaperProblem(const QUrl &url) {
    const QFileInfo f(url.toLocalFile());
    auto ext = f.suffix().toLower();
    if (!url.isLocalFile() || !url.host().isEmpty() || !f.isFile() || !f.isReadable())
        return "Не удалось открыть обои. Выберите локальный файл.";
    if (ext == "mp4" || ext == "webm")
        return f.size() > 250LL * 1024 * 1024 ? QString("Видео должно быть не больше 250 МБ") : QString();
    if (f.size() > 32 * 1024 * 1024)
        return "Изображение должно быть не больше 32 МБ";
    QImageReader reader(f.filePath());
    reader.setDecideFormatFromContent(true);
    auto size = reader.size();
    qint64 pixels = qint64(size.width()) * size.height();
    if (!size.isValid() || pixels <= 0 || pixels > 24000000 || !reader.canRead())
        return "Формат обоев не поддерживается или размер больше 24 Мп";
    int count = reader.imageCount();
    if (ext == "apng") {
        QFile png(f.filePath());
        if (!png.open(QIODevice::ReadOnly))
            return "Не удалось открыть APNG";
        auto header = png.read(1024 * 1024);
        auto pos = header.indexOf("acTL");
        if (pos < 0 || pos + 8 > header.size())
            return "Некорректный APNG";
        count = int(qFromBigEndian<quint32>(header.constData() + pos + 4));
    }
    if (count <= 0 || count > 600 || (count > 1 && pixels * count > 500000000LL))
        return "Слишком большая анимация. Выберите короткий файл до 600 кадров или видео.";
    return {};
}
QString sampleColor(const QByteArray &bytes) {
    QBuffer device;
    device.setData(bytes);
    device.open(QIODevice::ReadOnly);
    QImageReader reader(&device);
    auto size = reader.size();
    if (!size.isValid() || qint64(size.width()) * size.height() > 24000000)
        return {};
    reader.setScaledSize({36, 36});
    const auto image = reader.read().scaled(36, 36, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    if (image.isNull())
        return {};
    int bins[24] = {};
    for (int y = 0; y < 36; ++y)
        for (int x = 0; x < 36; ++x) {
            auto c = image.pixelColor(x, y);
            if (c.alpha() > 128 && c.hsvHue() >= 0 && c.value() > 42)
                bins[c.hsvHue() / 15] += c.hsvSaturation();
        }
    auto best = std::max_element(std::begin(bins), std::end(bins));
    return *best > 250 ? QColor::fromHsv(int(best - bins) * 15 + 7, 157, 240).name() : QString();
}
} // namespace

void Engine::setupAppearance() {
    auto saved = str(settings, "wallpaper_path");
    if (!saved.isEmpty())
        setWallpaper(QUrl(saved));
    auto refreshColor = [this] {
        const int token = ++coverToken;
        SET(artworkColor, QString());
        auto path = str(current, "artwork");
        if (!settings.value("cover_accent").toBool() || path.isEmpty())
            return;
        auto consume = [this, token](QByteArray data) {
            if (data.isEmpty() || data.size() > 8 * 1024 * 1024 || token != coverToken)
                return;
            auto sample = QtConcurrent::run(sampleColor, data);
            sample.then(this, [this, token](QString c) {
                if (token == coverToken)
                    SET(artworkColor, c);
            });
        };
        auto source = url(path);
        if (source.isLocalFile()) {
            QFile f(source.toLocalFile());
            if (f.size() <= 8 * 1024 * 1024 && f.open(QIODevice::ReadOnly))
                consume(f.readAll());
        } else if (source.scheme() == "https" && source.host().endsWith(".sndcdn.com"))
            network(source, [consume](QByteArray data, int status) {
                if (status == 200)
                    consume(data);
            });
    };
    connect(this, &Engine::currentChanged, this, refreshColor);
    connect(this, &Engine::settingsChanged, this,
            [this, refreshColor, last = settings.value("cover_accent")]() mutable {
                if (last != settings.value("cover_accent")) {
                    last = settings.value("cover_accent");
                    refreshColor();
                }
            });
}
void Engine::setWallpaper(QUrl source) {
    const int token = ++wallpaperToken;
    if (source.isEmpty()) {
        setting("wallpaper_path", QString());
        SET(wallpaperSource, QString());
        return;
    }
    auto check = QtConcurrent::run(wallpaperProblem, source);
    check.then(this, [this, source, token](QString problem) {
        if (token != wallpaperToken)
            return;
        if (!problem.isEmpty()) {
            if (QUrl(str(settings, "wallpaper_path")) == source)
                setWallpaper({});
            emit notice(problem);
            return;
        }
        setting("wallpaper_path", source.toString());
        SET(wallpaperSource, source.toString());
    });
}
void Engine::pickPixel(QString key) {
    if (!colorKeys.contains(key))
        return;
    emit notice("Наведите курсор на цвет. Пипетка сработает через 2 секунды.");
    QTimer::singleShot(2000, this, [this, key] {
        auto pos = QCursor::pos();
        auto screen = QGuiApplication::screenAt(pos);
        if (!screen)
            return;
        pos -= screen->geometry().topLeft();
        auto pixel = screen->grabWindow(0, pos.x(), pos.y(), 1, 1).toImage();
        if (!pixel.isNull())
            setting(key, pixel.pixelColor(0, 0).name());
        else
            emit notice("Не удалось определить цвет");
    });
}
void Engine::preset(QUrl url, bool save) {
    if (!url.isLocalFile() || !url.host().isEmpty())
        return;
    auto path = url.toLocalFile();
    if (!path.endsWith(".json", Qt::CaseInsensitive)) {
        emit notice("Выберите файл .json");
        return;
    }
    const QMap<QString, QPair<int, int>> ranges{{"radius", {0, 24}},
                                                {"blur", {0, 100}},
                                                {"brightness", {-100, 100}},
                                                {"saturation", {-100, 100}},
                                                {"glow", {0, 100}},
                                                {"dim_strength", {0, 100}},
                                                {"wallpaper_opacity", {0, 100}},
                                                {"ui_transparency", {0, 100}}};
    const QStringList toggles{"decorations", "cover_accent", "mica", "wallpaper_fit"};
    QStringList keys = colorKeys + toggles + ranges.keys();
    keys << "theme";
    if (save) {
        QJsonObject data;
        for (auto key : keys)
            data.insert(key, QJsonValue::fromVariant(settings.value(key)));
        QSaveFile out(path);
        auto bytes = QJsonDocument(data).toJson();
        bool ok = out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size() && out.commit();
        emit notice(ok ? "Тема сохранена" : "Не удалось записать тему");
        return;
    }
    QFile file(path);
    if (file.size() > 32768 || !file.open(QIODevice::ReadOnly)) {
        emit notice("Не удалось открыть тему");
        return;
    }
    auto data = QJsonDocument::fromJson(file.readAll()).object();
    auto next = settings;
    const QStringList themes{"graphite", "midnight", "amoled", "warm", "light"};
    if (!themes.contains(data.value("theme").toString())) {
        emit notice("Неподдерживаемая тема");
        return;
    }
    for (auto key : keys) {
        if (!data.contains(key))
            continue;
        auto v = data.value(key);
        if ((colorKeys.contains(key) &&
             !(v.isString() &&
               (validColor(v.toString()) || (key.startsWith("custom_") && v.toString().isEmpty())))) ||
            (toggles.contains(key) && !v.isBool()) ||
            (ranges.contains(key) &&
             (!v.isDouble() || v.toInt(-101) < ranges[key].first || v.toInt(-101) > ranges[key].second))) {
            emit notice("Некорректное поле темы — " + key);
            return;
        }
        next[key] = v.toVariant();
    }
    settings = next;
    emit settingsChanged();
    change("settings");
    emit notice("Тема загружена");
}
