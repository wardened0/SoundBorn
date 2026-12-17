#pragma once
#include <QMediaPlayer>
#include <atomic>

// All multimedia objects, including the playlist device, live on the audio thread.
// Each load or seek has its own id so queued events cannot update a newer request.
class Playback final : public QObject {
    Q_OBJECT
  public:
    explicit Playback(const std::atomic_int &latest) : latest(latest) {}
    ~Playback() override;
    void clear();
    void load(int id, QUrl url, QByteArray playlist, int target, bool exact, bool play, float volume);
    void setPlaying(bool play);
    void setVolume(float volume);

  signals:
    void ready(int id, int position);
    void state(int id, bool playing);
    void progress(int id, int position);
    void length(int id, int duration);
    void ended(int id);
    void failed(int id, QString message);
    void decoded(int id);

  private:
    const std::atomic_int &latest;
    QMediaPlayer *player = nullptr;
    int serial = 0, offset = 0, requested = 0;
    bool loaded = false, resume = false;
    void activate();
};

QByteArray fromFragment(const QByteArray &playlist, int target, int &offset);
bool canSlicePlaylist(const QByteArray &data);
