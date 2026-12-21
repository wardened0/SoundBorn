#pragma once
#include <QQuickItem>
#include <QWheelEvent>
static int checkPages(QQuickWindow *window, Engine &engine) {
    auto grid = window->findChild<QQuickItem *>("tracks");
    auto field = window->findChild<QQuickItem *>("trackSearch");
    if (!grid || !field)
        return 90;
    auto wait = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    Result stale, pending;
    int calls = 0;
    auto batch = [](int start, int count, int next) {
        List rows;
        for (int i = start; i < start + count; ++i)
            rows << Map{{"id", i + 1}, {"title", QString("Track %1").arg(i + 1)}, {"artist", QString("Artist %1").arg(i)},
                        {"duration", 236000}, {"genre", i % 2 ? "rock" : "jazz"}, {"unsupported", i % 10 == 1},
                        {"policy", i % 10 == 2 ? "SNIP" : "ALLOW"}};
        return Map{{"ready", rows}, {"next", next}};
    };
    engine.fixture = [&](QString route, QUrlQuery q, Result cb) {
        ++calls;
        const auto term = q.queryItemValue("q");
        const auto offset = q.queryItemValue("offset").toInt();
        if (term == "old")
            stale = cb;
        else if (term == "jazz")
            cb({}, "429");
        else if (term == "rock")
            cb(batch(offset, 40, offset ? -1 : 40), {});
        else if (route.endsWith("/related"))
            cb(batch(offset ? 40 : 0, offset ? 7 : 40, offset ? -1 : 2), {});
        else if (!offset)
            cb(batch(0, 40, 40), {});
        else if (offset == 40)
            pending = cb;
        else
            cb(batch(79, 10, -1), {});
    };
    engine.charts("rock");
    if (engine.trends.size() != 40 || std::any_of(engine.trends.begin(), engine.trends.end(),
            [](auto v) { return str(v.toMap(), "genre") != "rock"; }))
        return 91;
    engine.charts("jazz");
    if (!engine.trends.isEmpty() || str(engine.pageStates, "trends") != "error")
        return 92;
    engine.findSimilar(Map{{"id", 1000}, {"title", "Seed"}, {"artist", "Seed artist"}});
    if (engine.similar.size() != 40)
        return 93;
    engine.loadMore("similar");
    if (engine.similar.size() != 47)
        return 94;
    engine.setting("smooth_scroll", false);
    window->setProperty("page", 1);
    auto scroll = [&] {
        QPointF p = grid->mapToScene({100, 100});
        QWheelEvent ev(p, window->mapToGlobal(p), QPoint(0, -30000), {}, Qt::NoButton,
                       Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window, &ev);
        wait(180);
    };
    auto y = [&] { return grid->property("contentY").toDouble() - grid->property("originY").toDouble(); };
    for (bool cards : {false, true}) {
        engine.setting("cards", cards);
        field->setProperty("text", cards ? "Deep House" : "Late Night");
        engine.search("old");
        engine.search(field->property("text").toString());
        stale(batch(42, 3, -1), {});
        wait(450);
        if (engine.results.size() != 40 || pending || y() > 1)
            return 95;
        scroll();
        const double before = y();
        qInfo() << "probe scroll" << cards << before << calls;
        if (!pending || before < 100)
            return 96;
        const int sent = calls;
        engine.loadMore("search");
        if (calls != sent)
            return 97;
        pending({}, "429");
        if (engine.results.size() != 40 || str(engine.pageStates, "search") != "error")
            return 98;
        engine.loadMore("search");
        if (calls != sent + 1)
            return 99;
        pending(batch(40, 40, 80), {});
        pending = {};
        wait(240);
        qInfo() << "probe appended" << y() << engine.results.size();
        if (qAbs(y() - before) > 1 || engine.results.size() != 80)
            return 100;
        window->grabWindow().save(cards ? "test-search-cards.png" : "test-search-list.png");
        scroll();
        if (engine.results.size() != 89 || str(engine.pageStates, "search") != "end")
            return 101;
        scroll();
        const double end = grid->property("contentHeight").toDouble() - grid->height();
        if (qAbs(y() - end) > 1)
            return 102;
        QMetaObject::invokeMethod(grid, "positionViewAtBeginning");
    }
    window->setProperty("page", 0);
    window->setProperty("section", 2);
    engine.recent = batch(0, 93, -1).value("ready").toList();
    emit engine.recentChanged();
    wait(200);
    if (grid->property("count").toInt() != 40) return 103;
    scroll();
    if (grid->property("count").toInt() != 80) return 104;
    scroll();
    if (grid->property("count").toInt() != 93) return 105;
    engine.fixture = {};
    return 0;
}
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
