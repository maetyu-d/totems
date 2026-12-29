// Needs scsynth and the compiled SynthDefs. Set TOTEMS_TEST_DEVICE to choose an output; the default is the system one.
#include "helpers.h"
#include "sc/server.h"
#include <QElapsedTimer>
#include <QProcess>
#include <QTemporaryDir>
#include <QtEndian>
#include <cmath>
#include <csignal>

#define NEED(cond, why) do { if (!(cond)) { if (REQUIRE_INTEGRATION) QFAIL(why); QSKIP(why); } } while (0)

static Registry shipped(QString *problem) {
    Registry r = Registry::builtin();
    QStringList p;
    r.loadDirectory(QStringLiteral(DEFS_DIR), &p, true);
    *problem = p.join("; ");
    return r;
}

struct Live {
    ScBackend *backend;
    std::unique_ptr<Scheduler> sch;
    std::unique_ptr<Server> server;
    Session session;
    QList<Report> ticks;
    explicit Live(const Registry &reg) : session(reg) {
        auto b = std::make_unique<ScBackend>();
        backend = b.get();
        backend->setSimulate(false);
        sch = std::make_unique<Scheduler>(std::move(b));
        server = std::make_unique<Server>(backend);
        session.send = [this](EngineMessage m) { sch->post(std::move(m)); };
        QObject::connect(sch.get(), &Scheduler::reportsReady, &session, [this] { drain(); });
        sch->start(QThread::TimeCriticalPriority);
    }
    ~Live() { sch.reset(); server.reset(); }
    void drain() { Report r; while (sch->take(r)) { if (r.kind == Report::Tick) ticks << r; session.handle(r); } }
    bool boot() {
        QString e;
        const auto defs = readDefs(session.registry(), QStringLiteral(DEFS_DIR "/totems_master_v1.scsyndef"), &e);
        if (defs.isEmpty()) { qWarning() << e; return false; }
        server->boot({{}, qEnvironmentVariable("TOTEMS_TEST_DEVICE")}, defs);
        const bool ok = QTest::qWaitFor([&] { return server->info().state == ServerState::Ready || server->info().state == ServerState::Fault; }, 15000)
                        && server->info().state == ServerState::Ready;
        if (!ok) qWarning().noquote() << server->info().detail << "\n" << server->logText();
        return ok;
    }
    void load(const QList<QByteArray> &src, int bpm = 120, int tpb = 4) {
        Project p; p.doc = docOf(src); p.doc.bpm = bpm; p.doc.tpb = tpb;
        session.load(p);
        QVERIFY(QTest::qWaitFor([&] { return session.settled(); }));
    }
    int events() const { size_t n = 0; for (const Report &r : ticks) n += r.events.size(); return int(n); }
};

class TestIntegration : public QObject {
    Q_OBJECT
    Registry reg_;
    QString problem_;
    void prerequisites() {
        NEED(!findScsynth().isEmpty(), "scsynth is not installed");
        NEED(problem_.isEmpty() && !reg_.find("sine")->file.contains("totems_sine_v1.scsyndef/"), qPrintable("SynthDefs: " + problem_));
        NEED(QFile::exists(reg_.find("sine")->file), "SynthDefs are not built; run the build_synthdefs target");
    }
private Q_SLOTS:
    void initTestCase() { reg_ = shipped(&problem_); }

    void shippedDefinitionsMatchManifests() {
        prerequisites(); if (QTest::currentTestFailed()) return;
        const Registry b = Registry::builtin();
        for (const QString &k : b.keys()) {
            QString e;
            const auto d = Registry::loadPair(QStringLiteral(DEFS_DIR "/") + b.find(k)->def + ".json", &e);
            QVERIFY2(d, qPrintable(e));
            QCOMPARE(d->controls.size(), b.find(k)->controls.size());
            for (int i = 0; i < d->controls.size(); ++i) {
                const ControlSpec &x = d->controls[i], &y = b.find(k)->controls[i];
                QVERIFY(x.key == y.key && x.def == y.def && x.min == y.min && x.max == y.max && x.unit == y.unit);
            }
        }
    }

    void playEveryVoice() {
        prerequisites(); if (QTest::currentTestFailed()) return;
        Live l(reg_);
        QVERIFY(l.boot());
        qInfo().noquote() << l.server->version() << l.server->info().sampleRate << "Hz";
        QVERIFY(l.server->info().sampleRate > 8000);
        l.load({"(run (play sine :amp 0.02 :dur 0.1) (play pulse :amp 0.02 :dur 0.1) (play noise :amp 0.02 :dur 0.1) (play acid :amp 0.02 :dur 0.1) (play kick :amp 0.02 :dur 0.1) (play clap :amp 0.02 :dur 0.1) (play hat :amp 0.02 :dur 0.1) (play pad :amp 0.02 :dur 0.1))"});
        l.sch->play();
        QVERIFY(QTest::qWaitFor([&] { return l.ticks.size() >= 8; }));
        QVERIFY(l.sch->voices() > 0);
        l.session.apply({"park", [&](Document &d) { return setArmed(d, reg_, d.roots[0].id, false); }});
        const int sent = l.events();
        QVERIFY(sent >= 64);
        QVERIFY(QTest::qWaitFor([&] { return l.sch->voices() == 0; }, 2000));       // every /n_end arrived
        QCOMPARE(l.server->info().leaked, quint64(0));
        QCOMPARE(l.sch->dropped(), quint64(0));
        QCOMPARE(l.server->info().state, ServerState::Ready);
        QVERIFY2(!l.server->logText().contains("late"), qPrintable(l.server->logText()));
        QVERIFY2(!l.server->logText().contains("FAILURE"), qPrintable(l.server->logText()));
        l.sch->halt();
        QVERIFY(QTest::qWaitFor([&] { return l.sch->state() == SchedulerCore::State::Stopped; }));
    }

    void stopCancelsFutureNotes() {
        prerequisites(); if (QTest::currentTestFailed()) return;
        // Speak to the backend directly so a note can be queued well ahead of the stop.
        ScBackend b;
        QList<ServerInfo> infos;
        Server server(&b);
        b.setSimulate(false);
        b.open();
        QString e;
        server.boot({{}, qEnvironmentVariable("TOTEMS_TEST_DEVICE")}, readDefs(reg_, QStringLiteral(DEFS_DIR "/totems_master_v1.scsyndef"), &e));
        const auto until = [&](const std::function<bool()> &f, int ms) { QElapsedTimer t; t.start(); while (!f() && t.elapsed() < ms) { b.pump(realTime().steadyNs()); QCoreApplication::processEvents(QEventLoop::AllEvents, 1); } return f(); };
        QVERIFY(until([&] { return b.ready(); }, 15000));
        PlayEvent ev; ev.instrument = reg_.find("sine"); ev.controls = {440, 0.01, 0.3, 0};
        const auto note = [&](int ms) { const qint64 now = realTime().steadyNs(); b.dispatch({ev}, now + ms * 1000000LL, realTime().systemNs() - now, now); };
        note(400); note(500);
        QCOMPARE(b.voices(), 2);
        b.stop(realTime().steadyNs());
        QVERIFY(until([&] { return b.idle(); }, 600));
        // Same IDs would reappear through /n_go. Watch the server's own synth count past both onsets.
        QCOMPARE(b.voices(), 0);
        until([] { return false; }, 900);
        QCOMPARE(b.voices(), 0);
        QVERIFY(b.ready());
        // The session still works after a stop, and an overrunning voice would be reported.
        note(100);
        QCOMPARE(b.voices(), 1);
        QVERIFY(until([&] { return b.voices() == 0; }, 1500));
        QCOMPARE(server.info().leaked, quint64(0));
        // A child killed mid-play: silent Fault, then a clean fresh start.
        note(200);
#ifndef Q_OS_WIN
        QVERIFY(server.pid() > 0);
        ::kill(pid_t(server.pid()), SIGKILL);
        QVERIFY(until([&] { return !b.fault().isEmpty(); }, 3000));
        QVERIFY(!b.ready() && b.voices() == 0);
        server.boot({{}, qEnvironmentVariable("TOTEMS_TEST_DEVICE")}, readDefs(reg_, QStringLiteral(DEFS_DIR "/totems_master_v1.scsyndef"), &e));
        QVERIFY(until([&] { return b.ready(); }, 15000));
#endif
        // Panic always ends the process.
        const qint64 pid = server.pid();
        Q_UNUSED(pid);
        note(50);
        b.panic(realTime().steadyNs());
        QVERIFY(until([&] { return !b.ready() && b.idle(); }, 600));
#ifndef Q_OS_WIN
        QVERIFY(until([&] { return ::kill(pid_t(pid), 0) != 0; }, 3000));
#endif
        b.close();
    }

    void panicReachesAStuckScheduler() {
        prerequisites(); if (QTest::currentTestFailed()) return;
#ifndef Q_OS_WIN
        ScBackend b;                                       // never pumped after boot: stands in for a stuck scheduler
        Server server(&b);
        b.setSimulate(false);
        b.open();
        QString e;
        server.boot({{}, qEnvironmentVariable("TOTEMS_TEST_DEVICE")}, readDefs(reg_, QStringLiteral(DEFS_DIR "/totems_master_v1.scsyndef"), &e));
        QElapsedTimer t; t.start();
        while (!b.ready() && t.elapsed() < 15000) { b.pump(realTime().steadyNs()); QCoreApplication::processEvents(QEventLoop::AllEvents, 1); }
        QVERIFY(b.ready());
        const pid_t pid = pid_t(server.pid());
        QVERIFY(pid > 0 && ::kill(pid, 0) == 0);
        t.restart();
        server.panic();
        while (::kill(pid, 0) == 0 && t.elapsed() < 3000) QThread::msleep(5);
        QVERIFY(::kill(pid, 0) != 0);
        QVERIFY(t.elapsed() < 1000);
        b.close();
#endif
    }

    // The same encoder, rendered offline: each voice alone, then silence.
    void offlineRender() {
        prerequisites(); if (QTest::currentTestFailed()) return;
        QTemporaryDir dir;
        const auto at = [](double s) { return quint64(std::llround(s * 4294967296.0)); };
        QByteArray score;
        const auto add = [&](double t, const QList<QByteArray> &m) { score += osc::frame(osc::bundle(at(t), m)); };
        QString e;
        QList<QByteArray> defs;
        for (const DefFile &d : readDefs(reg_, QStringLiteral(DEFS_DIR "/totems_master_v1.scsyndef"), &e)) defs << osc::encode({"/d_recv", {d.bytes}});
        QVERIFY2(!defs.isEmpty(), qPrintable(e));
        add(0, defs);
        add(0, sessionSetup());
        const QStringList keys = {"sine", "pulse", "noise", "acid", "kick", "clap", "hat", "pad"};
        const int n = int(keys.size());
        for (int i = 0; i < n; ++i) {
            PlayEvent ev; ev.instrument = reg_.find(keys[i]);
            for (const ControlSpec &c : ev.instrument->controls) ev.controls.push_back(c.def);
            ev.controls[1] = 0.25;                          // loudest permitted
            ev.controls[2] = 0.5;
            if (i == 0) ev.controls[3] = -1;                // hard left
            add(1.0 + i, {encodeVoice(ev, 1000 + i)});
        }
        // A burst that would clip without the limiter.
        QList<QByteArray> burst;
        for (int i = 0; i < 32; ++i) { PlayEvent ev; ev.instrument = reg_.find("sine"); ev.controls = {200.0 + i, 0.25, 0.5, 0}; burst << encodeVoice(ev, 2000 + i); }
        add(1.0 + n, burst);
        add(3.0 + n, {osc::encode({"/n_free", {100}})});           // scsynth 3.14.1 crashes on exit with live synths
        QFile f(dir.filePath("score.osc"));
        QVERIFY(f.open(QIODevice::WriteOnly) && f.write(score) == score.size());
        f.close();
        QProcess p;
        p.setProcessChannelMode(QProcess::MergedChannels);
        p.start(findScsynth(), {"-N", f.fileName(), "_", dir.filePath("out.wav"), "48000", "WAV", "float", "-o", "2", "-i", "0", "-a", "128", "-D", "0"});
        QVERIFY(p.waitForFinished(30000));
        const QString log = QString::fromUtf8(p.readAll());
        QVERIFY2(p.exitCode() == 0 && !log.contains("FAILURE"), qPrintable(log));
        QFile w(dir.filePath("out.wav"));
        QVERIFY(w.open(QIODevice::ReadOnly));
        const QByteArray b = w.readAll();
        const qsizetype fmt = b.indexOf("fmt "), data = b.indexOf("data");
        QVERIFY(fmt > 0 && data > 0);
        QCOMPARE(qFromLittleEndian<quint16>(b.constData() + fmt + 10), quint16(2));
        QCOMPARE(qFromLittleEndian<quint32>(b.constData() + fmt + 12), 48000u);
        const float *s = reinterpret_cast<const float *>(b.constData() + data + 8);
        const qsizetype frames = (b.size() - data - 8) / 8;
        QVERIFY(frames >= (3 + n) * 48000 - 128);
        struct Span { double peak[2] = {0, 0}, sum[2] = {0, 0}, sq[2] = {0, 0}; };
        const auto measure = [&](double from, double to) {
            Span x;
            for (qsizetype i = qsizetype(from * 48000); i < std::min(frames, qsizetype(to * 48000)); ++i)
                for (int c = 0; c < 2; ++c) { const double v = s[i * 2 + c]; if (!std::isfinite(v)) { x.peak[c] = INFINITY; continue; } x.peak[c] = std::max(x.peak[c], std::fabs(v)); x.sum[c] += v; x.sq[c] += v * v; }
            return x;
        };
        QCOMPARE(measure(0, 1).peak[0], 0.0);
        for (int i = 0; i < n; ++i) {
            const Span on = measure(1.0 + i, 1.6 + i), off = measure(1.75 + i, 2.0 + i);
            qInfo("%s: peak %.4f / %.4f, tail %.2g", qPrintable(keys[i]), on.peak[0], on.peak[1], std::max(off.peak[0], off.peak[1]));
            QVERIFY(on.peak[0] > 0.005 && on.peak[0] <= 0.9001);
            if (i == 0) QVERIFY(on.peak[1] < 1e-4); else QVERIFY(on.peak[1] > 0.005);
            QVERIFY(off.peak[0] < 1e-3 && off.peak[1] < 1e-3);
            QVERIFY(std::fabs(on.sum[0]) / 28800 < 1e-2);  // no meaningful DC
        }
        const Span loud = measure(1 + n, 1.6 + n);
        qInfo("32 voices: peak %.4f", loud.peak[0]);
        QVERIFY(loud.peak[0] > 0.5 && loud.peak[0] <= 0.9001);
        QVERIFY(measure(2.5 + n, 3 + n).peak[0] < 1e-3);
    }
};
QTEST_GUILESS_MAIN(TestIntegration)
#include "test_integration.moc"
