// Totems that hear, share with, wake, trade with and stand on each other.
#include "helpers.h"

static QList<double> freqs(const Report &r) { QList<double> o; for (const PlayEvent &e : r.events) o << e.control("freq"); return o; }
static QStringList errors(const Session &s, const NodeId &root) { QStringList o; for (const Diagnostic &d : s.diagnostics(root)) if (d.error) o << d.message; return o; }
static QStringList said(const Report &r) { QStringList o; for (const Diagnostic &d : r.diagnostics) o << d.message; return o; }
// The playing document and the engine must always tell the same story.
static void sound(const Session &s) {
    for (const Document *d : {&s.draft(), &s.playing()}) {
        QSet<NodeId> owned;
        for (const Root &r : d->roots) { QVERIFY(d->has(r.id)); QVERIFY(!owned.contains(r.id)); owned.insert(r.id); }
        for (auto it = d->nodes.cbegin(); it != d->nodes.cend(); ++it)
            for (const NodeId &c : it->children) { QVERIFY(d->has(c)); QVERIFY(!owned.contains(c)); owned.insert(c); QCOMPARE(d->parent(c), it.key()); }
        QCOMPARE(owned.size(), d->nodes.size());
    }
}
static const char *kNotes = "(run (play sine :freq (at (list 100 200 300) clock)))";

class TestBetween : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void hearsTheTickBefore() {
        // Whatever the order of the two, the listener answers one tick later.
        const QByteArray caller = "(run (when (zmod clock 4) (play pulse)))", answer = "(run (when (heard (target call)) (play sine :freq 500)))";
        for (int first = 0; first < 2; ++first) {
            Rig r(linked(first ? QList<QByteArray>{answer, caller} : QList<QByteArray>{caller, answer}, {{"call", {first}}}));
            r.start();
            for (int i = 0; i < 12; ++i) QCOMPARE(freqs(r.tick()).contains(500), i % 4 == 1);
        }
        Rig r(linked({"(run (when (zmod clock 4) (play pulse)))", "(run (play sine :freq (+ 100 (since (target call)))))"}, {{"call", {0}}}));
        r.start();
        QList<double> heard;
        for (int i = 0; i < 6; ++i) heard << freqs(r.tick()).last();
        QCOMPARE(heard[0], 18000.0);                                 // a million: not yet, and held at the limit
        QCOMPARE(heard.mid(1), (QList<double>{101, 102, 103, 104, 101}));
        // A parked totem is not heard, nor one that has nothing to say.
        r.arm(r.root(), false);
        for (int i = 0; i < 8; ++i) { const Report t = r.tick(); QVERIFY(t.events.size() == 1); }
        r.engine.stop();
        r.engine.start();
        QCOMPARE(freqs(r.tick()).last(), 18000.0);                   // starting again forgets
    }
    void namesReachThroughTheGround() {
        const QByteArray gives = "(run (share ((root (at (list 100 200) clock)) (chord (list root (* root 2))))))", takes = "(run (play sine :freq (at chord 1)))";
        for (int first = 0; first < 2; ++first) {                    // no delay, in either order, and armed or not
            Document d = docOf(first ? QList<QByteArray>{takes, gives} : QList<QByteArray>{gives, takes});
            d.roots[first].armed = false;
            Rig r(d);
            QVERIFY2(r.problems.isEmpty(), qPrintable(r.problems.join("; ")));
            r.start();
            QCOMPARE(freqs(r.tick()), QList<double>{200});
            QCOMPARE(freqs(r.tick()), QList<double>{400});
        }
        // A name inside wins over one from the ground.
        Rig in(docOf({"(run (share ((x 100))))", "(run (let ((x 300)) (play sine :freq x)) (play sine :freq x))"}));
        in.start();
        QCOMPARE(freqs(in.tick()), (QList<double>{300, 100}));
        // The same random number for everyone.
        Rig dice(docOf({"(run (share ((n (rand 100 900)))))", "(run (play sine :freq n) (play sine :freq n))", "(run (play sine :freq n))"}));
        dice.start();
        const QList<double> thrown = freqs(dice.tick());
        QVERIFY(thrown.size() == 3 && thrown[0] == thrown[1] && thrown[1] == thrown[2]);
    }
    void sharedNamesFollowEdits() {
        Rig r(docOf({"(run (share ((x 100))))", "(run (play sine :freq x))"}));
        r.start();
        QCOMPARE(freqs(r.tick()), QList<double>{100});
        QVERIFY(r.set(r.at({0, 0, 0, 1}), "250").isEmpty());
        QCOMPARE(freqs(r.tick()), QList<double>{250});
        const NodeId decl = r.at({0, 0, 0, 0});
        QVERIFY(r.session.apply({"rename", [=](Document &d) { return renameDeclaration(d, decl, "root"); }}).isEmpty());
        QCOMPARE(r.session.draft().at(r.at({0, 1, 0}, 1)).value, "root");         // and every use of it
        QCOMPARE(freqs(r.tick()), QList<double>{250});
        // An unfinished value, then a missing name: what was playing goes on.
        QVERIFY(r.del(r.at({0, 0, 0, 1})).isEmpty());
        QCOMPARE(freqs(r.tick()), QList<double>{250});
        QVERIFY(r.session.held(r.root()));
        r.session.undo();
        QVERIFY(r.del(r.root()).isEmpty());
        QCOMPARE(freqs(r.tick()), QList<double>{250});
        QVERIFY(errors(r.session, r.root()).contains("Nothing here is named 'root'"));
        r.session.undo();
        QVERIFY(!r.session.anyHeld());
        QCOMPARE(freqs(r.tick()), QList<double>{250});
        sound(r.session);
    }
    void sharedNamesAreChecked() {
        const auto why = [](const QList<QByteArray> &s, int root = 0) { const Document d = docOf(s); QStringList o; for (const Diagnostic &x : compileRoot(d, d.roots[root].id, Registry::builtin()).diagnostics) if (x.error) o << x.message; return o.join("; "); };
        QVERIFY(why({"(run (share ((a (+ b 1)) (b (* a 2)))))"}).contains("depend on itself"));
        QVERIFY(why({"(run (share ((a (+ a 1)))))"}).contains("depend on itself"));
        QVERIFY(why({"(run (share ((a b))))", "(run (share ((b a))))"}, 1).contains("depend on itself"));
        QVERIFY(why({"(run (when true (share ((a 1)))))"}).contains("directly inside"));
        QVERIFY(why({"(run (share ((f (lambda (x) x)))))"}).contains("cannot be shared"));
        QCOMPARE(why({"(run (share ((a 1))))", "(run (share ((a 2))))"}, 0), QString());
        QVERIFY(why({"(run (share ((a 1))))", "(run (share ((a 2))))"}, 1).contains("already shared"));
        // A project may use the new words as names.
        QCOMPARE(why({"(run (let ((heard 1) (below 2) (park 3)) (play sine :freq (+ heard (+ below park)))))"}), QString());
        // A value that fails takes only those who use it.
        Rig r(docOf({"(run (share ((bad (at (list) 0)))))", "(run (play sine :freq bad))", "(run (play sine :freq 300))"}));
        r.start();
        const Report t = r.tick();
        QCOMPARE(freqs(t), QList<double>{300});
        QVERIFY(said(t).contains("The list is empty") && said(t).contains("'bad' has no value now"));
        // Clearing up a doubled name makes the second one good without touching it.
        Rig two(docOf({"(run (share ((a 100))))", "(run (share ((a 200))) (play sine :freq a))"}));
        QVERIFY(!errors(two.session, two.root(1)).isEmpty());
        two.del(two.root());
        two.settle();
        QVERIFY(errors(two.session, two.root()).isEmpty());
    }
    void wakesAndParks() {
        Document d = linked({"(run (when (= clock 2) (wake (target other))) (when (= clock 5) (park (target other))))", kNotes}, {{"other", {1}}});
        d.allowEdits = true;
        d.roots[1].armed = false;
        Rig r(d);
        r.start();
        for (int i = 0; i < 4; ++i) QVERIFY(r.tick().events.empty());                 // frozen
        r.engine.stop();
        r.session.setFrozen(false);
        r.start();
        QCOMPARE(r.hits(10), (QList<quint64>{3, 4, 5}));
        QVERIFY(!r.session.draft().roots[1].armed);
        r.session.undo();                                                            // automatic edits are one step
        QVERIFY(!r.session.draft().roots[1].armed && r.session.frozen());
        // One that the performer has in hand is left alone.
        r.engine.stop();
        r.session.setFrozen(false);
        r.session.setPickup({r.root(1)});
        r.start();
        QCOMPARE(r.hits(8), QList<quint64>());
    }
    void tradesBetweenTotems() {
        Document d = linked({"(run (when (= clock 1) (trade (target a) (target b))) (play sine :freq (at (list 100 200 300) clock)))", "(run (play sine :freq (+ 1 (at (list 1000 2000) clock))))"},
                            {{"a", {0, 1, 1, 0, 0}}, {"b", {1, 0, 1, 0, 1, 0}}});
        d.allowEdits = true;
        Rig r(d);
        r.session.setFrozen(false);
        r.start();
        QCOMPARE(freqs(r.tick()), (QList<double>{100, 1001}));
        QCOMPARE(freqs(r.tick()), (QList<double>{200, 2001}));
        QCOMPARE(freqs(r.tick()), (QList<double>{1000, 301}));
        QCOMPARE(freqs(r.tick()), (QList<double>{2000, 101}));
        sound(r.session);
        QCOMPARE(toScheme(r.session.draft(), r.root(1)), "(run (play sine :freq (+ 1 (at (list 100 200 300) clock))))");
        // Both can be edited afterwards, and what is played is what is shown.
        QVERIFY(r.set(r.at({0, 1, 0, 1, 0, 0}, 1), "700").isEmpty());
        r.tick();
        r.tick();
        QCOMPARE(freqs(r.tick()), (QList<double>{1000, 701}));
        r.session.undo();
        r.session.undo();                                                            // the trade itself
        sound(r.session);
        QCOMPARE(toScheme(r.session.draft(), r.root(1)), "(run (play sine :freq (+ 1 (at (list 1000 2000) clock))))");
        QCOMPARE(freqs(r.tick()).size(), 2);
    }
    void aHandoverIsCalledAheadAndLandsOnItsTick() {
        const auto made = [](const QByteArray &ahead) {
            Document d = linked({"(run (when (= (mod clock 16) 2) (handover (target a) (target b) " + ahead + ")) (play sine :freq (at (list 100 200) 0)))", "(run (play sine :freq (at (list 1000 2000) 0)))"},
                                {{"a", {0, 1, 1, 0, 0}}, {"b", {1, 0, 1, 0, 0}}});
            d.allowEdits = true;
            return d;
        };
        Rig r(made("4"));
        r.session.setFrozen(false);
        r.start();
        for (quint64 t = 0; t < 6; ++t) {
            const Report x = r.tick();
            QCOMPARE(freqs(x), (QList<double>{100, 1000}));                          // nothing changes on the way
            QVERIFY(x.deltas.empty());
            QCOMPARE(x.coming.size(), size_t(t >= 2));
            if (t >= 2) QVERIFY(x.coming[0].since == 2 && x.coming[0].due == 6);
        }
        const Report landed = r.tick();
        QCOMPARE(freqs(landed), (QList<double>{1000, 100}));
        QVERIFY(landed.deltas.size() == 1 && landed.coming.empty());
        sound(r.session);
        // Freezing, or parking the one who called it, calls it off.
        for (int i = 0; i < 12; ++i) r.tick();                                       // called again at 18
        r.session.setFrozen(true);
        for (int i = 0; i < 6; ++i) { const Report x = r.tick(); QVERIFY(x.coming.empty() && x.deltas.empty()); }
        Rig p(made("4"));
        p.session.setFrozen(false);
        p.start();
        for (int i = 0; i < 4; ++i) p.tick();
        QVERIFY(p.arm(p.root(), false).isEmpty());
        for (int i = 0; i < 6; ++i) QVERIFY(p.tick().deltas.empty());
        // Calling it on every tick on the way does not pile them up.
        Document each = linked({"(run (handover (target a) (target b) 4) (play sine :freq (at (list 100 200) 0)))", "(run (play sine :freq (at (list 1000 2000) 0)))"}, {{"a", {0, 1, 1, 0, 0}}, {"b", {1, 0, 1, 0, 0}}});
        each.allowEdits = true;
        Rig e(each);
        e.session.setFrozen(false);
        e.start();
        QList<quint64> at;
        for (int i = 0; i < 13; ++i) { const Report x = e.tick(); QVERIFY(x.coming.size() <= 1); if (!x.deltas.empty()) at << x.tick; }
        QCOMPARE(at, (QList<quint64>{4, 8, 12}));
        // A tick that is dropped takes only its own requests with it.
        Rig s(made("4"));
        s.session.setFrozen(false);
        s.start();
        for (int i = 0; i < 4; ++i) s.tick();
        s.engine.dropProposals();
        QCOMPARE(s.engine.coming().size(), size_t(1));
        Rig z(made("(- clock 2)"));                                                  // 0 ticks ahead
        z.session.setFrozen(false);
        z.start();
        z.tick(); z.tick();
        const Report zero = z.tick();
        QVERIFY(said(zero).join("; ").contains("from 1 to 1024") && zero.coming.empty());
    }
    void refusesATradeThatWouldNotMakeSense() {
        const auto after = [](const QList<QByteArray> &s, const QHash<QString, QList<int>> &aims) {
            Document d = linked(s, aims);
            d.allowEdits = true;
            Rig r(d);
            r.session.setFrozen(false);
            r.start();
            const QString was = toScheme(r.session.draft(), r.root(1));
            r.tick();
            const Report t = r.tick();
            [&] { QCOMPARE(toScheme(r.session.draft(), r.root(1)), was); sound(r.session); }();
            return said(t).join("; ");
        };
        const QByteArray go = "(run (when (= clock 0) (trade (target a) (target b))) (play sine :freq (at (list 100 200) clock)))";
        QVERIFY(after({go, "(run (let ((x 5)) (play sine :freq (at (list x 300) clock))))"}, {{"a", {0, 1, 1, 0, 0}}, {"b", {1, 0, 1, 1, 0, 0}}}).contains("uses a name"));
        QVERIFY(after({go, "(run (play sine :freq (at (at (list (list 1 2) (list 3 4)) 0) 0)))"}, {{"a", {1, 0, 1, 0, 0, 0}}, {"b", {1, 0, 1, 0, 0, 0, 1}}}).contains("inside the other"));
        // Its own names may travel.
        Document d = linked({go, "(run (play sine :freq (at (list (let ((y 7)) (* y 100)) 300) 0)))"}, {{"a", {0, 1, 1, 0, 0}}, {"b", {1, 0, 1, 0, 0}}});
        d.allowEdits = true;
        Rig r(d);
        r.session.setFrozen(false);
        r.start();
        r.tick();
        QCOMPARE(freqs(r.tick()), (QList<double>{300, 100}));
        QCOMPARE(freqs(r.tick()), (QList<double>{700, 100}));
    }
    void aTradeMeetsAnEditInFlight() {
        // The performer's edit leaves before the trade lands: it is redone on top, and nothing is in two places.
        Document d = linked({"(run (when (= clock 0) (trade (target a) (target b))) (play sine :freq (at (list 100 200) clock)))", "(run (play sine :freq (at (list 1000 2000) clock) :amp 0.1))"},
                            {{"a", {0, 1, 1, 0, 0}}, {"b", {1, 0, 1, 0, 0}}});
        d.allowEdits = true;
        Rig r(d);
        r.session.setFrozen(false);
        r.start();
        r.tick();
        std::vector<EngineMessage> late;
        const auto direct = r.session.send;
        r.session.send = [&](EngineMessage m) { late.push_back(std::move(m)); };
        QVERIFY(r.set(r.at({0, 2, 0}, 1), "0.2").isEmpty());
        const Report t = r.engine.seal();                                            // trades without knowing
        QCOMPARE(t.deltas.size(), size_t(1));
        r.session.send = direct;
        r.session.handle(t);
        for (EngineMessage &m : late) r.engine.post(std::move(m));
        r.tick();
        r.tick();
        sound(r.session);
        QCOMPARE(toScheme(r.session.draft(), r.root(1)), "(run (play sine :freq (at (list 100 200) clock) :amp 0.2))");
        QCOMPARE(toScheme(r.session.playing(), r.root(1)), toScheme(r.session.draft(), r.root(1)));
        const Report last = r.tick();
        QCOMPARE(freqs(last), (QList<double>{1000, 100}));
        QCOMPARE(last.events[1].control("amp"), 0.2);
    }
    void aSecondEditSurvivesTheFirstBeingRedone() {
        Document d = linked({"(run (when (= clock 0) (rotate (target l) 1)) (play sine :freq (at (list 100 200) 0) :amp 0.1 :dur 0.1))"}, {{"l", {0, 1, 1, 0, 0}}});
        d.allowEdits = true;
        Rig r(d);
        r.session.setFrozen(false);
        r.start();
        r.tick();
        std::vector<EngineMessage> late;
        const auto direct = r.session.send;
        r.session.send = [&](EngineMessage m) { late.push_back(std::move(m)); };
        QVERIFY(r.set(r.at({1, 2, 0}), "0.2").isEmpty());                              // on its way
        QVERIFY(r.set(r.at({1, 3, 0}), "0.5").isEmpty());                              // waiting behind it
        const Report t = r.engine.seal();
        QCOMPARE(t.deltas.size(), size_t(1));
        r.session.send = direct;
        r.session.handle(t);
        for (EngineMessage &m : late) r.engine.post(std::move(m));
        for (int i = 0; i < 3; ++i) r.tick();
        const Report last = r.tick();
        QCOMPARE(last.events[0].control("amp"), 0.2);
        QCOMPARE(last.events[0].control("dur"), 0.5);
        QCOMPARE(last.events[0].control("freq"), 200.0);
        QCOMPARE(toScheme(r.session.draft(), r.root()), toScheme(r.session.playing(), r.root()));
    }
    void rotatesInAnotherTotem() {
        Document d = linked({"(run (when (zmod clock 2) (rotate (target l) 1)))", "(run (play sine :freq (at (list 100 200 300) 0)))"}, {{"l", {1, 0, 1, 0, 0}}});
        d.allowEdits = true;
        Rig r(d);
        r.session.setFrozen(false);
        r.start();
        QList<double> got;
        for (int i = 0; i < 6; ++i) got << freqs(r.tick());
        QCOMPARE(got, (QList<double>{100, 200, 200, 300, 300, 100}));
    }
    void standsOnAnother() {
        // Listed upside down: the one on top still hears the one beneath at once.
        Rig r(docOf({"(run (when (below) (play sine :freq 500)))", "(run (when (zmod clock 3) (play pulse)))", "(run (when (below) (play sine :freq 900)))"}));
        const auto stack = [&](int up, int down) { const NodeId a = r.root(up), b = r.root(down); return r.session.apply({"stack", [=](Document &d) { return stackRoot(d, a, b); }}); };
        r.start();
        QCOMPARE(r.tick().events.size(), size_t(1));                                  // not standing on anything
        QVERIFY(stack(0, 1).isEmpty());
        QVERIFY(stack(2, 1).isEmpty());                                              // goes on top of the pole
        QCOMPARE(r.session.draft().roots[2].on, r.root(0));
        QVERIFY(!stack(1, 0).isEmpty() && !stack(0, 2).isEmpty() && !stack(0, 0).isEmpty());
        for (int i = 1; i < 7; ++i) QCOMPARE(r.tick().events.size(), size_t(i % 3 ? 0 : 3));
        // Taking out the middle one lets the top settle onto the base.
        QVERIFY(r.del(r.root(0)).isEmpty());
        QCOMPARE(r.session.draft().roots[1].on, r.root(0));
        r.tick(); r.tick();
        QCOMPARE(r.tick().events.size(), size_t(2));
        r.session.undo();
        QCOMPARE(poleFrom(r.session.draft(), r.root(1)).size(), 3);
        // Moving it to a place of its own takes it off.
        const NodeId top = r.root(2);
        QVERIFY(r.move(top, Place::canvas({900, 0})).isEmpty());
        QVERIFY(r.session.draft().root(top)->on.isNull());
        // The pole is saved.
        QString why;
        const auto back = loadProject(saveProject(r.session.project({})), &why);
        QVERIFY2(back, qPrintable(why));
        QCOMPARE(back->doc.roots, r.session.draft().roots);
        QByteArray bent = saveProject(r.session.project({}));
        bent.replace("\"on\": \"" + r.root(1).toByteArray(QUuid::WithoutBraces), "\"on\": \"" + r.root(0).toByteArray(QUuid::WithoutBraces));
        QVERIFY(!loadProject(bent, &why));
    }
    void namesInAPoleStayInIt() {
        Rig r(docOf({"(run (play pulse))", "(run (share ((x 100))))", "(run (play sine :freq x))", "(run (share ((x 700))))"}));
        r.start();
        QCOMPARE(freqs(r.tick()).last(), 100.0);
        const QList<NodeId> id{r.root(0), r.root(1), r.root(2), r.root(3)};
        const auto stack = [&](const NodeId &a, const NodeId &b) { return r.session.apply({"stack", [=](Document &d) { return stackRoot(d, a, b); }, {}, true}); };
        QVERIFY(stack(id[1], id[0]).isEmpty());                                       // now it shares only upwards
        QCOMPARE(freqs(r.tick()).last(), 700.0);
        QVERIFY(stack(id[2], id[1]).isEmpty());
        QCOMPARE(freqs(r.tick()).last(), 100.0);
        r.session.undo();
        QCOMPARE(freqs(r.tick()).last(), 700.0);
    }
};
QTEST_GUILESS_MAIN(TestBetween)
#include "test_between.moc"
