#pragma once
#include "core/scheme.h"
#include "runtime/session.h"
#include <QtTest>
using namespace totems;

inline const char *kA = "(run (when (zmod clock 4) (play pulse :freq 220 :amp 0.08 :dur 0.11)) (when (zmod clock 3)))";
inline const char *kB = "(run (let ((step (at (list 0 1 2 3 4) clock))) (when (zmod clock 2) (play pulse :freq (* 110 (pow 1.5 step)) :cutoff (+ 400 (* 100 (mod clock 11))) :dur 0.16))))";

inline Document docOf(const QList<QByteArray> &sources, bool armed = true) {
    Document d;
    for (const QByteArray &s : sources) {
        const ParseResult r = parseScheme(s);
        if (!r.ok()) qFatal("%s at %d in %s", qPrintable(r.error), r.offset, s.constData());
        for (const Subtree &t : r.roots) {
            d.insertNodes(t);
            const Node &n = d.at(t.root);
            d.roots << Root{t.root, 0, 0, armed && n.tag == Tag::Form && n.value == u"run"};
        }
        QHash<QString, NodeId> named;   // (target n) means the n-th list or number, set by the test itself
    }
    return d;
}

// As docOf, with every (target name) pointing at a path whose first step is the number of the root.
inline Document linked(const QList<QByteArray> &sources, const QHash<QString, QList<int>> &aims) {
    Document d;
    QHash<NodeId, QString> labels;
    for (const QByteArray &s : sources) {
        const ParseResult r = parseScheme(s);
        if (!r.ok()) qFatal("%s at %d in %s", qPrintable(r.error), r.offset, s.constData());
        labels.insert(r.labels);
        for (const Subtree &t : r.roots) { d.insertNodes(t); d.roots << Root{t.root, 0, 0, d.at(t.root).value == u"run"}; }
    }
    for (auto it = labels.cbegin(); it != labels.cend(); ++it) {
        if (!aims.contains(*it)) qFatal("no aim for %s", qPrintable(*it));
        QList<int> path = aims.value(*it);
        const NodeId root = d.roots[path.takeFirst()].id;
        d.nodes[it.key()].value = nodeAtPath(d, root, path).toString(QUuid::WithoutBraces);
    }
    return d;
}

// Session and engine joined without threads.
struct Rig {
    Engine engine;
    Session session;
    QStringList problems;
    explicit Rig(const Document &d, const Registry &reg = Registry::builtin()) : session(reg) {
        session.send = [this](EngineMessage m) { engine.post(std::move(m)); };
        Project p;
        p.doc = d;
        problems = session.load(p);
        settle();
    }
    void settle() { while (auto r = engine.settle()) session.handle(*r); }
    void start() { settle(); engine.start(); }
    Report tick() { Report r = engine.seal(); session.handle(r); return r; }
    QList<quint64> hits(int n) {
        QList<quint64> out;
        for (int i = 0; i < n; ++i) { const Report r = tick(); for (size_t k = 0; k < r.events.size(); ++k) out << r.tick; }
        return out;
    }
    NodeId root(int i = 0) const { return session.draft().roots[i].id; }
    NodeId at(const QList<int> &path, int r = 0) const { return nodeAtPath(session.draft(), root(r), path); }
    EditError move(const NodeId &src, const Place &p) {
        const Registry reg = session.registry();
        return session.apply({"move", [=](Document &d) { return moveNode(d, reg, src, p); }});
    }
    EditError set(const NodeId &id, const QString &v, const QString &key = {}) { return session.apply({"set", [=](Document &d) { return setAtom(d, id, v); }, key}); }
    EditError del(const NodeId &id) { return session.apply({"delete", [=](Document &d) { return deleteNode(d, id); }}); }
    EditError arm(const NodeId &id, bool on) {
        const Registry reg = session.registry();
        return session.apply({"arm", [=](Document &d) { return setArmed(d, reg, id, on); }});
    }
};

struct FakeTime final : TimeSource {
    qint64 steady = 1000000000000, wall = 1700000000000000000;
    qint64 steadyNs() override { return steady; }
    qint64 systemNs() override { return wall; }
    void pass(qint64 ns) { steady += ns; wall += ns; }
};
