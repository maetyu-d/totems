// The interactive soak of spec §10: the real window and real scsynth under continuous pan, zoom and subtree moves.
// soak SECONDS [simulate]. TOTEMS_TEST_DEVICE chooses the output. Prints a report; exits 1 when a target is missed.
#include "helpers.h"
#include "ui/window.h"
#include <QApplication>
#include <QProcess>
#include <QSettings>
#include <QTemporaryDir>
#include <QWheelEvent>
#include <cmath>

static double at(std::vector<qint64> v, double q) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return double(v[std::min(v.size() - 1, size_t(q * double(v.size())))]) / 1e6;
}
static double rssMb(qint64 pid) {
    QProcess p;
    p.start("ps", {"-o", "rss=", "-p", QString::number(pid)});
    p.waitForFinished(2000);
    return QString::fromLatin1(p.readAll()).trimmed().toDouble() / 1024;
}
static Document scene() {
    QList<QByteArray> src;
    const auto list = [](int n, int from, int step) { QByteArray b = "(list"; for (int i = 0; i < n; ++i) b += ' ' + QByteArray::number(from + (i % 12) * step); return b + ')'; };
    for (int i = 0; i < 16; ++i)
        src << "(run (when (zmod (+ clock " + QByteArray::number(i) + ") 8) (play pulse :freq (at " + list(22, 110 + 10 * i, 20) + " clock) :cutoff (at " + list(22, 400, 100) +
                   " clock) :amp 0.02 :dur 0.2)) (when (zmod clock 16)))";
    for (int i = 0; i < 16; ++i) src << "(at " + list(62, 100, 50) + " clock)";
    Document d = docOf(src);
    d.tpb = 8;
    for (int i = 0; i < 32; ++i) { d.roots[i].x = (i % 16) * 260; d.roots[i].y = i < 16 ? 0 : 1560; }
    return d;
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir settings;                               // never the real preferences
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    const bool still = qEnvironmentVariableIsSet("TOTEMS_STILL");
    const int seconds = argc > 1 ? atoi(argv[1]) : 45;
    const bool simulate = argc > 2;
    QApplication::setOrganizationName("TotemsTest");
    QApplication::setApplicationName(QStringLiteral("soak-%1").arg(QCoreApplication::applicationPid()));
    QSettings().setValue("device", qEnvironmentVariable("TOTEMS_TEST_DEVICE"));
    QTemporaryDir data;
    int failures = 0;
    const auto expect = [&](bool ok, const char *what) { if (!ok) { ++failures; printf("MISSED  %s\n", what); } };
    {
        Window w({QStringLiteral(RESOURCES), data.path()});
        w.ask = [](const QString &, const QString &, const QStringList &) { return 1; };
        w.setAttribute(Qt::WA_ShowWithoutActivating);
        w.resize(1400, 860);
        w.show();
        Canvas *c = w.canvas;
        Project p;
        p.doc = scene();
        const QString file = data.filePath("soak.totems");
        { QFile f(file); if (!f.open(QIODevice::WriteOnly)) return 2; f.write(saveProject(p)); }
        if (!w.openFile(file)) { printf("scene: %s\n", qPrintable(w.shownMessage())); return 2; }
        c->frame(true);
        if (qEnvironmentVariableIsSet("TOTEMS_BLOCKS")) c->setCarved(false);
        if (qEnvironmentVariableIsSet("TOTEMS_FLAT")) c->setRelief(false);
        if (qEnvironmentVariableIsSet("TOTEMS_SOAK_BARE")) c->setHelpers(false);   // to see what the hints and map cost
        QStringList notices;
        QObject::connect(&w.perf, &Performance::notice, &w, [&](const QString &n) { notices << n; });
        w.perf.setSimulate(simulate);
        if (!simulate) {
            w.perf.bootServer();
            if (!QTest::qWaitFor([&] { return w.perf.server().state == ServerState::Ready; }, 15000)) { printf("server: %s\n", qPrintable(w.perf.server().detail)); return 2; }
        }
        int visible = 0;
        for (auto it = c->document().nodes.cbegin(); it != c->document().nodes.cend(); ++it) visible += QRectF(c->rect()).intersects(c->screenRect(it.key()));
        int armed = 0;
        for (const Root &r : c->document().roots) armed += r.armed;
        w.perf.play();
        if (!QTest::qWaitFor([&] { return w.perf.running(); }, 5000)) { printf("did not start\n"); return 2; }

        c->frameNs.reserve(size_t(seconds) * 200);
        std::vector<qint64> work, interval;
        std::vector<double> memory;
        int peak = 0, moves = 0, tried = 0, undone = 0;
        qint64 last = 0, nextSample = 0;
        const qint64 begin = realTime().steadyNs(), end = begin + seconds * 1000000000LL;
        QPoint from, to;
        int phase = 0;
        QMap<QString, int> refused;
        NodeId lifted, oldParent;
        const double z0 = c->view.zoom, x0 = c->view.panX, y0 = c->view.panY;
        QTimer frame;
        frame.setTimerType(Qt::PreciseTimer);
        QEventLoop loop;
        QObject::connect(&frame, &QTimer::timeout, &w, [&] {
            const qint64 t = realTime().steadyNs();
            if (last) interval.push_back(t - last);
            last = t;
            if (t >= end || !w.perf.running()) { loop.quit(); return; }
            const double s = double(t - begin) / 1e9;
            // Pan and zoom never stop, except that a drag keeps its aim.
            if (still) { work.push_back(1); peak = std::max(peak, w.perf.voices()); return; }      // only what playing itself repaints
            const int k = phase++ % 40;
            if (k == 28 && moves > undone) { c->trigger(QStringLiteral("undo")); ++undone; }      // keeps the scene the same size
            if (k == 0 || k >= 14) {
                const double f = z0 * (1.12 + 0.12 * std::sin(s * 1.7)) / c->view.zoom;
                c->zoomBy(f, QPointF(c->width() / 2.0, c->height() / 2.0));
                const QPointF pan(x0 + 60 * std::sin(s * 2.3) - c->view.panX, y0 + 40 * std::cos(s * 1.9) - c->view.panY);
                QWheelEvent e(QPointF(200, 200), c->mapToGlobal(QPointF(200, 200)), pan.toPoint(), {}, Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
                QApplication::sendEvent(c, &e);
            } else if (k == 1) {
                // Carry a whole When, sound and all, into the next Run.
                const auto &roots = c->document().roots;
                int a0 = tried % 16;                          // the next Run that still has something in it
                while (c->document().at(roots[a0].id).children.isEmpty()) a0 = (a0 + 1) % 16;
                const Root src = roots[a0];
                const Root dst = roots[(a0 + 5) % 16];
                const NodeId when = c->document().at(src.id).children.value(0);
                const QRectF a = c->screenRect(when), b = c->screenRect(dst.id);
                from = QPointF(a.center().x(), a.center().y()).toPoint();
                to = QPointF(b.center().x(), b.center().y()).toPoint();
                lifted = c->nodeAt(from);
                oldParent = c->document().parent(lifted);
                if (!lifted.isNull()) QTest::mousePress(c, Qt::LeftButton, {}, from);
            } else if (!lifted.isNull() && k < 13) QTest::mouseMove(c, from + (to - from) * (k - 1) / 11);
            else if (!lifted.isNull()) {
                const QString aim = c->statusText();
                QTest::mouseRelease(c, Qt::LeftButton, {}, to);
                ++tried;
                if (c->document().parent(lifted) == oldParent) ++refused[aim + QStringLiteral(" | ") + w.shownMessage() + (c->rect().contains(from) && c->rect().contains(to) ? QString() : QStringLiteral(" | off screen"))];
                if (c->document().parent(lifted) != oldParent) ++moves;
                lifted = {};
            }
            c->repaint();
            work.push_back(realTime().steadyNs() - t);
            peak = std::max(peak, w.perf.voices());
            if (t >= nextSample) {
                nextSample = t + 15000000000LL;
                memory.push_back(rssMb(QCoreApplication::applicationPid()));
                last = 0;                                    // the ps call is not a frame
            }
        });
        frame.start(16);
        loop.exec();
        const bool ran = w.perf.running();
        SchedulerStats st = w.perf.stats();
        w.perf.stop();
        const bool quiet = QTest::qWaitFor([&] { return w.perf.stopped() && w.perf.voices() == 0; }, 5000);
        memory.push_back(rssMb(QCoreApplication::applicationPid()));
        const int late = int(w.perf.serverLog().count("late "));

        printf("%s, %d s, %s, screen %.0f Hz x%.0f\n", simulate ? "simulated" : "scsynth", seconds, qPrintable(QGuiApplication::platformName()), app.primaryScreen()->refreshRate(), w.devicePixelRatio());
        double load[3] = {};
#ifndef Q_OS_WIN
        getloadavg(load, 3);
#endif
        printf("load average %.1f on %d cores\n", load[1], QThread::idealThreadCount());
        printf("nodes %d, visible at start %d, armed roots %d, subtree moves %d of %d drags, each then undone\n", int(c->document().nodes.size()), visible, armed, moves, tried);
        printf("frames %zu   input and paint: median %.2f ms, p99 %.2f ms, max %.2f ms\n", work.size(), at(work, .5), at(work, .99), at(work, 1));
        printf("paint alone: median %.2f ms, p99 %.2f ms   frame interval: median %.2f ms, p99 %.2f ms, max %.2f ms\n", at(c->frameNs, .5), at(c->frameNs, .99), at(interval, .5), at(interval, .99), at(interval, 1));
        printf("ticks %llu, dispatch: median %.3f ms, p99 %.3f ms, max %.3f ms, least lead %.1f ms of %d\n", st.ticks, at(st.dispatchNs, .5), at(st.dispatchNs, .99), at(st.dispatchNs, 1), double(st.minLeadNs) / 1e6, w.perf.lookaheadMs());
        printf("ticks omitted %llu, notes dropped %llu, server late messages %d, peak voices %d, voices after stop %d\n", st.omitted, st.dropped, late, peak, w.perf.voices());
        printf("memory MB:");
        for (double m : memory) printf(" %.0f", m);
        printf("\n");
        for (auto it = refused.cbegin(); it != refused.cend(); ++it) printf("not moved %d: %s\n", it.value(), qPrintable(it.key()));
        for (const QString &n : notices) printf("notice: %s\n", qPrintable(n));
        expect(ran, "playback ran to the end");
        expect(visible >= 1900 && armed == 16, "scene size");
        expect(moves > seconds / 4, "subtree moves");
        expect(at(interval, .99) < 33 && at(work, .99) < 33, "p99 frame under 33 ms");
        expect(st.omitted == 0 && late == 0 && st.minLeadNs > 0, "no missed deadlines");
        expect(peak > 0 && peak <= 32, "1 to 32 voices");
        expect(quiet, "no voices after stop");
        w.perf.shutDownServer();
        QTest::qWait(300);
    }
    QSettings().clear();
    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
