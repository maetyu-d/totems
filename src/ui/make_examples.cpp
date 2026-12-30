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

static QHash<QString, QList<NodeId>> labels;           // every (target name) of the last document built

static Document build(const QList<Piece> &pieces, const char *seedName) {
    Document d;
    d.projectId = QUuid::createUuidV5(QUuid(), QByteArray(seedName));
    d.seed = 1;
    int n = 0;
    labels.clear();
    for (const Piece &p : pieces) {
        const ParseResult r = parseScheme(p.source);
        if (!r.ok()) { std::fprintf(stderr, "%s: %s\n", p.source, qPrintable(r.error)); std::exit(1); }
        // Stable identities, so regenerating the files changes nothing.
        QHash<NodeId, NodeId> map;
        Document t;
        t.insertNodes(r.roots[0]);
        t.walk(r.roots[0].root, [&](const NodeId &id, const Node &) { map.insert(id, QUuid::createUuidV5(d.projectId, QByteArray::number(n++))); });
        for (auto it = r.labels.cbegin(); it != r.labels.cend(); ++it) labels[*it] << map[it.key()];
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

// Points every (target name) of the last document built at a node.
static void aim(Document &d, const char *label, const NodeId &to) {
    if (to.isNull() || labels.value(QLatin1String(label)).isEmpty()) { std::fprintf(stderr, "nothing to aim %s at\n", label); std::exit(1); }
    for (const NodeId &t : labels.value(QLatin1String(label))) d.nodes[t].value = to.toString(QUuid::WithoutBraces);
}

// The list a let names, in this totem.
static NodeId named(const Document &d, const NodeId &root, const char *name) {
    NodeId list;
    d.walk(root, [&](const NodeId &x, const Node &n) { if (n.tag == Tag::Declaration && n.value == QLatin1String(name)) list = d.at(d.parent(x)).children.value(1); });
    return list;
}

// The sums are folded away, so the lists that make the pattern are in sight.
static ViewState folded(const Document &d) {
    ViewState look;
    for (auto it = d.nodes.cbegin(); it != d.nodes.cend(); ++it) {
        const Node &up = d.at(d.parent(it.key()));
        const bool sum = it->tag == Tag::Form && (it->value == u"*" || it->value == u"/" || it->value == u"+" || it->value == u"-");
        if (sum && (up.tag == Tag::Control || up.value == u"at")) look.collapsed.insert(it.key());
        if (it->value == u"when" && it->tag == Tag::Form && up.value == u"when" && up.children.value(1) != it.key()) look.collapsed.insert(it.key());   // the echoes
        if (it->value == u"play" && it->tag == Tag::Form && up.children.size() == 4 && d.at(up.children[1]).value == u"play" && up.children[1] != it.key()) look.collapsed.insert(it.key());   // the upper notes of the chord
    }
    return look;
}

// All stand on one level, with the loose spares lying below it. The guest waits where it will stand, and the rider is set on its totem.
// Returns the level.
static double stand(Document &d, const ViewState &look, int guest, int rider, int under) {
    const Metrics m;
    double level = 0;
    const auto tall = [&](const Root &r) { return layoutRoot(d, r.id, look.collapsed, m).bounds().height(); };
    const auto wide = [&](const Root &r) { return layoutRoot(d, r.id, look.collapsed, m).bounds().width(); };
    for (const Root &r : d.roots) if (r.armed) level = std::max(level, tall(r));
    for (Root &r : d.roots) r.y = r.armed || r.id == d.roots[guest].id ? level - tall(r) : level + 90;
    Root &on = d.roots[rider];
    const Root &below = d.roots[under];
    on.x = std::round(below.x + (wide(below) - wide(on)) / 2);
    on.y = std::round(below.y - 10 - tall(on));
    return level;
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
    // The first totem conducts: it shares the section, the bar's harmony and the gap with all the others. With automatic edits on
    // it also trades bass lines between the 303 and a guest in every section, ten times a round, so each ends where it began. A trade
    // is called on the second bar and crosses during it, and lands on the downbeat of the third. It wakes the guest for the full drop, after which the guest lies down again.
    Document acid = build({
        {"(run (share ((section (/ (- clock (mod clock 64)) 64)) (bar (at (list 0 0 3 -2) (/ (- clock (mod clock 16)) 16))) (gap (and (> (mod clock 640) 379) (< (mod clock 640) 384)))))"
         " (when (= (mod clock 64) 16) (handover (target spare) (target line) 16)) (when (= (mod clock 640) 447) (wake (target guest))))", -330, 0, true},
        {"(run (let ((level (at (list 0 0 0.55 0.6 0 0 1 1 0.7 0.35) section))) (when (and (zmod clock 4) (> level 0)) (play kick :freq 48 :amp level :dur 0.32 :punch (* 0.85 level))))"
         " (when (= (mod clock 640) 384) (play kick :freq 36 :amp 1 :dur 1.4 :punch 1)))", 0, 0, true},
        {"(run (let ((level (at (list 0 0 0 0.6 0 0 1 1 0 0) section))) (when (and (zmod (+ clock 4) 8) (> level 0)) (play clap :amp (* 0.55 level))))"
         " (let ((roll (- (mod clock 640) 320))) (when (and (> roll 15) (< roll 60)) (when (or (zmod clock 4) (or (and (> roll 31) (zmod clock 2)) (> roll 47))) (play clap :freq 1900 :amp (* 0.009 roll) :dur 0.1)))))", 330, 0, true},
        {"(run (let ((level (at (list 0 0 0.45 0.7 0 0.5 1.1 1.2 0.5 0.25) section))) (when (and (> level 0) (not gap)) (play hat :amp (* level (cycle (list 0.18 0.08 0.12 0.08))) :dur 0.04 :pan 0.2))"
         " (when (and (zmod (+ clock 2) 4) (> level 0.65)) (play hat :freq 7000 :amp (* 0.3 level) :dur 0.17 :pan -0.15))))", 660, 0, true},
        {"(run (let ((level (at (list 0 0.3 0.6 0.7 0.3 0.7 1.35 1.4 0.8 0.35) section)) (filter (at (list 150 150 240 380 170 200 1300 1600 400 170) section)) (climb (at (list 1 2 1.6 1.6 1 10 1.3 1.3 0.4 0.6) section))"
         " (note (cycle (list 0 0 12 0 3 0 10 12))) (push (cycle (list 2 1 0 1 1 2 1 0 2 1 1 0 1 2 0 1))) (duck (if (heard (target kick)) 0.6 1)))"
         " (when (and (> (* push level) 0) (not gap))"
         " (play acid :freq (* 55 (pow 2 (/ (+ note bar) 12))) :amp (* 0.2 push level duck) :dur (cycle (list 0.1 0.1 0.13)) :cutoff (* filter (pow climb (/ (mod clock 64) 64)))"
         " :res 0.85 :env (+ 1 push) :glide (cycle (list 0 0 0 -12 0))))))", 990, 0, true},
        {"(run (let ((soft (at (list 1 0.9 0 0 0.8 0 0 0 0 0.7) section)) (lead (at (list 0 0 0 0 0 0 0 1 0 0) section)) (line (list 12 -1 -1 15 -1 -1 12 -1 19 -1 17 -1 15 -1 10 -1)) (slow (/ (- clock (mod clock 2)) 2)))"
         " (when (> soft 0)"
         " (when (and (zmod clock 2) (> (at line slow) 0)) (play sine :freq (* 220 (pow 2 (/ (at line slow) 12))) :amp (* 0.2 soft) :dur 1.4 :pan -0.2))"
         " (when (and (zmod (+ clock 1) 2) (> (at line (/ (- clock 3) 2)) 0)) (play sine :freq (* 440 (pow 2 (/ (at line (/ (- clock 3) 2)) 12))) :amp (* 0.07 soft) :dur 1.1 :pan 0.6))"
         " (when (and (and (zmod clock 2) (> clock 5)) (> (at line (- slow 3)) 0)) (play sine :freq (* 220 (pow 2 (/ (at line (- slow 3)) 12))) :amp (* 0.05 soft) :dur 1 :pan -0.7)))"
         " (when (> lead 0)"
         " (when (> (at line clock) 0) (play pulse :freq (* 220 (pow 2 (/ (at line clock) 12))) :amp (* 0.25 lead) :dur 0.24 :cutoff 3200 :width 0.3 :pan -0.2))"
         " (when (> (at line (- clock 3)) 0) (play pulse :freq (* 220 (pow 2 (/ (at line (- clock 3)) 12))) :amp (* 0.12 lead) :dur 0.2 :cutoff 1500 :width 0.3 :pan 0.5)))))", 1320, 0, true},
        {"(run (let ((level (at (list 0 0 0 0.6 0.8 0 1 1 0 0) section)) (air (at (list 0 0.7 0.3 0 1 0.5 0 0 0 0.8) section)))"
         " (when (and (> level 0) (= (cycle (list 0 0 0 1 0 0 1 0)) 1))"
         " (play pulse :freq (* 220 (pow 2 (/ bar 12))) :amp (* 0.2 level) :dur 0.16 :cutoff 1400) (play pulse :freq (* 220 (pow 2 (/ (+ bar 7) 12))) :amp (* 0.2 level) :dur 0.16 :cutoff 1400 :pan -0.5)"
         " (play pulse :freq (* 220 (pow 2 (/ (+ bar 14) 12))) :amp (* 0.17 level) :dur 0.16 :cutoff 1800 :pan 0.5))"
         " (when (and (> air 0) (zmod clock 16))"
         " (play pad :freq (* 110 (pow 2 (/ bar 12))) :amp (* 0.12 air) :dur 2.6 :cutoff 900) (play pad :freq (* 110 (pow 2 (/ (+ bar 7) 12))) :amp (* 0.1 air) :dur 2.6 :pan -0.5 :cutoff 900)"
         " (play pad :freq (* 110 (pow 2 (/ (+ bar 12) 12))) :amp (* 0.08 air) :dur 2.6 :pan 0.5 :cutoff 1400))))", 1650, 0, true},
        {"(run (let ((rise (- (mod clock 640) 320))) (when (and (zmod clock 2) (and (> rise 0) (< rise 60)))"
         " (play noise :freq (* 500 (pow 24 (/ rise 64))) :amp (* 0.25 (/ rise 64)) :dur 0.14 :pan (rand -0.6 0.6))))"
         " (when (or (= (mod clock 640) 384) (= (mod clock 640) 448)) (play hat :freq 5000 :amp 0.6 :dur 1.6 :pan 0.3) (play noise :freq 9000 :amp 0.25 :dur 2.2 :pan -0.3)))", 1980, 0, true},
        {"(run (list 0 12 3 15 0 10 7 12) (when (zmod (+ clock 3) 8) (play noise :freq (rand 1500 6000) :amp 0.2 :dur 0.09 :pan (rand -0.8 0.8)))"
         " (when (= (mod clock 640) 575) (park (target guest))))", 2310, 0},
        {"(run (when (below) (play noise :freq 7000 :amp 0.05 :dur 0.3 :pan -0.35)))", 330, 0, true},
        {"(list 0 0 0 0 12 12 3 3)", 2690, 0},
        {"(list 24 -1 22 -1 19 -1 22 -1 17 -1 19 -1 15 -1 12 -1)", 2830, 0}}, "totems example 4");
    acid.bpm = 130;
    acid.allowEdits = true;
    const auto root = [&](int i) { return acid.roots[i].id; };
    NodeId line;                                            // the list behind the 303's notes
    acid.walk(root(4), [&](const NodeId &x, const Node &n) { if (n.tag == Tag::Declaration && n.value == u"note") line = nodeAtPath(acid, acid.parent(x), {1, 0}); });
    aim(acid, "kick", root(1));
    aim(acid, "guest", root(8));
    aim(acid, "spare", nodeAtPath(acid, root(8), {0}));
    aim(acid, "line", line);
    acid.roots[9].on = root(2);                             // a splash, standing on the clap
    // Open at a readable size with the ground in view.
    ViewState look = folded(acid);
    const double level = stand(acid, look, 8, 9, 2);
    look.zoom = 0.7;
    look.panX = 290;
    look.panY = 610 - level * look.zoom;
    write(dir, "4-acid.totems", acid, look);

    // An electropop song in A, at 124. Nine sections of eight bars: intro, verse, chorus, verse, chorus, middle eight, breakdown, metal, chorus.
    // The metal passage is drums alone at half time: two kick drums in sixteenths, a snare on the third beat and a china cymbal on every beat.
    // Four ticks to a beat. Pitches are semitones above A, and 0 in a tune is a rest.
    // The first totem conducts. It shares where the song is, and the chord of every bar: its root, and whether it is minor. Verses,
    // the intro and the breakdown go A, F sharp minor, D, E. The chorus goes D, E, C sharp minor, F sharp minor, B minor, E, A, A.
    // The middle eight stays on A over a bass that walks down, by way of D and D minor, and comes home through B and E.
    // With automatic edits on, it trades the sequencer's pattern with the guest's in every section but the metal one, and wakes the guest for the last chorus.
    Document pop = build({
        {"(run (share ((section (/ (- (mod clock 1152) (mod clock 128)) 128)) (bar (/ (- (mod clock 128) (mod clock 16)) 16))"
         " (eighth (/ (- (mod clock 128) (mod clock 2)) 2)) (quarter (/ (- (mod clock 128) (mod clock 4)) 4))"
         " (kind (at (list 0 0 1 0 1 2 0 0 1) section))"
         " (root (at (list 0 -3 -7 -5 0 -3 -7 -5 -7 -5 4 -3 2 -5 0 0 0 0 0 -7 -7 0 2 -5) (+ (* 8 kind) bar)))"
         " (minor (at (list 0 1 0 0 0 1 0 0 0 0 1 1 1 0 0 0 0 0 0 0 1 0 0 0) (+ (* 8 kind) bar)))"
         " (drums (or (> section 0) (> bar 3))) (fill (> (mod clock 128) 123))))"
         " (when (and (= (mod clock 128) 48) (not (= section 7))) (handover (target spare) (target arp) 16)) (when (= (mod clock 1152) 1023) (wake (target guest))))", -330, 0, true},
        // Four on the floor, an electro beat for the intro and the middle eight, a stutter for the breakdown, and toms to end every section.
        // In the metal passage both feet play: a gallop for four bars, then every sixteenth.
        {"(run (let ((floor (at (list 0 0.55 0.68 0.58 0.68 0 0 0 0.72) section)) (electro (at (list 0.55 0 0 0 0 0.45 0 0 0) section)) (stutter (at (list 0 0 0 0 0 0 0.62 0 0) section)))"
         " (when (and (zmod clock 4) (> floor 0)) (play kick :freq 50 :amp floor :dur 0.3 :punch 0.7))"
         " (when (and drums (> (* electro (cycle (list 1 0 0 0 0 0 1 0 0 0 1 0 0 1 0 0))) 0)) (play kick :freq 54 :amp electro :dur 0.24 :punch 0.9))"
         " (when (> (* stutter (cycle (list 1 0 0 0 1 0 0 0 1 0 0 0 1 0 1 1 1 0 0 0 1 0 0 0 1 1 1 1 1 1 1 1))) 0) (play kick :freq 50 :amp stutter :dur 0.2 :punch 0.8)))"
         " (when (and (= section 7) (or (> bar 3) (> (cycle (list 1 0 1 1)) 0)))"
         " (play kick :freq 56 :amp (* 0.8 (cycle (list 1 0.75 0.88 0.75))) :dur 0.16 :punch 1 :pan (cycle (list -0.12 0.12))))"
         " (when (= (mod clock 1152) 896) (play kick :freq 38 :amp 0.5 :dur 1.3 :punch 1))"
         " (when (or fill (and (= section 7) (> (mod clock 64) 59))) (play kick :freq (cycle (list 170 140 110 85)) :amp 0.36 :dur 0.22 :punch 0.25 :pan (cycle (list -0.5 -0.2 0.2 0.5)))))", 0, 0, true},
        // Hand claps on two and four in the choruses, a zap elsewhere, and a roll into every section.
        // The metal snare is a clap, a hiss and a small drum together, on the third beat, and between the kicks all through the last bar.
        {"(run (let ((hands (at (list 0 0 1 0 1 0 0 0 1.1) section)) (zap (at (list 0.8 1 0 1 0 0.5 1 0 0) section)))"
         " (when (and (> hands 0) (> (cycle (list 0 0 0 0 1 0 0 0 0 0 0 0 1 0 1 0)) 0)) (play clap :freq 1200 :amp (* 0.5 hands)))"
         " (when (and (and drums (> zap 0)) (zmod (+ clock 4) 8)) (play noise :freq 2600 :amp (* 0.22 zap) :dur 0.09) (play clap :freq 2400 :amp (* 0.2 zap) :dur 0.08)))"
         " (when (and (= section 7) (or (= (mod clock 16) 8) (and (= bar 7) (zmod (+ clock 1) 2))))"
         " (play clap :freq 900 :amp 0.8 :dur 0.22) (play noise :freq 3200 :amp 0.25 :dur 0.2) (play kick :freq 175 :amp 0.55 :dur 0.16 :punch 0.4))"
         " (when fill (play clap :freq 1700 :amp (* 0.08 (- (mod clock 128) 120)) :dur 0.1)))", 330, 0, true},
        // Sixteenths with the beat leant on, open hats off the beat in the choruses, and sleigh bells. A china cymbal for the metal passage.
        {"(run (let ((level (at (list 0.6 1 1.2 1.1 1.3 0 1.1 0 1.4) section)) (bells (at (list 0 0 1 0 1 0.5 0 0 1) section)))"
         " (when (and drums (> level 0)) (play hat :amp (* level (cycle (list 0.16 0.06 0.11 0.06))) :dur 0.04 :pan 0.25))"
         " (when (and (zmod (+ clock 2) 4) (> level 1.15)) (play hat :freq 6500 :amp (* 0.22 level) :dur 0.16 :pan -0.2))"
         " (when (and (zmod clock 2) (> bells 0)) (play hat :freq 12000 :amp (* 0.1 bells (cycle (list 1 0 0.6 0))) :dur 0.09 :pan -0.5)))"
         " (when (and (= section 7) (zmod clock 4)) (play hat :freq 2600 :amp (cycle (list 0.44 0 0 0 0.34 0 0 0 0.4 0 0 0 0.34 0 0 0)) :dur 0.5 :pan -0.3)))", 660, 0, true},
        // A bass that bounces between octaves and ducks under the kick. In the middle eight it holds one note a bar, walking down.
        {"(run (let ((level (at (list 0 0.9 1 0.9 1 0 0.8 0 1.1) section)) (filter (at (list 300 420 650 460 700 380 340 0 800) section))"
         " (step (cycle (list 0 0 0 12 0 0 12 0 0 0 0 12 0 12 7 12))) (push (cycle (list 2 0 1 1 0 1 2 1))) (duck (if (heard (target kick)) 0.7 1)))"
         " (when (> (* push level) 0)"
         " (play acid :freq (* 110 (pow 2 (/ (+ root step) 12))) :amp (* 0.16 push level duck) :dur 0.17 :cutoff filter :res 0.35 :env (+ 1 push) :wave 0.4))"
         " (when (and (= kind 2) (zmod clock 16))"
         " (play acid :freq (* 110 (pow 2 (/ (at (list 0 -1 -2 -3 -4 -5 2 -5) bar) 12))) :amp 0.22 :dur 1.9 :cutoff 480 :res 0.2 :env 1 :wave 0.3))))", 990, 0, true},
        // The sequencer: the notes of each chord in sixteenths, with an echo three steps behind. Its filter opens through the intro.
        {"(run (let ((level (at (list 1 0.5 0.7 0.8 0.7 0.4 1 0 0.9) section)) (bright (at (list 450 1100 2200 1400 2400 900 1500 0 3000) section))"
         " (open (at (list 6 1 1 1 1 1 2 0 1) section)) (arp (list 0 7 12 7 4 7 12 7 0 7 12 19 12 7 4 7)))"
         " (when (> level 0)"
         " (play pulse :freq (* 220 (pow 2 (/ (+ root (- (at arp clock) (if (= (at arp clock) 4) minor 0))) 12))) :amp (* 0.24 level) :dur 0.14"
         " :cutoff (* bright (pow open (/ (mod clock 128) 128))) :width 0.18 :pan -0.35)"
         " (play pulse :freq (* 220 (pow 2 (/ (+ root (- (at arp (+ clock 13)) (if (= (at arp (+ clock 13)) 4) minor 0))) 12))) :amp (* 0.1 level) :dur 0.14"
         " :cutoff (* 0.6 bright (pow open (/ (mod clock 128) 128))) :width 0.18 :pan 0.55))))", 1320, 0, true},
        // The tune. The verse is in eighths, four bars sung twice. The chorus and the middle eight are in quarters.
        {"(run (let ((level (at (list 0 0.9 1 1 1 1 0 0 1.1) section))"
         " (verse (list 19 0 16 19 0 16 14 12 16 0 0 12 0 9 12 0 17 0 21 17 0 12 14 0 14 0 0 11 14 19 0 0))"
         " (chorus (list 21 0 24 21 19 0 23 19 19 0 16 19 21 0 0 16 17 0 21 17 19 0 23 26 24 0 0 19 16 0 12 0))"
         " (middle (list 19 0 16 0 19 0 16 0 19 0 22 19 21 0 0 17 20 0 0 17 19 0 16 12 14 0 18 21 19 0 0 0)))"
         " (when (and (and (= kind 0) (> level 0)) (and (zmod clock 2) (> (at verse eighth) 0)))"
         " (play acid :freq (* 220 (pow 2 (/ (at verse eighth) 12))) :amp (* 0.25 level) :dur 0.23 :cutoff 1500 :res 0.1 :env 1 :wave 1 :pan -0.1)"
         " (play pulse :freq (* 440 (pow 2 (/ (at verse eighth) 12))) :amp (* 0.1 level) :dur 0.3 :cutoff 3000 :width 0.3 :pan 0.25))"
         " (when (and (= kind 1) (and (zmod clock 4) (> (at chorus quarter) 0)))"
         " (play acid :freq (* 220 (pow 2 (/ (at chorus quarter) 12))) :amp (* 0.24 level) :dur 0.46 :cutoff 1900 :res 0.1 :env 1 :wave 1 :pan -0.1)"
         " (play pulse :freq (* 440 (pow 2 (/ (at chorus quarter) 12))) :amp (* 0.12 level) :dur 0.6 :cutoff 3400 :width 0.3 :pan 0.25))"
         " (when (and (= kind 2) (and (zmod clock 4) (> (at middle quarter) 0)))"
         " (play sine :freq (* 220 (pow 2 (/ (at middle quarter) 12))) :amp 0.25 :dur 1.3 :pan -0.1)"
         " (play sine :freq (* 440 (pow 2 (/ (at middle quarter) 12))) :amp 0.08 :dur 1 :pan 0.4))))", 1650, 0, true},
        // The choir: three voices swell on every chord, one sings under the tune, and a falsetto floats over the later choruses.
        {"(run (let ((aah (at (list 0 0 1 0.4 1 0.8 0 0 1.1) section)) (ooh (at (list 0 0 1 0 1 0 0 0 1) section)) (high (at (list 0 0 0 0 0.6 0 0 0 1) section))"
         " (harmony (list 17 0 21 17 14 0 19 14 16 0 11 16 16 0 0 12 14 0 17 14 14 0 19 23 19 0 0 16 12 0 7 0)) (falsetto (list 24 23 23 21 21 19 19 16)))"
         " (when (and (> aah 0) (zmod clock 16))"
         " (play pad :freq (* 220 (pow 2 (/ root 12))) :amp (* 0.17 aah) :dur 2.6 :cutoff 1600)"
         " (play pad :freq (* 220 (pow 2 (/ (+ root (- 4 minor)) 12))) :amp (* 0.15 aah) :dur 2.6 :pan -0.6 :cutoff 1800)"
         " (play pad :freq (* 220 (pow 2 (/ (+ root 7) 12))) :amp (* 0.15 aah) :dur 2.6 :pan 0.6 :cutoff 1800))"
         " (when (and (> ooh 0) (and (zmod clock 4) (> (at harmony quarter) 0)))"
         " (play sine :freq (* 220 (pow 2 (/ (at harmony quarter) 12))) :amp (* 0.2 ooh) :dur 0.9 :pan 0.35))"
         " (when (and (> high 0) (zmod clock 16))"
         " (play sine :freq (* 220 (pow 2 (/ (at falsetto bar) 12))) :amp (* 0.13 high) :dur 1.9 :pan -0.4))))", 1980, 0, true},
        // A second bass, high and tuneful, for the second verse and the breakdown. Two of them, a little apart in pitch.
        {"(run (let ((level (at (list 0 0 0 0.5 0 0 1 0 0) section))"
         " (hook (list 19 19 19 16 19 0 16 14 16 16 16 14 16 0 21 0 21 21 21 19 21 0 24 0 23 23 23 21 19 0 14 0)))"
         " (when (and (> level 0) (and (zmod clock 2) (> (at hook eighth) 0)))"
         " (play acid :freq (* 110 (pow 2 (/ (at hook eighth) 12))) :amp (* 0.2 level) :dur 0.26 :cutoff 1100 :res 0.15 :env 1.5 :wave 0.2 :pan -0.3)"
         " (play acid :freq (* 110.8 (pow 2 (/ (at hook eighth) 12))) :amp (* 0.16 level) :dur 0.26 :cutoff 1100 :res 0.15 :env 1.5 :wave 0.2 :pan 0.3))))", 2310, 0, true},
        // Bleeps that go round in eleven against the sixteen, a crash on every chorus, and a rise out of the breakdown.
        {"(run (let ((level (at (list 1 0.5 0 0.6 0 0 1 0 0.5) section)))"
         " (when (and (> level 0) (> (cycle (list 1 0 0 1 0 0 1 0 0 0 1)) 0))"
         " (play sine :freq (* 440 (pow 2 (/ (cycle (list 12 19 14 21 16 24 19)) 12))) :amp (* 0.15 level) :dur 0.07 :pan (rand -0.7 0.7))))"
         " (when (and (= kind 1) (= (mod clock 128) 0)) (play hat :freq 5000 :amp 0.5 :dur 1.5 :pan 0.3) (play noise :freq 9000 :amp 0.2 :dur 2 :pan -0.3))"
         " (when (and (and (= section 6) (> bar 5)) (zmod clock 2))"
         " (play noise :freq (* 600 (pow 16 (/ (- (mod clock 128) 96) 32))) :amp (* 0.2 (/ (- (mod clock 128) 96) 32)) :dur 0.14 :pan (rand -0.6 0.6))))", 2640, 0, true},
        // The guest: more bells, and a high note on every bar.
        {"(run (list 12 7 4 7 12 7 0 7 12 19 12 7 4 7 0 7) (when (zmod (+ clock 2) 4) (play hat :freq 13000 :amp 0.2 :dur 0.12 :pan 0.6))"
         " (when (zmod clock 16) (play sine :freq (* 880 (pow 2 (/ (+ root 7) 12))) :amp 0.06 :dur 0.5 :pan 0.5))"
         " (when (= (mod clock 1152) 1151) (park (target guest))))", 2970, 0},
        {"(run (when (below) (play noise :freq 8000 :amp 0.03 :dur 0.35 :pan 0.3)))", 1980, 0, true},
        {"(list 0 12 0 12 7 12 7 12 4 12 4 12 7 12 7 12)", 3330, 0},
        {"(list 0 0 12 12 0 0 12 0 7 7 12 12 7 7 12 7)", 3470, 0}}, "totems example 5");
    pop.bpm = 124;
    pop.allowEdits = true;
    aim(pop, "kick", pop.roots[1].id);
    aim(pop, "guest", pop.roots[10].id);
    aim(pop, "spare", nodeAtPath(pop, pop.roots[10].id, {0}));
    aim(pop, "arp", named(pop, pop.roots[5].id, "arp"));
    pop.roots[11].on = pop.roots[7].id;                     // a breath, standing on the choir
    ViewState view = folded(pop);
    const double ground = stand(pop, view, 10, 11, 7);
    view.zoom = 0.7;
    view.panX = 290;
    view.panY = 610 - ground * view.zoom;
    write(dir, "5-electropop.totems", pop, view);

    // Arpeggios in the manner of Philip Glass over two mallet lines that go out of phase in the manner of Steve Reich. A minor, at 132.
    // Eight sections of eight bars. Four chords of two bars each go round all the time: A minor, F, C and E minor, each named by its
    // three notes, low, mid and top, which move by a step at most. The arpeggios go by threes against the bar, and a line above them
    // grows by a note in each section.
    // Both mallets play the same twelve notes. They begin together in the fifth bar of the second section. Every four bars the second
    // moves a note ahead, so after twelve moves they are together again, for the last four bars. Two clappers do the same with a rhythm.
    // With automatic edits on, the conductor trades the arpeggio's figure with the guest's in every section, and wakes the guest for the last.
    Document phase = build({
        {"(run (share ((section (/ (- (mod clock 1024) (mod clock 128)) 128)) (bar (/ (- (mod clock 128) (mod clock 16)) 16))"
         " (eighth (/ (- clock (mod clock 2)) 2)) (turn (/ (- (mod clock 128) (mod clock 32)) 32))"
         " (low (at (list 0 0 -2 -2) turn)) (mid (at (list 3 3 3 2) turn)) (top (at (list 7 8 7 7) turn)) (deep (at (list 0 -4 -9 -5) turn))"
         " (chord (list low mid top (+ low 12) (+ mid 12) (+ top 12)))"
         " (pattern (list 7 10 12 5 7 15 12 10 5 12 7 10))"
         " (together (> (mod clock 1024) 191))"
         " (phase (if (> (mod clock 1024) 191) (/ (- (- (mod clock 1024) 192) (mod clock 64)) 64) 0))))"
         " (when (= (mod clock 128) 48) (handover (target spare) (target figure) 16)) (when (= (mod clock 1024) 895) (wake (target guest))))", -330, 0, true},
        // It stands third, near enough to the guest for a trade to fit in one close view.
        // The arpeggio: three notes of the chord, round and round, so the figure falls differently in every bar.
        {"(run (let ((level (at (list 1 1 0.8 0.8 0.4 0.6 0.9 1) section)) (figure (list 0 1 2 0 1 2)))"
         " (when (> level 0)"
         " (play pulse :freq (* 110 (pow 2 (/ (at chord (at figure clock)) 12))) :amp (* 0.25 level) :dur 0.2 :cutoff 1800 :width 0.4 :pan -0.2)"
         " (play sine :freq (* 110 (pow 2 (/ (at chord (at figure clock)) 12))) :amp (* 0.16 level) :dur 0.2 :pan -0.1))))", 330, 0, true},
        // Two notes rocking above it at half the speed: twos against the threes.
        {"(run (let ((level (at (list 0.8 0.8 0.8 0.8 0.4 0 0.8 0.9) section)))"
         " (when (and (and (> level 0) (zmod clock 2)) (or (> section 0) (> bar 3)))"
         " (play sine :freq (* 220 (pow 2 (/ (at (list top mid) eighth) 12))) :amp (* 0.25 level) :dur 0.32 :pan 0.3))))", 0, 0, true},
        // The organ: a held bass note and its fifth under each chord, and in the fuller sections a low pulse in eighths.
        {"(run (let ((level (at (list 0 1 1 1 0.6 0.8 1 1) section)) (pedal (at (list 0 0 0 0.7 0 0 0.8 1) section)))"
         " (when (and (> level 0) (zmod clock 32))"
         " (play pad :freq (* 55 (pow 2 (/ deep 12))) :amp (* 0.4 level) :dur 4.2 :cutoff 900)"
         " (play pad :freq (* 55 (pow 2 (/ (+ deep 7) 12))) :amp (* 0.24 level) :dur 4.2 :cutoff 1100 :pan 0.3))"
         " (when (and (> pedal 0) (zmod clock 2))"
         " (play acid :freq (* 55 (pow 2 (/ deep 12))) :amp (* 0.22 pedal) :dur 0.2 :cutoff 600 :res 0.1 :env 1 :wave 1))))", 660, 0, true},
        // A line that grows: it climbs the chord, one note further in each section.
        {"(run (let ((count (at (list 0 2 3 4 0 5 6 6) section)))"
         " (when (and (> count 0) (zmod clock 2))"
         " (play pulse :freq (* 220 (pow 2 (/ (at chord (mod eighth count)) 12))) :amp 0.2 :dur 0.35 :cutoff 2400 :width 0.5 :pan 0.1))))", 990, 0, true},
        // The first mallet keeps its place.
        {"(run (let ((level (at (list 0 1 1 1 1 1 1 1) section)))"
         " (when (and together (> level 0))"
         " (play sine :freq (* 220 (pow 2 (/ (at pattern clock) 12))) :amp (* 0.23 level) :dur 0.22 :pan -0.6)"
         " (play sine :freq (* 440 (pow 2 (/ (at pattern clock) 12))) :amp (* 0.09 level) :dur 0.08 :pan -0.6))))", 1320, 0, true},
        // The second is the same, and moves ahead by the phase.
        {"(run (let ((level (at (list 0 1 1 1 1 1 1 1) section)))"
         " (when (and together (> level 0))"
         " (play sine :freq (* 220 (pow 2 (/ (at pattern (+ clock phase)) 12))) :amp (* 0.23 level) :dur 0.22 :pan 0.6)"
         " (play sine :freq (* 440 (pow 2 (/ (at pattern (+ clock phase)) 12))) :amp (* 0.09 level) :dur 0.08 :pan 0.6))))", 1650, 0, true},
        // Two pairs of hands clap one rhythm, the second moving ahead with the mallets.
        {"(run (let ((level (at (list 0 0 0 0 1 1 0 0.8) section)) (hands (list 1 1 1 0 1 1 0 1 0 1 1 0)))"
         " (when (and (> level 0) (zmod clock 2))"
         " (when (> (at hands eighth) 0) (play clap :freq 1100 :amp (* 0.2 level) :dur 0.12 :pan -0.4))"
         " (when (> (at hands (+ eighth phase)) 0) (play clap :freq 1700 :amp (* 0.2 level) :dur 0.12 :pan 0.4)))))", 1980, 0, true},
        // The guest: bells on the upper notes of the chord, a beat apart.
        {"(run (list 0 2 4 2 1 3) (when (zmod clock 4) (play sine :freq (* 440 (pow 2 (/ (at chord (+ 3 (mod (/ (- clock (mod clock 4)) 4) 3))) 12))) :amp 0.08 :dur 0.5 :pan 0.5))"
         " (when (= (mod clock 1024) 1023) (park (target guest))))", 2310, 0},
        {"(run (when (below) (play noise :freq 5000 :amp 0.02 :dur 0.03 :pan -0.6)))", 1320, 0, true},
        {"(list 0 1 2 3 2 1)", 2640, 0},
        {"(list 0 2 1 3 2 4)", 2780, 0}}, "totems example 6");
    phase.bpm = 132;
    phase.allowEdits = true;
    aim(phase, "guest", phase.roots[8].id);
    aim(phase, "spare", nodeAtPath(phase, phase.roots[8].id, {0}));
    aim(phase, "figure", named(phase, phase.roots[1].id, "figure"));
    phase.roots[9].on = phase.roots[5].id;                  // the tap of the stick, standing on the first mallet
    ViewState sight = folded(phase);
    const double floor = stand(phase, sight, 8, 9, 5);
    sight.zoom = 0.7;
    sight.panX = 290;
    sight.panY = 610 - floor * sight.zoom;
    write(dir, "6-arpeggios-in-phase.totems", phase, sight);
}
