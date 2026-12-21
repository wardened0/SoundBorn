#include "trackmodel.h"
#include "engine.h"

#include <QGuiApplication>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QQuickStyle>
#include <QQuickImageProvider>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlNetworkAccessManagerFactory>
#include <QPainter>
#include <QIcon>
#include <QFontDatabase>
#ifdef SOUNDBORN_TESTS
#include "../tests/seek.h"
#include "../tests/scroll.h"
#include "../tests/rank.h"
#include "../tests/presence.h"
#include <fileref.h>
#include <tag.h>
#endif
#include <windows.h>
#include <dwmapi.h>

static void applyCaption(QQuickWindow *window, const Map &settings) {
    if (QGuiApplication::platformName() != "windows")
        return;
    auto hwnd = reinterpret_cast<HWND>(window->winId());
    const bool mica=settings.value("mica").toBool();
    int backdrop=mica?2:1;
    auto supported=SUCCEEDED(DwmSetWindowAttribute(hwnd,38,&backdrop,sizeof(backdrop)));
    window->setProperty("backdropActive",mica && supported);
    QColor c(settings.value("caption_color").toString());
    if (!c.isValid())
        c = Qt::black;
    BOOL dark = qGray(c.rgb()) < 143;
    COLORREF background = RGB(c.red(), c.green(), c.blue());
    COLORREF text = dark ? RGB(255, 255, 255) : RGB(15, 15, 15);
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    const auto hr = DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &background, sizeof(background));
    DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR, &text, sizeof(text));
#ifdef SOUNDBORN_TESTS
    if (QCoreApplication::arguments().contains("--caption-test"))
        qInfo().noquote() << "caption" << c.name() << hr;
#endif
}

static void bindCaption(QQuickWindow *window, Engine &engine) {
    applyCaption(window, engine.settings);
    QObject::connect(&engine, &Engine::settingsChanged, window,
                     [window, &engine, last = engine.settings.value("caption_color"), mica=engine.settings.value("mica")]() mutable {
                         const auto color = engine.settings.value("caption_color");
                         if (color != last || mica!=engine.settings.value("mica")) {
                             mica=engine.settings.value("mica");
                             last = color;
                             applyCaption(window, engine.settings);
                         }
                     });
}

class Icons : public QQuickImageProvider {
  public:
    Icons() : QQuickImageProvider(Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &) override {
        auto parts = id.split('/');
        if (parts.size() < 2) return {};
        QImage im(":/assets/" + parts.first() + ".png");
        if (im.isNull())
            return im;
        im = im.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QPainter p(&im);
        p.setCompositionMode(QPainter::CompositionMode_SourceIn);
        p.fillRect(im.rect(), QColor("#" + parts.last()));
        p.end();
        if (size) *size = im.size();
        return im;
    }
};
class Covers : public QQmlNetworkAccessManagerFactory {
    QString folder;

  public:
    Covers(QString path) : folder(path) {}
    QNetworkAccessManager *create(QObject *parent) override {
        auto m = new QNetworkAccessManager(parent);
        auto cache = new QNetworkDiskCache(m);
        cache->setCacheDirectory(folder);
        cache->setMaximumCacheSize(128 * 1024 * 1024);
        m->setCache(cache);
        m->setTransferTimeout(15000);
        return m;
    }
};
int main(int argc, char **argv) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
#ifdef SOUNDBORN_TESTS
    if (argc == 3 && QByteArray(argv[1]) == "--stub-helper") {
        QByteArray payload;
        char buffer[8192];
        DWORD n;
        while (ReadFile(GetStdHandle(STD_INPUT_HANDLE), buffer, sizeof(buffer), &n, nullptr) && n)
            payload.append(buffer, n);
        if (!payload.startsWith("RIFF") || payload.size() < 88244)
            return 1;
        const QByteArray mode(argv[2]);
        if (mode == "delay")
            Sleep(3000);
        const QByteArray result = mode == "miss" ? "{}" : mode == "invalid" ? "broken" :
            mode == "network" ? R"({"error":"network"})" : R"({"artist":"Artist","title":"Song"})";
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), result.constData(), DWORD(result.size()), &n, nullptr);
        return 0;
    }
#endif
    for (const char *key :
         {"QT_PLUGIN_PATH", "QML_IMPORT_PATH", "QML2_IMPORT_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH"})
        qunsetenv(key);
    QElapsedTimer clock;
    clock.start();
    QQuickWindow::setDefaultAlphaBuffer(true);
    QGuiApplication app(argc, argv);
    app.setApplicationName("SoundBorn");
    app.setApplicationVersion(SOUNDBORN_VERSION);
    app.setWindowIcon(QIcon(":/assets/brand.png"));
    QQuickStyle::setStyle("Basic");
    QString root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QString legacy = qEnvironmentVariable("APPDATA") + "/SoundCloudDesktop/SoundCloud Desktop/library.json";
#ifdef SOUNDBORN_TESTS
    QStringList args = app.arguments();
    bool probe = args.contains("--seek-test") || args.contains("--local-test");
    const bool captionTest = args.contains("--caption-test");
    bool online = args.contains("--online-test"), test = args.contains("--release-test") || args.contains("--more-test") || args.contains("--verify") || args.contains("--fragment-test") || online || probe || captionTest;
    std::unique_ptr<QTemporaryDir> temp;
    if (test) {
        for (auto name : {"segoeui.ttf", "segoeuib.ttf", "seguisb.ttf", "seguisym.ttf", "seguiemj.ttf"})
            QFontDatabase::addApplicationFont(qEnvironmentVariable("WINDIR") + "/Fonts/" + name);
        temp = std::make_unique<QTemporaryDir>();
        if (!temp->isValid())
            return 12;
        root = temp->path();
        legacy = root + "/fixture.json";
        QFile file(legacy);
        file.open(QIODevice::WriteOnly);
        file.write(
            R"({"likes":[{"id":2293457177,"title":"Bad Times","artist":"Imael Angel","genre":"Deep House","duration":400915}],"settings":{"theme":"graphite"},"volume":0.0})");
    }
#else
    constexpr bool test = false, online = false;
#endif
    QDir().mkpath(root);
    QLockFile lock(root + "/run.lock");
    if (!lock.tryLock(0)) {
        if (!test)
            MessageBoxW(nullptr, L"Приложение уже открыто или папка библиотеки недоступна.", L"SoundBorn",
                        MB_OK);
        return 2;
    }
#ifdef SOUNDBORN_TESTS
    if (test && temp && args.contains("--verify") && args.value(args.indexOf("--verify")+1)=="21") {
        {
            Engine seed(root, legacy, true);
            if (!seed.error.isEmpty()) return 110;
            QSqlQuery damage;
            if (!damage.exec("UPDATE library SET payload='broken' WHERE section='settings'")) return 111;
        }
        {
            Engine recovered(root, legacy, true);
            if (!recovered.error.isEmpty() || recovered.likes.size()!=1 || recovered.recoveryInfo.isEmpty() ||
                QDir(root).entryList({"library-recovery-*.sqlite"}, QDir::Files).size()!=1) return 112;
            QSqlQuery q;
            if (!q.exec("PRAGMA max_page_count=1")) return 113;
            q.finish();
            recovered.setting("theme", QString(200000, 'x'));
            recovered.flush();
            if (recovered.error.isEmpty()) return 114;
            q.exec("PRAGMA max_page_count=10000");
            q.finish();
            recovered.setting("theme", "light");
            recovered.flush();
            if (!recovered.error.isEmpty()) return 115;
        }
        {
            auto locker = QSqlDatabase::addDatabase("QSQLITE", "locker");
            locker.setDatabaseName(root + "/library.sqlite");
            if (!locker.open() || !QSqlQuery("BEGIN EXCLUSIVE", locker).isActive()) return 116;
            Engine blocked(root, legacy, true);
            if (blocked.error.isEmpty()) return 117;
            locker.rollback();
        }
        QSqlDatabase::removeDatabase("locker");
        Engine reopened(root, legacy, true);
        if (!reopened.error.isEmpty() || reopened.likes.size()!=1 || reopened.settings.value("theme")!="light")
            return 118;
        qInfo()<<"probe SQLite recovery, lock, full disk OK";
        return 0;
    }
    if (captionTest) {
        if (QGuiApplication::platformName() != "windows")
            return 30;
        // Exercise DWM on a native window using only a temporary profile.
        {
            Engine first(root, legacy, true);
            QQuickWindow window;
            bindCaption(&window, first);
            if (first.settings.value("caption_color") != "#000000")
                return 31;
            first.setting("caption_color", "#336699");
            first.setting("cards", true);
            first.playlist("new", -1, "Saved", first.likes.first().toMap());
        }
    }
#endif
    Engine engine(root, legacy, test && !online
#ifdef SOUNDBORN_TESTS
        && !args.contains("--more-test")
#endif
    );
    if (!engine.error.isEmpty()) {
        qCritical() << engine.error;
        if (!test)
            MessageBoxW(nullptr, engine.error.toStdWString().c_str(), L"SoundBorn", MB_ICONWARNING);
        return 3;
    }
    if (!test && !engine.recoveryInfo.isEmpty())
        MessageBoxW(nullptr, engine.recoveryInfo.toStdWString().c_str(), L"SoundBorn", MB_ICONWARNING);
#ifdef SOUNDBORN_TESTS
    if (captionTest) {
        if (engine.settings.value("caption_color") != "#336699" || !engine.settings.value("cards").toBool() ||
            engine.playlists.size() != 1 || engine.likes.size() != 1)
            return 33;
        QQuickWindow window;
        bindCaption(&window, engine);
        engine.resetSettings();
        return engine.settings.value("caption_color") == "#000000" ? 0 : 34;
    }
    if (test) {
        if (engine.likes.size() != 1)
            return 4;
        engine.playlist("new", -1, "Test", engine.likes.first().toMap());
        engine.enqueue(engine.likes.first().toMap(), false);
        if (engine.queue.size() != 1 || engine.playlists.size() != 1)
            return 5;
        engine.flush();
    }
#endif
    Covers factory(root + "/artwork");
    TrackModel trackRows;
    QQmlApplicationEngine view;
    view.rootContext()->setContextProperty("trackRows", &trackRows);
    view.setNetworkAccessManagerFactory(&factory);
    view.addImageProvider("icon", new Icons);
    view.rootContext()->setContextProperty("backend", &engine);
    view.load(QUrl("qrc:/qt/qml/SoundBorn/qml/Main.qml"));
    if (view.rootObjects().isEmpty())
        return 6;
    auto window = qobject_cast<QQuickWindow *>(view.rootObjects().first());
    if (!window)
        return 7;
    bindCaption(window, engine);
#ifdef SOUNDBORN_TESTS
    if (args.contains("--verify") && QGuiApplication::platformName()=="windows")
        window->setPosition(-3000,-3000);
#endif
    window->show();
#ifdef SOUNDBORN_TESTS
    if (args.contains("--verify") && args.value(args.indexOf("--verify") + 1) == "26") {
        engine.importPlaylist("https://example.org/playlist");
        if (engine.playlistImporting || engine.playlistImportError.isEmpty())
            return 125;
        const auto link = qEnvironmentVariable("SB_PLAYLIST_URL");
        const auto provider = qEnvironmentVariable("SB_PLAYLIST_PROVIDER");
        const auto playTrack = qEnvironmentVariable("SB_PLAYLIST_PLAY");
        if (!playTrack.isEmpty()) {
            QObject::connect(&engine, &Engine::positionChanged, &app, [&] {
                if (engine.playing && engine.position >= 600) {
                    qInfo() << "probe playback" << str(engine.current, "title") << engine.position;
                    app.exit(0);
                }
            });
            QObject::connect(&engine, &Engine::notice, &app, [](const QString &message) { qInfo() << message; });
        }
        QObject::connect(&engine, &Engine::playlistImported, &app, [&](int row) {
            engine.flush();
            Engine reopened(root, {}, true);
            const auto imported = reopened.playlists.value(row).toMap();
            const auto rows = imported.value("tracks").toList();
            qInfo() << "probe import" << provider << rows.size();
            if (!reopened.error.isEmpty() || rows.isEmpty() || str(rows.first().toMap(), "provider") != provider) {
                app.exit(126);
                return;
            }
            if (playTrack.isEmpty()) {
                app.exit(0);
                return;
            }
            for (const auto &item : rows) {
                const auto track = item.toMap();
                if ((playTrack == "first" || str(track, "title").contains(playTrack, Qt::CaseInsensitive)) &&
                    !track.value("unsupported").toBool()) {
                    engine.play(List{track}, 0);
                    QTimer::singleShot(30000, &app, [&] { app.exit(129); });
                    return;
                }
            }
            app.exit(130);
        });
        QObject::connect(&engine, &Engine::playlistImportErrorChanged, &app, [&] {
            if (!engine.playlistImportError.isEmpty()) {
                qWarning() << engine.playlistImportError;
                app.exit(127);
            }
        });
        QTimer::singleShot(100000, &app, [&] { app.exit(128); });
        engine.importPlaylist(link);
        return app.exec();
    }
    if (args.contains("--release-test")) {
        app.setApplicationVersion("2.2.3");
        QObject::connect(&engine,&Engine::updateInfoChanged,&app,[&]{
            qInfo()<<"probe update"<<engine.updateInfo;
            if(engine.updateInfo=="verified") app.exit(0);
        });
        QObject::connect(&engine,&Engine::updateAvailable,&app,[&]{
            if(!engine.update.value("automatic").toBool()) return app.exit(83);
            engine.downloadUpdate();
        });
        QObject::connect(&engine,&Engine::updateProgressChanged,&app,[&,stopped=false]() mutable {
            if(engine.updateProgress>0 && !stopped) {
                stopped=true;
                engine.cancelDownload();
                QTimer::singleShot(300,&engine,&Engine::downloadUpdate);
            }
        });
        QTimer::singleShot(95000,&app,[&]{app.exit(84);});
        engine.checkUpdates();
        return app.exec();
    }
    if (args.contains("--more-test")) {
        if (args.contains("--audit"))
            return checkProfile(engine, app, args.value(args.indexOf("--audit") + 1));
        QObject::connect(&engine,&Engine::waveChanged,&app,[&,previous=List{},stage=0]( ) mutable {
            if(engine.wave.isEmpty()) return;
            qInfo()<<"probe wave"<<stage<<engine.wave.size();
            if(stage==0) {
                ++stage;
                QTimer::singleShot(200,&engine,&Engine::appendWave);
            } else if(stage==1) {
                previous=engine.wave;
                ++stage;
                QTimer::singleShot(200,&engine,[&]{engine.recommend(true);});
            } else {
                for(auto v:engine.wave) if(locate(previous,v.toMap())!=-1) return app.exit(86);
                if(engine.wave.size()>=1) app.exit(0);
            }
        });
        QTimer::singleShot(60000,&app,[&]{app.exit(85);});
        return app.exec();
    }
    if (args.contains("--fragment-test")) {
        QObject::connect(&engine, &Engine::statusChanged, &app, [&] {
            qInfo() << "fragment" << engine.status;
            if (engine.status.startsWith("Ищем совпадение")) app.exit(0);
        });
        engine.current = engine.likes.first().toMap();
        engine.position = 278000;
        engine.duration = 400915;
        engine.recognize("current", "");
        QTimer::singleShot(30000, &app, [&] { app.exit(49); });
        return app.exec();
    }
    if (test)
        qInfo() << "startup-ms" << clock.elapsed();
    if (probe) {
        checkSeek(engine, args.contains("--local-test"), root, window);
    } else if (online) {
        QObject::connect(&engine, &Engine::notice, &app, [](QString msg) { qInfo() << msg; });
        QObject::connect(
            &engine, &Engine::resultsChanged, &app,
            [&] {
                if (engine.results.isEmpty())
                    return;
                auto list = engine.results;
                engine.prepare(list.first().toMap());
                QTimer::singleShot(650, &app, [&, list] {
                    engine.play(list, 0);
                    QElapsedTimer cache;
                    cache.start();
                    engine.search("deep house");
                    qInfo() << "cache-ms" << cache.elapsed();
                if (engine.results.size() != 40)
                    return app.exit(87);
                engine.loadMore("search");
                });
            },
            Qt::SingleShotConnection);
        engine.search("deep house");
        engine.findSimilar(engine.likes.first().toMap());
        engine.recognize("url", "https://www.youtube.com/watch?v=dQw4w9WgXcQ");
        auto timer = new QTimer(&app);
        QObject::connect(timer, &QTimer::timeout, &app, [&, sought = false]() mutable {
            qInfo() << "search" << engine.results.size() << "charts" << engine.trends.size() << "wave"
                    << engine.wave.size() << "position" << engine.position << "recognition" << engine.status
                    << str(engine.match, "title") << "matches" << engine.found.size();
            if (!sought && engine.playing && !engine.loading && engine.position > 500 && engine.duration > 30000) {
                sought = true;
                engine.seek(engine.duration / 3);
                return;
            }
            if (engine.position > 500 && engine.wave.size() && engine.trends.size() &&
                engine.results.size() == 80 && engine.found.size() && engine.recent.size() &&
                !engine.similar.isEmpty() && locate(engine.similar, engine.likes.first().toMap()) < 0) {
                qInfo() << "probe youtube" << std::count_if(engine.results.cbegin(), engine.results.cend(),
                    [](const QVariant &v) { return str(v.toMap(), "provider") == "YouTube"; });
                window->grabWindow().save("test-online.png");
                app.exit(0);
            }
        });
        timer->start(3000);
        QTimer::singleShot(90000, &app, [&] { app.exit(8); });
    } else if (test) {
        int page = args.value(args.indexOf("--verify") + 1).toInt();
        window->setProperty("page", page < 9 ? page : 0);
        if (page >= 17 && page <= 20) {
            window->setProperty("page",6);
            window->setProperty("settingsPage",page-17);
            engine.setting("theme","light");
            engine.setting("accent","#3c59d0");
            engine.setting("scroll_speed",135);
            const auto savedTheme = QUrl::fromLocalFile(root+"/style.json");
            engine.preset(savedTheme,true);
            engine.resetGroup({"accent","theme"});
            engine.preset(savedTheme,false);
            if(str(engine.settings,"accent")!="#3c59d0" || engine.settings.value("scroll_speed")!=135)
                return 80;
            engine.setting("ui_scale",110);
            engine.setting("cards",true);
            if(page==18) {
                auto src=qEnvironmentVariable("SB_WALL");
                if(src.isEmpty()) {
                    src=root+"/logo.png";
                    QFile::copy(":/assets/brand.png",src);
                }
                engine.setWallpaper(QUrl::fromLocalFile(src));
            }
        }
        if (page == 16) {
            extern bool verifyUpdate(Engine &);
            return verifyUpdate(engine)?0:79;
        }
        if (page == 15) return verifyRank(engine);
        if (page == 22) return checkPages(window, engine);
        if (page == 23) return checkRecognition(engine, root);
        if (page == 24 && args.contains("--devices")) return checkDevices(engine);
        if (page == 14) {
            if (engine.settings.value("scroll_speed").toInt() != 85) return 65;
            engine.setting("cards", true);
            for (int i = 1; i < 100; ++i)
                engine.likes.append(Map{{"id", -10-i}, {"artist", "Artist"}, {"title", QString("Song %1").arg(i)},
                                        {"artwork", "qrc:/assets/brand.png"}});
            emit engine.likesChanged();
            window->setProperty("page", 2);
            checkScroll(window, engine, view);
            return app.exec();
        }
        if (page == 9 || page == 10) {
            engine.setting("cards", true);
            for (int i = 0; i < 10; ++i) {
                Map track{{"id", -10-i}, {"artist", "Artist"}, {"title", QString("Song %1").arg(i)}};
                engine.like(track);
            }
            engine.trends = engine.likes;
            emit engine.trendsChanged();
            window->setProperty("page", page == 9 ? 2 : 0);
            window->setProperty("section", 1);
        }
        if (page == 11) {
            window->setProperty("page", 6);
            engine.readRelease({{"tag_name", "v2.0.10"}});
            if (!engine.update.isEmpty())
                return 38;
            const auto nextTag = QString("v%1.%2.%3").arg(SB_MAJOR).arg(SB_MINOR).arg(SB_PATCH + 1);
            engine.readRelease({{"tag_name", nextTag}, {"prerelease", true}});
            if (!engine.update.isEmpty())
                return 39;
            engine.readRelease({{"tag_name", nextTag}, {"body", "Новая версия доступна для скачивания."}});
            if (engine.update.value("version").toString() != nextTag.mid(1))
                return 40;
        }
        if (page == 12)
            return verifyPresence(engine, app);
        if (page == 2) {
            QTimer::singleShot(300, window, [window] {
                QPointF at(320, 125);
                QMouseEvent move(QEvent::MouseMove, at, at, window->mapToGlobal(at.toPoint()), Qt::NoButton,
                                 Qt::NoButton, Qt::NoModifier);
                QCoreApplication::sendEvent(window, &move);
            });
        }
        if (page == 5 && args.contains("--integrity-test")) {
            engine.recognize("url", "https://example.invalid/test");
        }
        if (page == 4 || page == 13 || page == 25) {
            QByteArray wav;
            QDataStream d(&wav, QIODevice::WriteOnly);
            d.setByteOrder(QDataStream::LittleEndian);
            d.writeRawData("RIFF", 4);
            const int rate = page == 13 ? 22050 : 44100;
            const int bytes = 88200;
            d << quint32(36 + bytes);
            d.writeRawData("WAVEfmt ", 8);
            d << quint32(16) << quint16(1) << quint16(1) << quint32(rate) << quint32(rate * 2) << quint16(2)
              << quint16(16);
            d.writeRawData("data", 4);
            d << quint32(bytes);
            wav += QByteArray(bytes, 0);
            QFile f(root + "/Тест — Demo.wav");
            if (!f.open(QIODevice::WriteOnly))
                return 10;
            f.write(wav);
            f.close();
            if (page == 25) {
                QString oldArt;
                for (auto color : {Qt::red, Qt::blue}) {
                    QImage image(32, 32, QImage::Format_RGB32);
                    image.fill(color);
                    QBuffer picture;
                    picture.open(QIODevice::WriteOnly);
                    image.save(&picture, "PNG");
                    {
                        auto wide = QDir::toNativeSeparators(f.fileName()).toStdWString();
                        TagLib::FileRef track(wide.c_str());
                        if (track.isNull() || !track.tag()) return 120;
                        track.tag()->setTitle(color == Qt::red ? "First" : "Second");
                        TagLib::VariantMap art;
                        art["data"] = TagLib::ByteVector(picture.data().constData(), unsigned(picture.size()));
                        art["mimeType"] = TagLib::String("image/png");
                        if (!track.setComplexProperties("PICTURE", {art}) || !track.save()) return 121;
                    }
                    QEventLoop loop;
                    QObject::connect(&engine, &Engine::importingChanged, &loop, [&] {
                        if (!engine.importing) loop.quit();
                    });
                    QTimer::singleShot(6000, &loop, &QEventLoop::quit);
                    engine.importFiles(List{QUrl::fromLocalFile(f.fileName())});
                    loop.exec();
                    if (engine.local.size() != 1) return 122;
                    const auto t = engine.local.first().toMap();
                    const auto art = str(t, "artwork");
                    if (!QFile::exists(art) || (!oldArt.isEmpty() && (oldArt == art || QFile::exists(oldArt) ||
                        str(t, "title") != "Second"))) return 123;
                    oldArt = art;
                }
                engine.removeLocal(engine.local.first().toMap());
                return QFile::exists(oldArt) ? 124 : 0;
            }
            if (page == 13) {
                engine.current = {{"path", f.fileName()}};
                engine.position = 200;
                engine.duration = 11000;
                QObject::connect(&engine, &Engine::statusChanged, &app, [&] {
                    if (!engine.busy && engine.status.startsWith("Слишком тихо"))
                        QTimer::singleShot(0, &app, [&] { app.exit(0); });
                });
                engine.recognize("current", "");
                QTimer::singleShot(6000, &app, [&] { app.exit(47); });
                return app.exec();
            }
            engine.recognize("file", QUrl::fromLocalFile(f.fileName()).toString());
            QFile corrupt(root + "/broken.mp3");
            if (!corrupt.open(QIODevice::WriteOnly)) return 10;
            corrupt.write("not playable");
            corrupt.close();
            engine.importFiles(List{QUrl::fromLocalFile(root)});
        }
        if (page == 6) {
            engine.setting("caption_color", "#336699");
            engine.setting("theme", "midnight");
            engine.setting("accent", "#14b8a6");
            engine.setting("scroll_speed", 135);
        }
        QTimer::singleShot(page==18 ? 2200 : 950, &app, [&, page] {
            if(page==18) {
                if(engine.wallpaperSource.isEmpty()){ app.exit(81); return; }
                auto anim=window->findChild<QObject *>("wallAnimation");
                auto movie=window->findChild<QMediaPlayer *>("wallVideo");
                qInfo()<<"probe wallpaper"<<(anim?anim->property("frameCount").toInt():0)
                       <<(movie?movie->position():-1);
                if(qEnvironmentVariableIsSet("SB_WALL") &&
                    ((!movie && (!anim || anim->property("frameCount").toInt()<2)) ||
                     (movie && (!movie->isPlaying() || movie->position()<1)))) {app.exit(82);return;}
            }
            if (page == 4 &&
                (engine.busy || !engine.status.startsWith("Слишком тихо") || engine.local.size() != 1 || engine.local[0].toMap()["duration"].toInt() != 1000)) {
                app.exit(11);
                return;
            }
            if (page == 7) {
                auto track = engine.likes[0].toMap();
                engine.playlist("remove", 0, "", track);
                engine.playlist("rename", 0, "Updated", {});
                engine.like(track);
                engine.flush();
                QSqlQuery query("SELECT payload FROM library WHERE section='playlists'");
                if (!query.next() || !query.value(0).toByteArray().contains("Updated") ||
                    !engine.likes.isEmpty()) {
                    app.exit(13);
                    return;
                }
            }
            if (page == 5 && args.contains("--integrity-test")) {
                if (!engine.status.startsWith("Файлы распознавания изменены")) {
                    app.exit(15);
                    return;
                }
                qInfo() << "integrity OK";
            }
            if (page == 5) {
                engine.recognize("url", "file:///untrusted.mp3");
                if (engine.busy || engine.status.isEmpty()) {
                    app.exit(14);
                    return;
                }
                engine.cancel();
            }
            auto image = window->grabWindow();
            app.exit(image.save(QString("test-%1.png").arg(page)) ? 0 : 9);
        });
    }
#endif
    return app.exec();
}
