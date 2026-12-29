#include "helpers.h"
#include "core/evaluate.h"
#include "core/project.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <cmath>

// Evaluate one expression as the frequency-free value of a wide-range control.
struct Eval {
    RootOutput out;
    double value = std::nan("");
};
static Registry wide() {
    Registry r = Registry::builtin();
    auto d = std::make_shared<InstrumentDef>(InstrumentDef{"probe", "probe_v1", "probe_v1.scsyndef", 9, {{"v", 0, -1e300, 1e300, ""}}});
    r.add(d);
    return r;
}
static Eval evalExpr(const QByteArray &expr, quint64 tick = 0, quint64 seed = 0, QString *staticError = nullptr) {
    const Document d = docOf({"(run (play probe :v " + expr + "))"});
    const RootCheck c = compileRoot(d, d.roots[0].id, wide());
    Eval e;
    if (!c.ok) { if (staticError) *staticError = c.diagnostics.value(0).message; e.out.ok = false; return e; }
    Evaluator ev;
    e.out = ev.run(*c.program, *c.program->initial, {seed, tick, tick / 4.0, tick * 0.125, 120, 4}, true);
    if (!e.out.events.empty()) e.value = e.out.events[0].controls[0];
    return e;
}
static bool compiles(const QByteArray &src, QString *why = nullptr) {
    const Document d = docOf({src});
    const RootCheck c = compileRoot(d, d.roots[0].id, Registry::builtin());
    if (why) for (const Diagnostic &x : c.diagnostics) if (x.error) { *why = x.message; break; }
    return c.ok;
}

class TestCore : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void numbers() {
        double v;
        for (const char *ok : {"0", "-1", "007", "1.5", "2e3", "-1.25E-2", "9007199254740993", "1e-400"}) QVERIFY2(parseNumber(ok, &v), ok);
        for (const char *no : {"", "+1", ".5", "1.", "1e", "0x10", "nan", "inf", "1e999", "1,5", "--1", " 1", "1\n"}) QVERIFY2(!parseNumber(no, &v), no);
        QVERIFY(isIntegral(9007199254740991.0) && !isIntegral(9007199254740992.0) && !isIntegral(0.5));
    }
    void parserRoundTrip() {
        for (const QByteArray &src : {QByteArray(kA), QByteArray(kB)}) {
            const ParseResult r = parseScheme(src);
            QVERIFY(r.ok());
            Document d;
            d.insertNodes(r.roots[0]);
            QCOMPARE(toScheme(d, r.roots[0].root).toUtf8(), src);
        }
        const Document c = docOf({"; comment\n(run ; tail\n (play sine :freq 0100))"});
        QCOMPARE(toScheme(c, c.roots[0].id), QStringLiteral("(run (play sine :freq 0100))"));   // spelling survives
    }
    void parserErrors_data() {
        QTest::addColumn<QByteArray>("src");
        QTest::addColumn<int>("offset");
        QTest::newRow("unclosed") << QByteArray("(run") << 4;
        QTest::newRow("unknown form") << QByteArray("(run (system 1))") << 6;
        QTest::newRow("nested run") << QByteArray("(run (run))") << 6;
        QTest::newRow("stray close") << QByteArray("(run))") << 5;
        QTest::newRow("too few") << QByteArray("(run (+ 1))") << 9;
        QTest::newRow("too many") << QByteArray("(run (- 1 2 3))") << 12;
        QTest::newRow("reserved name") << QByteArray("(let ((clock 1)) clock)") << 7;
        QTest::newRow("bad number") << QByteArray("(run 1.2.3)") << 5;
        QTest::newRow("control without colon") << QByteArray("(play sine freq 1)") << 11;
        QTest::newRow("hole refused") << QByteArray("(+ ? 1)") << 3;
        QTest::newRow("utf8 offset") << QByteArray("; \xc3\xa9\n(run (oops))") << 11;
        QTest::newRow("bad utf8") << QByteArray("(run \xff)") << 0;
    }
    void parserErrors() {
        QFETCH(QByteArray, src);
        QFETCH(int, offset);
        const ParseResult r = parseScheme(src);
        QVERIFY(!r.ok() && r.roots.isEmpty());
        QCOMPARE(r.offset, offset);
    }
    void parserDepth() {
        QByteArray deep;
        for (int i = 0; i < 100000; ++i) deep += "(not ";
        QVERIFY(!parseScheme(deep).ok());
        QVERIFY(parseScheme(QByteArray("(not ").repeated(63) + "true" + QByteArray(")").repeated(63)).ok());
        QVERIFY(!parseScheme(QByteArray("(not ").repeated(64) + "true" + QByteArray(")").repeated(64)).ok());
    }
    void everyTemplateParses() {
        for (const OpInfo &o : operators()) {
            const Subtree t = makeTemplate(o.make);
            QCOMPARE(t.nodes.value(t.root).value, QString::fromLatin1(o.name));
        }
    }

    void arithmetic_data() {
        QTest::addColumn<QByteArray>("src");
        QTest::addColumn<quint64>("tick");
        QTest::addColumn<double>("want");
        const auto row = [](const char *s, quint64 t, double w) { QTest::newRow(s) << QByteArray(s) << t << w; };
        row("(+ 1 2 3.5)", 0, 6.5); row("(* 2 3 4)", 0, 24); row("(- 1 3)", 0, -2); row("(/ 1 4)", 0, 0.25);
        row("(pow 0 0)", 0, 1); row("(pow 2 -1)", 0, 0.5); row("(mod -1 5)", 0, 4); row("(mod -10 5)", 0, 0);
        row("(at (list 1 2 3) -1)", 0, 3); row("(at (list 1 2 3) -4)", 0, 3); row("(at (list 1 2 3) 7)", 0, 2);
        row("(cycle (list 1 2 3))", 4, 2); row("(len (list))", 0, 0); row("clock", 7, 7); row("beat", 6, 1.5); row("time", 8, 1.0);
        row("bpm", 0, 120); row("tpb", 0, 4);
        row("(if (zmod clock 2) 1 2)", 3, 2); row("(let ((x 2) (y 3)) (* x y))", 0, 6);
        row("(let ((x 1)) (let ((x 2) (y x)) (+ (* 10 x) y)))", 0, 21);          // simultaneous binding
        row("(let ((x 5)) (let ((f (lambda (y) (+ x y)))) (let ((x 100)) (call f 1))))", 0, 6);  // lexical capture
        row("(at (map (lambda (x) (* x x)) (list 1 2 3)) 2)", 0, 9); row("(len (map (lambda (x) x) (list)))", 0, 0);
        row("(if (or true (= 1 (/ 1 0))) 1 0)", 0, 1); row("(if (and false (= 1 (/ 1 0))) 1 0)", 0, 0);
        row("(if (= clock 0) 0 (/ 1 clock))", 0, 0); row("(rand 3 3)", 0, 3); row("(if (not (< 1 2)) 1 0)", 0, 0); row("(if (> 2 1) 1 0)", 0, 1);
        row("(at (at (list (list 1 2) (list 3 4)) 1) 0)", 0, 3);
    }
    void arithmetic() {
        QFETCH(QByteArray, src); QFETCH(quint64, tick); QFETCH(double, want);
        QString why;
        const Eval e = evalExpr(src, tick, 0, &why);
        QVERIFY2(e.out.ok, qPrintable(why + (e.out.diagnostics.isEmpty() ? QString() : e.out.diagnostics[0].message)));
        QCOMPARE(e.value, want);
    }
    void runtimeFailures_data() {
        QTest::addColumn<QByteArray>("src");
        for (const char *s : {"(/ 1 (- 1 1))", "(at (list) 0)", "(cycle (list))", "(rand 2 1)", "(pow 10 1000)", "(pow 0 -1)", "(pow -1 0.5)", "(mod (/ 1 2) 3)",
                              "(mod 1 (- 0 1))", "(at (list 1 2) (/ 1 2))", "(+ 1 (at (list true) 0))", "(* 1e200 1e200)", "(rand -1.7e308 1.7e308)",
                              "(let ((f (lambda (f) (call f f)))) (call f f))"})
            QTest::newRow(s) << QByteArray(s);
    }
    void runtimeFailures() {
        QFETCH(QByteArray, src);
        QString why;
        const Eval e = evalExpr(src, 0, 0, &why);
        QVERIFY2(why.isEmpty(), qPrintable(why));     // passes validation, fails only when run
        QVERIFY(!e.out.ok);
        QVERIFY(e.out.events.empty());
        QCOMPARE(e.out.diagnostics.size(), 1);
    }
    void staticErrors_data() {
        QTest::addColumn<QByteArray>("src");
        for (const char *s : {"(run (when 1))", "(run (when (play sine)))", "(run (zmod clock 1.5))", "(run (mod clock 0))", "(run (+ 1 true))", "(run (+ x 1))",
                              "(run (let ((x 1) (x 2)) x))", "(run (let ((x (play sine))) 1))", "(run (let ((x 1)) (let ((y 2)) 1) y))",
                              "(run (call (lambda (x) x)))", "(run (map (lambda (x) (play sine)) (list 1)))", "(run (map (lambda (x y) x) (list 1)))",
                              "(run (map (lambda (x) (when true (play sine))) (list 1)))", "(run (play sine :cutoff 100))", "(run (play sine :freq 1 :freq 2))",
                              "(run (play nosuch))", "(run (play sine :freq (list 1)))", "(run (list (when true)))", "(run (if false (+ 1 true) 1))",
                              "(run (call 3))", "(run (at 3 0))", "(run (let ((f (lambda () (play sine)))) (when (call f))))"})
            QTest::newRow(s) << QByteArray(s);
    }
    void staticErrors() { QFETCH(QByteArray, src); QString why; QVERIFY(!compiles(src, &why)); QVERIFY(!why.isEmpty()); }
    void effectsAllowed() {
        for (const char *s : {"(run (let ((f (lambda (x) (play sine :freq x)))) (call f 440)))", "(run (if true (play sine) (do)))", "(run (do (play sine) (play noise)))", "(run)", "(run (when true))"})
            QVERIFY2(compiles(s), s);
    }
    void dynamicPurity() {
        // The function's effect is unknown to the validator, so the guard at Play has to catch it.
        const Document d = docOf({"(run (let ((g (lambda (f) (if (= (call f) 1) 1 2)))) (call g (lambda () (do (play sine) 1)))) (play noise))"});
        const RootCheck c = compileRoot(d, d.roots[0].id, Registry::builtin());
        QVERIFY(c.ok);
        Evaluator e;
        const RootOutput o = e.run(*c.program, *c.program->initial, {}, true);
        QVERIFY(!o.ok && o.events.empty());
    }
    void exampleBAtTick2() {
        const Document d = docOf({kB});
        const RootCheck c = compileRoot(d, d.roots[0].id, Registry::builtin());
        Evaluator e;
        const RootOutput o = e.run(*c.program, *c.program->initial, {0, 2, 0.5, 0.25, 120, 4}, false);
        QCOMPARE(o.events.at(0).control("freq"), 247.5);
        QCOMPARE(o.events.at(0).control("cutoff"), 600.0);
        QCOMPARE(o.events.at(0).control("width"), 0.5);
    }
    void budgets() {
        QByteArray items = "(list" + QByteArray(" 1").repeated(256) + ")";
        QVERIFY(evalExpr("(len " + items + ")").out.ok);
        QString why;
        QVERIFY(!evalExpr("(len (list" + QByteArray(" 1").repeated(257) + "))", 0, 0, &why).out.ok);
        QVERIFY(why.contains("256"));
        // 256 x 16 calls is over 4,096 visits.
        const Eval e = evalExpr("(let ((xs " + items + ")) (len (map (lambda (a) (len (map (lambda (b) b) xs))) xs)))");
        QVERIFY(!e.out.ok && e.out.diagnostics[0].message.contains("4096"));
        QVERIFY(e.out.visits <= limits::visits + 1);
        const auto many = [](int n) { const Document d = docOf({"(run" + QByteArray(" (play sine)").repeated(n) + ")"}); const RootCheck c = compileRoot(d, d.roots[0].id, Registry::builtin()); Evaluator ev; return ev.run(*c.program, *c.program->initial, {}, false); };
        QCOMPARE(many(32).events.size(), size_t(32));
        QVERIFY(!many(33).ok && many(33).events.empty());
    }
    void clampingWarns() {
        const Document d = docOf({"(run (play sine :freq (* 100 1000) :amp 0.1))"});
        const RootCheck c = compileRoot(d, d.roots[0].id, Registry::builtin());
        Evaluator e;
        const RootOutput o = e.run(*c.program, *c.program->initial, {}, false);
        QVERIFY(o.ok);
        QCOMPARE(o.events[0].control("freq"), 18000.0);
        QCOMPARE(o.diagnostics.size(), 1);
        QVERIFY(!o.diagnostics[0].error);
    }
    void random() {
        // Reference digests computed independently with Python hashlib; see tests/random_reference.py.
        const NodeId id = NodeId::fromString(QStringLiteral("00112233-4455-6677-8899-aabbccddeeff"));
        QCOMPARE(randomUnit(0, id, 0, 0), RANDOM_REF_0);
        QCOMPARE(randomUnit(18446744073709551615ULL, id, 12345, 7), RANDOM_REF_1);
        const double hi = 1.0, top = 9007199254740991.0 / 9007199254740992.0;
        QVERIFY(randomBetween(0.9999999999999999, hi, top) < hi);
        const Eval a = evalExpr("(rand 0 1)", 5, 9), b = evalExpr("(rand 0 1)", 5, 9);
        QVERIFY(a.value >= 0 && a.value < 1 && a.value != b.value);          // different node identity
        const Document d = docOf({"(run (play probe :v (+ (rand 0 1) (rand 0 1))))"});
        const RootCheck c = compileRoot(d, d.roots[0].id, wide());
        Evaluator e;
        const double x = e.run(*c.program, *c.program->initial, {1, 3, 0, 0, 120, 4}, false).events[0].controls[0];
        QCOMPARE(e.run(*c.program, *c.program->initial, {1, 3, 0, 0, 120, 4}, false).events[0].controls[0], x);
        QVERIFY(e.run(*c.program, *c.program->initial, {1, 4, 0, 0, 120, 4}, false).events[0].controls[0] != x);
    }

    // Structural edits
    void moveKeepsIdentity() {
        Document d = docOf({kA});
        const NodeId run = d.roots[0].id, play = nodeAtPath(d, run, {0, 1}), dst = nodeAtPath(d, run, {1});
        const Subtree before = d.extract(play);
        QCOMPARE(moveNode(d, Registry::builtin(), play, Place::into(dst)), QString());
        QCOMPARE(d.parent(play), dst);
        QCOMPARE(d.extract(play).nodes, before.nodes);
        QCOMPARE(d.at(nodeAtPath(d, run, {0})).children.size(), 1);
    }
    void holesAndDisplacement() {
        const Registry reg = Registry::builtin();
        Document d = docOf({"(run (play sine :freq (+ 1 2)))"});
        const NodeId run = d.roots[0].id, sum = nodeAtPath(d, run, {0, 1, 0}), one = nodeAtPath(d, run, {0, 1, 0, 0});
        QCOMPARE(moveNode(d, reg, sum, Place::canvas({10, 20})), QString());
        QCOMPARE(d.at(nodeAtPath(d, run, {0, 1, 0})).tag, Tag::Hole);
        QVERIFY(!d.root(sum)->armed);
        // Drop a child of the parked sum over the hole; then replace it and find it parked.
        QCOMPARE(moveNode(d, reg, one, Place::over(nodeAtPath(d, run, {0, 1, 0}))), QString());
        QCOMPARE(d.at(sum).children.size(), 2);
        QCOMPARE(d.at(d.at(sum).children[0]).tag, Tag::Hole);
        QCOMPARE(moveNode(d, reg, sum, Place::over(one, {300, 40})), QString());
        QCOMPARE(d.root(one)->x, 300.0);
        for (auto it = d.nodes.cbegin(); it != d.nodes.cend(); ++it) QVERIFY(!d.rootOf(it.key()).isNull());
        QString why;
        QVERIFY(loadProject(saveProject({d, {}, {}, {}}), &why).has_value());
    }
    void illegalMovesChangeNothing() {
        const Registry reg = Registry::builtin();
        const Document d0 = docOf({kB, "(run)", "(lambda (q) q)", "(do (play sine))"});
        const NodeId run = d0.roots[0].id;
        const auto refuse = [&](const NodeId &src, const Place &p) {
            Document d = d0;
            const EditError e = moveNode(d, reg, src, p);
            QVERIFY(!e.isEmpty());
            QCOMPARE(d.nodes, d0.nodes);
            QCOMPARE(d.roots, d0.roots);
        };
        const NodeId let = nodeAtPath(d0, run, {0}), when = nodeAtPath(d0, run, {0, 1}), play = nodeAtPath(d0, run, {0, 1, 1}), freq = nodeAtPath(d0, run, {0, 1, 1, 1});
        refuse(let, Place::into(when));                                        // into its own descendant
        refuse(d0.roots[1].id, Place::into(when));                             // nested run
        refuse(play, Place::over(nodeAtPath(d0, freq, {0})));                  // action into a number slot
        refuse(freq, Place::into(when));                                       // a control row into a body
        refuse(d0.roots[2].id, Place::over(nodeAtPath(d0, freq, {0})));        // function into a number slot
        refuse(nodeAtPath(d0, run, {0, 0}), Place::canvas({}));                // the bindings group itself
        refuse(nodeAtPath(d0, freq, {0, 0}), Place::over(nodeAtPath(d0, when, {0})));  // 110 is not a test
        Document d = d0;                                                       // cutoff on sine
        const NodeId sine = nodeAtPath(d0, d0.roots[3].id, {0});
        QVERIFY(moveNode(d, reg, nodeAtPath(d0, play, {2}), Place::into(sine)).contains("cutoff"));
        QCOMPARE(moveNode(d, reg, freq, Place::into(sine)), QString());        // freq is shared, so it travels
    }
    void reorderAtMinimumArity() {
        Document d = docOf({"(run (+ 1 2))"});
        const NodeId sum = nodeAtPath(d, d.roots[0].id, {0}), one = d.at(sum).children[0];
        QCOMPARE(moveNode(d, Registry::builtin(), one, Place::into(sum)), QString());
        QCOMPARE(toScheme(d, sum), QStringLiteral("(+ 2 1)"));
    }
    void duplicateControlReplaces() {
        Document d = docOf({"(run (play sine :freq 100) (play sine :freq 200))"});
        const NodeId run = d.roots[0].id, c = nodeAtPath(d, run, {0, 1});
        QCOMPARE(moveNode(d, Registry::builtin(), c, Place::into(nodeAtPath(d, run, {1}))), QString());
        QCOMPARE(toScheme(d, run), QStringLiteral("(run (play sine) (play sine :freq 100))"));
        QCOMPARE(d.roots.size(), 2);                                           // the old :freq is parked
    }
    void renameAvoidsCapture() {
        Document d = docOf({"(run (let ((x 1)) (let ((y 2)) (+ x y))))"});
        const NodeId x = nodeAtPath(d, d.roots[0].id, {0, 0, 0, 0});
        QVERIFY(!renameDeclaration(d, x, "y").isEmpty());
        QVERIFY(!renameDeclaration(d, x, "clock").isEmpty());
        QCOMPARE(renameDeclaration(d, x, "z"), QString());
        QCOMPARE(toScheme(d, d.roots[0].id), QStringLiteral("(run (let ((z 1)) (let ((y 2)) (+ z y))))"));
    }
    void copiesRemapInnerTargets() {
        Document d = docOf({"(run (play sine :freq (at (list 1 2) 0)))"});
        const NodeId run = d.roots[0].id, list = nodeAtPath(d, run, {0, 1, 0, 0});
        Subtree rot = makeTemplate("(rotate ? 1)");
        rot.nodes[rot.nodes[rot.root].children[0]] = Node{Tag::Target, list.toString(QUuid::WithoutBraces), {}};
        QCOMPARE(insertTree(d, Registry::builtin(), rot, Place::into(run)), QString());
        const Subtree copy = cloneFresh(d.extract(run));
        for (auto it = copy.nodes.cbegin(); it != copy.nodes.cend(); ++it) {
            QVERIFY(!d.has(it.key()));
            if (it->tag == Tag::Target) QVERIFY(copy.nodes.contains(NodeId::fromString(it->value)));
        }
        const Subtree loose = cloneFresh(rot);                                 // target outside the copy: kept
        QCOMPARE(loose.nodes[loose.nodes[loose.root].children[0]].value, list.toString(QUuid::WithoutBraces));
    }
    void wrapAndDelete() {
        const Registry reg = Registry::builtin();
        Document d = docOf({"(run (play sine))"});
        const NodeId run = d.roots[0].id, play = nodeAtPath(d, run, {0});
        QCOMPARE(wrapNode(d, reg, play, makeTemplate("(when (zmod clock 4))")), QString());
        QCOMPARE(toScheme(d, run), QStringLiteral("(run (when (zmod clock 4) (play sine)))"));
        QCOMPARE(deleteNode(d, nodeAtPath(d, run, {0, 0})), QString());
        QCOMPARE(toScheme(d, run), QStringLiteral("(run (when ? (play sine)))"));
        QVERIFY(!deleteNode(d, nodeAtPath(d, run, {0, 0})).isEmpty());
    }
    void instrumentChangeParksOrphans() {
        Document d = docOf({"(run (play pulse :freq 100 :cutoff 900))"});
        const NodeId run = d.roots[0].id;
        QCOMPARE(setInstrument(d, Registry::builtin(), nodeAtPath(d, run, {0, 0}), "sine", {500, 0}), QString());
        QCOMPARE(toScheme(d, run), QStringLiteral("(run (play sine :freq 100))"));
        QCOMPARE(d.at(d.roots[1].id).value, QStringLiteral("cutoff"));
    }

    // Files
    void projectRoundTrip() {
        Document d = docOf({kB, "(+ 1 2)", "clock"});
        d.seed = 18446744073709551615ULL;
        d.nodes[nodeAtPath(d, d.roots[1].id, {0})] = Node{Tag::Hole, "number", {}};
        ViewState v;
        v.zoom = 1.5; v.panX = -12.25; v.collapsed.insert(nodeAtPath(d, d.roots[0].id, {0}));
        v.zOrder = {d.roots[2].id, d.roots[0].id, d.roots[1].id};
        QString why;
        const QByteArray bytes = saveProject({d, v, instrumentsUsed(d, Registry::builtin()), docOf({kA})});
        const auto p = loadProject(bytes, &why);
        QVERIFY2(p.has_value(), qPrintable(why));
        QCOMPARE(p->doc.nodes, d.nodes);
        QCOMPARE(p->doc.roots, d.roots);
        QCOMPARE(p->doc.parents, d.parents);
        QCOMPARE(p->doc.seed, d.seed);
        QCOMPARE(p->view.zOrder, v.zOrder);
        QCOMPARE(p->view.collapsed, v.collapsed);
        QCOMPARE(p->instruments.value("pulse"), QStringLiteral("totems_pulse_v1"));
        QVERIFY(p->recovery.has_value());
        const QStringList keys = QJsonDocument::fromJson(bytes).object().keys();
        QCOMPARE(keys, (QStringList{"allowEdits", "bpm", "instruments", "nodes", "projectId", "recovery", "roots", "schema", "seed", "tpb", "view"}));
    }
    void projectRefusals() {
        const Document d = docOf({"(run (play sine :freq 100))"});
        const QByteArray good = saveProject({d, {}, {}, {}});
        const auto refuse = [&](const std::function<void(QJsonObject &)> &f, const char *what) {
            QJsonObject o = QJsonDocument::fromJson(good).object();
            f(o);
            QString why;
            QVERIFY2(!loadProject(QJsonDocument(o).toJson(), &why), what);
            QVERIFY2(!why.isEmpty(), what);
        };
        const QString root = d.roots[0].id.toString(QUuid::WithoutBraces);
        const auto node = [](QJsonObject &o, const QString &id, const std::function<void(QJsonObject &)> &f) {
            QJsonObject ns = o["nodes"].toObject(), n = ns[id].toObject(); f(n); ns[id] = n; o["nodes"] = ns; };
        QString why;
        QVERIFY(loadProject(good, &why));
        refuse([](QJsonObject &o) { o["schema"] = 2; }, "newer schema");
        refuse([](QJsonObject &o) { o["extra"] = 2; }, "unknown field");
        refuse([](QJsonObject &o) { o.remove("seed"); }, "missing field");
        refuse([](QJsonObject &o) { o["seed"] = "-1"; }, "bad seed");
        refuse([](QJsonObject &o) { o["bpm"] = 120.5; }, "fractional bpm");
        refuse([](QJsonObject &o) { o["tpb"] = 25; }, "tpb range");
        refuse([](QJsonObject &o) { o["roots"] = QJsonArray(); }, "orphans");
        refuse([&](QJsonObject &o) { QJsonArray r = o["roots"].toArray(); r << r[0]; o["roots"] = r; }, "root twice");
        refuse([&](QJsonObject &o) { node(o, root, [&](QJsonObject &n) { QJsonArray c = n["children"].toArray(); c << c[0]; n["children"] = c; }); }, "two owners");
        refuse([&](QJsonObject &o) { node(o, root, [&](QJsonObject &n) { n["children"] = QJsonArray{root}; }); }, "cycle");
        refuse([&](QJsonObject &o) { node(o, root, [&](QJsonObject &n) { n["value"] = "exec"; }); }, "unknown operator");
        refuse([&](QJsonObject &o) { node(o, root.toUpper(), [&](QJsonObject &n) { n["tag"] = "number"; }); }, "uppercase id");
        refuse([](QJsonObject &o) { QJsonObject v = o["view"].toObject(); v["zoom"] = 9; o["view"] = v; }, "zoom");
        refuse([](QJsonObject &o) { QJsonObject v = o["view"].toObject(); v["zOrder"] = QJsonArray(); o["view"] = v; }, "zOrder");
        QVERIFY(!loadProject("{\"schema\":1,\"sche\\u006da\":1}", &why));
        QVERIFY(why.contains("twice"));
        QVERIFY(!loadProject(QByteArray(kMaxProjectBytes + 1, ' '), &why));
        QVERIFY(!loadProject(good.left(good.size() / 2), &why));
        QVERIFY(!loadProject(QByteArray("[").repeated(200000), &why));
        // Dangling edit targets are allowed.
        Document t = docOf({"(run)"});
        Subtree rot = makeTemplate("(rotate ? 1)");
        rot.nodes[rot.nodes[rot.root].children[0]] = Node{Tag::Target, QUuid::createUuid().toString(QUuid::WithoutBraces), {}};
        QCOMPARE(insertTree(t, Registry::builtin(), rot, Place::into(t.roots[0].id)), QString());
        QVERIFY(loadProject(saveProject({t, {}, {}, {}}), &why));
    }
    void manifests() {
        const QByteArray ok = R"({"schema":1,"key":"bell","def":"my_bell","file":"my_bell.scsyndef","maxLifetimeSec":9,"controls":{"freq":[440,20,18000,"Hz"]}})";
        QString why;
        QVERIFY2(Registry::parseManifest(ok, &why) != nullptr, qPrintable(why));
        const auto bad = [&](const char *a, const char *b) { QByteArray x = ok; x.replace(a, b); why.clear(); QVERIFY2(!Registry::parseManifest(x, &why), b); QVERIFY(!why.isEmpty()); };
        bad("my_bell.scsyndef", "../my_bell.scsyndef"); bad("\"bell\"", "\"play\""); bad("440,20", "10,20"); bad("\"freq\"", "\"out\"");
        bad("\"schema\":1", "\"schema\":2"); bad("\"key\":\"bell\"", "\"key\":\"bell\",\"key\":\"b\""); bad("my_bell\",\"file", "totems_master_v1\",\"file");
        QString e;
        QVERIFY(!readSynthDef("nonsense", &e));
        QVERIFY(!readSynthDef(QByteArray("SCgf\0\0\0\2\0\1\3abc\x7f\xff\xff\xff", 18), &e));
    }
};
QTEST_APPLESS_MAIN(TestCore)
#include "test_core.moc"
