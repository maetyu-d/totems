#include "helpers.h"
#include "sc/backend.h"
#include <QElapsedTimer>
#include <QTcpServer>
#include <QTcpSocket>
#include <cmath>

using osc::Message;

// A scripted scsynth: answers the handshake, and misbehaves on request.
class FakeServer : public QTcpServer {
public:
    QList<Message> got;
    QList<QByteArray> bundles;
    QString failOn;             // answer this command with /fail
    QSet<QString> mute;         // never answer these
    bool wrongSync = false, shred = false;
    QTcpSocket *peer = nullptr;
    osc::Deframer in;
    FakeServer() {
        listen(QHostAddress::LocalHost, 0);
        connect(this, &QTcpServer::newConnection, this, [this] {
            peer = nextPendingConnection();
            in = {};
            connect(peer, &QTcpSocket::readyRead, this, [this] {
                QList<QByteArray> ps;
                in.feed(peer->readAll(), &ps);
                for (const QByteArray &p : ps) {
                    if (p.startsWith("#bundle")) { bundles << p; continue; }
                    const auto ms = osc::decode(p);
                    for (const Message &m : *ms) { got << m; answer(m); }
                }
            });
        });
    }
    void raw(const QByteArray &b) { peer->write(b); peer->flush(); }
    void say(const Message &m) {
        const QByteArray f = osc::frame(osc::encode(m));
        if (!shred) { raw(f); return; }
        for (char c : f) raw(QByteArray(1, c));
    }
    void answer(const Message &m) {
        const QString &a = m.address;
        if (mute.contains(a)) return;
        if (a == failOn) { say({"/fail", {a, QStringLiteral("scripted")}}); return; }
        if (a == "/status") say({"/status.reply", {1, 0, 1, 2, 4, 1.0f, 2.0f, 44100.0, 44100.2}});
        if (a == "/notify") say({"/done", {QStringLiteral("/notify"), 0, 64}});
        if (a == "/d_recv") say({"/done", {QStringLiteral("/d_recv")}});
        if (a == "/sync") say({"/synced", {*m.i(0) + (wrongSync ? 1000 : 0)}});
        if (a == "/g_new") say({"/n_go", {*m.i(0), 0, -1, -1, 1}});
        if (a == "/s_new") say({"/n_go", {*m.i(1), 100, -1, -1, 0}});
    }
    int count(const QString &a) const { return int(std::count_if(got.begin(), got.end(), [&](const Message &m) { return m.address == a; })); }
};

struct Link {
    FakeServer server;
    ScBackend b;
    ServerInfo last;
    QList<ServerState> states;
    int kills = 0;
    Link() {
        b.setSimulate(false);
        b.onInfo = [this](const ServerInfo &i) { last = i; states << i.state; };
        b.onKill = [this](int) { ++kills; };
        b.open();
    }
    ~Link() { b.close(); }
    void go() { b.connectTo(server.serverPort(), {{"totems_master_v1", "M"}, {"totems_sine_v1", "S"}}); }
    bool until(const std::function<bool()> &f, int ms = 3000) {
        QElapsedTimer t; t.start();
        while (!f() && t.elapsed() < ms) { b.pump(realTime().steadyNs()); QCoreApplication::processEvents(QEventLoop::AllEvents, 2); }
        return f();
    }
    bool ready() { go(); return until([&] { return b.ready(); }); }
    PlayEvent note(double dur = 0.05) {
        PlayEvent e; e.instrument = Registry::builtin().find("sine");
        e.controls = {440, 0.05, dur, 0};
        return e;
    }
    qint64 now() { return realTime().steadyNs(); }
};

class TestOsc : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void byteFixtures() {
        // Hand-assembled from the OSC 1.0 rules, not produced by the encoder.
        QCOMPARE(osc::encode({"/status", {}}), QByteArray("/status\0,\0\0\0", 12));
        QCOMPARE(osc::encode({"/notify", {1}}), QByteArray("/notify\0,i\0\0\0\0\0\1", 16));
        QCOMPARE(osc::encode({"/n_set", {102, QStringLiteral("gain"), 0.5f}}),
                 QByteArray("/n_set\0\0,isf\0\0\0\0\0\0\0\x66gain\0\0\0\0\x3f\0\0\0", 32));
        QCOMPARE(osc::encode({"/d", {QByteArray("abc")}}), QByteArray("/d\0\0,b\0\0\0\0\0\3abc\0", 16));
        QCOMPARE(osc::frame("abcd"), QByteArray("\0\0\0\4abcd", 8));
        const QByteArray b = osc::bundle(ntpFromUnixNs(1700000000250000000), {osc::encode({"/a", {}})});
        QCOMPARE(b, QByteArray("#bundle\0", 8) + QByteArray::fromHex("e8fe6f80" "40000000" "00000008" "2f610000" "2c000000"));
        QCOMPARE(osc::bundle(osc::kImmediately, {}), QByteArray("#bundle\0\0\0\0\0\0\0\0\1", 16));
    }
    void voiceMessage() {
        Link l;
        PlayEvent e = l.note();
        const auto m = osc::decode(encodeVoice(e, 1000));
        QVERIFY(m && m->size() == 1);
        const Message &x = m->first();
        QCOMPARE(x.s(0), QStringLiteral("totems_sine_v1"));
        QCOMPARE(*x.i(1), 1000); QCOMPARE(*x.i(2), 1); QCOMPARE(*x.i(3), 101);
        QCOMPARE(x.s(4), QStringLiteral("out")); QVERIFY(std::holds_alternative<float>(x.args[5])); QCOMPARE(*x.number(5), 16.0);
        InstrumentDef d = *e.instrument; d.controls = {d.controls[0]};
        e.instrument = std::make_shared<InstrumentDef>(d); e.controls = {440};
        QVERIFY(encodeVoice(e, 1000).contains(",siiisfsf\0"));
    }
    void deframing() {
        QByteArray stream;
        for (int i = 0; i < 20; ++i) stream += osc::frame(osc::encode({"/n_go", {i}}));
        for (int chunk : {1, 3, 7, 4096}) {                  // split headers and coalesced frames
            osc::Deframer d; QList<QByteArray> out;
            for (int p = 0; p < stream.size(); p += chunk) QVERIFY(d.feed(stream.mid(p, chunk), &out));
            QCOMPARE(out.size(), 20);
            QCOMPARE(*osc::decode(out[19])->first().i(0), 19);
        }
        QList<QByteArray> out;
        QVERIFY(!osc::Deframer().feed(QByteArray::fromHex("00400004"), &out));   // over 4 MiB
        QVERIFY(!osc::Deframer().feed(QByteArray::fromHex("00000000"), &out));
        QVERIFY(!osc::Deframer().feed(QByteArray::fromHex("ffffffff"), &out));
        QVERIFY(!osc::Deframer().feed(QByteArray::fromHex("00000003616263"), &out));
    }
    void malformedPackets() {
        const QByteArray good = osc::encode({"/x", {1, 2.0f, QStringLiteral("hi"), QByteArray("blob!")}});
        QVERIFY(osc::decode(good));
        for (int n = 0; n < good.size(); ++n) (void)osc::decode(good.left(n));   // never reads past the end
        QVERIFY(!osc::decode(good.left(good.size() - 4)));
        QVERIFY(!osc::decode("abcd") && !osc::decode("") && !osc::decode("/abc"));
        QVERIFY(!osc::decode(QByteArray("/a\0\0,b\0\0\x7f\xff\xff\xff", 12)));
        QVERIFY(!osc::decode(QByteArray("#bundle\0\0\0\0\0\0\0\0\1\0\0\0\x40", 20)));
        QByteArray nest = osc::encode({"/a", {}});
        for (int i = 0; i < 20; ++i) nest = osc::bundle(1, {nest});
        QVERIFY(!osc::decode(nest));
    }
    void handshake() {
        for (bool shred : {false, true}) {
            Link l; l.server.shred = shred;
            QVERIFY(l.ready());
            QStringList order;
            for (const Message &m : l.server.got) order << m.address;
            QCOMPARE(order, (QStringList{"/status", "/notify", "/d_recv", "/d_recv", "/sync", "/g_new", "/g_new", "/s_new", "/sync"}));
            QCOMPARE(l.states, (QList<ServerState>{ServerState::Connecting, ServerState::Loading, ServerState::Ready}));
            QCOMPARE(qRound(l.last.sampleRate), 44100);
            QCOMPARE(l.kills, 0);
        }
    }
    void handshakeFailures() {
        for (const char *cmd : {"/notify", "/d_recv", "/g_new", "/s_new"}) {
            Link l; l.server.failOn = cmd;
            l.go();
            QVERIFY2(l.until([&] { return l.last.state == ServerState::Fault; }), cmd);
            QVERIFY(!l.b.ready() && !l.b.fault().isEmpty());
            QCOMPARE(l.kills, 1);
            QTest::qWait(10);
            QVERIFY(!l.states.contains(ServerState::Ready));
            // A second attempt with a healthy server succeeds.
            l.server.failOn.clear();
            QVERIFY(l.ready());
            QVERIFY(l.b.fault().isEmpty());
        }
    }
    void mismatchedSyncTimesOut() {
        Link l; l.server.wrongSync = true;
        l.go();
        QVERIFY(!l.until([&] { return l.b.ready(); }, 700));
        QVERIFY(l.until([&] { return l.last.state == ServerState::Fault; }, 6000));
    }
    void corruptStreamFaults() {
        Link l;
        QVERIFY(l.ready());
        l.server.raw(QByteArray::fromHex("7fffffff"));
        QVERIFY(l.until([&] { return l.last.state == ServerState::Fault; }));
    }
    void scheduledBundle() {
        Link l;
        QVERIFY(l.ready());
        const qint64 now = l.now(), offset = realTime().systemNs() - now, onset = now + 60000000;
        QCOMPARE(l.b.dispatch({l.note(), l.note()}, onset, offset, now), (std::vector<bool>{true, true}));
        QVERIFY(l.until([&] { return l.server.bundles.size() == 1; }));
        const QByteArray b = l.server.bundles[0];
        QCOMPARE(qFromBigEndian<quint64>(b.constData() + 8), ntpFromUnixNs(onset + offset));
        const auto m = osc::decode(b);
        QCOMPARE(m->size(), 2);
        QCOMPARE(*m->at(0).i(1), 1000); QCOMPARE(*m->at(1).i(1), 1001);
        QCOMPARE(l.b.voices(), 2);
        l.server.say({"/n_go", {1000, 101, -1, -1, 0}});
        l.server.say({"/n_end", {1000, 101, -1, -1, 0}});
        QVERIFY(l.until([&] { return l.b.voices() == 1; }));
        // 1001 never reports back: freed after its lifetime plus 500 ms, and named.
        QVERIFY(l.until([&] { return l.server.count("/n_free") == 1; }));
        QCOMPARE(l.last.overran.isEmpty() ? l.states.size() : 0, l.states.size());
        QVERIFY(l.until([&] { return l.b.voices() == 0; }));
        QCOMPARE(l.last.overran, QStringList{"totems_sine_v1"});
    }
    void voiceCap() {
        Link l;
        QVERIFY(l.ready());
        std::vector<PlayEvent> many(70, l.note(5));
        const auto ok = l.b.dispatch(many, l.now(), 0, l.now());
        QCOMPARE(std::count(ok.begin(), ok.end(), true), 64);
        QVERIFY(ok[63] && !ok[64]);
        QCOMPARE(l.b.dropped(), quint64(6));
    }
    void noteFailureEndsSession() {
        Link l;
        QVERIFY(l.ready());
        l.b.dispatch({l.note()}, l.now(), 0, l.now());
        l.server.say({"/fail", {QStringLiteral("/n_free"), QStringLiteral("Node 7 not found")}});
        QTest::qWait(20);
        QVERIFY(!l.until([&] { return l.last.state == ServerState::Fault; }, 100));   // harmless race
        l.server.say({"/fail", {QStringLiteral("/s_new"), QStringLiteral("SynthDef not found")}});
        QVERIFY(l.until([&] { return l.last.state == ServerState::Fault; }));
        QCOMPARE(l.b.voices(), 0);
        QCOMPARE(l.kills, 1);
    }
    void stopWaitsForSync() {
        Link l;
        QVERIFY(l.ready());
        l.b.dispatch({l.note(5)}, l.now() + 1000000000, 0, l.now());
        l.server.got.clear();
        l.b.stop(l.now());
        QVERIFY(!l.b.idle());
        QVERIFY(l.until([&] { return l.b.idle(); }));
        QStringList order;
        for (const Message &m : l.server.got) order << m.address;
        QCOMPARE(order, (QStringList{"/clearSched", "/g_freeAll", "/sync"}));
        QCOMPARE(l.b.voices(), 0);
        QVERIFY(l.b.ready());
    }
    void unansweredStopFaults() {
        Link l;
        QVERIFY(l.ready());
        l.server.mute = {"/sync"};
        l.b.stop(l.now());
        QElapsedTimer t; t.start();
        QVERIFY(l.until([&] { return l.last.state == ServerState::Fault; }));
        QVERIFY(t.elapsed() >= 490 && t.elapsed() < 900);
        QCOMPARE(l.kills, 1);
    }
    void panic() {
        for (bool answered : {true, false}) {
            Link l;
            QVERIFY(l.ready());
            if (!answered) l.server.mute = {"/sync"};
            l.server.got.clear();
            QElapsedTimer t; t.start();
            l.b.panic(l.now());
            QVERIFY(l.until([&] { return l.last.state == ServerState::Offline; }));
            QVERIFY(t.elapsed() < 500);
            QCOMPARE(l.kills, 1);
            QVERIFY(!l.b.ready() && l.b.idle());
            l.until([&] { return l.server.got.size() >= 4; }, 200);
            QCOMPARE(l.server.got.value(0).address, QStringLiteral("/n_set"));
            QCOMPARE(*l.server.got.value(0).number(2), 0.0);
        }
    }
    void disconnectAndSilence() {
        Link l;
        QVERIFY(l.ready());
        l.server.peer->abort();
        QVERIFY(l.until([&] { return l.last.state == ServerState::Fault; }));
        Link q;
        QVERIFY(q.ready());
        q.server.mute = {"/status"};
        QVERIFY(q.until([&] { return q.last.state == ServerState::Fault; }, 6000));
        QVERIFY(q.server.count("/status") >= 3);
    }
};
QTEST_GUILESS_MAIN(TestOsc)
#include "test_osc.moc"
