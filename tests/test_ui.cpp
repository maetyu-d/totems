// Drives the real window and widgets, offscreen and in simulation.
#include "helpers.h"
#include "ui/accessible.h"
#include "ui/chooser.h"
#include "ui/navigator.h"
#include "ui/window.h"
#include <QAccessibleInterface>
#include <QApplication>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QScreen>
#include <QTemporaryDir>
#include <QToolButton>

struct Ui {
    QTemporaryDir data;
    std::unique_ptr<Window> w;
    Canvas *c;
    QList<QPair<quint64, NodeId>> heard;
    int answer = 0;
    QStringList asked;
    explicit Ui(const char *example = "1-first-gesture") {
        make();
        if (example) QVERIFY(w->openFile(QStringLiteral(RESOURCES "/examples/") + example + ".totems", true));
        settle();
    }
    void make() {
        w = std::make_unique<Window>(AppPaths{QStringLiteral(RESOURCES), data.path()});
        c = w->canvas;
        w->ask = [this](const QString &t, const QString &, const QStringList &) { asked << t; return answer; };
        c->confirm = [this](const QString &q) { asked << q; return answer == 0; };
        QObject::connect(&w->perf, &Performance::cue, w.get(), [this](const Report &r) { for (const PlayEvent &e : r.events) heard << qMakePair(r.tick, e.playId); });
        w->show();
        w->activateWindow();
        c->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(w.get()));
    }
    const Document &doc() const { return c->document(); }
    NodeId at(const QList<int> &p, int root = 0) const { return nodeAtPath(doc(), doc().roots.value(root).id, p); }
    QPoint pos(const NodeId &id) const { const QRectF r = c->screenRect(id); return QPointF(r.x() + std::min(r.width() / 2, 30.0), r.center().y()).toPoint(); }
    void settle() { QVERIFY(QTest::qWaitFor([&] { return w->perf.session.settled(); }, 3000)); }
    void key(int k, Qt::KeyboardModifiers m = {}) { QTest::keyClick(QApplication::focusWidget() ? QApplication::focusWidget() : c, Qt::Key(k), m); }
    void type(const QString &s) { QTest::keyClicks(QApplication::focusWidget(), s); }
    void click(QPoint p, Qt::MouseButton b = Qt::LeftButton) { QTest::mouseClick(c, b, {}, p); }
    void drag(QPoint from, QPoint to, Qt::KeyboardModifiers m = {}) {
        QTest::mousePress(c, Qt::LeftButton, m, from);
        QTest::mouseMove(c, from + QPoint(3, 0));
        for (int i = 1; i <= 5; ++i) QTest::mouseMove(c, from + (to - from) * i / 5);
        QTest::mouseRelease(c, Qt::LeftButton, m, to);
    }
    bool menu(const QString &id) {             // choose from the open menu, as a click would
        for (QWidget *t : QApplication::topLevelWidgets())
            if (auto *m = qobject_cast<QMenu *>(t); m && m->isVisible())
                for (QAction *a : m->actions()) if (a->objectName() == id) {
                    QTest::mouseClick(m, Qt::LeftButton, {}, m->actionGeometry(a).center());
                    QTest::qWait(20);
                    return true;
                }
        return false;
    }
    void choose(const QString &q) {
        QVERIFY2(c->chooser()->isVisible(), qPrintable("chooser closed before " + q + ": " + w->shownMessage()));
        c->chooser()->setQuery(q);
        QVERIFY2(!c->chooser()->visibleLabels().isEmpty(), qPrintable(q));
        QCOMPARE(c->chooser()->visibleLabels()[0], q);
        key(Qt::Key_Return);
    }
    void load(Document d) {                    // as a file, so that it is checked on the way in
        d.allowEdits = true;
        QFile f(data.filePath("made.totems"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(saveProject({d, {}, instrumentsUsed(d, Registry::builtin()), {}}));
        f.close();
        QVERIFY(w->openFile(f.fileName(), true));
        settle();
        c->frame(true);
    }
    QRectF bounds(const NodeId &root) const { const Root *r = doc().root(root); return c->layoutOf(root).bounds().translated(r->x, r->y); }
    QString text(int root = 0) const { return toScheme(doc(), doc().roots.value(root).id); }
    QList<quint64> ticks() const { QList<quint64> t; for (const auto &h : heard) t << h.first; return t; }
};

class TestUi : public QObject {
    Q_OBJECT
    // Play it, move while it sounds, listen, undo, listen.
    void firstGesture(const std::function<void(Ui &)> &move, const std::function<void(Ui &)> &undo, const std::function<void(Ui &)> &toggle) {
        Ui u;
        const NodeId play = u.at({0, 1});
        const Subtree before = u.doc().extract(play);
        toggle(u);
        QTRY_VERIFY_WITH_TIMEOUT(u.heard.size() >= 2, 4000);
        QCOMPARE(u.ticks().first(2), (QList<quint64>{0, 4}));
        move(u);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(u.doc().parent(play), u.at({1}));
        QCOMPARE(u.doc().extract(play).nodes, before.nodes);         // timbre and nested controls travelled whole
        QTRY_VERIFY(!u.w->perf.session.dirty(u.doc().roots[0].id));
        const qsizetype n = u.heard.size();
        QTRY_VERIFY_WITH_TIMEOUT(u.heard.size() >= n + 4, 4000);
        for (qsizetype i = n + 1; i < u.heard.size(); ++i) { QCOMPARE(u.heard[i].first % 3, quint64(0)); QCOMPARE(u.heard[i].second, play); QVERIFY(u.heard[i].first > u.heard[i - 1].first); }
        undo(u);
        QCOMPARE(u.doc().parent(play), u.at({0}));
        QTRY_VERIFY(!u.w->perf.session.dirty(u.doc().roots[0].id));
        const qsizetype k = u.heard.size();
        QTRY_VERIFY_WITH_TIMEOUT(u.heard.size() >= k + 3, 4000);
        for (qsizetype i = k + 1; i < u.heard.size(); ++i) QCOMPARE(u.heard[i].first % 4, quint64(0));
        toggle(u);
        QTRY_VERIFY(u.w->perf.stopped());
    }
private Q_SLOTS:
    void initTestCase() {
        QApplication::setOrganizationName("TotemsTest");
        QApplication::setApplicationName(QStringLiteral("ui-%1").arg(QCoreApplication::applicationPid()));
        installAccessibility();
    }
    void cleanupTestCase() { QSettings().clear(); }

    void centresResolve() {
        Ui u("2-computed-controls");
        for (double scale : {1.0, 1.5}) {
            u.c->setTextScale(scale);
            for (double zoom : {0.5, 1.0, 2.0}) {
                u.c->view.zoom = zoom;
                int n = 0;
                for (const Root &r : u.doc().roots) {
                    const RootLayout &l = u.c->layoutOf(r.id);
                    for (const Box &b : l.boxes) {
                        if (b.style == Box::Group) continue;
                        if (b.tag == Tag::Declaration || b.style != Box::Row) {          // rows share their centre with their value
                            const QPointF centre = b.style == Box::Atom ? b.header.center() : QPointF(b.header.left() + 6, b.header.center().y());
                            QVERIFY2(u.c->nodeAt(u.c->toScreen(centre + QPointF(r.x, r.y))) == b.id, qPrintable(QStringLiteral("%1 scale %2 zoom %3").arg(b.text).arg(scale).arg(zoom)));
                            // The leftmost strip selects the enclosing form, even beside a nested child.
                            if (b.style == Box::Form && !b.collapsed) QVERIFY2(u.c->nodeAt(u.c->toScreen(QPointF(b.rect.left() + 6 + r.x, b.rect.bottom() - 3 + r.y))) == b.id, qPrintable(QStringLiteral("strip of %1 scale %2 zoom %3 bottom %4 root %5").arg(b.text).arg(scale).arg(zoom).arg(b.rect.bottom()).arg(r.y)));
                        }
                        // No clipped glyphs, and children stay inside their parents.
                        if (!b.text.isEmpty()) QVERIFY(b.textX + u.c->metrics().advance(b.text) <= b.header.right() + 0.01);
                        if (b.parent >= 0 && l.boxes[size_t(b.parent)].style != Box::Group) QVERIFY(l.boxes[size_t(b.parent)].rect.contains(b.rect));
                        ++n;
                    }
                }
                QVERIFY(n > 50);
            }
            QVERIFY(QFontMetricsF(u.c->metrics().font).height() <= u.c->metrics().row);
        }
        const Metrics m;
        QCOMPARE(m.row, 24.0);
    }
    void gestureByDrag() {
        firstGesture([](Ui &u) { u.drag(u.pos(u.at({0, 1})), u.pos(u.at({1}))); },
                     [](Ui &u) { u.key(Qt::Key_Z, Qt::ControlModifier); if (u.w->perf.session.undoLabel() == "move") u.c->trigger("undo"); },
                     [](Ui &u) { u.key(Qt::Key_Space); });
    }
    void gestureByKeyboard() {
        firstGesture([](Ui &u) {
            u.key(Qt::Key_Tab);                                      // first root
            while (u.c->selection() != u.at({0, 1})) { const NodeId was = u.c->selection(); u.key(Qt::Key_Down); QVERIFY(u.c->selection() != was); }
            const NodeId dst = u.at({1});
            u.key(Qt::Key_X);
            for (int i = 0; i < 30 && !u.c->statusText().contains("into when") ; ++i) u.key(Qt::Key_Down);
            Q_UNUSED(dst);
            // The first When is also a "when"; go on until the second one is named.
            while (u.c->screenRect(u.at({1})).isEmpty()) QTest::qWait(1);
            u.key(Qt::Key_Return);
            if (u.doc().parent(nodeAtPath(u.doc(), u.doc().roots[0].id, {0, 1})) == u.at({0})) {   // landed back in the first: try the next
                u.key(Qt::Key_X);
                for (int i = 0; i < 4; ++i) u.key(Qt::Key_Down);
                u.key(Qt::Key_Return);
            }
        }, [](Ui &u) {
            u.key(Qt::Key_M);
            QTest::qWait(30);
            QWidget *m = QApplication::activePopupWidget();
            QVERIFY(m);
            for (int i = 0; i < 60; ++i) { auto *q = qobject_cast<QMenu *>(m); if (q->activeAction() && q->activeAction()->objectName() == "undo") break; QTest::keyClick(m, Qt::Key_Down); }
            QTest::keyClick(m, Qt::Key_Return);
            QTest::qWait(30);
        }, [](Ui &u) { u.c->setFocus(); u.key(Qt::Key_Space); });
    }
    void gestureBySingleClicks() {
        firstGesture([](Ui &u) {
            u.click(u.pos(u.at({0, 1})));
            u.c->openMenu(u.c->mapToGlobal(QPoint(600, 300)));       // the Actions button and right click open the same menu
            QTest::qWait(20);
            QVERIFY(u.menu("pickup"));
            u.click(u.pos(u.at({1})));
        }, [](Ui &u) {
            u.c->openMenu(u.c->mapToGlobal(QPoint(600, 300)));
            QTest::qWait(20);
            QVERIFY(u.menu("undo"));
        }, [](Ui &u) { QTest::mouseClick(u.w->findChild<QPushButton *>("play"), Qt::LeftButton); });
    }
    void keyboardCreateEditParkPanic() {
        Ui u(nullptr);                                                // a new project: (run (when (zmod clock 4)))
        const NodeId run = u.doc().roots[0].id;
        u.key(Qt::Key_Tab);
        u.key(Qt::Key_Down);                                          // the When
        u.key(Qt::Key_N);
        u.choose("play");
        QCOMPARE(u.text(), QStringLiteral("(run (when (zmod clock 4) (play sine)))"));
        u.key(Qt::Key_N);                                             // Play is selected: add a control
        u.choose(":freq");
        u.key(Qt::Key_Return);
        u.type("330");
        u.key(Qt::Key_Return);
        QCOMPARE(u.text(), QStringLiteral("(run (when (zmod clock 4) (play sine :freq 330)))"));
        QVERIFY(!u.doc().root(run)->armed);
        while (u.c->selection() != run) u.key(Qt::Key_Left);
        u.key(Qt::Key_A);
        QVERIFY(u.doc().root(run)->armed);
        u.key(Qt::Key_Space);
        QTRY_VERIFY(!u.heard.isEmpty());
        u.key(Qt::Key_A);
        QVERIFY(!u.doc().root(run)->armed);
        QTest::qWait(300);
        const qsizetype n = u.heard.size();
        QTest::qWait(700);
        QCOMPARE(u.heard.size(), n);
        u.key(Qt::Key_Escape);
        QTest::qWait(30);
        QVERIFY(u.w->perf.running());
        u.key(Qt::Key_Escape);
        QTRY_VERIFY(u.w->perf.stopped());
        QVERIFY(u.w->shownMessage().contains("Panic"));
        u.key(Qt::Key_A);                                             // nothing selected: does nothing
        u.key(Qt::Key_D);
        QCOMPARE(u.doc().roots.size(), 1);
    }
    void buildExampleBFromChooser() {
        Ui u(nullptr);
        const NodeId run = u.doc().roots[0].id;
        u.c->select(u.at({0}));
        u.key(Qt::Key_Delete);
        QCOMPARE(u.text(), QStringLiteral("(run)"));
        u.c->select(run);
        u.key(Qt::Key_N); u.choose("let");                           // selects the first hole: the value of x
        const auto fill = [&](const QString &q) { u.key(Qt::Key_Return); u.choose(q); };
        fill("at");                                                   // (at ? clock)
        fill("list");                                                 // (list 1 2 3)
        const NodeId list = u.at({0, 0, 0, 1, 0});
        const QStringList want = {"0", "1", "2"};
        for (int i = 0; i < 3; ++i) { u.c->select(u.doc().at(list).children[i]); u.key(Qt::Key_Return); u.type(want[i]); u.key(Qt::Key_Return); }
        for (const char *v : {"3", "4"}) { u.c->select(list); u.key(Qt::Key_N); u.choose(v); }
        u.c->select(u.at({0, 0, 0, 0}));                             // rename x
        u.key(Qt::Key_Return); u.type("step"); u.key(Qt::Key_Return);
        u.c->select(u.at({0, 1}));
        fill("when");
        const NodeId when = u.at({0, 1});
        u.c->select(u.at({0, 1, 0, 1})); u.key(Qt::Key_Return); u.type("2"); u.key(Qt::Key_Return);
        u.c->select(when); u.key(Qt::Key_N); u.choose("play");
        const NodeId play = u.at({0, 1, 1});
        u.c->select(u.at({0, 1, 1, 0})); u.key(Qt::Key_Return); u.choose("pulse");
        const auto control = [&](const QString &k) { u.c->select(play); u.key(Qt::Key_N); u.choose(k); return u.doc().at(play).children.last(); };
        const auto number = [&](const NodeId &hole, const QString &v) { u.c->select(hole); u.key(Qt::Key_Return); u.choose(v); };
        // Replace a control's number by a form: delete it, then fill the hole.
        const auto form = [&](const NodeId &ctl, const QString &op) { u.c->select(u.doc().at(ctl).children[0]); u.key(Qt::Key_Delete); u.c->select(u.doc().at(ctl).children[0]); fill(op); return u.doc().at(ctl).children[0]; };
        const NodeId mul = form(control(":freq"), "*");
        number(u.doc().at(mul).children[0], "110");
        u.c->select(u.doc().at(mul).children[1]); fill("pow");
        const NodeId pow = u.doc().at(mul).children[1];
        number(u.doc().at(pow).children[0], "1.5");
        u.c->select(u.doc().at(pow).children[1]); u.key(Qt::Key_Return);
        QVERIFY(u.c->chooser()->visibleLabels().contains("step"));   // names in scope are offered
        u.choose("step");
        const NodeId add = form(control(":cutoff"), "+");
        number(u.doc().at(add).children[0], "400");
        u.c->select(u.doc().at(add).children[1]); fill("*");
        const NodeId mul2 = u.doc().at(add).children[1];
        number(u.doc().at(mul2).children[0], "100");
        u.c->select(u.doc().at(mul2).children[1]); fill("mod");
        u.c->select(nodeAtPath(u.doc(), mul2, {1, 1})); u.key(Qt::Key_Return); u.type("11"); u.key(Qt::Key_Return);
        const NodeId dur = control(":dur");
        u.c->select(dur); u.key(Qt::Key_Return); u.type("0.16"); u.key(Qt::Key_Return);
        QCOMPARE(u.text().toUtf8(), QByteArray(kB));
        u.settle();
        QVERIFY(u.w->perf.session.diagnostics(run).isEmpty());

        // Tear off the cutoff expression, reuse it elsewhere, save and reopen.
        u.c->frame(true);
        const QPoint empty(u.c->width() - 200, 60);
        QVERIFY(u.c->nodeAt(empty).isNull());
        u.drag(u.pos(add), empty);
        QCOMPARE(u.doc().parent(add), NodeId());
        QCOMPARE(u.doc().at(u.at({0, 1, 1, 2, 0})).tag, Tag::Hole);
        u.drag(u.pos(add), u.pos(mul));                              // over :freq's expression, inside its sum of parts
        QVERIFY(!u.doc().parent(add).isNull());
        const QString path = u.data.filePath("b.totems"), saved = u.text();
        QVERIFY(u.w->saveFile(path));
        // The cutoff is now a hole, so opening offers the last playable version or the unfinished one.
        u.w->newProject();
        u.asked.clear();
        u.answer = 1;
        QVERIFY(u.w->openFile(path));
        QCOMPARE(u.asked, QStringList{"Unfinished edits"});
        QCOMPARE(u.text(), saved);
        u.answer = 0;
        QVERIFY(u.w->openFile(path));
        QCOMPARE(u.text().toUtf8(), QByteArray(kB));
        QVERIFY(!u.doc().roots[0].armed);
    }
    void dropZones() {
        Ui u("2-computed-controls");
        const NodeId loose = u.doc().roots[2].id, rand = u.doc().roots[3].id;
        // Onto a control's label: replaces the value, and the old value is parked, not lost.
        const NodeId ctl = u.at({0, 1, 1, 2}), old = u.doc().at(ctl).children[0];
        u.drag(u.pos(loose), u.pos(ctl));
        QCOMPARE(u.doc().parent(loose), ctl);
        QVERIFY(u.doc().root(old) && !u.doc().root(old)->armed);
        const QRectF parked = u.c->layoutOf(old).bounds().translated(u.doc().root(old)->x, u.doc().root(old)->y);
        for (const Root &r : u.doc().roots) if (r.id != old) QVERIFY(!u.c->layoutOf(r.id).bounds().translated(r.x, r.y).intersects(parked));
        // Between list items.
        const NodeId list = u.at({0, 0, 0, 1, 0}), two = u.doc().at(list).children[2];
        const QRectF r = u.c->screenRect(two);
        u.drag(u.pos(rand), QPointF(r.x() + 20, r.top() + 2).toPoint());
        QCOMPARE(u.doc().at(list).children[2], rand);
        QCOMPARE(u.doc().at(list).children[3], two);
        // Somewhere it cannot go: nothing changes, and the reason is shown.
        const Document before = u.doc();
        u.drag(u.pos(u.at({0, 1, 1})), u.pos(u.at({0, 1, 0, 1})));   // play onto the 2 in zmod
        QCOMPARE(u.doc().nodes, before.nodes);
        QVERIFY(!u.w->shownMessage().isEmpty());
        QVERIFY(!u.c->busy());
    }
    void cancelRestores() {
        Ui u;
        const Document before = u.doc();
        const QPoint from = u.pos(u.at({0, 1}));
        QTest::mousePress(u.c, Qt::LeftButton, {}, from);
        QTest::mouseMove(u.c, from + QPoint(3, 3));
        QVERIFY(!u.c->statusText().startsWith("Moving"));            // under 5 px is still a click
        QTest::mouseMove(u.c, from + QPoint(100, 30));
        QVERIFY(u.c->statusText().startsWith("Moving"));
        u.key(Qt::Key_Escape);
        QTest::mouseRelease(u.c, Qt::LeftButton, {}, from + QPoint(100, 30));
        QCOMPARE(u.doc().nodes, before.nodes);
        QTest::mousePress(u.c, Qt::LeftButton, {}, from);
        QTest::mouseMove(u.c, from + QPoint(60, 30));
        QTest::mouseMove(u.c, from + QPoint(100, 30));
        u.w->findChild<QPushButton *>("play")->setFocus();            // focus loss
        QVERIFY(!u.c->busy());
        QCOMPARE(u.doc().nodes, before.nodes);
        QVERIFY(!u.w->perf.session.canUndo());
    }
    void duplicateAndScrub() {
        Ui u;
        const NodeId play = u.at({0, 1});
        u.drag(u.pos(play), QPoint(u.c->width() - 60, u.c->height() - 120), Qt::AltModifier);
        const Root copy = u.doc().roots.last();
        QVERIFY(!copy.armed && copy.id != play);
        QCOMPARE(toScheme(u.doc(), copy.id), toScheme(u.doc(), play));
        const NodeId v = u.at({0, 1, 1, 0}), amp = u.at({0, 1, 2, 0});
        const auto scrub = [&](const NodeId &id, int dx, int back) {
            u.click(u.pos(id));
            const QRectF r = u.c->screenRect(id);
            const QPoint h(int(r.right()) - 3, int(r.center().y()));
            QTest::mousePress(u.c, Qt::LeftButton, {}, h);
            QTest::mouseMove(u.c, h + QPoint(dx / 2, 0));
            QTest::mouseMove(u.c, h + QPoint(dx, 0));
            QTest::mouseMove(u.c, h + QPoint(back, 0));
            QTest::mouseRelease(u.c, Qt::LeftButton, {}, h + QPoint(back, 0));
        };
        scrub(v, 120, 60);
        QCOMPARE(u.doc().at(v).value, QStringLiteral("230"));
        scrub(amp, 60, 12);
        QCOMPARE(u.doc().at(amp).value, QStringLiteral("0.10"));
        u.c->trigger("undo");
        QCOMPARE(u.doc().at(amp).value, QStringLiteral("0.08"));
        u.c->trigger("undo");
        QCOMPARE(u.doc().at(v).value, QStringLiteral("220"));        // one gesture, one step
    }
    void marksCollapseAndView() {
        Ui u;
        const Root r = u.doc().roots[0];
        const QPoint mark = u.c->screenRectOf(r.id, u.c->layoutOf(r.id).mark(u.c->metrics())).center().toPoint();
        u.click(mark);
        QVERIFY(!u.doc().roots[0].armed);
        u.click(mark);
        QVERIFY(u.doc().roots[0].armed);
        const NodeId when = u.at({0}), play = u.at({0, 1});
        const QRectF h = u.c->screenRect(when);
        u.click(QPointF(h.x() + 8, h.center().y()).toPoint());       // the disclosure mark
        QVERIFY(u.c->screenRect(play).isEmpty());
        // The hidden Play still flashes through its collapsed parent, and still sounds.
        u.key(Qt::Key_Space);
        QTRY_VERIFY(u.heard.size() >= 1);
        u.key(Qt::Key_Space);
        // Dropping into a collapsed form opens it.
        u.settle();
        u.drag(u.pos(u.doc().roots[2].id), u.pos(when));
        QVERIFY(!u.c->screenRect(play).isEmpty());
        const Document before = u.doc();
        const double zoom = u.c->view.zoom;
        u.key(Qt::Key_Equal); u.key(Qt::Key_J); u.key(Qt::Key_I);
        QVERIFY(u.c->view.zoom > zoom);
        QCOMPARE(u.doc().nodes, before.nodes);
        QCOMPARE(u.doc().roots, before.roots);
        u.key(Qt::Key_H);
        QVERIFY(!u.w->chromeVisible() && u.w->shownMessage().contains("Press H"));
        u.key(Qt::Key_H);
        QVERIFY(u.w->chromeVisible());
    }
    void rebindAsksFirst() {
        Ui u(nullptr);
        Project p;
        p.doc = docOf({"(run (let ((x 1)) (do (+ x 0)) (let ((x 2)) (do))))"}, false);
        QTemporaryDir d;
        QFile f(d.filePath("r.totems"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(saveProject(p)); f.close();
        QVERIFY(u.w->openFile(f.fileName()));
        u.c->frame(true);
        const NodeId sum = u.at({0, 1, 0}), inner = u.at({0, 2, 1});
        u.answer = 1;
        u.drag(u.pos(sum), u.pos(inner));
        QCOMPARE(u.asked.size(), 1);
        QVERIFY(u.asked[0].contains("'x'"));
        QCOMPARE(u.doc().parent(sum), u.at({0, 1}));
        u.answer = 0;
        u.drag(u.pos(sum), u.pos(inner));
        QCOMPARE(u.doc().parent(sum), inner);
    }
    void rotateFreezeUndo() {
        Ui u("3-rotating-list");
        const NodeId list = u.at({0, 1, 0, 0});
        const QList<NodeId> order = u.doc().at(list).children;
        QVERIFY(u.w->perf.session.frozen());                         // opening never starts evolution
        u.w->findChild<QPushButton *>("edits")->click();
        QVERIFY(!u.w->perf.session.frozen());
        u.key(Qt::Key_Space);
        QTRY_VERIFY(u.doc().at(list).children != order);
        u.c->trigger("freeze");
        QTest::qWait(200);
        const QList<NodeId> held = u.doc().at(list).children;
        QTest::qWait(400);
        QCOMPARE(u.doc().at(list).children, held);
        u.c->trigger("undo");
        QCOMPARE(u.doc().at(list).children, order);
        u.key(Qt::Key_Space);
    }
    void pickTarget() {
        Ui u;
        const NodeId run = u.at({}, 0);
        u.c->select(run);
        u.key(Qt::Key_N); u.choose("swap");
        u.key(Qt::Key_Return); u.choose("Pick a target…");
        const NodeId freq = u.at({0, 1, 1, 0}), dur = u.at({0, 1, 3, 0});
        u.click(u.pos(u.at({0})));                                   // a form is not a number
        QVERIFY(u.w->shownMessage().contains("number"));
        u.click(u.pos(freq));
        u.c->select(u.at({2, 1})); u.key(Qt::Key_Return); u.choose("Pick a target…");
        while (u.c->nodeAt(u.pos(dur)) != dur) QTest::qWait(1);
        u.click(u.pos(dur));
        QCOMPARE(u.doc().at(u.at({2, 0})).value, freq.toString(QUuid::WithoutBraces));
        QCOMPARE(u.doc().at(u.at({2, 1})).value, dur.toString(QUuid::WithoutBraces));
        u.settle();
        QVERIFY(u.w->perf.session.diagnostics(run).isEmpty());
    }
    void blocksDescribeThemselves() {
        Ui u;
        const auto boxOf = [&](const NodeId &id) { const RootLayout &l = u.c->layoutOf(u.doc().rootOf(id)); return l.boxes[size_t(l.find(id))]; };
        QCOMPARE(boxOf(u.at({0, 0})).cells, 4);
        QVERIFY(boxOf(u.at({0, 0})).beat);
        QCOMPARE(boxOf(u.at({1, 0})).cells, 3);
        QCOMPARE(boxOf(u.at({1, 0}, 2)).cells, 5);                   // cycle, over five items
        QVERIFY(boxOf(u.at({1, 0, 0}, 2)).stepped);
        // Numbers in a control sit within its range; those in a list are compared with each other.
        const NodeId freq = u.at({0, 1, 1, 0});
        const double was = boxOf(freq).level;
        QVERIFY(was > 0 && was < 1);
        QVERIFY(u.c->setValue(freq, "440"));
        QVERIFY(boxOf(freq).level > was);
        const NodeId spare = u.doc().roots[3].id;
        QVERIFY(boxOf(u.doc().at(spare).children[0]).level < boxOf(u.doc().at(spare).children[1]).level);
        QCOMPARE(boxOf(u.doc().at(spare).children[2]).level, 1.0);
        QVERIFY(boxOf(u.doc().roots[4].id).level < 0);               // a loose number has nothing to be measured against
        QVERIFY(u.c->setValue(u.at({0, 0, 1}), "7"));
        QCOMPARE(boxOf(u.at({0, 0})).cells, 7);
        QCOMPARE(u.c->tick(), -1);
        u.key(Qt::Key_Space);
        QTRY_VERIFY(u.c->tick() >= 2);
        QVERIFY(!u.w->shownMessage().contains("Space plays"));
        u.key(Qt::Key_Space);
        QTRY_COMPARE(u.c->tick(), -1);
    }
    void addRowAndHints() {
        Ui u;
        QVERIFY(u.w->shownMessage().contains("Space plays"));        // until the first click or key
        const NodeId second = u.at({1});
        const RootLayout &l = u.c->layoutOf(u.doc().roots[0].id);
        const QPoint add = u.c->screenRectOf(u.doc().roots[0].id, l.boxes[size_t(l.find(second))].gap).center().toPoint();
        QTest::mouseMove(u.c, add);
        QVERIFY(u.w->shownMessage().contains("Click to add to this when"));
        QCOMPARE(u.c->cursor().shape(), Qt::PointingHandCursor);
        QTest::mouseMove(u.c, u.pos(u.at({0, 1})));
        QVERIFY(u.w->shownMessage().contains("Play one note"));
        QCOMPARE(u.c->cursor().shape(), Qt::OpenHandCursor);
        u.click(add);
        u.choose("play");
        QCOMPARE(u.doc().at(second).children.size(), 2);
        u.key(Qt::Key_Escape);
        QTest::mouseMove(u.c, QPoint(u.c->width() - 20, 20));
        QVERIFY(u.w->shownMessage().isEmpty());
        // A removed operand leaves a hole that one click fills.
        const NodeId three = u.at({1, 0, 1});
        u.c->select(three);
        u.key(Qt::Key_Delete);
        u.click(u.pos(u.at({1, 0, 1})));
        QVERIFY(u.c->chooser()->isVisible());
    }
    void quickButtons() {
        Ui u;
        const auto quick = [&](const char *id) { for (const Canvas::Quick &q : u.c->quicks()) if (q.action == id) return q.rect.center().toPoint(); return QPoint(); };
        const NodeId freq = u.at({0, 1, 1, 0}), run = u.doc().roots[0].id;
        QVERIFY(u.c->quicks().isEmpty());
        u.click(u.pos(freq));
        QVERIFY(!quick("up").isNull());
        u.click(quick("up"));
        QCOMPARE(u.doc().at(freq).value, QStringLiteral("221"));
        const qsizetype roots = u.doc().roots.size();
        u.click(quick("up"));                                        // QTest's double click is only the second press
        QTest::mouseDClick(u.c, Qt::LeftButton, {}, quick("up"));    // two quick presses count twice, and never add a totem
        QCOMPARE(u.doc().at(freq).value, QStringLiteral("223"));
        QCOMPARE(u.doc().roots.size(), roots);
        QVERIFY(!u.c->chooser()->isVisible());
        u.c->select(run);
        u.click(quick("arm"));
        QVERIFY(!u.doc().root(run)->armed);
        // They never cover another totem, at any zoom, and leave with the rest of the controls.
        for (const double zoom : {0.5, 1.0, 1.6}) {
            u.c->view.zoom = zoom;
            for (const Canvas::Quick &q : u.c->quicks())
                for (const Root &r : u.doc().roots) QVERIFY(!u.c->screenRectOf(r.id, u.c->layoutOf(r.id).bounds()).intersects(q.rect));
        }
        u.key(Qt::Key_H);
        QVERIFY(u.c->quicks().isEmpty());
        u.key(Qt::Key_H);
        QVERIFY(!u.c->quicks().isEmpty());
    }
    void carryingShowsWhereItFits() {
        Ui u;
        const NodeId play = u.at({0, 1});
        const QPoint from = u.pos(play);
        QCOMPARE(u.c->welcomes(), 0);
        QTest::mousePress(u.c, Qt::LeftButton, {}, from);
        QTest::mouseMove(u.c, from + QPoint(30, 0));
        QVERIFY(u.c->welcomes() >= 2);                               // the empty When here and the one in the parked Run
        u.key(Qt::Key_Escape);
        QTest::mouseRelease(u.c, Qt::LeftButton, {}, from + QPoint(30, 0));
        QCOMPARE(u.c->welcomes(), 0);
    }
    void barButtons() {
        Ui u;
        auto *undo = u.w->findChild<QPushButton *>("undo"), *redo = u.w->findChild<QPushButton *>("redo"), *add = u.w->findChild<QPushButton *>("add");
        QVERIFY(!undo->isEnabled() && !redo->isEnabled());
        const NodeId freq = u.at({0, 1, 1, 0});
        QVERIFY(u.c->setValue(freq, "300"));
        QTest::mouseClick(undo, Qt::LeftButton);
        QCOMPARE(u.doc().at(freq).value, QStringLiteral("220"));
        QTest::mouseClick(redo, Qt::LeftButton);
        QCOMPARE(u.doc().at(freq).value, QStringLiteral("300"));
        const qsizetype n = u.doc().roots.size();
        QTest::mouseClick(add, Qt::LeftButton);
        u.choose("list");
        QCOMPARE(u.doc().roots.size(), n + 1);
        u.w->resize(960, 600);                                       // everything still fits at the smallest size
        QTest::qWait(20);
        for (QPushButton *b : u.w->findChildren<QPushButton *>()) if (b->isVisible() && !b->text().isEmpty())
            QVERIFY2(b->width() >= b->fontMetrics().horizontalAdvance(b->text()) + 8, qPrintable(b->text()));
    }
    void examplesOpenClean() {
        for (const char *name : {"1-first-gesture", "2-computed-controls", "3-rotating-list", "4-acid", "5-electropop", "6-arpeggios-in-phase"}) {
            Ui u(name);
            for (const double scale : {1.0, 1.5}) {
                u.c->setTextScale(scale);
                QList<QRectF> all;
                for (const Root &r : u.doc().roots) {
                    const QRectF b = u.c->layoutOf(r.id).bounds().translated(r.x, r.y);
                    if (qEnvironmentVariableIsSet("SHOW")) qInfo() << name << scale << b;
                    for (const QRectF &o : std::as_const(all)) if (!qEnvironmentVariableIsSet("SHOW")) QVERIFY2(!o.intersects(b), qPrintable(QStringLiteral("%1 at %2, %3 at text size %4").arg(QLatin1String(name)).arg(r.x).arg(r.y).arg(scale)));
                    all << b;
                    for (const Diagnostic &d : u.w->perf.session.diagnostics(r.id)) QVERIFY2(!r.armed || !d.error, qPrintable(d.message));
                }
            }
        }
    }
    // The demo plays as written: kick on the beat with a gap every eighth bar, claps on two and four, a 303 that follows its lists.
    void acidDemoPlays() {
        Ui u("4-acid");
        QVERIFY(u.w->shownMessage().contains("Space plays"));        // nothing is parked or missing
        QVERIFY(u.w->openFile(QStringLiteral(RESOURCES "/examples/4-acid.totems")));
        QVERIFY(u.w->windowTitle().startsWith("Untitled"));          // a supplied example is never saved over
        Rig rig(u.doc(), u.w->perf.session.registry());
        QHash<QString, QList<quint64>> when;
        QHash<QString, double> loud[10];
        double bright[10] = {};
        rig.start();
        for (int t = 0; t < 640; ++t) {
            const Report r = rig.tick();
            QVERIFY2(r.diagnostics.isEmpty(), r.diagnostics.isEmpty() ? "" : qPrintable(QStringLiteral("tick %1: %2").arg(t).arg(r.diagnostics[0].message)));
            if (t >= 380 && t < 384) QVERIFY(r.events.empty());      // a beat of silence before the drop
            for (const PlayEvent &e : r.events) {
                when[e.instrument->key] << r.tick;
                loud[t / 64][e.instrument->key] = std::max(loud[t / 64][e.instrument->key], e.control("amp"));
                if (e.instrument->key == u"acid") bright[t / 64] = std::max(bright[t / 64], e.control("cutoff"));
            }
        }
        QCOMPARE(loud[0].keys(), QStringList{"sine"});               // it opens with the melody alone
        QCOMPARE(when["sine"].first(4), (QList<quint64>{0, 3, 6, 6}));    // the line at half speed, and no echo before its note
        for (const quint64 t : when["kick"]) QVERIFY(t % 4 == 0 && t >= 128 && (t < 256 || t >= 384));   // none in the breakdown or build
        QCOMPARE(when["kick"].size(), 6 * 16 + 1);                   // and one deep one on the drop
        QCOMPARE(when["kick"].count(384), 2);
        QVERIFY(when["hat"].contains(384) && when["noise"].contains(384) && when["noise"].contains(378));   // riser, then crash
        QVERIFY(when["clap"].first() == 196 && when["clap"].contains(379));
        QVERIFY(loud[6]["kick"] > 1.5 * loud[3]["kick"] && loud[6]["acid"] > 1.5 * loud[3]["acid"]);
        QVERIFY(bright[6] > 2.5 * bright[3] && bright[6] > 6 * bright[4]);
        QVERIFY(when["pulse"].contains(448) && !loud[6].contains("sine") && loud[9].contains("sine") && loud[9].contains("pad"));
        // The level lists show the present section.
        const RootLayout &l = u.c->layoutOf(u.doc().roots[1].id);
        QVERIFY(std::any_of(l.boxes.begin(), l.boxes.end(), [](const Box &b) { return b.stepped && b.hold == 64; }));
    }
    // The song plays as written: an intro without a kick, verses and choruses on their chords, a middle eight over a bass that walks down,
    // a breakdown without the tune, and drums alone at half time before the last chorus.
    void electropopPlays() {
        Ui u("5-electropop");
        QVERIFY(u.w->shownMessage().contains("Space plays"));
        const Document before = u.doc();
        const auto pitch = [](double semitones, double from = 220) { return from * std::pow(2, semitones / 12); };
        const auto same = [](double a, double b) { return std::fabs(a - b) < 0.01; };
        for (const bool live : {false, true}) {
            Rig rig(before, u.w->perf.session.registry());
            rig.session.setFrozen(!live);
            rig.start();
            QHash<QString, QList<quint64>> when;
            QHash<quint64, QList<double>> pads, leads, basses;
            QList<quint64> trades, guest;
            QHash<QString, double> loud[9];
            QHash<QString, QList<quint64>> metal;
            for (int t = 0; t < 1152; ++t) {
                const Report r = rig.tick();
                QVERIFY2(r.diagnostics.isEmpty(), r.diagnostics.isEmpty() ? "" : qPrintable(QStringLiteral("tick %1: %2").arg(t).arg(r.diagnostics[0].message)));
                for (const Delta &x : r.deltas) if (x.kind == EditRequest::Trade) trades << r.tick;
                for (const PlayEvent &e : r.events) {
                    const QString key = e.instrument->key;
                    when[key] << r.tick;
                    if (t / 128 == 7 && e.control("dur") < 1) metal[key] << r.tick - 896;
                    loud[t / 128][key] = std::max(loud[t / 128][key], e.control("amp"));
                    if (e.rootId == before.roots[10].id) guest << r.tick;
                    if (key == u"pad") pads[r.tick] << e.control("freq");
                    if (e.rootId == before.roots[6].id && key != u"pulse") leads[r.tick] << e.control("freq");
                    if (e.rootId == before.roots[4].id && e.control("dur") > 1) basses[r.tick] << e.control("freq");
                }
            }
            // Intro: the sequencer from the first tick, drums from the fifth bar, and no bass, tune or choir.
            QVERIFY(when["pulse"].first() == 0 && when["kick"].first() == 64);
            QVERIFY(!loud[0].contains("acid") && !loud[0].contains("pad") && loud[0].contains("hat"));
            // Four on the floor in the verses and choruses.
            for (const int s : {1, 2, 3, 4, 8}) for (int t = s * 128; t < s * 128 + 124; t += 4) QVERIFY2(when["kick"].contains(t), qPrintable(QString::number(t)));
            // The chorus: D with the tune on F sharp, then C sharp minor two bars on. A crash opens each.
            QVERIFY(pads[256].size() == 3 && same(pads[256][0], pitch(-7)) && same(pads[256][1], pitch(-3)) && same(pads[256][2], pitch(0)));
            QVERIFY(pads[288].size() == 3 && same(pads[288][0], pitch(4)) && same(pads[288][1], pitch(7)) && same(pads[288][2], pitch(11)));
            QVERIFY(same(leads[256].value(0), pitch(21)) && same(leads[128].value(0), pitch(19)));
            for (const quint64 t : {256, 512, 1024}) QVERIFY(when["noise"].contains(t) && when["clap"].contains(t + 4));
            QVERIFY(!pads.contains(128) && loud[2]["pad"] > 2 * loud[3]["pad"]);
            // The middle eight: no kick on the floor, and a held bass that walks down from A by semitones.
            for (int bar = 0; bar < 6; ++bar) QVERIFY2(basses[640 + 16 * bar].size() == 1 && same(basses[640 + 16 * bar][0], pitch(-bar, 110)), qPrintable(QString::number(bar)));
            QVERIFY(same(pads[640 + 64][1], pitch(-7 + 3)));               // D minor over the F
            QVERIFY(same(leads[640].value(0), pitch(19)) && loud[5].contains("sine"));
            // The breakdown: no tune and no choir.
            for (int t = 768; t < 896; ++t) QVERIFY(!leads.contains(t) && !pads.contains(t));
            // The metal passage: drums and nothing else. Both feet gallop for four bars and then play every sixteenth, the snare is on
            // the third beat alone until it joins the kicks through the last bar, and a china cymbal marks every beat.
            QStringList drums = loud[7].keys();
            drums.sort();
            QCOMPARE(drums, (QStringList{"clap", "hat", "kick", "noise"}));
            QList<quint64> feet, snare, china;
            for (const quint64 t : metal["kick"]) if (!feet.contains(t)) feet << t;
            for (int t = 0; t < 128; ++t) QCOMPARE(feet.contains(t), t >= 60 || t % 4 != 1);
            for (const quint64 t : metal["clap"]) if (t < 120) snare << t;
            QCOMPARE(snare, (QList<quint64>{8, 24, 40, 56, 72, 88, 104, 113, 115, 117, 119}));
            for (const quint64 t : metal["hat"]) QVERIFY(t % 4 == 0);
            QCOMPARE(metal["hat"].size(), 32);
            QVERIFY(loud[7]["kick"] > loud[8]["kick"]);
            // Then everything for the last chorus, which is the loudest of the three.
            QVERIFY(loud[8]["kick"] > loud[2]["kick"] && loud[8]["pad"] > loud[2]["pad"]);
            if (!live) { QVERIFY(trades.isEmpty() && guest.isEmpty()); continue; }
            // With edits live the sequencer's pattern is traded halfway through every section but the metal one, and the guest plays the last chorus.
            QCOMPARE(trades, (QList<quint64>{64, 192, 320, 448, 576, 704, 832, 1088}));
            QVERIFY(!guest.isEmpty() && guest.first() >= 1024);
            rig.tick();                                                   // the guest lies down as the song comes round
            QCOMPARE(rig.session.draft().nodes, before.nodes);            // and everything is given back
            QCOMPARE(rig.session.draft().roots, before.roots);
        }
    }
    // The second mallet plays what the first does, a note further ahead every four bars, until they meet again. The clappers do the same.
    void arpeggiosGoOutOfPhase() {
        Ui u("6-arpeggios-in-phase");
        QVERIFY(u.w->shownMessage().contains("Space plays"));
        const Document before = u.doc();
        const auto pitch = [](double semitones, double from) { return from * std::pow(2, semitones / 12); };
        const auto same = [](double a, double b) { return std::fabs(a - b) < 0.01; };
        const QList<int> pattern{7, 10, 12, 5, 7, 15, 12, 10, 5, 12, 7, 10}, hands{1, 1, 1, 0, 1, 1, 0, 1, 0, 1, 1, 0};
        for (const bool live : {false, true}) {
            Rig rig(before, u.w->perf.session.registry());
            rig.session.setFrozen(!live);
            rig.start();
            QHash<quint64, double> first, second, arpeggio, bass;
            QHash<quint64, QList<double>> claps;
            QHash<quint64, int> line;
            QList<quint64> trades, guest;
            for (int t = 0; t < 1024; ++t) {
                const Report r = rig.tick();
                QVERIFY2(r.diagnostics.isEmpty(), r.diagnostics.isEmpty() ? "" : qPrintable(QStringLiteral("tick %1: %2").arg(t).arg(r.diagnostics[0].message)));
                for (const Delta &x : r.deltas) if (x.kind == EditRequest::Trade) trades << r.tick;
                for (const PlayEvent &e : r.events) {
                    const QString key = e.instrument->key;
                    const double f = e.control("freq");
                    if (e.rootId == before.roots[5].id && e.control("dur") > 0.1) first[r.tick] = f;
                    if (e.rootId == before.roots[6].id && e.control("dur") > 0.1) second[r.tick] = f;
                    if (e.rootId == before.roots[1].id && key == u"pulse") arpeggio[r.tick] = f;
                    if (e.rootId == before.roots[3].id && key == u"pad" && e.control("pan") == 0) bass[r.tick] = f;
                    if (e.rootId == before.roots[4].id) line[r.tick / 128]++;
                    if (key == u"clap") claps[r.tick] << f;
                    if (e.rootId == before.roots[8].id) guest << r.tick;
                }
            }
            // The mallets come in together in the fifth bar of the second section and never rest.
            for (int t = 0; t < 1024; ++t) {
                QCOMPARE(first.contains(t), t >= 192);
                if (t < 192) continue;
                const int ahead = (t - 192) / 64;
                QVERIFY2(same(first[t], pitch(pattern[t % 12], 220)) && same(second[t], pitch(pattern[(t + ahead) % 12], 220)), qPrintable(QString::number(t)));
                QCOMPARE(same(first[t], second[t]), ahead % 12 == 0 || pattern[t % 12] == pattern[(t + ahead) % 12]);
            }
            QVERIFY(same(first[1000], second[1000]) && !same(first[300], second[300]));     // together again at the end
            // The clappers: one rhythm in eighths, the second ahead by the same amount.
            for (int t = 512; t < 768; ++t) {
                const int e = t / 2, ahead = (t - 192) / 64;
                QCOMPARE(claps[t].size(), t % 2 ? 0 : hands[e % 12] + hands[(e + ahead) % 12]);
            }
            // The arpeggio goes by threes through four chords of two bars, over the organ's A, F, C and E.
            if (!live) for (int t = 0; t < 128; ++t) QVERIFY(same(arpeggio[t], pitch(QList<QList<int>>{{0, 3, 7}, {0, 3, 8}, {-2, 3, 7}, {-2, 2, 7}}[t / 32][t % 3], 110)));
            for (int k = 0; k < 4; ++k) QVERIFY(same(bass[128 + 32 * k], pitch(QList<int>{0, -4, -9, -5}[k], 55)));
            // The line above grows by a note a section, and rests while the clappers begin.
            QVERIFY(line[0] == 0 && line[1] == 64 && line[4] == 0 && line[7] == 64);
            if (!live) { QVERIFY(trades.isEmpty() && guest.isEmpty()); continue; }
            QCOMPARE(trades, (QList<quint64>{64, 192, 320, 448, 576, 704, 832, 960}));
            QVERIFY(!guest.isEmpty() && guest.first() >= 896);
            QVERIFY(same(arpeggio[68], pitch(15, 110)));               // the traded figure is heard: the middle note an octave up, where the top was
            rig.tick();
            QCOMPARE(rig.session.draft().nodes, before.nodes);
            QCOMPARE(rig.session.draft().roots, before.roots);
        }
    }
    void reliefIsOnlySkinDeep() {
        Ui u("1-first-gesture");
        u.c->setCarved(false);                                       // the block look
        u.c->select({});
        const NodeId root = u.doc().roots[0].id, inner = u.at({0});
        const QRectF where = u.c->screenRect(inner);
        const QRect r = u.c->screenRectOf(root, u.c->layoutOf(root).bounds()).toRect();   // screenRect is the header only
        const auto look = [&] { return u.c->grab().toImage().convertToFormat(QImage::Format_RGB32); };
        const auto light = [&](const QImage &i, QPoint at) { return qGray(i.pixel(at * i.devicePixelRatio())); };
        const QPoint face(r.x() + 5, r.bottom() - 40), left(r.x(), r.bottom() - 40), right(r.x() + r.width() - 1, r.bottom() - 40), side(r.x() + r.width() + 2, r.bottom() - 40);
        QImage i = look();
        QVERIFY(light(i, left) > light(i, face) && light(i, right) < light(i, face));
        QVERIFY(light(i, side) > 15 && light(i, side) < light(i, face));   // the slab shows against the canvas
        QVERIFY(u.c->nodeAt(side).isNull());                        // and cannot be clicked
        u.c->setRelief(false);
        i = look();
        QVERIFY(light(i, left) == light(i, face) && light(i, right) == light(i, face) && light(i, side) < 12);
        QCOMPARE(u.c->screenRect(inner), where);
    }
    // Only what moves is repainted, so what is on the screen must stay what a whole repaint would give.
    // Carved totems are blended with what is behind them, which may round differently by a level or two.
    void strikesRepaintWhatTheyMove() {
        for (const auto &[name, carved] : {std::pair{"1-first-gesture", true}, {"3-rotating-list", true}, {"4-acid", true}, {"1-first-gesture", false}, {"4-acid", false}}) {
            Ui u(name);
            u.c->setCarved(carved);
            u.c->select({});
            u.w->perf.setSimulate(true);
            u.w->perf.play();
            QTRY_VERIFY_WITH_TIMEOUT(u.c->tick() >= 1, 8000);
            QImage last;
            int moved = 0;
            for (int i = 0; i < 60; ++i) {
                QTest::qWait(17);
                QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
                const QImage screen = u.w->screen()->grabWindow(u.w->winId()).toImage().convertToFormat(QImage::Format_RGB32);
                const QImage whole = u.w->grab().toImage().convertToFormat(QImage::Format_RGB32);
                QCOMPARE(screen.size(), whole.size());
                QRect wrong;
                for (int y = 0; y < whole.height(); ++y) for (int x = 0; x < whole.width(); ++x) if (const QRgb a = screen.pixel(x, y), b = whole.pixel(x, y); a != b && (!carved || std::max({std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)), std::abs(qBlue(a) - qBlue(b))}) > 2)) wrong |= QRect(x, y, 1, 1);
                if (!wrong.isEmpty() && qEnvironmentVariableIsSet("SHOW")) { screen.save(qEnvironmentVariable("SHOW") + "-screen.png"); whole.save(qEnvironmentVariable("SHOW") + "-whole.png"); }
                QVERIFY2(wrong.isEmpty(), qPrintable(QStringLiteral("%1, look %2, tick %3: %4,%5 %6x%7").arg(name).arg(i).arg(u.c->tick()).arg(wrong.x()).arg(wrong.y()).arg(wrong.width()).arg(wrong.height())));
                moved += whole != last;
                last = whole;
            }
            QVERIFY(moved > 5);
        }
    }
    void carvedTotemsAreReadable() {
        // Words stand out from every material, however deep, at every hour, in colour and in grey, read or parked.
        const auto lin = [](int v) { const double s = v / 255.0; return s <= 0.03928 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4); };
        const auto light = [&](const QColor &c) { return 0.2126 * lin(c.red()) + 0.7152 * lin(c.green()) + 0.0722 * lin(c.blue()); };
        const auto contrast = [&](const QColor &a, const QColor &b) { const double x = light(a), y = light(b); return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05); };
        double worst = 21;
        for (int r = 0; r < 256; r += 5) for (int g = 0; g < 256; g += 5) for (int b = 0; b < 256; b += 5) worst = std::min(worst, contrast({r, g, b}, Canvas::inkOn({r, g, b})));
        QVERIFY2(worst >= 4, qPrintable(QString::number(worst)));
        Ui u("1-first-gesture");
        QVERIFY(u.c->carved());
        // The paints differ in brightness, not only in hue, and so does each from its own words.
        const QList<QColor> paints{u.c->paintOf(Tag::Control, ":freq", false), u.c->paintOf(Tag::Number, "0.5", false), u.c->paintOf(Tag::Number, "5", false), u.c->paintOf(Tag::Reference, "clock", false)};
        for (int i = 0; i + 1 < paints.size(); ++i) QVERIFY2(contrast(paints[i], paints[i + 1]) >= 1.5, qPrintable(QStringLiteral("%1 and %2: %3").arg(paints[i].name(), paints[i + 1].name()).arg(contrast(paints[i], paints[i + 1]))));
        // Every kind of panel has a paint of its own.
        const QStringList kinds{"when", "zmod", "and", "+", "list", "play", "trade", "heard"};
        for (int i = 0; i < kinds.size(); ++i) for (int j = 0; j < i; ++j) {
            const QColor a = u.c->panelOf(Canvas::kindOf(kinds[i]), false, false), b = u.c->panelOf(Canvas::kindOf(kinds[j]), false, false);
            QVERIFY2(std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue()) >= 90, qPrintable(kinds[i] + " and " + kinds[j]));
        }
        QCOMPARE(Canvas::kindOf("mod"), Canvas::kindOf("zmod"));
        // The same places are aimed at whatever the look.
        const NodeId play = u.at({0, 1});
        const QRectF where = u.c->screenRect(play);
        u.c->setCarved(false);
        QCOMPARE(u.c->screenRect(play), where);
        u.c->setCarved(true);
        // Words go only when asked, and only from afar. What is said about a block stays.
        u.c->select(play);
        const QString said = u.c->statusText();
        while (u.c->view.zoom > 0.4) u.c->zoomBy(0.8, QPointF(300, 300));
        QVERIFY(!u.c->hushed());
        u.c->setQuiet(true);
        QVERIFY(u.c->hushed());
        QCOMPARE(u.c->statusText(), said);
        u.c->zoomBy(1 / u.c->view.zoom, QPointF(300, 300));
        QVERIFY(!u.c->hushed());
    }
    void outlineFollowsTheNumbers() {
        Ui u(nullptr);
        u.load(docOf({"(run (play sine :freq (at (list 100 300 200) clock)))"}));
        const auto widths = [&] { QList<double> w; const NodeId r = u.doc().roots[0].id; for (const Canvas::Band &b : u.c->outline(u.doc(), u.c->layoutOf(r), 0)) if (b.box >= 0) w << b.rect.width(); return w; };
        const QList<double> w = widths();
        QCOMPARE(w.size(), 3);
        QVERIFY(w[0] < w[2] && w[2] < w[1]);
        QVERIFY(w[0] < u.bounds(u.doc().roots[0].id).width() && w[1] > u.bounds(u.doc().roots[0].id).width());
        // The bands cover the totem from head to foot, with no gap.
        double y = 0;
        for (const Canvas::Band &b : u.c->outline(u.doc(), u.c->layoutOf(u.doc().roots[0].id), 0)) { QCOMPARE(b.rect.top(), y); y = b.rect.bottom(); }
        QCOMPARE(y, u.bounds(u.doc().roots[0].id).height());
    }
    void piecesKeepTheirMaterialAndWear() {
        Ui u(nullptr);
        Document d = docOf({"(run (play kick :amp (at (list 0.1 0.2) clock)))", "(run (play acid :freq (at (list 100 200 300) clock)))"});
        d.roots[1].x = 520;
        u.load(d);
        const NodeId a = u.doc().roots[0].id, b = u.doc().roots[1].id, list = u.at({0, 1, 0, 0}, 1), item = u.at({0, 1, 0, 0, 1}, 1);
        const auto of = [&](const NodeId &id) { return Canvas::materialName(u.c->materialOf(id, u.doc().rootOf(id))); };
        QCOMPARE(of(a), "basalt");
        QCOMPARE(of(b), "brass");
        QCOMPARE(of(list), "brass");
        const Registry reg = u.w->perf.session.registry();
        const auto put = [&](const NodeId &what, const Place &at) { return u.w->perf.session.apply({"move", [=](Document &x) { return moveNode(x, reg, what, at); }}); };
        const QString moved = put(list, Place::into(a));
        QVERIFY2(moved.isEmpty(), qPrintable(moved));
        QCOMPARE(u.doc().rootOf(list), a);
        QCOMPARE(of(list), "brass");                                 // it shows where it came from
        QCOMPARE(of(item), "brass");
        QCOMPARE(of(a), "basalt");
        // Worked on, and both are there after saving and opening again.
        QVERIFY(u.c->setValue(item, "250"));
        QCOMPARE(u.c->view.wear.value(item), 1);
        QString why;
        const Project again = loadProject(saveProject(u.w->perf.session.project(u.c->view)), &why).value_or(Project{});
        QCOMPARE(again.view.origin.value(list), "brass");
        QCOMPARE(again.view.wear.value(item), 1);
        u.c->trigger("undo");
        u.c->trigger("undo");
        QCOMPARE(u.doc().rootOf(list), b);                           // home again, and nothing to tell
        QVERIFY(!u.c->view.origin.contains(list) && !u.c->view.origin.contains(item));
    }
    void lightFollowsTheMusic() {
        Ui u(nullptr);
        Document d = docOf({"(run (play sine :amp 0.25 :dur 0.05) (play sine :amp 0.25 :dur 0.05) (play sine :amp 0.25 :dur 0.05) (play sine :amp 0.25 :dur 0.05))"});
        d.bpm = 300;
        u.load(d);
        QCOMPARE(u.c->hour(), 0.0);
        u.w->perf.play();
        // The sun is looked at as often as it is drawn: it never leaves its place by more than a hand's breadth of pixels.
        QPointF last = u.c->sunAt(u.c->hour());
        double leap = 0, slip = 0, shift = 0, sky = u.c->skyHour();
        QRectF shade;
        const auto watch = [&] {
            const QRectF cast = u.c->shadowBounds();
            if (!shade.isEmpty()) slip = std::max({slip, std::abs(cast.left() - shade.left()), std::abs(cast.right() - shade.right()), std::abs(cast.bottom() - shade.bottom())});
            shade = cast;
            shift = std::max(shift, std::abs(u.c->skyHour() - sky));
            sky = u.c->skyHour();
            const QPointF now = u.c->sunAt(u.c->hour()); leap = std::max(leap, QLineF(last, now).length()); last = now;
        };
        QTRY_VERIFY_WITH_TIMEOUT((QTest::qWait(8), watch(), u.c->hour() > 0.15), 9000);
        QTRY_VERIFY_WITH_TIMEOUT(u.c->seenHour() > 0.13, 3000);      // and the picture keeps up
        u.w->perf.stop();
        QTRY_VERIFY_WITH_TIMEOUT((QTest::qWait(8), watch(), u.c->hour() == 0.0), 15000);                      // back the way it came, not at once
        QVERIFY2(leap > 0 && leap < 12, qPrintable(QString::number(leap)));
        QVERIFY2(slip > 0 && slip < 6, qPrintable(QString::number(slip)));                                       // the shadows go with it, and so does the sky
        QVERIFY2(shift > 0 && shift < 0.02, qPrintable(QString::number(shift)));
        QTRY_COMPARE(u.c->seenHour(), 0.0);
        QCOMPARE(u.c->skyHour(), 0.0);
        // Made a strip at a time, the picture is the same as one made in one go.
        QTest::qWait(400);
        const QImage strips = u.c->grab().toImage();
        u.c->setCarved(false);
        u.c->setCarved(true);
        QCOMPARE(u.c->grab().toImage(), strips);
        u.c->setReducedMotion(true);                                 // the sun stands still
        u.w->perf.play();
        QTRY_VERIFY_WITH_TIMEOUT(u.c->tick() >= 12, 6000);
        QCOMPARE(u.c->hour(), 0.0);
        u.w->perf.stop();
        QTRY_VERIFY(u.w->perf.stopped());
    }
    void theSunKeepsTime() {
        // The way is measured in beats: the same however many frames it is drawn in, and so twice as fast at twice the tempo.
        const auto after = [](double beats, double step) { double h = 0, pace = 0; for (int i = 0; i < int(std::lround(beats / step)); ++i) Canvas::sail(h, pace, 0.8, step); return h; };
        QVERIFY(std::abs(after(20, 0.04) - after(20, 0.5)) < 0.002);
        QVERIFY(after(4, 0.05) < 0.05 && after(200, 0.05) == 0.8);
        // Slow, never backwards, never past its goal, and with no jerk when the goal changes.
        double h = 0, pace = 0, before = 0;
        for (int i = 0; i < 6000; ++i) {
            const double was = h, goal = i < 3000 ? 0.9 : 0.4;
            Canvas::sail(h, pace, goal, 0.035);
            QVERIFY(std::abs(h - was) <= 0.012 * 0.035 + 1e-6);
            QVERIFY(i < 3000 ? h >= was && h <= 0.9 + 1e-9 : h >= 0.4 - 0.002);
            QVERIFY(std::abs((h - was) - before) < 5e-5);
            before = h - was;
        }
        QCOMPARE(h, 0.4);
        // The arc has no corner in it.
        Ui u(nullptr);
        QPointF turn = u.c->sunAt(0.001) - u.c->sunAt(0);
        for (int i = 1; i < 999; ++i) {
            const QPointF next = u.c->sunAt((i + 1) / 1000.0) - u.c->sunAt(i / 1000.0);
            QVERIFY2(QLineF(turn, next).length() < 0.12, qPrintable(QString::number(i)));
            turn = next;
        }
    }
    void loudNotesPushFurther() {
        Ui u("1-first-gesture");
        Project p;
        p.doc = docOf({"(run (when (= clock 1) (play pulse :amp 0.02) (play pulse :amp 0.6)))"});
        QFile f(u.data.filePath("loud.totems"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(saveProject(p)); f.close();
        QVERIFY(u.w->openFile(f.fileName()));
        u.w->perf.setSimulate(true);
        const NodeId quiet = u.at({0, 1}), loud = u.at({0, 2});
        const QRectF where = u.c->screenRect(loud);
        const auto strike = [&] { u.w->perf.play(); return QTest::qWaitFor([&] { return u.c->tick() >= 1; }, 8000); };
        QVERIFY(strike());
        QVERIFY(u.c->liftOf(quiet) > 2 && u.c->liftOf(loud) > 1.5 * u.c->liftOf(quiet));
        QCOMPARE(u.c->screenRect(loud), where);                     // only the drawing moves, so aim is unaffected
        QTRY_VERIFY_WITH_TIMEOUT(u.c->liftOf(loud) == 0 && u.c->liftOf(quiet) == 0, 1000);
        for (const bool calm : {true, false}) {                     // Reduced Motion, then Flat Blocks: nothing moves
            u.w->perf.stop();
            QTRY_VERIFY(u.w->perf.stopped());
            u.c->setReducedMotion(calm);
            u.c->setRelief(calm);
            QVERIFY(strike());
            QCOMPARE(u.c->liftOf(loud), 0.0);
        }
    }
    void handlingHasWeight() {
        for (const int look : {0, 1, 2}) {                          // carved, Flat Blocks, Reduced Motion
            Ui u("1-first-gesture");
            u.c->setRelief(look != 1);
            u.c->setReducedMotion(look == 2);
            const bool moves = look == 0;
            u.c->select({});
            const auto save = [&](const char *n) { if (moves && qEnvironmentVariableIsSet("SHOW")) u.w->grab().save(qEnvironmentVariable("SHOW") + n + ".png"); };
            const NodeId root = u.doc().roots[0].id, zmod = u.at({0, 0}), play = u.at({0, 1}), second = u.at({1});
            const QRectF z = u.c->screenRect(zmod), s = u.c->screenRect(second);
            const QImage before = u.c->grab().toImage();
            const QPoint from = u.c->screenRect(play).center().toPoint(), to(int(s.x()) + 60, int(s.y()) + 1);   // the line before the second When
            QTest::mousePress(u.c, Qt::LeftButton, {}, from);
            for (int i = 1; i <= 6; ++i) QTest::mouseMove(u.c, from + (to - from) * i / 6);
            QTest::qWait(250);
            save("1-parted");
            QCOMPARE(u.c->unsettled(), moves);                       // the blocks at the line have parted
            QCOMPARE(u.c->screenRect(zmod), z);                      // but aiming goes by where they rest
            QCOMPARE(u.c->screenRect(second), s);
            QTest::mouseRelease(u.c, Qt::LeftButton, {}, to);
            QCOMPARE(u.doc().parent(play), root);
            QCOMPARE(u.c->unsettled(), moves);
            for (const char *n : {"2-falling", "3-falling", "4-landed", "5-landed"}) { QTest::qWait(40); save(n); }
            QTRY_VERIFY_WITH_TIMEOUT(!u.c->unsettled(), 2000);
            save("6-rest");
            // Undone, all is as it was; and a cancelled drag leaves nothing behind.
            u.c->trigger("undo");
            QTRY_VERIFY(u.doc().parent(play) == u.at({0}));
            u.c->select({});
            QTest::mouseMove(u.c, QPoint(5, 5));
            QTest::mousePress(u.c, Qt::LeftButton, {}, from);
            for (int i = 1; i <= 6; ++i) QTest::mouseMove(u.c, from + (to - from) * i / 6);
            QTest::qWait(60);
            u.key(Qt::Key_Escape);
            QTest::mouseRelease(u.c, Qt::LeftButton, {}, to);
            QTRY_VERIFY_WITH_TIMEOUT(!u.c->unsettled(), 2000);
            u.c->select({});
            QTest::mouseMove(u.c, QPoint(5, 5));
            QTest::qWait(30);
            const QImage after = u.c->grab().toImage();
            QRect differs;
            for (int y = 0; y < before.height() - 32 * before.devicePixelRatio(); ++y) for (int x = 0; x < before.width(); ++x) if (before.pixel(x, y) != after.pixel(x, y)) differs |= QRect(x, y, 1, 1);
            save("7-after");
            QCOMPARE(differs, QRect());
        }
    }
    void scrubbingReshapesAList() {
        Ui u("3-rotating-list");
        const RootLayout &l = u.c->layoutOf(u.doc().roots[0].id);
        QList<Box> cells;
        for (const Box &b : l.boxes) if (b.level >= 0 && u.doc().at(u.doc().parent(b.id)).value == u"list") cells << b;
        QVERIFY(cells.size() >= 3);
        const auto low = *std::min_element(cells.begin(), cells.end(), [](const Box &a, const Box &b) { return a.level < b.level; });
        const QRectF where = u.c->screenRect(low.id);
        QVERIFY(low.level < 0.2);
        QVERIFY(u.c->setValue(low.id, "99999"));
        const RootLayout &n = u.c->layoutOf(u.doc().roots[0].id);
        QCOMPARE(n.boxes[size_t(n.find(low.id))].level, 1.0);
        for (const Box &b : cells) if (b.id != low.id) QVERIFY(n.boxes[size_t(n.find(b.id))].level < 0.2);
        QCOMPARE(u.c->screenRect(low.id).topLeft(), where.topLeft());
    }
    void armedTotemsStand() {
        for (const char *name : {"1-first-gesture", "3-rotating-list", "4-acid"}) {      // the land comes up to every armed totem
            Ui u(name);
            const auto land = u.c->ground();
            for (size_t i = 1; i < land.size(); ++i) QCOMPARE(land[i].from, land[i - 1].to);
            for (const Root &r : u.doc().roots) if (r.armed && r.on.isNull()) {
                const QRectF b = u.c->layoutOf(r.id).bounds().translated(r.x, r.y);
                const auto under = std::find_if(land.begin(), land.end(), [&](const Canvas::Ground &g) { return b.center().x() < g.to; });
                QVERIFY(under->from <= b.left() && under->to >= b.right() && under->y > b.bottom() && under->y < b.bottom() + 20);
            }
        }
        Ui u("1-first-gesture");
        const NodeId second = u.doc().roots[1].id;
        const QList<Root> before = u.doc().roots;
        QCOMPARE(u.c->stood(second), 0.0);
        u.c->select(second);
        u.c->trigger("arm");
        QVERIFY(u.doc().root(second)->armed);
        QVERIFY(u.c->stood(second) < 1);                            // it gets up
        QTRY_COMPARE_WITH_TIMEOUT(u.c->stood(second), 1.0, 2000);
        for (qsizetype i = 0; i < before.size(); ++i) QCOMPARE(QPointF(u.doc().roots[i].x, u.doc().roots[i].y), QPointF(before[i].x, before[i].y));   // where it was
        // Level ground is asked for, and is one step to undo.
        const QList<Root> armed = u.doc().roots;
        u.key(Qt::Key_G);
        double foot = 0;
        QList<QRectF> all;
        for (const Root &r : u.doc().roots) {
            const QRectF b = u.c->layoutOf(r.id).bounds().translated(r.x, r.y);
            for (const QRectF &o : std::as_const(all)) QVERIFY(!o.intersects(b));
            all << b;
            if (r.armed && foot == 0) foot = b.bottom();
            if (r.armed) QCOMPARE(b.bottom(), foot);
        }
        for (const Root &r : u.doc().roots) if (!r.armed) QVERIFY(r.y > foot);
        u.c->trigger("undo");
        QVERIFY(u.doc().roots == armed);
        u.c->trigger("arm");
        QVERIFY(u.c->stood(second) > 0);
        QTRY_COMPARE_WITH_TIMEOUT(u.c->stood(second), 0.0, 2000);
        u.c->setReducedMotion(true);
        u.c->trigger("arm");
        QCOMPARE(u.c->stood(second), 1.0);                          // at once
    }
    void polesAreBuiltByHand() {
        Ui u(nullptr);
        Document d = docOf({"(run (when (zmod clock 4) (play pulse)))", "(run (when (below) (play sine)))", "(run (play sine))"});
        for (int i = 0; i < 3; ++i) { d.roots[i].x = i * 420; d.roots[i].y = 300; }
        u.load(d);
        const NodeId base = u.doc().roots[0].id, mid = u.doc().roots[1].id, top = u.doc().roots[2].id;
        const auto grip = [&](const NodeId &id) { return u.pos(id); };
        const auto stands = [&](const NodeId &up, const NodeId &down) {
            const QRectF a = u.bounds(up), b = u.bounds(down);
            QCOMPARE(u.doc().root(up)->on, down);
            QVERIFY(std::abs(a.bottom() - (b.top() - 10)) <= 1);
            QVERIFY(std::abs(a.center().x() - b.center().x()) <= 1);
        };
        // Let go over the head of another: it stands there, and it hears at once.
        u.drag(grip(mid), grip(base) + QPoint(6, 0));
        stands(mid, base);
        u.drag(grip(top), grip(mid) + QPoint(6, 0));
        stands(top, mid);
        // The base takes the pole with it, and a change of size is taken up.
        u.drag(grip(base), grip(base) + QPoint(90, 40));
        stands(mid, base);
        stands(top, mid);
        u.c->select(mid);
        u.c->trigger("collapse");
        stands(top, mid);
        u.c->setTextScale(1.5);
        stands(mid, base);
        stands(top, mid);
        u.c->setTextScale(1);
        u.key(Qt::Key_G);
        stands(mid, base);
        QCOMPARE(int(u.c->ground().size()), 3);                      // one foot on the ground
        // Off again, with what stands on it; and one step back.
        u.c->select(mid);
        QVERIFY(u.c->trigger("unstack"));
        QVERIFY(u.doc().root(mid)->on.isNull());
        stands(top, mid);
        QVERIFY(!u.bounds(mid).intersects(u.bounds(base)));
        u.c->trigger("undo");
        stands(mid, base);
        // By keyboard, too.
        u.c->select(top);
        u.c->trigger("unstack");
        u.c->select(top);
        QVERIFY(u.c->trigger("stack"));
        QVERIFY(u.c->statusText().contains("stand on"));
        u.click(u.pos(base));                                        // any part of the pole will do
        stands(top, mid);
        QVERIFY(!u.c->busy());
        // Beside, it only moves.
        u.drag(grip(top), grip(base) + QPoint(220, 60));
        QVERIFY(u.doc().root(top)->on.isNull());
    }
    void pointsIntoOtherTotems() {
        Ui u(nullptr);
        Document d = docOf({"(run (when (zmod clock 4) (play pulse)))", "(run (play sine :freq (at (list 100 200 300) clock)))"});
        d.roots[1].x = 420;
        u.load(d);
        u.c->select(u.doc().roots[1].id);
        u.c->trigger("new");
        u.choose("if");
        u.key(Qt::Key_Return);
        u.choose("heard");
        u.key(Qt::Key_Return);
        u.choose(QStringLiteral("Pick a target…"));
        QVERIFY(u.c->busy());
        u.click(u.pos(u.at({0, 1})));                                // anywhere on the other one
        QVERIFY(!u.c->busy());
        QVERIFY2(u.text(1).contains("(if (heard (target t-" + u.doc().roots[0].id.toString(QUuid::WithoutBraces) + "))"), qPrintable(u.text(1)));
        QCOMPARE(u.c->links().size(), 1);
        QVERIFY(u.c->links()[0].kind == Canvas::Link::Heard && u.c->links()[0].from == u.doc().roots[0].id);
        QCOMPARE(targetLabel(u.doc(), u.doc().roots[0].id), "pulse");
        // A list in another totem, from there.
        u.c->select(u.doc().roots[0].id);
        u.c->trigger("new");
        u.choose("rotate");
        u.key(Qt::Key_Return);
        u.choose(QStringLiteral("Pick a target…"));
        u.click(u.pos(u.at({0, 1, 0, 0}, 1)));
        QCOMPARE(u.c->links().size(), 2);
        // A shared name is offered everywhere, and every use can be followed to it.
        u.c->select(u.doc().roots[0].id);
        u.c->trigger("new");
        u.choose("share");
        u.key(Qt::Key_Return);
        u.type("250");
        u.key(Qt::Key_Return);
        QVERIFY2(u.text().contains("(share ((x 250)))"), qPrintable(u.text()));
        QVERIFY(u.c->setValue(u.at({0, 1, 0, 0, 1}, 1), "x"));
        QCOMPARE(u.c->links().size(), 3);
        u.settle();
        QVERIFY(u.c->problemAt(u.at({0, 1, 0, 0, 1}, 1)).isEmpty());
        u.c->select(u.doc().roots[0].id);
        u.c->trigger("new");
        u.choose("share");
        QVERIFY2(u.text().contains("(share ((x2 ?)))"), qPrintable(u.text()));       // not the same name twice
    }
    void whatPassesBetweenIsSeen() {
        Ui u(nullptr);
        Document d = linked({"(run (share ((n (at (list 100 200) clock)))) (when (= clock 6) (trade (target a) (target b))) (play sine :freq (at (list 100 200 300) clock)))",
                             "(run (when (heard (target one)) (play sine :freq n)) (play pulse :freq (at (list 700 800 900 1000) clock)))"},
                            {{"a", {0, 2, 1, 0, 0}}, {"b", {1, 1, 1, 0, 0}}, {"one", {0}}});
        d.roots[1].x = 520;
        u.load(d);
        QCOMPARE(u.c->links().size(), 3);
        const auto kind = [&](Canvas::Link::Kind k) { for (const auto &l : u.c->links()) if (l.kind == k) return l; return Canvas::Link{}; };
        const QImage still = u.c->grab().toImage();
        u.w->perf.session.setFrozen(false);
        u.w->perf.play();
        QTRY_VERIFY(u.c->lit(kind(Canvas::Link::Heard)) && u.c->lit(kind(Canvas::Link::Shared)));
        QTRY_VERIFY_WITH_TIMEOUT(u.c->lit(kind(Canvas::Link::Edits)), 4000);
        QVERIFY(u.c->unsettled());                                   // the lists are on their way
        QTest::qWait(850);
        if (const QByteArray to = qgetenv("TOTEMS_GRAB"); !to.isEmpty()) u.w->grab().save(QString::fromLocal8Bit(to));
        QTRY_VERIFY_WITH_TIMEOUT(!u.c->unsettled(), 5000);
        QVERIFY(u.text().contains("700 800 900 1000") && u.text(1).contains("100 200 300"));
        u.w->perf.stop();
        QTRY_VERIFY(u.w->perf.stopped());
        QTRY_VERIFY_WITH_TIMEOUT(!u.c->lit(kind(Canvas::Link::Heard)), 2000);
        // Quiet with reduced motion, and nothing at all in the flat look.
        u.c->setReducedMotion(true);
        u.w->perf.play();
        QTRY_VERIFY(u.c->tick() >= 1);
        for (const auto &l : u.c->links()) QVERIFY(!u.c->lit(l));
        u.w->perf.stop();
        QTRY_VERIFY(u.w->perf.stopped());
        u.c->setRelief(false);
        QVERIFY(!u.c->unsettled());
        Q_UNUSED(still);
    }
    void aHandoverLandsWithTheSound() {
        Ui u(nullptr);
        Document d = linked({"(run (when (= clock 2) (handover (target a) (target b) 8)) (play sine :freq (at (list 100 200 300) clock)))", "(run (play pulse :freq (at (list 700 800 900 1000) clock)))"},
                            {{"a", {0, 1, 1, 0, 0}}, {"b", {1, 0, 1, 0, 0}}});
        d.roots[1].x = 520;
        u.load(d);
        const QString before = u.text();
        u.w->perf.session.setFrozen(false);
        // What is seen at the moment each tick is heard.
        QHash<quint64, int> flying, landed;
        QHash<quint64, bool> moved;
        connect(&u.w->perf, &Performance::cue, u.c, [&](const Report &r) { flying[r.tick] = u.c->flying(); landed[r.tick] = u.c->landed(); moved[r.tick] = u.text() != before; });
        u.w->perf.play();
        QTRY_VERIFY_WITH_TIMEOUT(u.c->tick() >= 14, 8000);
        for (quint64 t = 0; t < 14; ++t) {
            QCOMPARE(flying[t], t >= 2 && t < 10 ? 2 : 0);
            QCOMPARE(moved[t], t >= 10);
        }
        QCOMPARE(landed[9], 0);
        QCOMPARE(landed[10], 2);
        QTRY_VERIFY(!u.c->unsettled() && !u.c->landed());
        u.w->perf.stop();
        QTRY_VERIFY(u.w->perf.stopped());
        // Frozen on the way: the lists are at home again at once, and stay there.
        u.c->trigger("undo");
        QCOMPARE(u.text(), before);
        u.w->perf.session.setFrozen(false);
        u.w->perf.play();
        QTRY_VERIFY_WITH_TIMEOUT(u.c->flying() == 2, 4000);
        u.w->perf.session.setFrozen(true);
        QTRY_VERIFY_WITH_TIMEOUT(u.c->flying() == 0, 1000);
        QCOMPARE(u.c->landed(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(u.c->tick() >= 12, 4000);
        QCOMPARE(u.text(), before);
        u.w->perf.stop();
        QTRY_VERIFY(u.w->perf.stopped());
        // Stopped on the way.
        u.w->perf.session.setFrozen(false);
        u.w->perf.play();
        QTRY_VERIFY_WITH_TIMEOUT(u.c->flying() == 2, 4000);
        u.w->perf.stop();
        QTRY_VERIFY(u.w->perf.stopped());
        QTRY_COMPARE(u.c->flying(), 0);
        // Nothing moves with reduced motion.
        u.c->setReducedMotion(true);
        u.w->perf.play();
        QTRY_VERIFY(u.c->tick() >= 4);
        QCOMPARE(u.c->flying(), 0);
        u.w->perf.stop();
        QTRY_VERIFY(u.w->perf.stopped());
    }
    void acidGuestComesAndGoes() {
        Ui u("4-acid");
        const Document before = u.doc();
        Rig rig(u.doc(), u.w->perf.session.registry());
        rig.session.setFrozen(false);
        rig.start();
        QList<quint64> guest, trades;
        QHash<quint64, double> bass, clap;
        const NodeId perc = before.roots[8].id;
        for (int t = 0; t < 640; ++t) {
            const Report r = rig.tick();
            QVERIFY2(r.diagnostics.isEmpty(), r.diagnostics.isEmpty() ? "" : qPrintable(r.diagnostics[0].message));
            for (const Delta &x : r.deltas) if (x.kind == EditRequest::Trade) trades << r.tick;
            for (const PlayEvent &e : r.events) { if (e.rootId == perc) guest << r.tick; if (e.instrument->key == u"acid") bass[r.tick] = e.control("freq"); }
        }
        QVERIFY(!guest.isEmpty() && guest.first() >= 448 && guest.last() < 576);
        QCOMPARE(trades, (QList<quint64>{32, 96, 160, 224, 288, 352, 416, 480, 544, 608}));         // halfway through each section
        QVERIFY(qFuzzyCompare(bass[385], bass[401]) && !qFuzzyCompare(bass[385], bass[417]));       // and it is heard
        QCOMPARE(rig.session.draft().nodes, before.nodes);           // and everything is given back
        QCOMPARE(rig.session.draft().roots, before.roots);
    }
    void navigatorMovesTheView() {
        Ui u("4-acid");
        const Document before = u.doc();
        auto *nav = u.c->navigator();
        const auto press = [&](const char *n) { QTest::mouseClick(nav->findChild<QToolButton *>(n), Qt::LeftButton); };
        QVERIFY(nav->isVisible() && nav->overview()->isVisible());
        const double zoom = u.c->view.zoom;
        press("zoomin");
        QVERIFY(u.c->view.zoom > zoom);
        press("zoomout"); press("zoomout");
        QVERIFY(u.c->view.zoom < zoom);
        press("scale");
        QCOMPARE(u.c->view.zoom, 1.0);
        // Drag in the overview: the view follows, and the pointer keeps its hold.
        const double x = u.c->view.panX, y = u.c->view.panY;
        const QPoint at = nav->overview()->map().map(u.c->toWorld(QPointF(u.c->width() / 2.0, u.c->height() / 2.0))).toPoint();
        QTest::mousePress(nav->overview(), Qt::LeftButton, {}, at);
        QTest::mouseMove(nav->overview(), at + QPoint(20, 15));
        QTest::mouseRelease(nav->overview(), Qt::LeftButton, {}, at + QPoint(20, 15));
        QVERIFY(u.c->view.panX < x - 50 && u.c->view.panY < y - 50);
        press("fit");
        for (const Root &r : u.doc().roots) QVERIFY(QRectF(u.c->rect()).contains(u.c->screenRectOf(r.id, u.c->layoutOf(r.id).bounds())));
        QVERIFY(!nav->overview()->isVisible());                      // nothing is out of view
        // Dragging empty canvas pans.
        const double px = u.c->view.panX;
        const QPoint empty(u.c->width() - 40, 40);
        QVERIFY(u.c->nodeAt(empty).isNull());
        u.drag(empty, empty - QPoint(1000, 0));
        QCOMPARE(u.c->view.panX, px - 1000);
        QVERIFY(nav->overview()->isVisible());
        u.key(Qt::Key_0);
        QVERIFY(!nav->overview()->isVisible());
        u.key(Qt::Key_H);
        QVERIFY(!nav->isVisible());
        QVERIFY(u.doc().nodes == before.nodes && u.doc().roots == before.roots);
    }
    void failedOpenKeepsProject() {
        Ui u;
        const Document before = u.doc();
        QFile f(u.data.filePath("bad.totems"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{\"schema\": 9}"); f.close();
        QVERIFY(!u.w->openFile(f.fileName()));
        QCOMPARE(u.doc().nodes, before.nodes);
        QVERIFY(u.w->shownMessage().contains("newer"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("{\"schema\": 9}"));        // the file itself is untouched
    }
    void autosaveAndRecovery() {
        QSettings().setValue("simulate", true);
        Ui u(nullptr);
        u.w->begin();
        QVERIFY(u.asked.isEmpty());
        QVERIFY(!u.w->perf.running());                               // nothing sounds on launch
        for (int i = 0; i < 5; ++i) {
            QVERIFY(u.c->setValue(u.at({0, 1, 1, 0}), QString::number(300 + i)));
            u.w->autosave();
        }
        QCOMPARE(u.w->autosaves().size(), 3);
        u.w.reset();                                                  // gone without closing: a crash
        u.make();
        u.w->begin();
        QCOMPARE(u.asked, QStringList{"Recover?"});
        QCOMPARE(u.doc().at(u.at({0, 1, 1, 0})).value, QStringLiteral("304"));
        QVERIFY(u.w->perf.stopped() && u.w->perf.session.frozen());
        u.answer = 1;
        u.w->close();                                                 // a proper goodbye leaves no question behind
        u.w.reset();
        u.asked.clear();
        u.make();
        u.w->begin();
        QVERIFY(u.asked.isEmpty());
        u.w->newProject();
        u.w.reset();
        QSettings().remove("simulate");
    }
    void accessibleTree() {
        Ui u;
        QAccessibleInterface *c = QAccessible::queryAccessibleInterface(u.c);
        QVERIFY(c && c->role() == QAccessible::Tree);
        QVERIFY(c->childCount() >= u.doc().roots.size());
        QAccessibleInterface *run = c->child(0);
        QCOMPARE(run->text(QAccessible::Name), QStringLiteral("run, armed, 2 inside"));
        QVERIFY(run->state().checked && run->state().expanded);
        QAccessibleInterface *play = run->child(0)->child(1);
        QCOMPARE(play->text(QAccessible::Name), QStringLiteral("play pulse, 4 inside"));
        QCOMPARE(play->parent()->parent(), run);
        QCOMPARE(play->child(1)->text(QAccessible::Value), QStringLiteral("220"));
        QCOMPARE(play->rect().topLeft(), u.c->mapToGlobal(u.c->screenRect(u.at({0, 1})).topLeft().toPoint()));
        QCOMPARE(c->childAt(play->rect().center().x(), play->rect().center().y()), play);
        QCOMPARE(run->indexOfChild(run->child(1)), 1);
        // The whole gesture through accessibility actions alone.
        play->actionInterface()->doAction("pickup");
        u.click(u.pos(u.at({1})));
        QCOMPARE(u.doc().at(u.at({1})).children.size(), 2);
        QVERIFY(run->actionInterface()->actionNames().contains("arm"));
        run->actionInterface()->doAction("arm");
        QCOMPARE(run->text(QAccessible::Name), QStringLiteral("run, parked, 2 inside"));
        // Errors are described where they are.
        run->child(1)->child(1)->child(1)->child(0)->actionInterface()->doAction("delete");
        u.settle();
        QVERIFY(run->child(1)->child(1)->child(1)->child(0)->text(QAccessible::Description).contains("Empty slot"));
    }
    void incompleteShowsBadgeAndRestores() {
        Ui u;
        u.key(Qt::Key_Space);
        QTRY_VERIFY(!u.heard.isEmpty());
        const NodeId run = u.doc().roots[0].id;
        u.c->select(u.at({0, 1, 1, 0}));
        u.key(Qt::Key_Delete);
        QTRY_VERIFY(u.w->perf.session.held(run));
        const qsizetype n = u.heard.size();
        QTRY_VERIFY(u.heard.size() >= n + 2);                        // still playing the previous version
        u.c->select(run);
        QVERIFY(u.c->trigger("restore"));
        QVERIFY(!u.w->perf.session.held(run));
        QCOMPARE(u.doc().at(u.at({0, 1, 1, 0})).value, QStringLiteral("220"));
    }
};
int main(int argc, char **argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QTemporaryDir settings;                               // never the real preferences
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    TestUi t;
    return QTest::qExec(&t, argc, argv);
}
#include "test_ui.moc"
