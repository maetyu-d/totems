#include "core/project.h"
#include "core/edit.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>

namespace totems {
namespace {

QString idText(const NodeId &id) { return id.toString(QUuid::WithoutBraces); }

// Lowercase, hyphenated, no braces: anything else is refused rather than normalised.
bool readId(const QString &s, NodeId *out) {
    const NodeId id = NodeId::fromString(s);
    if (id.isNull() || idText(id) != s) return false;
    *out = id;
    return true;
}

struct Bad { QString why; };
[[noreturn]] void bad(const QString &m) { throw Bad{m}; }

double finite(const QJsonValue &v, const char *what) {
    if (!v.isDouble() || !std::isfinite(v.toDouble()) || std::fabs(v.toDouble()) > 1e9) bad(QStringLiteral("%1 is not a usable number").arg(QLatin1String(what)));
    return v.toDouble();
}

int integer(const QJsonValue &v, int lo, int hi, const char *what) {
    const double d = v.toDouble(-1e18);
    if (!v.isDouble() || std::trunc(d) != d || d < lo || d > hi) bad(QStringLiteral("%1 must be a whole number from %2 to %3").arg(QLatin1String(what)).arg(lo).arg(hi));
    return int(d);
}

QJsonObject encode(const Project &p, bool nested) {
    const Document &d = p.doc;
    QJsonArray roots, instruments, order, collapsed;
    for (const Root &r : d.roots) {
        QJsonObject o{{QStringLiteral("id"), idText(r.id)}, {QStringLiteral("x"), r.x}, {QStringLiteral("y"), r.y}, {QStringLiteral("armed"), r.armed}};
        if (!r.on.isNull()) o.insert(QStringLiteral("on"), idText(r.on));
        roots << o;
    }
    QJsonObject nodes;
    for (auto it = d.nodes.cbegin(); it != d.nodes.cend(); ++it) {
        QJsonArray kids;
        for (const NodeId &c : it->children) kids << idText(c);
        nodes.insert(idText(it.key()), QJsonObject{{QStringLiteral("tag"), tagName(it->tag)}, {QStringLiteral("value"), it->value}, {QStringLiteral("children"), kids}});
    }
    QStringList keys = p.instruments.keys();
    keys.sort();
    for (const QString &k : keys) instruments << QJsonObject{{QStringLiteral("key"), k}, {QStringLiteral("def"), p.instruments[k]}};
    QSet<NodeId> listed;
    for (const NodeId &id : p.view.zOrder) if (d.rootIndex(id) >= 0 && !listed.contains(id)) { order << idText(id); listed.insert(id); }
    for (const Root &r : d.roots) if (!listed.contains(r.id)) order << idText(r.id);
    for (const NodeId &id : p.view.collapsed) if (d.at(id).tag == Tag::Form && d.has(id)) collapsed << idText(id);
    QJsonObject view{{QStringLiteral("zoom"), p.view.zoom}, {QStringLiteral("panX"), p.view.panX}, {QStringLiteral("panY"), p.view.panY},
                     {QStringLiteral("zOrder"), order}, {QStringLiteral("collapsed"), collapsed}};
    // How pieces look, and nothing else. Left out when there is nothing to say.
    QJsonObject origin, wear;
    for (auto it = p.view.origin.cbegin(); it != p.view.origin.cend(); ++it) if (d.has(it.key())) origin.insert(idText(it.key()), *it);
    for (auto it = p.view.wear.cbegin(); it != p.view.wear.cend(); ++it) if (d.has(it.key())) wear.insert(idText(it.key()), *it);
    if (!origin.isEmpty()) view.insert(QStringLiteral("origin"), origin);
    if (!wear.isEmpty()) view.insert(QStringLiteral("wear"), wear);
    QJsonObject o{
        {QStringLiteral("schema"), 1}, {QStringLiteral("projectId"), idText(d.projectId)}, {QStringLiteral("seed"), QString::number(d.seed)},
        {QStringLiteral("bpm"), d.bpm}, {QStringLiteral("tpb"), d.tpb}, {QStringLiteral("roots"), roots}, {QStringLiteral("nodes"), nodes},
        {QStringLiteral("instruments"), instruments}, {QStringLiteral("allowEdits"), d.allowEdits},
        {QStringLiteral("view"), view},
        {QStringLiteral("recovery"), QJsonValue::Null}};
    if (!nested && p.recovery) {
        Project r{*p.recovery, p.view, p.instruments, {}};
        o[u"recovery"] = encode(r, true);
    }
    return o;
}

void checkNode(const NodeId &id, const Node &n, const Document &d) {
    const auto name = [&] { return QStringLiteral("Node %1").arg(idText(id)); };
    const qsizetype k = n.children.size();
    const auto leaf = [&](bool ok, const char *what) { if (!ok || k) bad(name() + QStringLiteral(" is not a valid ") + QLatin1String(what)); };
    switch (n.tag) {
    case Tag::Form: {
        const OpInfo *o = findOperator(n.value);
        if (!o) bad(name() + QStringLiteral(" uses the unknown operator '%1'").arg(n.value));
        if (k < o->fixed.size() + o->restMin || (o->rest == Role::None && k > o->fixed.size())) bad(name() + QStringLiteral(" has the wrong number of operands"));
        break;
    }
    case Tag::Bindings: case Tag::Params: if (!n.value.isEmpty()) bad(name() + QStringLiteral(" should have no value")); break;
    case Tag::Binding: if (k != 2 || !n.value.isEmpty()) bad(name() + QStringLiteral(" is not a valid binding")); break;
    case Tag::Control: if (k != 1 || !isIdentifier(n.value)) bad(name() + QStringLiteral(" is not a valid control")); break;
    case Tag::Declaration: leaf(isIdentifier(n.value) && !isReserved(n.value), "name"); break;
    case Tag::Reference: leaf(isIdentifier(n.value) && (findBuiltin(n.value) || !isReserved(n.value)), "reference"); break;
    case Tag::Instrument: leaf(isIdentifier(n.value), "instrument"); break;
    case Tag::Number: leaf(parseNumber(n.value, nullptr), "number"); break;
    case Tag::Boolean: leaf(n.value == u"true" || n.value == u"false", "boolean"); break;
    case Tag::Target: { NodeId t; leaf(readId(n.value, &t), "target"); break; }
    case Tag::Hole: leaf(n.value.size() <= 64, "hole"); break;
    }
    // Ownership shape: leaves may be unexpected in value slots (an incomplete draft), structure may not.
    for (int i = 0; i < k; ++i) {
        const Tag c = d.at(n.children[i]).tag;
        const Role r = roleAt(n, i);
        const auto want = [&](Role role, Tag tag, bool holeOk) {
            if ((r == role) != (c == tag) && !(r == role && holeOk && c == Tag::Hole))
                bad(name() + QStringLiteral(" has a %1 where a %2 belongs").arg(tagName(c), roleName(r)));
        };
        want(Role::Bindings, Tag::Bindings, false);
        want(Role::Params, Tag::Params, false);
        want(Role::Binding, Tag::Binding, false);
        want(Role::Declaration, Tag::Declaration, false);
        want(Role::Control, Tag::Control, true);
        want(Role::Instrument, Tag::Instrument, true);
        if (c == Tag::Target && r != Role::ListTarget && r != Role::NumberTarget && r != Role::RunTarget) bad(name() + QStringLiteral(" has a misplaced target"));
        if (d.at(n.children[i]).tag == Tag::Form && d.at(n.children[i]).value == u"run") bad(QStringLiteral("A run is nested"));
    }
}

Project decode(const QJsonObject &o, bool nested) {
    static const QStringList known = {QStringLiteral("schema"), QStringLiteral("projectId"), QStringLiteral("seed"), QStringLiteral("bpm"), QStringLiteral("tpb"), QStringLiteral("roots"),
                                      QStringLiteral("nodes"), QStringLiteral("instruments"), QStringLiteral("allowEdits"), QStringLiteral("view"), QStringLiteral("recovery")};
    const double schema = o[u"schema"].toDouble(0);
    if (schema > 1) bad(QStringLiteral("This project was made by a newer version of Totems"));
    if (schema != 1) bad(QStringLiteral("This is not a Totems project"));
    for (const QString &k : known) if (!o.contains(k)) bad(QStringLiteral("The field '%1' is missing").arg(k));
    for (const QString &k : o.keys()) if (!known.contains(k)) bad(QStringLiteral("Unknown field '%1'").arg(k));

    Project p;
    Document &d = p.doc;
    if (!readId(o[u"projectId"].toString(), &d.projectId)) bad(QStringLiteral("Bad project ID"));
    bool ok = false;
    const QString seed = o[u"seed"].toString();
    d.seed = seed.toULongLong(&ok);
    if (!ok || QString::number(d.seed) != seed) bad(QStringLiteral("Bad seed"));
    d.bpm = integer(o[u"bpm"], 20, 300, "bpm");
    d.tpb = integer(o[u"tpb"], 1, 24, "tpb");
    if (!o[u"allowEdits"].isBool()) bad(QStringLiteral("allowEdits must be true or false"));
    d.allowEdits = o[u"allowEdits"].toBool();

    if (!o[u"nodes"].isObject() || !o[u"roots"].isArray() || !o[u"instruments"].isArray() || !o[u"view"].isObject()) bad(QStringLiteral("A field has the wrong type"));
    const QJsonObject nodes = o[u"nodes"].toObject();
    if (nodes.size() > limits::nodes) bad(QStringLiteral("More than %1 nodes").arg(limits::nodes));
    for (auto it = nodes.begin(); it != nodes.end(); ++it) {
        NodeId id;
        if (!readId(it.key(), &id)) bad(QStringLiteral("Bad node ID '%1'").arg(it.key().left(60)));
        const QJsonObject n = it.value().toObject();
        Node node;
        if (!tagFromName(n[u"tag"].toString(), &node.tag)) bad(QStringLiteral("Node %1 has an unknown tag").arg(it.key()));
        if (!n[u"value"].isString() || !n[u"children"].isArray()) bad(QStringLiteral("Node %1 is malformed").arg(it.key()));
        node.value = n[u"value"].toString();
        for (const QJsonValue &c : n[u"children"].toArray()) {
            NodeId cid;
            if (!readId(c.toString(), &cid)) bad(QStringLiteral("Node %1 has a bad child ID").arg(it.key()));
            node.children << cid;
        }
        d.nodes.insert(id, node);
    }
    QSet<NodeId> owned;
    int armed = 0;
    for (const QJsonValue &v : o[u"roots"].toArray()) {
        const QJsonObject r = v.toObject();
        Root root;
        if (!readId(r[u"id"].toString(), &root.id) || !d.has(root.id)) bad(QStringLiteral("A root refers to a missing node"));
        if (owned.contains(root.id)) bad(QStringLiteral("A root is listed twice"));
        owned.insert(root.id);
        root.x = finite(r[u"x"], "x");
        root.y = finite(r[u"y"], "y");
        if (!r[u"armed"].isBool()) bad(QStringLiteral("armed must be true or false"));
        root.armed = r[u"armed"].toBool();
        if (r.contains(u"on") && !readId(r[u"on"].toString(), &root.on)) bad(QStringLiteral("A root stands on something unreadable"));
        const Node &n = d.at(root.id);
        if (root.armed && !(n.tag == Tag::Form && n.value == u"run")) bad(QStringLiteral("Only a run can be armed"));
        if (n.tag == Tag::Bindings || n.tag == Tag::Params) bad(QStringLiteral("A loose %1 group is not allowed").arg(tagName(n.tag)));
        armed += root.armed;
        d.roots << root;
    }
    if (armed > limits::armedRoots) bad(QStringLiteral("More than %1 armed roots").arg(limits::armedRoots));
    for (auto it = d.nodes.cbegin(); it != d.nodes.cend(); ++it)
        for (const NodeId &c : it->children) {
            if (!d.has(c)) bad(QStringLiteral("Node %1 refers to a missing child").arg(idText(it.key())));
            if (owned.contains(c)) bad(QStringLiteral("Node %1 has more than one owner").arg(idText(c)));
            owned.insert(c);
        }
    if (owned.size() != d.nodes.size()) bad(QStringLiteral("Some nodes belong to nothing"));
    // With one owner each, anything unreachable from a root is a cycle. Iterative, so depth is checked before recursion.
    qsizetype reached = 0;
    QList<QPair<NodeId, int>> stack;
    for (const Root &r : std::as_const(d.roots)) stack << qMakePair(r.id, 1);
    while (!stack.isEmpty()) {
        const auto [id, depth] = stack.takeLast();
        if (depth > limits::depth) bad(QStringLiteral("Nested deeper than %1 levels").arg(limits::depth));
        ++reached;
        for (const NodeId &c : d.at(id).children) stack << qMakePair(c, depth + 1);
    }
    if (reached != d.nodes.size()) bad(QStringLiteral("The project contains a cycle"));
    for (auto it = d.nodes.cbegin(); it != d.nodes.cend(); ++it) checkNode(it.key(), it.value(), d);
    d.rebuildParents();
    const QList<Root> stacked = d.roots;
    tidyPoles(d);
    if (stacked != d.roots) bad(QStringLiteral("A pole of totems is not possible as written"));

    for (const QJsonValue &v : o[u"instruments"].toArray()) {
        const QJsonObject i = v.toObject();
        if (!isIdentifier(i[u"key"].toString()) || !isIdentifier(i[u"def"].toString())) bad(QStringLiteral("Bad instrument record"));
        p.instruments.insert(i[u"key"].toString(), i[u"def"].toString());
    }
    const QJsonObject view = o[u"view"].toObject();
    p.view.zoom = finite(view[u"zoom"], "zoom");
    if (p.view.zoom < 0.25 || p.view.zoom > 4) bad(QStringLiteral("zoom must be from 0.25 to 4"));
    p.view.panX = finite(view[u"panX"], "panX");
    p.view.panY = finite(view[u"panY"], "panY");
    for (const QJsonValue &v : view[u"zOrder"].toArray()) {
        NodeId id;
        if (!readId(v.toString(), &id) || d.rootIndex(id) < 0 || p.view.zOrder.contains(id)) bad(QStringLiteral("zOrder must list each root once"));
        p.view.zOrder << id;
    }
    if (p.view.zOrder.size() != d.roots.size()) bad(QStringLiteral("zOrder must list each root once"));
    for (const QJsonValue &v : view[u"collapsed"].toArray()) {
        NodeId id;
        if (!readId(v.toString(), &id) || d.at(id).tag != Tag::Form || !d.has(id)) bad(QStringLiteral("collapsed refers to a missing form"));
        p.view.collapsed.insert(id);
    }
    // Only for looks, so anything unknown here is passed over.
    const QJsonObject origin = view[u"origin"].toObject(), wear = view[u"wear"].toObject();
    for (auto it = origin.begin(); it != origin.end(); ++it) { NodeId id; if (readId(it.key(), &id) && d.has(id) && it.value().toString().size() <= 32) p.view.origin.insert(id, it.value().toString()); }
    for (auto it = wear.begin(); it != wear.end(); ++it) { NodeId id; if (readId(it.key(), &id) && d.has(id)) p.view.wear.insert(id, std::clamp(it.value().toInt(), 0, limits::wear)); }
    const QJsonValue rec = o[u"recovery"];
    if (rec.isObject() && !nested) p.recovery = decode(rec.toObject(), true).doc;
    else if (!rec.isNull()) bad(QStringLiteral("Bad recovery data"));
    return p;
}

}

bool hasDuplicateKeys(const QByteArray &j, QString *where) {
    // Qt keeps the last of two equal keys silently, so scan the raw text first. Keys are compared after unescaping.
    QList<QSet<QByteArray>> objects;
    QList<char> stack;
    qsizetype i = 0;
    while (i < j.size()) {
        const char c = j[i];
        if (c == '{' || c == '[') {
            stack << c;
            if (c == '{') objects << QSet<QByteArray>();
            if (stack.size() > 512) { if (where) *where = QStringLiteral("Nested too deeply"); return true; }
            ++i;
        } else if (c == '}' || c == ']') {
            if (!stack.isEmpty() && stack.takeLast() == '{' && !objects.isEmpty()) objects.removeLast();
            ++i;
        } else if (c == '"') {
            const qsizetype s = i++;
            while (i < j.size() && j[i] != '"') i += j[i] == '\\' ? 2 : 1;
            ++i;
            qsizetype k = i;
            while (k < j.size() && (j[k] == ' ' || j[k] == '\n' || j[k] == '\r' || j[k] == '\t')) ++k;
            if (k < j.size() && j[k] == ':' && !stack.isEmpty() && stack.last() == '{') {
                QByteArray key = j.mid(s, i - s);
                if (key.contains('\\')) key = QJsonDocument::fromJson("[" + key + "]").array().at(0).toString().toUtf8();
                else key = key.mid(1, key.size() - 2);
                if (objects.last().contains(key)) { if (where) *where = QStringLiteral("The key '%1' appears twice").arg(QString::fromUtf8(key.left(60))); return true; }
                objects.last().insert(key);
            }
        } else ++i;
    }
    return false;
}

QByteArray saveProject(const Project &p) { return QJsonDocument(encode(p, false)).toJson(QJsonDocument::Indented); }

std::optional<Project> loadProject(const QByteArray &bytes, QString *error) {
    QString why;
    if (bytes.size() > kMaxProjectBytes) why = QStringLiteral("The file is larger than 16 MiB");
    else if (!hasDuplicateKeys(bytes, &why)) {
        QJsonParseError pe;
        const QJsonDocument j = QJsonDocument::fromJson(bytes, &pe);
        if (pe.error != QJsonParseError::NoError) why = QStringLiteral("Not valid JSON: ") + pe.errorString();
        else {
            try { return decode(j.object(), false); } catch (const Bad &b) { why = b.why; }
        }
    }
    if (error) *error = why;
    return {};
}

QHash<QString, QString> instrumentsUsed(const Document &d, const Registry &reg) {
    QHash<QString, QString> out;
    for (const Node &n : d.nodes)
        if (n.tag == Tag::Instrument) {
            const InstrumentPtr def = reg.find(n.value);
            out.insert(n.value, def ? def->def : QStringLiteral("totems_%1_v1").arg(n.value));
        }
    return out;
}

}
