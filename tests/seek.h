#pragma once
#include <QMouseEvent>
#include <QQuickItem>
#include <QQuickWindow>

static void clickSeekBar(QQuickWindow *window, QQuickItem *bar, double fraction) {
    const auto at = bar->mapToScene({fraction * bar->width(), bar->height() / 2});
    for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent event(type, at, at, window->mapToGlobal(at.toPoint()), Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &event);
    }
}

// Uses the test player's decoded buffers only, never the microphone or system output.
static void checkSeek(Engine &engine, bool local, QString root, QQuickWindow *window) {
    Map wav{{"id", -1}, {"title", "Test"}, {"path", root + "/test.wav"}, {"duration", 20000}};
    {
        QFile f(root + "/test.wav");
        f.open(QIODevice::WriteOnly);
        QDataStream out(&f);
        out.setByteOrder(QDataStream::LittleEndian);
        constexpr int bytes = 44100 * 20;
        out.writeRawData("RIFF", 4);
        out << quint32(bytes + 36);
        out.writeRawData("WAVEfmt ", 8);
        out << quint32(16) << quint16(1) << quint16(1) << quint32(22050) << quint32(44100) << quint16(2)
            << quint16(16);
        out.writeRawData("data", 4);
        out << quint32(bytes);
        f.write(QByteArray(bytes, 0));
        f.close();
    }
    auto count = std::make_shared<int>(0);
    QObject::connect(&engine, &Engine::decodedBuffer, &engine, [count] { ++*count; });
    auto other = wav;
    other["id"] = -2;
    engine.play({local ? wav : engine.likes.first().toMap(), other}, 0);
    auto bar = window->findChild<QQuickItem *>("seekBar");
    auto timer = new QTimer(&engine);
    QElapsedTimer clock;
    clock.start();
    QObject::connect(
        timer, &QTimer::timeout, &engine, [&engine, count, clock, bar, window, stage = 0, target = 0,
                                          ticks = 0, sent = 0, maxGap = 0LL]() mutable {
            maxGap = qMax(maxGap, clock.restart());
            ++ticks;
            if (ticks % 20 == 0)
                qInfo() << "probe" << stage << engine.position << *count << engine.loading << engine.playing;
            if (ticks >= 900) {
                QCoreApplication::exit(28);
                return;
            }
            if (stage == 5) {
                // Click back and forth while a previous HLS fragment is still loading.
                static constexpr int percent[] = {82, 8, 60, 92, 48, 16, 79, 32};
                if (!bar || !bar->isEnabled() || bar->width() < 1) {
                    QCoreApplication::exit(35);
                    return;
                }
                const double fraction = percent[sent++] / 100.;
                target = qRound(engine.duration * fraction);
                clickSeekBar(window, bar, fraction);
                if (qAbs(engine.position - target) > 500) {
                    qWarning() << "probe click ignored" << engine.position << target;
                    QCoreApplication::exit(36);
                    return;
                }
                if (sent == 8) {
                    engine.toggle();
                    ++stage;
                }
                return;
            }
            if (stage == 8) {
                if (++sent == 5) {
                    engine.step(1);
                    *count = 0;
                    target = 0;
                    ++stage;
                }
                return;
            }
            if (stage == 2 || stage == 6) {
                if (engine.loading || engine.playing || qAbs(engine.position - target) >= 500)
                    return;
                engine.toggle();
                *count = 0;
                ++stage;
                return;
            }
            if (engine.loading || !engine.playing || engine.position < target + 550 || *count < 5)
                return;
            if (stage == 0)
                target = int(engine.duration * 0.667);
            else if (stage == 1) {
                engine.toggle();
                target = int(engine.duration * 0.24);
            } else if (stage == 3)
                target = int(engine.duration * 0.49);
            else if (stage == 4) {
                ++stage;
                return;
            } else if (stage == 7) {
                if (engine.position > target + 2500) {
                    QCoreApplication::exit(37);
                    return;
                }
                // Change tracks with a network seek in flight. Late events must be discarded.
                sent = 0;
                ++stage;
                engine.seek(engine.duration * 3 / 4);
                return;
            } else if (stage == 9) {
                qInfo() << "probe max event loop gap (ms)" << maxGap;
                if (maxGap > 800 || engine.position > 2500 || engine.index != 1 ||
                    str(engine.current) != "-2") {
                    QCoreApplication::exit(29);
                    return;
                }
                qInfo() << "probe OK";
                QCoreApplication::exit(0);
                return;
            } else
                return;
            ++stage;
            *count = 0;
            qInfo() << "probe seek" << target;
            engine.seek(target);
        });
    timer->start(50);
}
