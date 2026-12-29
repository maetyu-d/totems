#include "helpers.h"
#include "runtime/scheduler.h"
#include <cmath>
#include <deque>

static NodeId addTarget(Document &d, const NodeId &run, const char *form, const QList<NodeId> &targets, bool first = false) {
    Subtree t = makeTemplate(form);
    const QList<NodeId> kids = t.nodes[t.root].children;
    for (int i = 0; i < targets.size(); ++i) t.nodes[kids[i]] = Node{Tag::Target, targets[i].toString(QUuid::WithoutBraces), {}};
    d.insertNodes(t);
    d.parents.insert(t.root, run);
    first ? d.nodes[run].children.prepend(t.root) : d.nodes[run].children.append(t.root);
    return t.root;
}
static Document evolving(bool rotateFirst = false) {
    Document d = docOf({"(run (play sine :freq (at (list 100 200 300) 0)))"});
    d.allowEdits = true;
    const NodeId run = d.roots[0].id;
    addTarget(d, run, "(rotate ? 1)", {nodeAtPath(d, run, {0, 1, 0, 0})}, rotateFirst);
    return d;
}
static double freq(const Report &r, size_t i = 0) { return i < r.events.size() ? r.events[i].control("freq") : -1; }

class RecordingBackend : public Backend {
public:
    bool up = true, quiet = true; QString why; int panics = 0, stops = 0; std::vector<qint64> onsets;
    void pump(qint64) override {}
    bool ready() const override { return up; }
    bool idle() const override { return quiet; }
    QString fault() const override { return why; }
    std::vector<bool> dispatch(const std::vector<PlayEvent> &e, qint64 on, qint64, qint64) override { onsets.push_back(on); return std::vector<bool>(e.size(), true); }
    void stop(qint64) override { ++stops; }
    void panic(qint64) override { ++panics; }
    int voices() const override { return 0; }
    quint64 dropped() const override { return 0; }
};

    struct Loop {
        FakeTime time; SchedulerCore core{time}; RecordingBackend backend; std::deque<Report> reports;
        explicit Loop(const char *src) {
            core.setBackend(&backend);
            core.publish = [this](Report r) { reports.push_back(std::move(r)); return true; };
            Session s;
            s.send = [this](EngineMessage m) { core.engine.post(std::move(m)); };
            Project p; p.doc = docOf({src});
            s.load(p);
            core.step();
            reports.clear();
        }
        void advanceMs(double ms, double stepMs = 1) { for (double t = 0; t < ms; t += stepMs) { time.pass(qint64(stepMs * 1e6)); core.step(); } }
    };

class TestRuntime : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void rhythmTransfer() {
        Rig r(docOf({kA}));
        r.start();
        const NodeId play = r.at({0, 1});
        QCOMPARE(r.hits(9), (QList<quint64>{0, 4, 8}));
        QCOMPARE(r.move(play, Place::into(r.at({1}))), QString());
        QVERIFY(r.session.dirty(r.root()));
        QCOMPARE(r.hits(7), (QList<quint64>{9, 12, 15}));
        QVERIFY(!r.session.dirty(r.root()));
        r.session.undo();
        for (int i = 16; i <= 20; ++i) { const Report x = r.tick(); if (i % 4 == 0) { QCOMPARE(x.events.size(), size_t(1)); QCOMPARE(x.events[0].playId, play); } else QVERIFY(x.events.empty()); }
        r.session.redo();
        QCOMPARE(r.hits(4), (QList<quint64>{21, 24}));
    }
    void incompleteKeepsPlaying() {
        Rig r(docOf({"(run (play sine :freq 100))", "(run (play sine :freq 900))"}));
        r.start();
        r.tick();
        const NodeId hundred = r.at({0, 1, 0});
        QCOMPARE(r.move(hundred, Place::canvas({400, 0})), QString());
        Report x = r.tick();
        QCOMPARE(freq(x), 100.0);
        QVERIFY(r.session.held(r.root(0)) && !r.session.held(r.root(1)));
        // An unrelated root still publishes.
        QCOMPARE(r.set(r.at({0, 1, 0}, 1), "800"), QString());
        x = r.tick();
        QCOMPARE(freq(x, 0), 100.0); QCOMPARE(freq(x, 1), 800.0);
        // One repair, one change.
        QCOMPARE(r.set(r.at({0, 1, 0}), "150"), QString());
        QCOMPARE(freq(r.tick()), 150.0);
        QVERIFY(!r.session.held(r.root(0)));
    }
    void parkSilencesWhileInvalid() {
        Rig r(docOf({"(run (play sine :freq 100))"}));
        r.start();
        r.tick();
        QCOMPARE(r.del(r.at({0, 1, 0})), QString());
        QCOMPARE(r.tick().events.size(), size_t(1));
        QCOMPARE(r.arm(r.root(), false), QString());
        QCOMPARE(r.tick().events.size(), size_t(0));
        QVERIFY(r.arm(r.root(), true).startsWith("Cannot arm"));
        r.session.undo();                                  // re-arming an invalid draft must not sound
        QCOMPARE(r.tick().events.size(), size_t(0));
        QCOMPARE(r.set(r.at({0, 1, 0}), "300"), QString());
        QCOMPARE(freq(r.tick()), 300.0);
    }
    void muteBeatsPatchInFlight() {
        Rig r(docOf({"(run (play sine :freq 100))"}));
        r.start();
        r.tick();
        QCOMPARE(r.set(r.at({0, 1, 0}), "200"), QString());   // patch is queued
        QCOMPARE(r.arm(r.root(), false), QString());          // then parked before the seal
        QCOMPARE(r.tick().events.size(), size_t(0));
        QCOMPARE(r.tick().events.size(), size_t(0));
        QCOMPARE(r.arm(r.root(), true), QString());
        QCOMPARE(freq(r.tick()), 200.0);
    }
    void deleteArmedRoot() {
        Rig r(docOf({"(run (play sine))", "(run (play noise))"}));
        r.start();
        QCOMPARE(r.tick().events.size(), size_t(2));
        QCOMPARE(r.del(r.root(0)), QString());
        QCOMPARE(r.tick().events.size(), size_t(1));
        r.session.undo();
        const Report x = r.tick();
        QCOMPARE(x.events.size(), size_t(2));
        QCOMPARE(x.events[0].instrument->key, QStringLiteral("sine"));       // original order restored
    }
    void crossRootTransactionIsAtomic() {
        Rig r(docOf({"(run (play sine :freq 100) (play sine :freq 101))", "(run (play sine :freq 200))"}));
        r.start();
        r.tick();
        // Move one Play across and break the destination in the same held group.
        QCOMPARE(r.move(r.at({1}), Place::into(r.root(1))), QString());
        QCOMPARE(r.del(r.at({0, 1, 0}, 1)), QString());
        Report x = r.tick();   // the first edit was already in flight
        x = r.tick();
        QCOMPARE(x.events.size(), size_t(3));
        QVERIFY(r.session.held(r.root(1)));
        QVERIFY(!r.session.held(r.root(0)));
        QCOMPARE(r.move(r.at({1}, 1), Place::into(r.root(0))), QString());   // joins the held group
        x = r.tick();
        QCOMPARE(x.events.size(), size_t(3));
        QVERIFY(r.session.held(r.root(0)));
        QCOMPARE(freq(x, 1), 200.0);
        r.session.restorePlaying();
        QVERIFY(!r.session.anyHeld());
        QCOMPARE(toScheme(r.session.draft(), r.root(1)), QStringLiteral("(run (play sine :freq 200) (play sine :freq 101))"));
        QCOMPARE(r.tick().events.size(), size_t(3));
        QCOMPARE(r.session.draft().nodes, r.session.playing().nodes);
    }
    void restoreRemovesDisplacedPieces() {
        Rig r(docOf({"(run (play sine :freq 100))"}));
        r.start();
        r.tick();
        const NodeId v = r.at({0, 1, 0});
        QCOMPARE(r.move(v, Place::canvas({500, 5})), QString());
        QCOMPARE(r.session.draft().roots.size(), 2);
        r.tick();
        r.session.restorePlaying(r.root());
        QCOMPARE(r.session.draft().roots.size(), 1);
        QCOMPARE(r.at({0, 1, 0}), v);
    }
    void rebindRequired() {
        Rig r(docOf({"(run (let ((x 1)) (do (+ x 0)) (let ((x 2)) (do))))"}));
        const NodeId sum = r.at({0, 1, 0}), inner = r.at({0, 2, 1});
        const Document before = r.session.draft();
        QVERIFY(!r.move(sum, Place::into(inner)).isEmpty());
        QCOMPARE(r.session.rebind(), QList<NodeId>{r.session.draft().at(sum).children[0]});
        QCOMPARE(r.session.draft().nodes, before.nodes);
        // The rule survives a stop on the canvas.
        QCOMPARE(r.move(sum, Place::canvas({0, 300})), QString());
        QVERIFY(!r.move(sum, Place::into(inner)).isEmpty());
        const Registry reg = r.session.registry();
        QCOMPARE(r.session.apply({"rebind", [=](Document &d) { return moveNode(d, reg, sum, Place::into(inner)); }, {}, true}), QString());
        QCOMPARE(r.session.bindings().value(r.session.draft().at(sum).children[0]), r.at({0, 2, 0, 0, 0}));
        // Moving inside the same scope never asks.
        QCOMPARE(r.move(sum, Place::into(r.at({0, 2}))), QString());
    }
    void scrubIsOneUndo() {
        Rig r(docOf({"(run (play sine :freq 100))"}));
        r.start();
        const NodeId v = r.at({0, 1, 0});
        for (int i = 1; i <= 50; ++i) QCOMPARE(r.set(v, QString::number(100 + i), "scrub"), QString());
        QCOMPARE(freq(r.tick()), 101.0);                    // one patch per tick
        QCOMPARE(freq(r.tick()), 150.0);
        r.session.undo();
        QCOMPARE(r.session.draft().at(v).value, QStringLiteral("100"));
        QVERIFY(!r.session.canUndo());
    }
    void positionNeverTouchesSound() {
        Rig r(docOf({"(run (play sine))"}));
        r.start();
        const quint64 rev = r.engine.revision();
        const NodeId run = r.root();
        QCOMPARE(r.session.apply({"move", [=](Document &d) { return setRootPosition(d, run, {50, 60}); }}), QString());
        QVERIFY(!r.session.dirty(run) && r.session.draft().root(run)->armed);
        r.tick();
        QCOMPARE(r.engine.revision(), rev);
        r.session.undo();
        QCOMPARE(r.session.draft().root(run)->x, 0.0);
    }
    void historyIsBounded() {
        Rig r(docOf({"(run (play sine :freq 100))"}));
        for (int i = 0; i < 260; ++i) { QCOMPARE(r.set(r.at({0, 1, 0}), QString::number(200 + i)), QString()); r.settle(); }
        int n = 0;
        while (r.session.canUndo()) { r.session.undo(); r.settle(); ++n; }
        QCOMPARE(n, 200);
    }

    // Automatic edits
    void rotationTrace() {
        for (bool first : {false, true}) {
            Rig r(evolving(first));
            r.session.setFrozen(false);
            r.start();
            for (double want : {100.0, 200.0, 300.0, 100.0}) QCOMPARE(freq(r.tick()), want);
            QCOMPARE(r.session.draft().nodes, r.session.playing().nodes);
        }
    }
    void manualEditWins() {
        Rig r(evolving());
        r.session.setFrozen(false);
        r.start();
        QCOMPARE(freq(r.tick()), 100.0);
        const NodeId first = r.at({0, 1, 0, 0, 0});
        QCOMPARE(r.set(first, "99"), QString());
        QCOMPARE(freq(r.tick()), 99.0);
        QCOMPARE(freq(r.tick()), 200.0);
        QCOMPARE(freq(r.tick()), 300.0);
        QCOMPARE(freq(r.tick()), 99.0);
    }
    void allowEditsOff() {
        Document d = evolving();
        d.allowEdits = false;
        Rig r(d);
        r.session.setFrozen(false);
        r.start();
        for (int i = 0; i < 4; ++i) QCOMPARE(freq(r.tick()), 100.0);
        r.session.setAllowEdits(true);
        QCOMPARE(freq(r.tick()), 100.0);
        QCOMPARE(freq(r.tick()), 200.0);
    }
    void protectedDragWins() {
        Rig r(evolving());
        r.session.setFrozen(false);
        r.start();
        r.tick();
        r.session.setPickup({r.root()});
        for (int i = 0; i < 3; ++i) QCOMPARE(freq(r.tick()), 100.0);
        r.session.setPickup({});
        QCOMPARE(freq(r.tick()), 200.0);
    }
    void freezeThenUndoRestoresIdentities() {
        Document d = evolving();
        Rig r(d);
        const QList<NodeId> original = r.session.draft().at(r.at({0, 1, 0, 0})).children;
        r.session.setFrozen(false);
        r.start();
        for (int i = 0; i < 5; ++i) r.tick();
        QVERIFY(r.session.draft().at(r.at({0, 1, 0, 0})).children != original);
        QCOMPARE(r.session.undoLabel(), QStringLiteral("automatic edits"));
        r.session.undo();                                    // one step for the whole evolution, and it freezes
        QVERIFY(r.session.frozen());
        QCOMPARE(r.session.draft().at(r.at({0, 1, 0, 0})).children, original);
        QVERIFY(!r.session.canUndo());
        for (int i = 0; i < 3; ++i) QCOMPARE(freq(r.tick()), 100.0);
    }
    void staleEditIsRebased() {
        // The engine applies a rotation the session has not heard about yet.
        Rig r(evolving());
        r.session.setFrozen(false);
        r.start();
        r.session.handle(r.engine.seal());
        const Report unseen = r.engine.seal();               // rotation applied, report delayed
        QCOMPARE(unseen.deltas.size(), size_t(1));
        const NodeId third = r.at({0, 1, 0, 0, 2});
        QCOMPARE(r.set(third, "333"), QString());            // based on the old revision
        r.session.handle(unseen);
        r.tick();                                            // refused, rebased, resent
        r.tick();
        QVERIFY(!r.session.dirty(r.root()));
        QCOMPARE(r.session.draft().at(third).value, QStringLiteral("333"));
        QCOMPARE(r.session.draft().nodes, r.session.playing().nodes);
        QSet<double> heard;
        for (int i = 0; i < 3; ++i) heard.insert(freq(r.tick()));
        QCOMPARE(heard, (QSet<double>{100, 200, 333}));
    }
    void conflictsResolveInOrder() {
        Document d = docOf({"(run (play sine :freq (at (list 100 200 300) 0) :dur 0.1 :amp 0.2))"});
        d.allowEdits = true;
        const NodeId run = d.roots[0].id, list = nodeAtPath(d, run, {0, 1, 0, 0}), a = d.at(list).children[0], b = d.at(list).children[1],
                     dur = nodeAtPath(d, run, {0, 2, 0}), amp = nodeAtPath(d, run, {0, 3, 0});
        addTarget(d, run, "(rotate ? 1)", {list});
        addTarget(d, run, "(swap ? ?)", {a, b});             // inside the rotated list: rejected whole
        addTarget(d, run, "(swap ? ?)", {dur, b});           // one side clashes: rejected whole
        addTarget(d, run, "(swap ? ?)", {dur, amp});         // disjoint: accepted
        addTarget(d, run, "(rotate ? 1)", {list});           // same target: first wins
        Rig r(d);
        QVERIFY(r.problems.isEmpty());
        r.session.setFrozen(false);
        r.start();
        r.tick();
        const Report x = r.tick();
        QCOMPARE(x.deltas.size(), size_t(2));
        QCOMPARE(freq(x), 200.0);
        QCOMPARE(x.events[0].control("dur"), 0.2);
        QCOMPARE(x.events[0].control("amp"), 0.1);
        int skipped = 0;
        for (const Diagnostic &g : x.diagnostics) skipped += g.message.startsWith("Edit skipped");
        QCOMPARE(skipped, 3);
        QCOMPARE(r.session.draft().nodes, r.session.playing().nodes);
        QCOMPARE(r.at({0, 2, 0}), amp);                      // identities travelled with the numbers
    }
    void swapMustFitAndTargetsMustExist() {
        Document d = docOf({"(run (when (zmod clock 1) (play sine :amp 0.2)))", "(run (play sine :freq 440))"});
        d.allowEdits = true;
        const NodeId run = d.roots[0].id;
        const NodeId one = nodeAtPath(d, run, {0, 0, 1}), amp = nodeAtPath(d, run, {0, 1, 1, 0});
        addTarget(d, run, "(swap ? ?)", {one, amp});         // 0.2 is not a whole number
        addTarget(d, run, "(rotate ? 1)", {QUuid::createUuid()});
        addTarget(d, run, "(swap ? ?)", {amp, nodeAtPath(d, d.roots[1].id, {0, 1, 0})});  // another root
        Rig r(d);
        QVERIFY(r.problems.isEmpty());
        r.session.setFrozen(false);
        r.start();
        for (int i = 0; i < 3; ++i) { const Report x = r.tick(); QCOMPARE(x.events.size(), size_t(2)); QVERIFY(x.deltas.empty()); }
    }
    void globalLimits() {
        QList<QByteArray> src;
        for (int i = 0; i < 5; ++i) src << "(run" + QByteArray(" (play sine)").repeated(i == 4 ? 1 : 30) + ")";
        src.insert(4, "(run" + QByteArray(" (play sine)").repeated(9) + ")");
        Rig r(docOf(src));
        r.start();
        const Report x = r.tick();
        QCOMPARE(x.events.size(), size_t(121));              // 4x30 + the last 1; the 9 did not fit
        QCOMPARE(x.diagnostics.size(), 1);
        SilentBackend b;
        const auto ok = b.dispatch(x.events, 0, 0, 0);
        QCOMPARE(std::count(ok.begin(), ok.end(), true), 64);
        QCOMPARE(b.dropped(), quint64(57));
        b.pump(1000000000);
        QCOMPARE(b.voices(), 0);
    }
    void failingRootLeavesOthersAlone() {
        Rig r(docOf({"(run (play sine) (play sine :freq (/ 1 (mod clock 2))))", "(run (play noise))"}));
        r.start();
        Report x = r.tick();
        QCOMPARE(x.events.size(), size_t(1));                // nothing leaks from the failed root
        QCOMPARE(x.diagnostics.size(), 1);
        x = r.tick();
        QCOMPARE(x.events.size(), size_t(3));
    }
    void randomStableAcrossUnrelatedEdits() {
        Rig r(docOf({"(run (play sine :freq (rand 100 1000)) (play noise :freq 300))"})), s(r.session.draft());
        r.start(); s.start();
        QCOMPARE(r.set(r.at({1, 1, 0}), "500"), QString());
        for (int i = 0; i < 6; ++i) { const double a = freq(r.tick()), b = freq(s.tick()); QCOMPARE(a, b); QVERIFY(a >= 100 && a < 1000); }
    }
    void saveMidPerformanceRestoresTrace() {
        Rig r(evolving());
        r.session.setFrozen(false);
        r.start();
        r.tick(); r.tick();
        ViewState v;
        QString why;
        const auto p = loadProject(saveProject(r.session.project(v)), &why);
        QVERIFY2(p, qPrintable(why));
        Rig a(p->doc), b(p->doc);
        QVERIFY(a.session.frozen());                         // reopened projects never evolve by themselves
        for (Rig *x : {&a, &b}) { x->session.setFrozen(false); x->start(); }
        for (int i = 0; i < 8; ++i) QCOMPARE(freq(a.tick()), freq(b.tick()));
    }
    void recoveryNeverArms() {
        Rig r(docOf({"(run (play sine :freq 100))"}));
        r.start();
        r.tick();
        QCOMPARE(r.del(r.at({0, 1, 0})), QString());
        r.tick();
        QString why;
        const auto p = loadProject(saveProject(r.session.project({})), &why);
        QVERIFY2(p && p->recovery, qPrintable(why));
        Rig s(Document{});
        QCOMPARE(s.session.load(*p).size(), 1);
        s.settle();
        QVERIFY(s.session.hasRecovery() && !s.session.draft().roots[0].armed);
        s.session.restoreRecovery();
        s.settle();
        QCOMPARE(toScheme(s.session.draft(), s.root()), QStringLiteral("(run (play sine :freq 100))"));
        QVERIFY(!s.session.draft().roots[0].armed);
        s.engine.start();
        QCOMPARE(s.tick().events.size(), size_t(0));
    }

    // Time
    void millionTicks() {
        TickClock c;
        c.reset(137, 7);
        for (int i = 0; i < 1000000; ++i) c.advance();
        // 1e6 * 60 / 959 seconds, in exact integer nanoseconds.
        const qint64 exact = (1000000LL * 60 * 1000000000LL + 479) / 959;
        QVERIFY(std::llabs(qint64(std::llround(c.onset() * 1e9)) - exact) < 1000);
    }
    void tempoChangesIntegrate() {
        TickClock c;
        c.reset(120, 4);
        c.advance(4);
        c.setBpm(60);
        QCOMPARE(c.onset(), 0.5);
        QCOMPARE(c.onset(1), 0.75);
        c.advance(4);
        c.setBpm(240);
        c.advance(8);
        QCOMPARE(c.onset(), 2.0);
        // Many changes stay accurate too.
        c.reset(120, 4);
        long double exact = 0;
        int bpm = 120;
        for (int i = 0; i < 200000; ++i) { exact += 60.0L / (bpm * 4); c.advance(); bpm = 20 + (i * 37) % 281; c.setBpm(bpm); }
        QVERIFY(std::fabs(double(exact - (long double)c.onset())) < 1e-6);
    }
    void ntpExample() {
        const quint64 t = ntpFromUnixNs(1700000000250000000);
        QCOMPARE(quint32(t >> 32), 3908988800u);
        QCOMPARE(quint32(t), 1073741824u);
        QCOMPARE(quint32(ntpFromUnixNs(2085978496LL * 1000000000) >> 32), 0u);   // 2036 rollover
    }
    void schedulerDeadlines() {
        Loop l("(run (play sine))");
        const qint64 t0 = l.time.steady;
        QVERIFY(l.core.start());
        l.advanceMs(1000);
        QVERIFY(l.backend.onsets.size() >= 8);
        for (size_t i = 0; i < l.backend.onsets.size(); ++i) QCOMPARE(l.backend.onsets[i], t0 + 100000000 + qint64(i) * 125000000);
        QCOMPARE(l.core.stats().omitted, quint64(0));
    }
    void schedulerSkipsAfterStall() {
        Loop l("(run (play sine))");
        QVERIFY(l.core.start());
        l.advanceMs(300);
        const size_t before = l.backend.onsets.size();
        l.time.pass(900000000);                              // stalled for 0.9 s
        l.core.step();
        l.advanceMs(500);
        quint64 omitted = 0, last = 0;
        for (const Report &r : l.reports) { if (last || r.tick) QVERIFY(r.tick > last || r.tick == 0); last = r.tick; omitted += r.omitted; }
        QCOMPARE(omitted, quint64(6));                       // ticks 3 to 8; no burst of old notes
        QCOMPARE(l.core.stats().omitted, omitted);
        QVERIFY(l.backend.onsets.size() - before <= 5);
        for (qint64 o : l.backend.onsets) QCOMPARE((o - l.backend.onsets[0]) % 125000000, 0);
    }
    void schedulerClockJumpAndSleep() {
        for (int kind = 0; kind < 2; ++kind) {
            Loop l("(run (play sine))");
            QVERIFY(l.core.start());
            l.advanceMs(200);
            if (kind) l.time.pass(3000000000); else l.time.wall += 60000000;
            l.core.step();
            QCOMPARE(l.backend.panics, 1);
            QVERIFY(!l.reports.empty());
            QVERIFY(l.core.state() == SchedulerCore::State::Fault || l.core.state() == SchedulerCore::State::Stopped);
            const size_t n = l.backend.onsets.size();
            l.advanceMs(500);
            QCOMPARE(l.backend.onsets.size(), n);
        }
        Loop l("(run (play sine))");                         // a 40 ms correction is ridden out
        QVERIFY(l.core.start());
        l.advanceMs(200);
        l.time.wall += 40000000;
        l.advanceMs(300);
        QCOMPARE(l.core.state(), SchedulerCore::State::Running);
    }
    void schedulerStopAndFault() {
        Loop l("(run (play sine))");
        QVERIFY(l.core.start());
        l.advanceMs(200);
        l.backend.quiet = false;
        l.core.stop();
        QCOMPARE(l.core.state(), SchedulerCore::State::Stopping);
        QVERIFY(!l.core.start());                            // no restart until the server has confirmed silence
        l.advanceMs(20);
        l.backend.quiet = true;
        l.advanceMs(2);
        QCOMPARE(l.core.state(), SchedulerCore::State::Stopped);
        QVERIFY(l.core.start());
        l.advanceMs(200);
        QCOMPARE(l.reports.back().tick < 3, true);           // time starts again from zero
        l.backend.why = "gone"; l.backend.up = false;
        l.core.step();
        QCOMPARE(l.core.state(), SchedulerCore::State::Fault);
        QVERIFY(!l.core.start());
        l.backend.why.clear(); l.backend.up = true;
        l.core.step();
        QCOMPARE(l.core.state(), SchedulerCore::State::Stopped);   // recovered, and silent
    }
    void schedulerFaultsWhenUiStalls() {
        Loop l("(run (play sine))");
        l.core.publish = [](Report) { return false; };
        QVERIFY(l.core.start());
        l.advanceMs(300);
        QVERIFY(l.core.state() != SchedulerCore::State::Running);
    }
    void threadedSchedulerRuns() {
        Session s;
        Scheduler sch(std::make_unique<SilentBackend>());
        s.send = [&](EngineMessage m) { QVERIFY(sch.post(std::move(m))); };
        s.setAsync(true);
        sch.start();
        QList<quint64> ticks;
        const auto drain = [&] { Report r; while (sch.take(r)) { if (r.kind == Report::Tick && !r.events.empty()) ticks << r.tick; s.handle(r); } };
        QObject::connect(&sch, &Scheduler::reportsReady, &s, drain);
        Project p;
        p.doc = docOf({kA});
        p.doc.bpm = 300; p.doc.tpb = 8;                      // 25 ms ticks
        s.load(p);
        QTRY_VERIFY(s.settled());
        sch.play();
        QTRY_VERIFY(ticks.size() >= 3);
        const NodeId play = nodeAtPath(s.draft(), s.draft().roots[0].id, {0, 1}), dst = nodeAtPath(s.draft(), s.draft().roots[0].id, {1});
        const Registry reg = s.registry();
        QCOMPARE(s.apply({"move", [=](Document &d) { return moveNode(d, reg, play, Place::into(dst)); }}), QString());
        ticks.clear();
        QTRY_VERIFY(ticks.size() >= 8);
        for (int i = 4; i < ticks.size(); ++i) QCOMPARE(ticks[i] % 3, quint64(0));
        sch.halt();
        QTRY_COMPARE(sch.state(), SchedulerCore::State::Stopped);
        QTest::qWait(60);
        const auto n = ticks.size();
        QTest::qWait(150);
        QCOMPARE(ticks.size(), n);
    }
};
QTEST_GUILESS_MAIN(TestRuntime)
#include "test_runtime.moc"
