// totems_trace: runs acceptance cases through the production session, engine and evaluator (spec §10.1).
#include "core/scheme.h"
#include "runtime/session.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>

using namespace totems;

namespace {

struct Failure { QString why; };
[[noreturn]] void die(const QString &m) { throw Failure{m}; }

QList<int> readPath(const QJsonValue &v) {
    if (!v.isArray()) die(QStringLiteral("A path must be an array"));
    QList<int> out;
    for (const QJsonValue &i : v.toArray()) {
        const double d = i.toDouble(-1);
        if (!i.isDouble() || d < 0 || d != int(d)) die(QStringLiteral("A path must hold child indices"));
        out << int(d);
    }
    return out;
}

QJsonArray runCase(const QJsonObject &c, const QDir &dir) {
    static const QStringList known = {QStringLiteral("id"), QStringLiteral("file"), QStringLiteral("lastTickInclusive"), QStringLiteral("control"), QStringLiteral("labels"), QStringLiteral("commands")};
    const QString name = c[u"id"].toString();
    for (const QString &k : known) if (!c.contains(k)) die(QStringLiteral("Case '%1' has no '%2'").arg(name, k));
    for (const QString &k : c.keys()) if (!known.contains(k)) die(QStringLiteral("Case '%1' has an unknown field '%2'").arg(name, k));
    if (name.isEmpty()) die(QStringLiteral("A case has no id"));

    QFile f(dir.filePath(c[u"file"].toString()));
    if (!f.open(QIODevice::ReadOnly)) die(QStringLiteral("Cannot read %1: %2").arg(f.fileName(), f.errorString()));
    const ParseResult parsed = parseScheme(f.readAll());
    if (!parsed.ok()) die(QStringLiteral("%1 at byte %2: %3").arg(f.fileName()).arg(parsed.offset).arg(parsed.error));

    Project p;
    p.doc.allowEdits = true;
    for (const Subtree &t : parsed.roots) {
        p.doc.insertNodes(t);
        p.doc.roots << Root{t.root, 0, 0, true};
    }
    if (p.doc.roots.isEmpty()) die(QStringLiteral("%1 is empty").arg(f.fileName()));
    const NodeId root = p.doc.roots.first().id;
    const auto resolve = [&](const Document &d, const QJsonValue &v) {
        const NodeId id = nodeAtPath(d, root, readPath(v));
        if (id.isNull()) die(QStringLiteral("Case '%1' has a path that leads nowhere").arg(name));
        return id;
    };
    const QJsonObject labels = c[u"labels"].toObject();
    QHash<QString, NodeId> targets;
    for (auto it = labels.begin(); it != labels.end(); ++it) targets.insert(it.key(), resolve(p.doc, it.value()));
    for (auto it = parsed.labels.cbegin(); it != parsed.labels.cend(); ++it) {
        if (!targets.contains(it.value())) die(QStringLiteral("The label '%1' has no path").arg(it.value()));
        p.doc.nodes[it.key()].value = targets.value(it.value()).toString(QUuid::WithoutBraces);
    }

    Engine engine;
    Session session;
    session.send = [&](EngineMessage m) { engine.post(std::move(m)); };
    QObject::connect(&session, &Session::notice, [](const QString &s) { std::fprintf(stderr, "%s\n", qPrintable(s)); });
    const QStringList problems = session.load(p);
    if (!problems.isEmpty()) die(QStringLiteral("%1: %2").arg(f.fileName(), problems.join(QStringLiteral("; "))));
    session.setFrozen(false);
    while (auto r = engine.settle()) session.handle(*r);

    struct Cmd { qint64 tick; QJsonObject o; };
    QList<Cmd> commands;
    const qint64 last = c[u"lastTickInclusive"].toInteger(-1);
    if (last < 0) die(QStringLiteral("Case '%1' has a bad lastTickInclusive").arg(name));
    for (const QJsonValue &v : c[u"commands"].toArray()) {
        const Cmd k{v[u"tick"].toInteger(-1), v.toObject()};
        if (k.tick < 0 || k.tick > last) die(QStringLiteral("Case '%1' has a command outside its ticks").arg(name));
        commands << k;
    }
    const QString control = c[u"control"].toString();
    QJsonArray trace;
    engine.start();
    for (qint64 t = 0; t <= last; ++t) {
        for (const Cmd &k : std::as_const(commands)) {
            if (k.tick != t) continue;
            const QString op = k.o[u"op"].toString();
            if (op == u"move") {
                const NodeId src = resolve(session.draft(), k.o[u"source"]), dst = resolve(session.draft(), k.o[u"destination"]);
                const Registry reg = session.registry();
                const EditError e = session.apply({QStringLiteral("move"), [=](Document &d) { return moveNode(d, reg, src, Place::into(dst)); }});
                if (!e.isEmpty()) die(QStringLiteral("Case '%1' move failed: %2").arg(name, e));
            } else if (op == u"undo") {
                if (!session.canUndo()) die(QStringLiteral("Case '%1' has nothing to undo").arg(name));
                session.undo();
            } else if (op == u"freeze") session.setFrozen(true);
            else die(QStringLiteral("Unknown command '%1'").arg(op));
        }
        const Report r = engine.seal();
        for (const Diagnostic &d : r.diagnostics) std::fprintf(stderr, "%s tick %lld: %s\n", qPrintable(name), qlonglong(t), qPrintable(d.message));
        for (const PlayEvent &e : r.events) {
            const double v = e.control(control);
            if (std::isnan(v)) die(QStringLiteral("%1 has no control '%2'").arg(e.instrument->key, control));
            trace << QJsonArray{t, v};
        }
        session.handle(r);
    }
    return trace;
}

}

int main(int argc, char **argv) {
    if (argc != 2) { std::fprintf(stderr, "Usage: totems_trace PATH_TO_CASES_JSON\n"); return 2; }
    try {
        QFile f(QString::fromLocal8Bit(argv[1]));
        if (!f.open(QIODevice::ReadOnly)) die(QStringLiteral("Cannot read %1: %2").arg(f.fileName(), f.errorString()));
        QJsonParseError pe;
        const QJsonDocument j = QJsonDocument::fromJson(f.readAll(), &pe);
        if (pe.error != QJsonParseError::NoError || !j.isArray()) die(QStringLiteral("The cases file must be a JSON array: %1").arg(pe.errorString()));
        QJsonObject out;
        const QDir dir = QFileInfo(f.fileName()).absoluteDir();
        for (const QJsonValue &v : j.array()) {
            const QString id = v[u"id"].toString();
            if (out.contains(id)) die(QStringLiteral("The case '%1' appears twice").arg(id));
            out.insert(id, runCase(v.toObject(), dir));
        }
        const QByteArray text = QJsonDocument(out).toJson(QJsonDocument::Compact);
        std::fwrite(text.constData(), 1, size_t(text.size()), stdout);
        std::fputc('\n', stdout);
        return 0;
    } catch (const Failure &e) {
        std::fprintf(stderr, "totems_trace: %s\n", qPrintable(e.why));
        return 1;
    }
}
