#include "playback.h"
#include "engine.h"
#include <QMediaDevices>
#include <QAudioBuffer>
#include <QAudioBufferOutput>
#include <QtConcurrent>
#include <QtEndian>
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
static Capture loopback(std::shared_ptr<std::atomic_bool> stop) {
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
        FAILED(devices->GetDefaultAudioEndpoint(eRender, eMultimedia, &device)) ||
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
    int peak = 0;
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
    }
    result.error = peak < 60 ? "Слишком тихо. Включите музыку и попробуйте ещё раз." : "";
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

void Engine::cancel() {
    ++recToken;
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
    buffer.close();
    buffer.setData({});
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
    retrying = true;
    fragmentMs = seconds * 1000;
    recognize(lastMode, lastInput);
    retrying = false;
}

void Engine::recognize(QString mode, QString input) {
    if (busy)
        return;
    cancel();
    if (!retrying)
        fragmentMs = mode == "current" ? qMax(0, qMin(position, duration - 10000)) : 0;
    lastMode = mode;
    lastInput = input;
    SET(canRetry, mode == "file" || mode == "url");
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
        if (current.isEmpty()) {
            finish("Сначала включите трек");
            return;
        }
        stream(current, resolved);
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
                        if (!err.isEmpty() || str(t).isEmpty() || str(t, "kind") != "track")
                            finish("Не удалось найти трек по ссылке");
                        else
                            stream(t, resolved);
                    });
        } else if (QString("mp3 mp4 mov m4a aac wav ogg oga flac opus mkv webm m3u8 m4v")
                       .split(' ')
                       .contains(QFileInfo(u.path()).suffix().toLower()))
            decode(u);
        else
            runHelper("resolve", u.toEncoded());
    } else if (mode == "desktop") {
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
        watcher->setFuture(QtConcurrent::run(loopback, stopCapture));
    } else if (mode == "mic") {
        auto device = QMediaDevices::defaultAudioInput();
        if (device.isNull()) {
            finish("Микрофон не найден");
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
        buffer.open(QIODevice::WriteOnly);
        mic->start(&buffer);
        if (mic->error() != QtAudio::NoError || mic->state() == QtAudio::StoppedState) {
            finish("Нет доступа к микрофону");
            return;
        }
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
            buffer.close();
            auto pcm = microphonePcm(buffer.data(), format);
            buffer.setData({});
            identify(pcm, format.sampleRate(), format.channelCount());
        });
    } else
        finish("Неизвестный источник");
}
void Engine::decode(QUrl url, bool checked) {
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
        int skip = sliced ? int(qint64(qMax(0, fragmentMs-offset))*44100/1000)*2 : 0;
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
            int trim = qMin(skip, int(b.byteCount()));
            skip -= trim;
            data->append(b.constData<char>()+trim, qMin(882000 - int(data->size()), int(b.byteCount())-trim));
            if (data->size() >= 882000)
                done();
        });
        connect(player, &QMediaPlayer::mediaStatusChanged, this, [this, player, token, done, sliced](auto state) {
            if (token != recToken || fragmentPlayer != player)
                return;
            if (state == QMediaPlayer::EndOfMedia)
                done();
            else if (state == QMediaPlayer::LoadedMedia) {
                if (sliced) { player->play(); return; }
                if (!player->isSeekable() || (player->duration() && fragmentMs >= player->duration())) {
                    finish("Отметка недоступна. Выберите более раннее время или системный звук.");
                    return;
                }
                player->setPosition(fragmentMs);
                player->play();
            }
        });
        connect(player, &QMediaPlayer::errorOccurred, this, [this, token, player](auto, QString) {
            if (recToken == token && fragmentPlayer == player)
                finish("Не удалось прочитать фрагмент. Попробуйте системный звук.");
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
            data->append(b.constData<char>(), qMin(882000 - int(data->size()), int(b.byteCount())));
        if (data->size() >= 882000)
            done();
    });
    connect(decoder, &QAudioDecoder::finished, this, done);
    connect(decoder, qOverload<QAudioDecoder::Error>(&QAudioDecoder::error), this, [this, active](auto error) {
        if (active() && error != QAudioDecoder::NoError)
            finish("Не удалось прочитать аудио. Попробуйте «Системный звук».");
    });
    decoder->setAudioFormat(f);
    if (active())
        decoder->setSource(url);
    if (active())
        decoder->start();
}
void Engine::identify(QByteArray pcm, int rate, int channels) {
    if (rate <= 0 || channels <= 0 || pcm.size() < rate * channels) {
        finish("Слишком короткий фрагмент");
        return;
    }
    pcm.truncate(qMin(pcm.size(), qsizetype(rate) * channels * 20));
    int peak = 0;
    for (qsizetype i = 0; i + 1 < pcm.size(); i += 2)
        peak = qMax(peak, qAbs(int(qFromLittleEndian<qint16>(pcm.constData() + i))));
    if (peak < 60) {
        finish("Слишком тихо. Выберите другой фрагмент.");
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
static bool verifyRecognizer() {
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
    connect(p, &QProcess::finished, this, [this, p, mode, active](int, QProcess::ExitStatus) {
        if (!active())
            return;
        auto result = QJsonDocument::fromJson(p->readAllStandardOutput().trimmed().split('\n').last());
        helper = nullptr;
        p->deleteLater();
        if (!result.isObject() || result.object().contains("error")) {
            finish(mode == "identify" ? "Сервис недоступен. Повторите позже." : "Не удалось получить звук по ссылке.");
            return;
        }
        Map data = result.toVariant().toMap();
        if (mode == "resolve") {
            const QUrl streamUrl(str(data, "stream"), QUrl::StrictMode);
            if (!streamUrl.isValid() || streamUrl.host().isEmpty() || !streamUrl.userInfo().isEmpty() ||
                (streamUrl.scheme() != "https" && streamUrl.scheme() != "http"))
                finish("Недопустимый адрес аудиопотока");
            else
                decode(streamUrl);
            return;
        }
        if (data.isEmpty()) {
            finish("Совпадений нет. Попробуйте другой фрагмент.");
            return;
        }
        finish("Похоже, это ваш трек");
        SET(match, data);
        int token = recToken;
        auto query = str(data, "title") + " " + str(data, "artist");
        request("/search/tracks", {{"q", QUrl::toPercentEncoding(query)}, {"limit", "20"}},
                [this, token](Map raw, QString) {
                    if (token == recToken)
                        SET(found, tracks(raw));
                });
    });
    p->start(QCoreApplication::applicationDirPath() + "/Recognizer/Recognizer.exe", {mode});
    if (active())
        p->write(payload);
    if (active())
        p->closeWriteChannel();
}
