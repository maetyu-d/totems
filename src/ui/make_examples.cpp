// Writes the example projects. Run by hand after a change to the examples or the file format.
#include "core/project.h"
#include "core/scheme.h"
#include "ui/layout.h"
#include <QDir>
#include <QGuiApplication>
#include <QFile>
#include <cstdio>
using namespace totems;

struct Piece { const char *source; double x, y; bool armed = false; };

static Document build(const QList<Piece> &pieces, const char *seedName) {
    Document d;
    d.projectId = QUuid::createUuidV5(QUuid(), QByteArray(seedName));
    d.seed = 1;
    int n = 0;
    for (const Piece &p : pieces) {
        const ParseResult r = parseScheme(p.source);
        if (!r.ok()) { std::fprintf(stderr, "%s: %s\n", p.source, qPrintable(r.error)); std::exit(1); }
        // Stable identities, so regenerating the files changes nothing.
        QHash<NodeId, NodeId> map;
        Document t;
        t.insertNodes(r.roots[0]);
        t.walk(r.roots[0].root, [&](const NodeId &id, const Node &) { map.insert(id, QUuid::createUuidV5(d.projectId, QByteArray::number(n++))); });
        Subtree s{map[r.roots[0].root], {}};
        for (auto it = t.nodes.cbegin(); it != t.nodes.cend(); ++it) { Node k = *it; for (NodeId &c : k.children) c = map[c]; s.nodes.insert(map[it.key()], k); }
        d.insertNodes(s);
        d.roots << Root{s.root, p.x, p.y, p.armed};
    }
    return d;
}

static void write(const QDir &dir, const char *name, const Document &d, const ViewState &view = {}) {
    QFile f(dir.filePath(QString::fromLatin1(name)));
    const QByteArray b = saveProject({d, view, instrumentsUsed(d, Registry::builtin()), {}});
    QString e;
    if (!loadProject(b, &e) || !f.open(QIODevice::WriteOnly) || f.write(b) != b.size()) { std::fprintf(stderr, "%s: %s\n", name, qPrintable(e + f.errorString())); std::exit(1); }
}

int main(int argc, char **argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");                // only to measure text
    QGuiApplication app(argc, argv);
    QHashSeed::setDeterministicGlobalSeed();              // so that sets are written in the same order each time
    if (argc != 2) return 2;
    const QDir dir(QString::fromLocal8Bit(argv[1]));
    write(dir, "1-first-gesture.totems", build({
        {"(run (when (zmod clock 4) (play pulse :freq 220 :amp 0.08 :dur 0.11)) (when (zmod clock 3)))", 0, 0, true},
        {"(run (when (zmod clock 3)))", 330, 0},
        {"(play sine :freq (cycle (list 110 165 220 330 440)) :dur 0.24)", 640, 0},
        {"(list 400 900 1800)", 640, 420}, {"0.45", 800, 420}, {"clock", 800, 474}}, "totems example 1"));
    write(dir, "2-computed-controls.totems", build({
        {"(run (let ((step (at (list 0 1 2 3 4) clock))) (when (zmod clock 2) (play pulse :freq (* 110 (pow 1.5 step)) :cutoff (+ 400 (* 100 (mod clock 11))) :dur 0.16))))", 0, 0, true},
        {"(run (when (zmod clock 8) (play noise :freq 6000 :amp 0.05 :dur 0.05)))", 420, 0},
        {"(* 200 (+ 1 (mod clock 5)))", 720, 0}, {"(rand 100 900)", 720, 280}}, "totems example 2"));
    Document c = build({
        {"(run (play pulse :cutoff (at (list 400 900 1800) 0) :dur 0.08))", 0, 0, true},
        {"(run (when (zmod clock 4) (play sine :freq 110 :amp 0.1 :dur 0.3)))", 360, 0}}, "totems example 3");
    const NodeId run = c.roots[0].id, list = nodeAtPath(c, run, {0, 1, 0, 0});
    const auto id = [&](const char *n) { return QUuid::createUuidV5(c.projectId, QByteArray(n)); };
    c.nodes.insert(id("rotate"), Node{Tag::Form, QStringLiteral("rotate"), {id("target"), id("one")}});
    c.nodes.insert(id("target"), Node{Tag::Target, list.toString(QUuid::WithoutBraces), {}});
    c.nodes.insert(id("one"), Node{Tag::Number, QStringLiteral("1"), {}});
    c.nodes[run].children << id("rotate");
    c.rebuildParents();
    c.allowEdits = true;
    write(dir, "3-rotating-list.totems", c);

    // One totem for each part, so that arming and parking them is an arrangement too. Four ticks to a beat; pitches are semitones above A.
    // Ten sections of four bars: alone, drift, kick, groove, breakdown, build, drop, full drop, strip down, outro.
    // Each part begins with a list of ten levels, one for each section. Everything stops for the last beat of the build.
#define SECTION "(/ (- clock (mod clock 64)) 64)"
#define BAR "(at (list 0 0 3 -2) (/ (- clock (mod clock 16)) 16))"
#define OPEN "(or (< (mod clock 640) 380) (> (mod clock 640) 383))"
    Document acid = build({
        {"(run (let ((level (at (list 0 0 0.55 0.6 0 0 1 1 0.7 0.35) " SECTION "))) (when (and (zmod clock 4) (> level 0)) (play kick :freq 48 :amp level :dur 0.32 :punch (* 0.85 level))))"
         " (when (= (mod clock 640) 384) (play kick :freq 36 :amp 1 :dur 1.4 :punch 1)))", 0, 0, true},
        {"(run (let ((level (at (list 0 0 0 0.6 0 0 1 1 0 0) " SECTION "))) (when (and (zmod (+ clock 4) 8) (> level 0)) (play clap :amp (* 0.55 level))))"
         " (let ((roll (- (mod clock 640) 320))) (when (and (> roll 15) (< roll 60)) (when (or (zmod clock 4) (or (and (> roll 31) (zmod clock 2)) (> roll 47))) (play clap :freq 1900 :amp (* 0.009 roll) :dur 0.1)))))", 330, 0, true},
        {"(run (let ((level (at (list 0 0 0.45 0.7 0 0.5 1.1 1.2 0.5 0.25) " SECTION "))) (when (and (> level 0) " OPEN ") (play hat :amp (* level (cycle (list 0.18 0.08 0.12 0.08))) :dur 0.04 :pan 0.2))"
         " (when (and (zmod (+ clock 2) 4) (> level 0.65)) (play hat :freq 7000 :amp (* 0.3 level) :dur 0.17 :pan -0.15))))", 660, 0, true},
        {"(run (let ((level (at (list 0 0.3 0.6 0.7 0.3 0.7 1.35 1.4 0.8 0.35) " SECTION ")) (filter (at (list 150 150 240 380 170 200 1300 1600 400 170) " SECTION ")) (climb (at (list 1 2 1.6 1.6 1 10 1.3 1.3 0.4 0.6) " SECTION "))"
         " (note (cycle (list 0 0 12 0 3 0 10 12))) (push (cycle (list 2 1 0 1 1 2 1 0 2 1 1 0 1 2 0 1))) (duck (cycle (list 0.7 1 1 1))) (bar " BAR "))"
         " (when (and (> (* push level) 0) " OPEN ")"
         " (play acid :freq (* 55 (pow 2 (/ (+ note bar) 12))) :amp (* 0.2 push level duck) :dur (cycle (list 0.1 0.1 0.13)) :cutoff (* filter (pow climb (/ (mod clock 64) 64)))"
         " :res 0.85 :env (+ 1 push) :glide (cycle (list 0 0 0 -12 0))))))", 990, 0, true},
        {"(run (let ((soft (at (list 1 0.9 0 0 0.8 0 0 0 0 0.7) " SECTION ")) (lead (at (list 0 0 0 0 0 0 0 1 0 0) " SECTION ")) (line (list 12 -1 -1 15 -1 -1 12 -1 19 -1 17 -1 15 -1 10 -1)) (slow (/ (- clock (mod clock 2)) 2)))"
         " (when (> soft 0)"
         " (when (and (zmod clock 2) (> (at line slow) 0)) (play sine :freq (* 220 (pow 2 (/ (at line slow) 12))) :amp (* 0.2 soft) :dur 1.4 :pan -0.2))"
         " (when (and (zmod (+ clock 1) 2) (> (at line (/ (- clock 3) 2)) 0)) (play sine :freq (* 440 (pow 2 (/ (at line (/ (- clock 3) 2)) 12))) :amp (* 0.07 soft) :dur 1.1 :pan 0.6))"
         " (when (and (and (zmod clock 2) (> clock 5)) (> (at line (- slow 3)) 0)) (play sine :freq (* 220 (pow 2 (/ (at line (- slow 3)) 12))) :amp (* 0.05 soft) :dur 1 :pan -0.7)))"
         " (when (> lead 0)"
         " (when (> (at line clock) 0) (play pulse :freq (* 220 (pow 2 (/ (at line clock) 12))) :amp (* 0.25 lead) :dur 0.24 :cutoff 3200 :width 0.3 :pan -0.2))"
         " (when (> (at line (- clock 3)) 0) (play pulse :freq (* 220 (pow 2 (/ (at line (- clock 3)) 12))) :amp (* 0.12 lead) :dur 0.2 :cutoff 1500 :width 0.3 :pan 0.5)))))", 1320, 0, true},
        {"(run (let ((level (at (list 0 0 0 0.6 0.8 0 1 1 0 0) " SECTION ")) (air (at (list 0 0.7 0.3 0 1 0.5 0 0 0 0.8) " SECTION ")) (bar " BAR "))"
         " (when (and (> level 0) (= (cycle (list 0 0 0 1 0 0 1 0)) 1))"
         " (play pulse :freq (* 220 (pow 2 (/ bar 12))) :amp (* 0.2 level) :dur 0.16 :cutoff 1400) (play pulse :freq (* 220 (pow 2 (/ (+ bar 7) 12))) :amp (* 0.2 level) :dur 0.16 :cutoff 1400 :pan -0.5)"
         " (play pulse :freq (* 220 (pow 2 (/ (+ bar 14) 12))) :amp (* 0.17 level) :dur 0.16 :cutoff 1800 :pan 0.5))"
         " (when (and (> air 0) (zmod clock 16))"
         " (play pad :freq (* 110 (pow 2 (/ bar 12))) :amp (* 0.12 air) :dur 2.6 :cutoff 900) (play pad :freq (* 110 (pow 2 (/ (+ bar 7) 12))) :amp (* 0.1 air) :dur 2.6 :pan -0.5 :cutoff 900)"
         " (play pad :freq (* 110 (pow 2 (/ (+ bar 12) 12))) :amp (* 0.08 air) :dur 2.6 :pan 0.5 :cutoff 1400))))", 1650, 0, true},
        {"(run (let ((rise (- (mod clock 640) 320))) (when (and (zmod clock 2) (and (> rise 0) (< rise 60)))"
         " (play noise :freq (* 500 (pow 24 (/ rise 64))) :amp (* 0.25 (/ rise 64)) :dur 0.14 :pan (rand -0.6 0.6))))"
         " (when (or (= (mod clock 640) 384) (= (mod clock 640) 448)) (play hat :freq 5000 :amp 0.6 :dur 1.6 :pan 0.3) (play noise :freq 9000 :amp 0.25 :dur 2.2 :pan -0.3)))", 1980, 0, true},
        {"(run (when (zmod (+ clock 3) 8) (play noise :freq (rand 1500 6000) :amp 0.2 :dur 0.09 :pan (rand -0.8 0.8))))", 2310, 0},
        {"(list 0 12 3 15 0 10 7 12)", 2550, 0}, {"(list 0 0 0 0 12 12 3 3)", 2690, 0},
        {"(list 24 -1 22 -1 19 -1 22 -1 17 -1 19 -1 15 -1 12 -1)", 2830, 0}}, "totems example 4");
#undef SECTION
#undef BAR
#undef OPEN
    acid.bpm = 130;
    // The sums are folded away, so the lists that make the pattern are in sight.
    ViewState look;
    for (auto it = acid.nodes.cbegin(); it != acid.nodes.cend(); ++it) {
        const Node &up = acid.at(acid.parent(it.key()));
        const bool sum = it->tag == Tag::Form && (it->value == u"*" || it->value == u"/" || it->value == u"+" || it->value == u"-");
        if (sum && (up.tag == Tag::Control || up.value == u"at")) look.collapsed.insert(it.key());
        if (it->value == u"when" && it->tag == Tag::Form && up.value == u"when" && up.children.value(1) != it.key()) look.collapsed.insert(it.key());   // the echoes
        if (it->value == u"play" && it->tag == Tag::Form && up.children.size() == 4 && acid.at(up.children[1]).value == u"play" && up.children[1] != it.key()) look.collapsed.insert(it.key());   // the upper notes of the chord
    }
    // All stand on one level, with the spares lying below it. Open at a readable size with the ground in view.
    const Metrics m;
    double level = 0;
    const auto tall = [&](const Root &r) { return layoutRoot(acid, r.id, look.collapsed, m).bounds().height(); };
    for (const Root &r : acid.roots) if (r.armed) level = std::max(level, tall(r));
    for (Root &r : acid.roots) r.y = r.armed ? level - tall(r) : level + 90;
    look.zoom = 0.7;
    look.panX = 60;
    look.panY = 610 - level * look.zoom;
    write(dir, "4-acid.totems", acid, look);
}
