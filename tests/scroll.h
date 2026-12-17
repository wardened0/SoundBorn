#pragma once
#include <QQuickItem>
#include <QWheelEvent>
static void checkScroll(QQuickWindow *window, Engine &engine, QQmlApplicationEngine &view) {
    engine.setting("smooth_scroll", false);
    QTimer::singleShot(700, window, [window, &engine, &view] {
        auto list = window->findChild<QQuickItem *>("tracks");
        if (!list || list->property("count").toInt() != 100)
            return QCoreApplication::exit(60);
        auto send = [=](int angle, int pixels) {
            QPointF p = list->mapToScene({100, 100});
            QWheelEvent ev(p, window->mapToGlobal(p), QPoint(0, pixels), QPoint(0, angle), Qt::NoButton,
                           Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(window, &ev);
        };
        send(-120, 0);
        send(-120, -13);
        const double offset = list->property("contentY").toDouble() - list->property("originY").toDouble();
        qInfo() << "probe wheel" << offset << list->property("cellHeight");
        if (qAbs(offset - list->property("cellHeight").toDouble() * 0.85 - 13) > 1)
            return QCoreApplication::exit(61);
        engine.setting("smooth_scroll", true);
        QQmlComponent probe(&view);
        probe.setData(R"(
            import QtQuick
            Item {
                id: stats
                required property var grid
                property real worst: 0
                property int slow: 0
                FrameAnimation {
                    running: true
                    onTriggered: {
                        if (currentFrame < 16) return
                        const ms = frameTime*1000
                        stats.worst = Math.max(stats.worst, ms)
                        if (ms > 20) ++stats.slow
                        let g = stats.grid
                        g.contentY = Math.min(g.contentY+22, g.originY+g.contentHeight-g.height)
                        if (g.contentY >= g.originY+g.contentHeight-g.height-1) {
                            console.log("frame-ms",stats.worst,"slow",stats.slow,"frames",currentFrame-15)
                            running = false
                            Qt.exit(stats.slow ? 62 : 0)
                        }
                    }
                }
            })",
                      QUrl());
        auto sample = probe.createWithInitialProperties({{"grid", QVariant::fromValue(list)}});
        if (!sample) {
            qWarning() << probe.errors();
            return QCoreApplication::exit(63);
        }
        sample->setParent(window);
    });
    QTimer::singleShot(20000, window, [] { QCoreApplication::exit(64); });
}
