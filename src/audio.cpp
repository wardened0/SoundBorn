#include "playback.h"
#include "engine.h"
#include "ranking.h"
#include <QMediaDevices>
#include <QAudioBuffer>
#include <QAudioBufferOutput>
#include <QtConcurrent>
#include <QtEndian>
#include <cmath>
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <wrl/client.h>
#include <ksmedia.h>
using Microsoft::WRL::ComPtr;

struct Capture {
    QByteArray pcm;
    int rate = 0;
    QString error;
};
static Capture loopback(std::shared_ptr<std::atomic_bool> stop, QString endpoint,
                        std::shared_ptr<std::atomic_int> level) {
    if (*stop)
        return {};
    auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    auto cleanup = qScopeGuard([hr] {
        if (SUCCEEDED(hr))
            CoUninitialize();
    });
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<IMMDevice> device;
    ComPtr<IAudioClient> audio;
    ComPtr<IAudioCaptureClient> input;
    WAVEFORMATEX *fmt = nullptr;
    auto freeFormat = qScopeGuard([&] { CoTaskMemFree(fmt); });
    Capture result;
    result.error = "Устройство вывода недоступно";
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))) ||
        FAILED(devices->GetDevice(reinterpret_cast<LPCWSTR>(endpoint.utf16()), &device)) ||
        FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                reinterpret_cast<void **>(audio.GetAddressOf()))) ||
        FAILED(audio->GetMixFormat(&fmt)))
        return result;
    bool floating = fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
    if (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
        floating =
            reinterpret_cast<WAVEFORMATEXTENSIBLE *>(fmt)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    if ((floating && fmt->wBitsPerSample != 32) || (!floating && fmt->wBitsPerSample != 16)) {
        result.error = "Неподдерживаемый формат вывода";
        return result;
    }
    if (FAILED(audio->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 10000000, 0, fmt,
                                 nullptr)) ||
        FAILED(audio->GetService(IID_PPV_ARGS(&input))) || *stop || FAILED(audio->Start()))
        return result;
    auto end = qScopeGuard([&] { audio->Stop(); });
    result.rate = fmt->nSamplesPerSec;
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 10000 && !*stop) {
        UINT32 n = 0;
        if (FAILED(input->GetNextPacketSize(&n)))
            return result;
        if (!n) {
            QThread::msleep(8);
            continue;
        }
        BYTE *data = nullptr;
        DWORD flags = 0;
        if (FAILED(input->GetBuffer(&data, &n, &flags, nullptr, nullptr)))
            return result;
        int peak = 0;
        for (unsigned i = 0; i < n; i++) {
            double sum = 0;
            if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT))
                for (int j = 0; j < fmt->nChannels; j++) {
                    auto k = i * fmt->nChannels + j;
                    sum += floating ? reinterpret_cast<float *>(data)[k]
                                    : reinterpret_cast<short *>(data)[k] / 32768.;
                }
            short value = short(qBound(-1., sum / fmt->nChannels, 1.) * 32767);
            peak = qMax(peak, std::abs(int(value)));
            result.pcm.append(reinterpret_cast<char *>(&value), 2);
        }
        input->ReleaseBuffer(n);
        level->store(qMax(level->load(), peak));
    }
    result.error = result.pcm.isEmpty() ? "Нет сигнала на выбранном выходе" : "";
    return result;
}

static QByteArray microphonePcm(const QByteArray &recording, const QAudioFormat &format) {
    // Keep complete frames only. The GUI timer may fire after the ten-second mark.
    const auto frames = qMin(recording.size() / format.bytesPerFrame(), qsizetype(format.sampleRate()) * 10);
    if (format.sampleFormat() == QAudioFormat::Int16)
        return recording.left(frames * format.bytesPerFrame());
    const auto samples = frames * format.channelCount();
    QByteArray pcm(samples * 2, Qt::Uninitialized);
    for (qsizetype i = 0; i < samples; ++i) {
        const auto value = format.normalizedSampleValue(recording.constData() + i * format.bytesPerSample());
        qToLittleEndian<qint16>(qint16(qBound(-1.f, value, 1.f) * 32767), pcm.data() + i * 2);
    }
    return pcm;
}

static int pcmPeak(QByteArrayView pcm) {
    int peak = 0;
    for (qsizetype i = 0; i + 1 < pcm.size(); i += 2)
        peak = qMax(peak, qAbs(int(qFromLittleEndian<qint16>(pcm.data() + i))));
    return peak;
}
void Engine::setupCapture() {
    auto devices = new QMediaDevices(this);
    auto options = [](const QList<QAudioDevice> &list) {
        List result;
        for (const auto &device : list) {
            Map item{{"name", device.description()}, {"id", QString::fromLatin1(device.id().toBase64())}};
            if (device.isDefault())
                result.prepend(item);
            else
                result.append(item);
        }
        return result;
    };
    auto updateInputs = [this, options] { SET(microphones, options(QMediaDevices::audioInputs())); };
    auto updateOutputs = [this, options] { SET(outputs, options(QMediaDevices::audioOutputs())); };
    connect(devices, &QMediaDevices::audioInputsChanged, this, updateInputs);
    connect(devices, &QMediaDevices::audioOutputsChanged, this, updateOutputs);
    updateInputs();
    updateOutputs();
    connect(&meter, &QTimer::timeout, this, [this] {
        SET(signalLevel, std::sqrt(capturePeak->exchange(0) / 32768.));
    });
}
void Engine::cancel() {
    ++recToken;
    meter.stop();
    SET(signalLevel, 0.);
    SET(captureDevice, QString());
    fragmentUrl.clear();
    firstFailure.clear();
    timeout.stop();
    if (stopCapture)
        *stopCapture = true;
    if (helper) {
        helper->disconnect(this);
        helper->kill();
        helper->deleteLater();
        helper = nullptr;
    }
    if (mic) {
        mic->stop();
        mic->deleteLater();
        mic = nullptr;
    }
    if (fragmentPlayer) {
        fragmentPlayer->disconnect(this);
        fragmentPlayer->stop();
        fragmentPlayer->deleteLater();
        fragmentPlayer = nullptr;
    }
    if (decoder) {
        decoder->disconnect(this);
        decoder->stop();
        decoder->deleteLater();
        decoder = nullptr;
    }
    recording.clear();
    SET(busy, false);
    SET(status, QString("Выберите источник звука"));
}
void Engine::finish(QString text) {
    cancel();
    SET(status, text);
}
void Engine::retryFragment(int seconds) {
    if (busy || !canRetry || seconds < 0 || seconds > 86400)
        return;
    startRecognition(lastMode, lastInput, seconds, retryTrack);
}

void Engine::recognize(QString mode, QString input, int seconds) {
    auto snapshot = current;
    if (!snapshot.isEmpty() && duration > 0)
        snapshot["duration"] = duration;
    startRecognition(mode, input, seconds, snapshot);
}
void Engine::startRecognition(QString mode, QString input, int seconds, const Map &snapshot) {
    if (busy)
        return;
    cancel();
    fragmentMs = seconds >= 0 ? qMin(seconds, 86400) * 1000 :
                 mode == "current" ? qMax(0, qMin(position, duration - 10000)) : 0;
    lastMode = mode;
    lastInput = input;
    retryTrack = mode == "current" ? snapshot : Map{};
    fragmentLength = retryTrack.value("duration").toLongLong();
    SET(canRetry, mode == "file" || mode == "url" || !retryTrack.isEmpty());
    const QUrl source(input);
    SET(retrySource, mode == "current" ? str(retryTrack, "artist") + " — " + str(retryTrack, "title")
                  : mode == "file" ? source.fileName() : mode == "url" ? source.host() + source.path() : QString());
    int token = recToken;
    SET(busy, true);
    SET(match, Map{});
    SET(found, List{});
    SET(status, QString("Подготовка звука…"));
    timeout.start(45000);
    auto resolved = [this, token](QUrl url, QString error) {
        if (recToken != token)
            return;
        if (!error.isEmpty())
            finish(error);
        else
            decode(url);
    };
    if (mode == "current") {
        if (retryTrack.isEmpty()) {
            finish("Сначала включите трек");
            return;
        }
        stream(retryTrack, resolved);
    } else if (mode == "file") {
        QUrl u(input);
        if (!u.isLocalFile()) {
            finish("Выберите аудиофайл");
            return;
        }
        decode(u);
    } else if (mode == "url") {
        QUrl u(input.trimmed());
        if (!u.isValid() || u.host().isEmpty() || (u.scheme() != "https" && u.scheme() != "http")) {
            finish("Вставьте ссылку на видео или аудио");
            return;
        }
        if (u.host() == "soundcloud.com" || u.host().endsWith(".soundcloud.com") || u.host() == "snd.sc") {
            request("/resolve", {{"url", QUrl::toPercentEncoding(u.toString())}},
                    [this, token, resolved](Map t, QString err) {
                        if (token != recToken)
                            return;
                        if (t.contains("track"))
                            t = t.value("track").toMap();
                        if (!err.isEmpty())
                            finish(err);
                        else if (str(t).isEmpty() || str(t, "kind") != "track")
                            finish("Не удалось найти трек по ссылке");
                        else {
                            fragmentLength = t.value("duration").toLongLong();
                            stream(t, resolved);
                        }
                    });
        } else if (QString("mp3 mp4 mov m4a aac wav ogg oga flac opus mkv webm m3u8 m4v")
                       .split(' ')
                       .contains(QFileInfo(u.path()).suffix().toLower()))
            decode(u);
        else
            runHelper("resolve", u.toEncoded());
    } else if (mode == "desktop" || mode == "mic") {
        const bool desktop = mode == "desktop";
        const auto devices = desktop ? QMediaDevices::audioOutputs() : QMediaDevices::audioInputs();
        const auto selected = QByteArray::fromBase64(input.toLatin1());
        QAudioDevice device;
        for (const auto &candidate : devices)
            if (input.isEmpty() ? candidate.isDefault() : candidate.id() == selected) {
                device = candidate;
                break;
            }
        if (device.isNull()) {
            finish(desktop ? "Выход Windows недоступен" : "Микрофон не найден");
            return;
        }
        SET(captureDevice, device.description());
        capturePeak = std::make_shared<std::atomic_int>(0);
        meter.start(80);
        if (desktop) {
            SET(status, QString("Слушаем системный звук · 10 секунд"));
            auto watcher = new QFutureWatcher<Capture>(this);
            connect(watcher, &QFutureWatcher<Capture>::finished, this, [this, watcher, token] {
                auto r = watcher->result();
                watcher->deleteLater();
                if (token != recToken)
                    return;
                if (!r.error.isEmpty())
                    finish(r.error);
                else
                    identify(r.pcm, r.rate);
            });
            stopCapture = std::make_shared<std::atomic_bool>(false);
            watcher->setFuture(QtConcurrent::run(loopback, stopCapture, QString::fromUtf8(device.id()), capturePeak));
            return;
        }
        auto format = device.preferredFormat();
        format.setSampleFormat(QAudioFormat::Int16);
        if (!device.isFormatSupported(format))
            format = device.preferredFormat();
        if (!format.isValid() || !format.bytesPerFrame() || !device.isFormatSupported(format)) {
            finish("Неподдерживаемый формат микрофона");
            return;
        }
        mic = new QAudioSource(device, format, this);
        auto source = mic->start();
        if (!source || mic->error() != QtAudio::NoError || mic->state() == QtAudio::StoppedState) {
            finish("Нет доступа к микрофону");
            return;
        }
        connect(source, &QIODevice::readyRead, this, [this, source, token, format] {
            if (token != recToken || !mic)
                return;
            const auto chunk = source->readAll();
            recording += chunk;
            capturePeak->store(qMax(capturePeak->load(), pcmPeak(microphonePcm(chunk, format))));
        });
        connect(mic, &QAudioSource::stateChanged, this, [this, token](QtAudio::State state) {
            if (token == recToken && mic && state == QtAudio::StoppedState)
                finish("Запись прервана. Проверьте подключение микрофона.");
        }, Qt::QueuedConnection);
        SET(status, QString("Слушаем микрофон · 10 секунд"));
        QTimer::singleShot(10000, Qt::PreciseTimer, this, [this, token, format] {
            if (token != recToken || !mic)
                return;
            if (mic->state() == QtAudio::StoppedState || mic->error() != QtAudio::NoError) {
                finish("Запись прервана. Проверьте подключение микрофона.");
                return;
            }
            mic->stop();
            mic->deleteLater();
            mic = nullptr;
            auto pcm = microphonePcm(recording, format);
            recording.clear();
            identify(pcm, format.sampleRate(), format.channelCount());
        });
    } else
        finish("Неизвестный источник");
}
void Engine::tryAnother(QString reason) {
    if (!fragmentUrl.isEmpty() && firstFailure.isEmpty()) {
        int next = fragmentMs + 10000;
        if (fragmentLength && next + 1000 > fragmentLength)
            next = fragmentMs > 0 && fragmentLength >= 1000 ? qMax(0, fragmentMs - 10000) : -1;
        if (next >= 0) {
            firstFailure = reason;
            fragmentMs = next;
            decode(fragmentUrl);
            return;
        }
    }
    finish(reason);
}
void Engine::decode(QUrl url, bool checked) {
    fragmentUrl = url;
    if (fragmentMs > 0) {
        SET(status, QString("Читаем 10 секунд с отметки %1 с…").arg(fragmentMs / 1000));
        timeout.start(45000);
        const int token = recToken;
        QByteArray clipped;
        int offset = 0;
        if (url.scheme()=="https" && url.path().endsWith(".m3u8")) {
            if (const auto cached = manifests.object(url))
                clipped = fromFragment(*cached, fragmentMs, offset);
            else if (!checked) {
                network(url, [this, url, token](QByteArray bytes, int statusCode) {
                    if (recToken != token || !busy) return;
                    if (statusCode == 200 && canSlicePlaylist(bytes))
                        manifests.insert(url, new QByteArray(bytes));
                    decode(url, true);
                });
                return;
            }
        }
        const bool sliced = !clipped.isEmpty();
        // Trim within the segment in decoded mono PCM. Seeking again can stall Qt's HLS demuxer.
        int skip = sliced ? int(qint64(qMax(0, fragmentMs-offset))*44100/1000) : 0;
        auto player = new QMediaPlayer(this);
        fragmentPlayer = player;
        QAudioFormat format;
        format.setSampleRate(44100);
        format.setChannelCount(1);
        format.setSampleFormat(QAudioFormat::Int16);
        auto tap = new QAudioBufferOutput(format, player);
        player->setAudioBufferOutput(tap);
        auto data = std::make_shared<QByteArray>();
        auto done = [this, token, player, data] {
            if (recToken != token || fragmentPlayer != player)
                return;
            fragmentPlayer = nullptr;
            player->disconnect(this);
            player->deleteLater();
            identify(*data);
        };
        connect(tap, &QAudioBufferOutput::audioBufferReceived, this,
                [this, player, token, data, done, skip](const QAudioBuffer &b) mutable {
            if (recToken != token || fragmentPlayer != player || !b.isValid())
                return;
            int trim = qMin(skip, int(b.frameCount()));
            skip -= trim;
            const auto frames = qMin(441000 - int(data->size()/2), int(b.frameCount()) - trim);
            data->append(b.constData<char>() + trim * 2, frames * 2);
            if (data->size()/2 >= 441000)
                done();
        });
        connect(player, &QMediaPlayer::mediaStatusChanged, this, [this, player, token, done, sliced](auto state) {
            if (token != recToken || fragmentPlayer != player)
                return;
            if (state == QMediaPlayer::EndOfMedia)
                done();
            else if (state == QMediaPlayer::LoadedMedia) {
                if (sliced) { player->play(); return; }
                if (player->duration() > 0)
                    fragmentLength = player->duration();
                if (!player->isSeekable() || (player->duration() && fragmentMs >= player->duration())) {
                    finish(firstFailure.isEmpty() ? QString("Отметка недоступна. Выберите более раннее время.") : firstFailure);
                    return;
                }
                player->setPosition(fragmentMs);
                player->play();
            }
        });
        connect(player, &QMediaPlayer::errorOccurred, this, [this, token, player](auto error, QString) {
            if (recToken == token && fragmentPlayer == player)
                finish(error == QMediaPlayer::NetworkError || (!fragmentUrl.isLocalFile() && error == QMediaPlayer::ResourceError)
                       ? "Ошибка сети при чтении фрагмента" : "Не удалось прочитать фрагмент");
        });
        if (sliced) {
            auto device = new QBuffer(player);
            device->setData(clipped);
            device->open(QIODevice::ReadOnly);
            player->setSourceDevice(device, url);
        } else player->setSource(url);
        return;
    }
    SET(status, QString("Читаем первые 10 секунд…"));
    timeout.start(32000);
    decoder = new QAudioDecoder(this);
    auto data = std::make_shared<QByteArray>();
    QAudioFormat f;
    f.setSampleFormat(QAudioFormat::Int16);
    f.setChannelCount(1);
    f.setSampleRate(44100);
    // Queued signals can still arrive after cancel() disconnects the old decoder.
    const auto active = [this, token = recToken] { return token == recToken && decoder; };
    auto done = [this, data, active] {
        if (!active())
            return;
        if (data->size() / 2 < 441000)
            fragmentLength = data->size() / 2 * 1000 / 44100;
        else if (decoder->duration() > 0)
            fragmentLength = decoder->duration();
        decoder->disconnect(this);
        decoder->stop();
        decoder->deleteLater();
        decoder = nullptr;
        identify(*data);
    };
    connect(decoder, &QAudioDecoder::bufferReady, this, [this, data, done, active] {
        if (!active())
            return;
        auto b = decoder->read();
        if (b.isValid())
            data->append(b.constData<char>(), 2 * qMin(441000 - int(data->size()/2), int(b.frameCount())));
        if (data->size()/2 >= 441000)
            done();
    });
    connect(decoder, &QAudioDecoder::finished, this, done);
    connect(decoder, qOverload<QAudioDecoder::Error>(&QAudioDecoder::error), this, [this, active](auto error) {
        if (active() && error != QAudioDecoder::NoError)
            finish(!fragmentUrl.isLocalFile() && error == QAudioDecoder::ResourceError
                   ? "Ошибка сети при чтении аудио" : "Не удалось прочитать аудио");
    });
    decoder->setAudioFormat(f);
    if (active())
        decoder->setSource(url);
    if (active())
        decoder->start();
}
void Engine::identify(QByteArray pcm, int rate, int channels) {
    meter.stop();
    SET(signalLevel, 0.);
    const auto frames = channels > 0 ? pcm.size() / (qsizetype(2) * channels) : 0;
    if (rate <= 0 || frames < rate) {
        tryAnother(firstFailure.isEmpty() ? QString("Слишком короткий фрагмент") : firstFailure);
        return;
    }
    pcm.truncate(qMin(frames, qsizetype(rate) * 10) * channels * 2);
    const int peak = pcmPeak(pcm);
    if (peak < 60) {
        tryAnother("Слишком тихо. Нет сигнала в записи.");
        return;
    }
    if (peak < 8192) {
        const double gain = qMin(12., 16384. / peak);
        for (qsizetype i = 0; i + 1 < pcm.size(); i += 2) {
            const auto v = qFromLittleEndian<qint16>(pcm.constData() + i);
            qToLittleEndian<qint16>(qRound(v * gain), pcm.data() + i);
        }
    }
    QByteArray wav;
    QDataStream out(&wav, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    out.writeRawData("RIFF", 4);
    out << quint32(pcm.size() + 36);
    out.writeRawData("WAVEfmt ", 8);
    out << quint32(16) << quint16(1) << quint16(channels) << quint32(rate) << quint32(rate * channels * 2)
        << quint16(channels * 2) << quint16(16);
    out.writeRawData("data", 4);
    out << quint32(pcm.size());
    wav += pcm;
    runHelper("identify", wav);
}
bool verifyRecognizer() {
    QFile manifest(":/assets/recognizer.sha256");
    if (!manifest.open(QIODevice::ReadOnly))
        return false;
    QString root = QCoreApplication::applicationDirPath() + "/Recognizer/";
    QSet<QString> verified;
    while (!manifest.atEnd()) {
        auto line = manifest.readLine().trimmed();
        auto path = QString::fromUtf8(line.mid(66));
        QFile f(root + path);
        QCryptographicHash sha(QCryptographicHash::Sha256);
        if (!f.open(QIODevice::ReadOnly) || !sha.addData(&f) || sha.result().toHex() != line.left(64))
            return false;
        verified.insert(path);
    }
    QDirIterator it(root, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext())
        if (!verified.contains(QDir(root).relativeFilePath(it.next())))
            return false;
    return verified.contains("Recognizer.exe");
}

void Engine::importPlaylist(QString link) {
    if (playlistImporting)
        return;
    const QUrl url(link.trimmed(), QUrl::StrictMode);
    const QStringList soundCloud{"soundcloud.com", "www.soundcloud.com", "m.soundcloud.com",
                                 "on.soundcloud.com", "snd.sc"};
    const QStringList hosts{"youtube.com", "www.youtube.com", "music.youtube.com", "m.youtube.com",
                            "youtu.be", "deezer.com", "www.deezer.com", "open.spotify.com",
                            "music.yandex.ru", "music.yandex.com", "music.yandex.kz", "music.yandex.by"};
    const bool native = soundCloud.contains(url.host());
    if (url.scheme() != "https" || !url.userInfo().isEmpty() || url.port(443) != 443 ||
        (!native && !hosts.contains(url.host()))) {
        SET(playlistImportError, QString("Вставьте публичную ссылку HTTPS на плейлист поддерживаемого сервиса"));
        return;
    }
    SET(playlistImportError, QString());
    SET(playlistImporting, true);
    if (native) {
        request("/resolve", {{"url", QUrl::toPercentEncoding(url.toString(QUrl::RemoveQuery | QUrl::RemoveFragment))}},
                [this](Map data, QString error) {
                    if (error.isEmpty() && str(data, "kind") == "playlist" && str(data, "sharing") != "private") {
                        importSoundCloudTracks(data, {}, 0);
                        return;
                    }
                    SET(playlistImportError, error.isEmpty() ? QString("Нужна ссылка на публичный плейлист SoundCloud") : error);
                    SET(playlistImporting, false);
                });
        return;
    }
    auto watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, url] {
        const bool valid = watcher->result();
        watcher->deleteLater();
        if (!valid) {
            SET(playlistImportError, QString("Помощник не прошёл проверку целостности"));
            SET(playlistImporting, false);
            return;
        }
        auto process = new QProcess(this);
        const auto folder = QCoreApplication::applicationDirPath() + "/Recognizer";
        process->setWorkingDirectory(folder);
        process->setCreateProcessArgumentsModifier(
            [](QProcess::CreateProcessArguments *args) { args->flags |= CREATE_NO_WINDOW; });
        connect(process, &QProcess::started, this, [process, url] {
            process->write(url.toEncoded());
            process->closeWriteChannel();
        });
        connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart)
                return;
            SET(playlistImportError, QString("Не удалось запустить помощник"));
            SET(playlistImporting, false);
            process->deleteLater();
        });
        QTimer::singleShot(90000, process, [process] {
            if (process->state() != QProcess::NotRunning)
                process->kill();
        });
        connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus exit) {
            const auto response = QJsonDocument::fromJson(process->readAllStandardOutput()).object().toVariantMap();
            process->deleteLater();
            const auto provider = str(response, "provider");
            const QHash<QString, QStringList> formats{
                {"YouTube", {"youtube:", "https://www.youtube.com/watch?v=", "^[a-zA-Z0-9_-]{11}$"}},
                {"Deezer", {"deezer:", "https://www.deezer.com/track/", "^[0-9]{1,20}$"}},
                {"Spotify", {"spotify:", "https://open.spotify.com/track/", "^[a-zA-Z0-9]{22}$"}},
                {"Yandex Music", {"yandex:", "https://music.yandex.ru/track/", "^[0-9]{1,20}$"}}};
            List rows;
            QSet<QString> ids;
            const auto format = formats.value(provider);
            if (!code && exit == QProcess::NormalExit && !format.isEmpty()) {
                const QRegularExpression idPattern(format[2]);
                for (const auto &item : response.value("tracks").toList().mid(0, 1000)) {
                    const auto track = item.toMap();
                    const auto id = str(track);
                    if (!idPattern.match(id).hasMatch() || ids.contains(id) || str(track, "title").trimmed().isEmpty())
                        continue;
                    ids.insert(id);
                    const auto artist = str(track, "artist").trimmed();
                    const int ms = track.value("duration_ms").toInt();
                    rows << Map{{"id", format[0] + id}, {"title", str(track, "title")},
                                {"artist", str(track, "artist")}, {"artwork", str(track, "artwork")},
                                {"duration", ms > 0 ? qMin(ms, 86400000) : qBound(0, track.value("duration").toInt(), 86400) * 1000},
                                {"permalink", format[1] + id}, {"provider", provider},
                                {"match_on_play", !artist.isEmpty()}, {"unsupported", artist.isEmpty()}};
                }
            }
            if (rows.isEmpty()) {
                SET(playlistImportError, str(response, "error") == "region"
                    ? QString("Источник ограничил доступ в текущем регионе (451)")
                    : str(response, "error") == "network" || exit == QProcess::CrashExit
                    ? QString("Не удалось получить плейлист. Проверьте соединение и повторите.")
                    : QString("Плейлист пуст или недоступен. Проверьте публичную ссылку."));
                SET(playlistImporting, false);
                return;
            }
            saveImportedPlaylist(response, rows);
        });
        process->start(folder + "/Recognizer.exe", {"playlist"});
    });
    watcher->setFuture(QtConcurrent::run(verifyRecognizer));
}

void Engine::saveImportedPlaylist(Map response, List rows) {
    if (rows.isEmpty()) {
        SET(playlistImportError, QString("В плейлисте нет доступных треков"));
        SET(playlistImporting, false);
        return;
    }
    auto name = str(response, "title").trimmed().left(160);
    if (name.isEmpty())
        name = str(response, "provider");
    const int row = int(playlists.size());
    playlists.append(Map{{"id", QUuid::createUuid().toString(QUuid::Id128)}, {"name", name}, {"tracks", rows}});
    emit playlistsChanged();
    change("playlists");
    SET(playlistImporting, false);
    emit playlistImported(row);
    emit notice(response.value("public_excerpt").toBool()
                    ? QString("Импортировано из публичной версии Spotify: %1").arg(rows.size())
                    : response.value("limited").toBool() ? QString("Импортированы доступные треки из первых 1000")
                                                          : QString("Импортировано треков: %1").arg(rows.size()));
}

void Engine::runHelper(QString mode, QByteArray payload) {
    const int token = recToken;
    timeout.start(32000);
    auto watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, token, watcher, mode, payload] {
        watcher->deleteLater();
        if (token != recToken)
            return;
        if (!watcher->result()) {
            finish("Файлы распознавания изменены. Переустановите SoundBorn.");
            return;
        }
        launchHelper(mode, payload);
    });
    watcher->setFuture(QtConcurrent::run(verifyRecognizer));
}
void Engine::launchHelper(QString mode, QByteArray payload) {
    timeout.start(55000);
    SET(status, QString(mode == "resolve" ? "Получаем звук из видео…" : "Ищем совпадение в Shazam…"));
    auto p = new QProcess(this);
    helper = p;
    p->setWorkingDirectory(QCoreApplication::applicationDirPath() + "/Recognizer");
    p->setCreateProcessArgumentsModifier(
        [](QProcess::CreateProcessArguments *args) { args->flags |= CREATE_NO_WINDOW; });
    const auto active = [this, p, token = recToken] { return token == recToken && helper == p; };
    connect(p, &QProcess::errorOccurred, this, [this, active](auto) {
        if (active())
            finish("Помощник распознавания недоступен. Проверьте папку Recognizer.");
    });
    connect(p, &QProcess::finished, this, [this, p, mode, active](int code, QProcess::ExitStatus exit) {
        if (!active())
            return;
        auto result = QJsonDocument::fromJson(p->readAllStandardOutput().trimmed().split('\n').last());
        helper = nullptr;
        p->deleteLater();
        if (code || exit != QProcess::NormalExit || !result.isObject() || result.object().contains("error")) {
            const auto error = result.object().value("error").toString();
            finish(error == "network" ? "Ошибка сети. Проверьте подключение" :
                   error == "source" ? "Не удалось получить звук по ссылке" : "Сбой помощника распознавания");
            return;
        }
        Map data = result.toVariant().toMap();
        if (mode == "resolve") {
            const QUrl streamUrl(str(data, "stream"), QUrl::StrictMode);
            if (!streamUrl.isValid() || streamUrl.host().isEmpty() || !streamUrl.userInfo().isEmpty() ||
                (streamUrl.scheme() != "https" && streamUrl.scheme() != "http"))
                finish("Недопустимый адрес аудиопотока");
            else {
                fragmentLength = qint64(data.value("duration").toDouble() * 1000);
                decode(streamUrl);
            }
            return;
        }
        if (data.isEmpty()) {
            tryAnother("Совпадений нет. Попробуйте другой фрагмент.");
            return;
        }
        finish("Результат Shazam");
        SET(match, data);
        int token = recToken;
        auto query = str(data, "title") + " " + str(data, "artist");
        request("/search/tracks", {{"q", QUrl::toPercentEncoding(query)}, {"limit", "20"}},
                [this, token](Map raw, QString error) {
                    if (token != recToken)
                        return;
                    SET(found, Music::variants(match, tracks(raw)));
                    if (!error.isEmpty())
                        SET(status, QString("Shazam определил трек. Ошибка сети SoundCloud"));
                });
    });
#ifdef SOUNDBORN_TESTS
    if (property("testHelper").isValid())
        p->start(QCoreApplication::applicationFilePath(), {"--stub-helper", property("testHelper").toString()});
    else
#endif
        p->start(QCoreApplication::applicationDirPath() + "/Recognizer/Recognizer.exe", {mode});
    if (active())
        p->write(payload);
    if (active())
        p->closeWriteChannel();
}
