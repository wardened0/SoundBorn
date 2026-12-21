#pragma once
#include <QtCore>
#include <QtNetwork>
#include <QtSql>
#include <QAudioDecoder>
#include <QMediaPlayer>
#include <QAudioSource>
using Map = QVariantMap;
using List = QVariantList;
using Result = std::function<void(Map, QString)>;
using Stream = std::function<void(QUrl, QString)>;
bool verifyRecognizer();
class Playback;
struct WaveSession;
struct TrackPage;

class Engine : public QObject {
    Q_OBJECT
#define FIELD(T, N)                                                                                          \
  Q_PROPERTY(T N MEMBER N NOTIFY N##Changed FINAL) public : T N{};                                           \
    Q_SIGNAL void N##Changed();
    FIELD(Map, settings)
    FIELD(List, likes)
    FIELD(List, playlists)
    FIELD(bool, playlistImporting)
    FIELD(QString, playlistImportError)
    FIELD(List, local)
    FIELD(List, recent)
    FIELD(List, results)
    FIELD(Map, pageStates)
    FIELD(List, trends)
    FIELD(List, wave)
    FIELD(QString, waveState)
    FIELD(bool, browsingWave)
    FIELD(bool, scrollingWave)
    FIELD(List, sameFolder)
    FIELD(bool, needsTaste)
    FIELD(List, relatedTrends)
    FIELD(List, similar)
    FIELD(QString, similarInfo)
    FIELD(QStringList, genres)
    FIELD(QString, discordInfo)
    FIELD(QString, updateInfo)
    FIELD(Map, update)
    FIELD(bool, checking)
    FIELD(bool, downloading)
    FIELD(int, updateProgress)
    FIELD(QString, artworkColor)
    FIELD(QString, wallpaperSource)
    Q_INVOKABLE void downloadUpdate();
    Q_INVOKABLE void cancelDownload();
    Q_INVOKABLE QString wallpaperName() const { return QUrl(wallpaperSource).fileName(); }
    Q_INVOKABLE void setWallpaper(QUrl url);
    Q_INVOKABLE void preset(QUrl url, bool save);
    Q_INVOKABLE void resetGroup(QStringList keys);
    Q_INVOKABLE void pickPixel(QString key);
    FIELD(bool, canRetry)
    FIELD(QString, retrySource)
    FIELD(bool, waitingForWave)
    FIELD(bool, wavePending)
    FIELD(bool, canUndoHide)
    FIELD(QString, recoveryInfo)
    FIELD(List, microphones)
    FIELD(List, outputs)
    FIELD(double, signalLevel)
    FIELD(QString, captureDevice)
    Q_SIGNAL void updateAvailable();
    Q_INVOKABLE void checkUpdates();
    void readRelease(const QJsonObject &data);
    Q_INVOKABLE void findSimilar(Map track, bool force = false);
    Q_INVOKABLE void appendWave();
    Q_INVOKABLE void retryWave();
    Q_INVOKABLE void retryFragment(int seconds);
    FIELD(QString, reason)
    FIELD(QString, searchInfo)
    FIELD(QString, trendInfo)
    FIELD(Map, current)
    FIELD(List, queue)
    FIELD(List, playNext)
    FIELD(List, peaks)
    FIELD(int, index)
    FIELD(bool, playing)
    FIELD(bool, wantPlay)
    FIELD(bool, loading)
    FIELD(int, position)
    FIELD(int, duration)
    FIELD(double, volume)
    FIELD(bool, shuffle)
    FIELD(int, repeat)
    FIELD(bool, busy)
    FIELD(QString, status)
    FIELD(Map, match)
    FIELD(List, found)
    FIELD(bool, importing)
#undef FIELD
  public:
    explicit Engine(QString path, QString legacy, bool offline);
    ~Engine();
    Q_SIGNAL void notice(QString text);
    Q_SIGNAL void decodedBuffer();
    Q_INVOKABLE void setting(QString key, QVariant value);
    Q_INVOKABLE void resetSettings();
    Q_INVOKABLE void like(Map track);
    Q_INVOKABLE void playlist(QString action, int row, QString name, Map track);
    Q_INVOKABLE void importPlaylist(QString link);
    Q_SIGNAL void playlistImported(int row);
    Q_INVOKABLE void removeLocal(Map track);
    Q_INVOKABLE void importFiles(List paths);
    Q_INVOKABLE void copy(QString text);
    Q_INVOKABLE QUrl url(QString file);
    Q_INVOKABLE void reveal(QString file);
    Q_INVOKABLE void search(QString query);
    Q_INVOKABLE void invalidateSearch();
    Q_INVOKABLE void loadMore(QString kind);
    Q_INVOKABLE void playPage(QString kind, int row);
    Q_INVOKABLE void openOriginal(Map track);
    Q_INVOKABLE void prepare(Map t);
    Q_INVOKABLE void charts(QString genre);
    Q_INVOKABLE void recommend(bool force);
    Q_INVOKABLE void play(List items, int row);
    Q_INVOKABLE void playWave(int row);
    Q_INVOKABLE void dislike(Map track);
    Q_INVOKABLE void undoHide();
    Q_INVOKABLE void jump(int row);
    Q_INVOKABLE void enqueue(Map track, bool next);
    Q_INVOKABLE void toggle();
    Q_INVOKABLE void step(int direction);
    Q_INVOKABLE void seek(int ms);
    Q_INVOKABLE void loudness(double v);
    Q_INVOKABLE void recognize(QString mode, QString input, int seconds = -1);
    Q_INVOKABLE void cancel();
    void flush();
    void record(QString signal);
#ifdef SOUNDBORN_TESTS
    friend int verifyRank(Engine &engine);
    bool verifyWaveQueue(const List &items);
    std::function<void(QString, QUrlQuery, Result)> fixture;
#endif
    void request(QString route, QUrlQuery params, Result callback, bool retry = true);
    void stream(Map track, Stream callback);
    QString dir;
    QString error;

  private:
    QThreadPool waveIO;
    QSet<QString> olderWave;
    std::shared_ptr<WaveSession> session, previousSession;
    QHash<QString,QPair<qint64,Map>> relatedCache;
    QHash<QString, std::shared_ptr<TrackPage>> pages, pageCache;
    std::weak_ptr<TrackPage> playingPage;
    void startPage(QString kind, QString key, bool force = false);
    void fillPage(QString kind);
    void pageState(QString kind, QString state, QString error = {});
    void resetRelated(List rows);
    void fetchWave();
    void showWave(List rows, List related);
    void saveWave();
    void related(QString id, bool force, Result done);
    void setupIntegrations();
    void setupAppearance();
    void getAsset(QByteArray expected);
    int downloadToken=0, coverToken=0, wallpaperToken=0;
    QPointer<QNetworkReply> downloadReply;
    int fragmentMs = 0;
    QString lastMode, lastInput;
    Map retryTrack;
    void startRecognition(QString mode, QString input, int seconds, const Map &snapshot);
    QUrl fragmentUrl;
    QString firstFailure;
    qint64 fragmentLength = 0;
    void tryAnother(QString reason);
    void setupCapture();
    QTimer meter;
    std::shared_ptr<std::atomic_int> capturePeak;
    QSqlDatabase db;
    QTimer saver, refresh, timeout;
    QSet<QString> dirty;
    List history;
    List disliked;
    Map hiddenTrack, hiddenLike;
    int hiddenRow = -1, hiddenRelatedRow = -1;
    bool pendingBeforeHide = false;
    void filterHidden(List &rows) const;
    void syncHidden();
    void cancelRefresh();
    void cleanCovers();
    QSet<QString> unavailable;
    bool waveQueue = false;
    QSet<QString> played;
    QList<Map> trail;
    QMap<int, int> intervals;
    int covered = 0;
    void countInterval(int start, int end);
    void finishQueue();
    void resumeWave();
    QList<int> unplayedRows() const;
    int shuffledRow(const QList<int> &rows);
    void prefetchWave();
    int autoSkips = 0;
    void selectTrack(int row, bool back = false);
    void advance(int direction);
    void finishListening(bool ended);
    void skipUnavailable(QString message);
    void settingsUpdated(QVariant previousPeriod, QVariant previousTaste);
    bool offline, started = false, retried = false;
    void change(QString key);
    void setupAudio();
    void startTrack(int resumeAt = 0);
    void cachePlaylist(QUrl url);
    void getStream(QString id, QString route, Stream cb);
    void importSoundCloudTracks(Map playlist, List loaded, int offset);
    void saveImportedPlaylist(Map response, List rows);
    QHash<QString, QList<Stream>> resolving;
    QHash<QString, QString> routes;
    QCache<QUrl, QByteArray> manifests{8};
    QSet<QUrl> manifestJobs;
    QUrl playbackUrl;
    QThread audioThread;
    Playback *audio = nullptr;
    QTimer seekDelay, seekWatch;
    QByteArray activeManifest;
    std::atomic_int sourceId{0};
    int pendingSeek = -1, lastSeek = -1, listened = 0;
    bool fallback = false;
    void applySeek();
    void playbackError(QString message);
    void network(QUrl url, std::function<void(QByteArray, int)> cb);
    void authorize(std::function<void(bool)> cb);
    void asset(QStringList urls);
    void authorized(QString id);
    QNetworkAccessManager net;
    QList<std::function<void(bool)>> pending;
    QHash<QString, QPair<qint64, QUrl>> streams;
    QString client, accessError;
    int waveToken = 0, playToken = 0, recToken = 0;
    QPointer<QAudioDecoder> decoder;
    QPointer<QMediaPlayer> fragmentPlayer;
    QPointer<QAudioSource> mic;
    QPointer<QProcess> helper;
    QByteArray recording;
    std::shared_ptr<std::atomic_bool> stopCapture;
    void decode(QUrl source, bool checked = false);
    void runHelper(QString mode, QByteArray payload);
    void launchHelper(QString mode, QByteArray payload);
    void finish(QString text);
    void identify(QByteArray pcm, int rate = 44100, int channels = 1);
};
inline QString str(const Map &t, QString k = "id") { return t.value(k).toString(); }
inline int locate(const List &items, const Map &track) {
    for (int i = 0; i < items.size(); i++)
        if (str(items[i].toMap()) == str(track))
            return i;
    return -1;
}
#define SET(N, V)                                                                                            \
    do {                                                                                                     \
        auto value_ = (V);                                                                                   \
        if (N != value_) {                                                                                   \
            N = value_;                                                                                      \
            emit N##Changed();                                                                               \
        }                                                                                                    \
    } while (0)

List tracks(Map data);
