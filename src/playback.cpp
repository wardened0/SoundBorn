#include "playback.h"
#include <QAudioBuffer>
#include <QAudioBufferOutput>
#include <QAudioOutput>
#include <QBuffer>
#include <QCoreApplication>
#include <QTimer>
#include <cmath>

// Long seeks in an AAC HLS stream can leave Qt 6.8 without decoded audio.
// Keep the signed URLs and initialization data, starting at the requested fragment.
bool canSlicePlaylist(const QByteArray &data) {
    return data.startsWith("#EXTM3U") && data.contains("#EXT-X-ENDLIST") && data.contains("#EXTINF:") &&
        data.size() < 2000000 && (data.contains("#EXT-X-MEDIA-SEQUENCE:0\n") ||
        data.contains("#EXT-X-MEDIA-SEQUENCE:0\r\n")) && !data.contains("#EXT-X-KEY:") &&
        !data.contains("#EXT-X-BYTERANGE:") && !data.contains("#EXT-X-DISCONTINUITY");
}

QByteArray fromFragment(const QByteArray &playlist, int target, int &offset) {
    QByteArray head, tail;
    int skipped = 0;
    double start = 0;
    const auto lines = playlist.split('\n');
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const auto line = lines[i].trimmed();
        if (line.startsWith("#EXT-X-MEDIA-SEQUENCE:"))
            continue;
        if (line.startsWith("#EXTINF:")) {
            double span = line.mid(8).split(',').first().toDouble() * 1000;
            if (!std::isfinite(span) || span <= 0 || i + 1 >= lines.size())
                return {};
            const auto segment = lines[++i].trimmed();
            if (segment.isEmpty() || segment.startsWith('#'))
                return {};
            if (start + span <= target && tail.isEmpty()) {
                start += span;
                ++skipped;
            } else {
                tail += line + '\n' + segment + '\n';
            }
        } else if (line.startsWith("#EXT-X-ENDLIST"))
            break;
        else if (!line.isEmpty())
            head += line + '\n';
    }
    if (tail.isEmpty())
        return {};
    offset = qRound(start);
    return head + "#EXT-X-MEDIA-SEQUENCE:" + QByteArray::number(skipped) + "\n" + tail + "#EXT-X-ENDLIST\n";
}

Playback::~Playback() { clear(); }

void Playback::clear() {
    if (!player)
        return;
    player->blockSignals(true);
    delete player;
    player = nullptr;
    loaded = false;
}

void Playback::load(int id, QUrl url, QByteArray playlist, int target, bool exact, bool play, float volume) {
    if (id != latest)
        return;
    serial = id;
    resume = play;
    requested = target;
    // Keep the existing decoder for ordinary files and progressive streams.
    if (player && playlist.isEmpty() && !player->sourceDevice() && player->source() == url &&
        player->error() == QMediaPlayer::NoError) {
        if (loaded)
            activate();
        return;
    }
    clear();
    if (id != latest)
        return;
    offset = 0;
    QByteArray data;
    if (!playlist.isEmpty()) {
        data = fromFragment(playlist, target, offset);
        if (!data.isEmpty() && !exact)
            requested = offset;
    }
    player = new QMediaPlayer(this);
    auto output = new QAudioOutput(player);
    output->setVolume(volume);
    player->setAudioOutput(output);
#ifdef SOUNDBORN_TESTS
    const auto args = QCoreApplication::arguments();
    if (args.contains("--seek-test") || args.contains("--local-test") || args.contains("--audit")) {
        auto tap = new QAudioBufferOutput(player);
        player->setAudioBufferOutput(tap);
        connect(tap, &QAudioBufferOutput::audioBufferReceived, player, [this](const QAudioBuffer &b) {
            if (b.isValid())
                emit decoded(serial);
        });
    }
#endif
    connect(player, &QMediaPlayer::playingChanged, player, [this](bool on) { emit state(serial, on); });
    connect(player, &QMediaPlayer::positionChanged, player, [this](qint64 pos) {
        if (loaded)
            emit progress(serial, offset + int(pos));
    });
    connect(player, &QMediaPlayer::durationChanged, player, [this](qint64 duration) {
        if (duration > 0)
            emit length(serial, offset + int(duration));
    });
    connect(player, &QMediaPlayer::errorOccurred, player, [this](auto error, const QString &message) {
        if (error != QMediaPlayer::NoError)
            emit failed(serial, message);
    });
    connect(player, &QMediaPlayer::mediaStatusChanged, player, [this](QMediaPlayer::MediaStatus status) {
        if (status == QMediaPlayer::LoadedMedia && !loaded) {
            // Return from the backend's status callback before calling setPosition or play.
            QTimer::singleShot(0, player, [this] {
                if (!loaded && player->error() == QMediaPlayer::NoError)
                    activate();
            });
        } else if (status == QMediaPlayer::EndOfMedia)
            emit ended(serial);
    });
    if (data.isEmpty())
        player->setSource(url);
    else {
        auto device = new QBuffer(player);
        device->setData(data);
        device->open(QIODevice::ReadOnly);
        player->setSourceDevice(device, url);
    }
}

void Playback::activate() {
    if (serial != latest) {
        loaded = true;
        return;
    }
    loaded = false;
    const int pos = qMax(0, requested - offset);
    if (pos > 0 || player->position() != 0) {
        if (!player->isSeekable() && pos > 0) {
            emit failed(serial, "Этот поток не поддерживает перемотку");
            return;
        }
        player->setPosition(pos);
    }
    loaded = true;
    setPlaying(resume);
    emit ready(serial, offset + int(player->position()));
    emit state(serial, player->isPlaying());
}

void Playback::setPlaying(bool play) {
    resume = play;
    if (!loaded || (play && serial != latest))
        return;
    if (play)
        player->play();
    else
        player->pause();
}

void Playback::setVolume(float volume) {
    if (player)
        player->audioOutput()->setVolume(volume);
}
