#include "core/validate.h"

namespace totems {
namespace {

enum class Effect : quint8 { Pure, Effect, Unknown };
Effect join(Effect a, Effect b) {
    if (a == Effect::Effect || b == Effect::Effect) return Effect::Effect;
    if (a == Effect::Unknown || b == Effect::Unknown) return Effect::Unknown;
    return Effect::Pure;
}

struct Type {
    Kind kind = Kind::Unknown;
    Effect effect = Effect::Pure;         // of evaluating this expression
    Effect callEffect = Effect::Unknown;  // of calling it, when it is a function
    int arity = -1;
    std::shared_ptr<Type> result;
};

struct Compiler {
    const Document &doc;
    const Registry &reg;
    RootCheck out;
    std::shared_ptr<Program> prog = std::make_shared<Program>();
    std::shared_ptr<Links> links = std::make_shared<Links>();
    struct Scope { QString name; quint32 decl; Type type; };
    std::vector<Scope> scope;
    QList<SharedName> shared = sharedNames(doc);
    QHash<QString, SharedName> reach = {};
    NodeId sharing = {};                    // the shared name whose value is being compiled

    void error(const NodeId &n, const QString &m) { out.diagnostics << Diagnostic{n, m, true}; }
    void warn(const NodeId &n, const QString &m) { out.diagnostics << Diagnostic{n, m, false}; }

    quint32 addNode(const NodeId &id, Op op, int kids, const Node &src) {
        const quint32 i = quint32(prog->nodes.size());
        PNode n;
        n.op = op;
        n.first = quint32(links->slots.size());
        n.count = quint16(kids);
        prog->nodes.push_back(n);
        prog->ids.push_back(id);
        links->parentSlot.push_back(-1);
        for (int k = 0; k < kids; ++k) {
            links->slots.push_back(0);
            prog->slotOwner.push_back(i);
            prog->slotRole.push_back(roleAt(src, k));
        }
        return i;
    }
    void link(quint32 parent, int k, quint32 child) {
        const quint32 s = prog->nodes[parent].first + quint32(k);
        links->slots[s] = child;
        links->parentSlot[child] = qint32(s);
    }

    void expect(const NodeId &id, const Type &t, Role role, bool pure) {
        const Node &n = doc.at(id);
        if (pure && t.effect == Effect::Effect) {
            error(id, QStringLiteral("play, rotate and swap cannot be used here; this slot must only calculate a value"));
            return;
        }
        auto want = [&](Kind k) {
            if (t.kind != Kind::Unknown && t.kind != k)
                error(id, QStringLiteral("Expected %1, but this gives %2").arg(roleName(role), kindName(t.kind)));
        };
        switch (role) {
        case Role::Number: want(Kind::Number); break;
        case Role::Integer: case Role::PositiveInteger: {
            want(Kind::Number);
            double v;
            if (n.tag == Tag::Number && parseNumber(n.value, &v)) {
                if (!isIntegral(v)) error(id, QStringLiteral("Expected a whole number"));
                else if (role == Role::PositiveInteger && v <= 0) error(id, QStringLiteral("Must be above 0"));
            }
            break;
        }
        case Role::Bool: want(Kind::Bool); break;
        case Role::List: want(Kind::List); break;
        case Role::Closure: want(Kind::Closure); break;
        case Role::Value:
            if (t.kind == Kind::Unit) error(id, QStringLiteral("Expected a value, but this gives nothing"));
            break;
        default: break;
        }
    }

    Type body(quint32 self, const Node &n, int from, bool pure, int depth) {
        Type last{Kind::Unit, Effect::Pure, Effect::Unknown, -1, {}};
        Effect e = Effect::Pure;
        for (int i = from; i < n.children.size(); ++i) {
            last = expr(self, i, n.children[i], pure, depth);
            e = join(e, last.effect);
            if (pure && last.effect == Effect::Effect)
                error(n.children[i], QStringLiteral("play, rotate and swap cannot be used inside a calculation"));
        }
        last.effect = e;
        return last;
    }

    Type leaf(quint32 parent, int k, const NodeId &id, Op op, double num, Kind kind) {
        const quint32 i = addNode(id, op, 0, doc.at(id));
        prog->nodes[i].num = num;
        link(parent, k, i);
        return Type{kind, Effect::Pure, Effect::Unknown, -1, {}};
    }

    Type expr(quint32 parent, int k, const NodeId &id, bool pure, int depth) {
        const Node &n = doc.at(id);
        const Type unknown;
        if (depth > limits::depth) { error(id, QStringLiteral("Nested deeper than %1 levels").arg(limits::depth)); return unknown; }
        switch (n.tag) {
        case Tag::Hole:
            error(id, QStringLiteral("Empty slot: needs a %1").arg(n.value));
            return unknown;
        case Tag::Number: {
            double v = 0;
            if (!parseNumber(n.value, &v)) { error(id, QStringLiteral("Not a number")); return unknown; }
            return leaf(parent, k, id, Op::Number, v, Kind::Number);
        }
        case Tag::Boolean:
            return leaf(parent, k, id, Op::Boolean, n.value == u"true", Kind::Bool);
        case Tag::Reference: {
            if (const BuiltinInfo *b = findBuiltin(n.value)) return leaf(parent, k, id, b->op, 0, Kind::Number);
            for (auto it = scope.rbegin(); it != scope.rend(); ++it)
                if (it->name == n.value) {
                    leaf(parent, k, id, Op::Local, 0, Kind::Unknown);
                    prog->nodes.back().ref = qint32(it->decl);
                    Type t = it->type;
                    t.effect = Effect::Pure;
                    return t;
                }
            if (const auto it = reach.constFind(n.value); it != reach.cend()) {
                if (!sharing.isNull() && reaches(it->decl, sharing)) error(id, QStringLiteral("'%1' would depend on itself").arg(n.value));
                leaf(parent, k, id, Op::Ground, 0, Kind::Unknown);
                size_t at = 0;
                while (at < prog->imports.size() && prog->imports[at].decl != it->decl) ++at;
                if (at == prog->imports.size()) prog->imports.push_back({it->root, it->decl, it->name});
                prog->nodes.back().ref = qint32(at);
                return unknown;
            }
            error(id, QStringLiteral("Nothing here is named '%1'").arg(n.value));
            return unknown;
        }
        case Tag::Form: return form(parent, k, id, n, pure, depth);
        default:
            error(id, QStringLiteral("A %1 does not belong here").arg(tagName(n.tag)));
            return unknown;
        }
    }

    // Does working out the shared name `from` need `to`?
    bool reaches(const NodeId &from, const NodeId &to) const {
        QSet<NodeId> seen;
        QList<NodeId> todo{from};
        while (!todo.isEmpty()) {
            const NodeId decl = todo.takeLast();
            if (decl == to) return true;
            if (seen.contains(decl)) continue;
            seen.insert(decl);
            BindingMap means;
            resolveBindings(doc, doc.rootOf(decl), &means);
            doc.walk(doc.at(doc.parent(decl)).children.value(1), [&](const NodeId &id, const Node &) {
                const NodeId d = means.value(id);
                if (std::any_of(shared.begin(), shared.end(), [&](const SharedName &x) { return x.decl == d; })) todo << d;
            });
        }
        return false;
    }

    // Leaves for the targets of an operator. What they point at may be in any totem.
    void aim(quint32 self, int i, const NodeId &id, Role role) {
        const Node &c = doc.at(id);
        if (c.tag == Tag::Hole) { error(id, QStringLiteral("Pick a target")); return; }
        if (c.tag != Tag::Target) { error(id, QStringLiteral("Only a target can go here")); return; }
        const NodeId to = NodeId::fromString(c.value);
        leaf(self, i, id, Op::Target, 0, Kind::Unknown);
        const QString why = targetProblem(to, role);
        if (why.isEmpty()) { prog->nodes.back().ref = qint32(prog->aims.size()); prog->aims.push_back(to); }
        else warn(id, why + QStringLiteral("; this does nothing"));
    }

    void share(quint32 self, const Node &n, int depth) {
        const NodeId groupId = n.children[0];
        const Node &g = doc.at(groupId);
        if (g.tag != Tag::Bindings) { error(groupId, QStringLiteral("share needs its names first")); return; }
        const quint32 gi = addNode(groupId, Op::Bindings, int(g.children.size()), g);
        link(self, 0, gi);
        std::vector<Scope> own;
        const bool open = !doc.root(prog->rootId) || doc.root(prog->rootId)->on.isNull();
        for (int i = 0; i < g.children.size(); ++i) {
            const Node &b = doc.at(g.children[i]);
            if (b.tag != Tag::Binding || b.children.size() != 2 || doc.at(b.children[0]).tag != Tag::Declaration) { error(g.children[i], QStringLiteral("Not a binding")); continue; }
            const quint32 bi = addNode(g.children[i], Op::Binding, 2, b);
            link(gi, i, bi);
            const NodeId decl = b.children[0];
            const QString name = doc.at(decl).value;
            leaf(bi, 0, decl, Op::Declaration, 0, Kind::Unknown);
            checkName(decl, name, own);
            for (const SharedName &x : std::as_const(shared)) {      // the first to share a name keeps it
                if (x.decl == decl) break;
                const Root *o = doc.root(x.root);
                if (x.name == name && (x.root == prog->rootId || (open && o && o->on.isNull()))) { error(decl, QStringLiteral("'%1' is already shared by another totem").arg(name)); break; }
            }
            sharing = decl;
            const Type v = expr(bi, 1, b.children[1], true, depth + 3);
            sharing = {};
            expect(b.children[1], v, Role::Value, true);
            if (v.kind == Kind::Closure) error(b.children[1], QStringLiteral("A function cannot be shared, only numbers, tests and lists"));
            prog->shares.insert(decl, bi);
            own.push_back({name, quint32(prog->nodes.size()), Type{}});
        }
    }

    Type form(quint32 parent, int k, const NodeId &id, const Node &n, bool pure, int depth) {
        const OpInfo *o = findOperator(n.value);
        if (!o) { error(id, QStringLiteral("Unknown form '%1'").arg(n.value)); return {}; }
        const bool top = prog->nodes.empty();
        if (o->op == Op::Run && !top) { error(id, QStringLiteral("run cannot be nested")); return {}; }
        const int count = int(n.children.size());
        const quint32 self = addNode(id, o->op, count, n);
        if (!top) link(parent, k, self);
        const int min = int(o->fixed.size()) + o->restMin;
        if (count < min) error(id, QStringLiteral("%1 needs at least %2 argument(s)").arg(n.value).arg(min));
        if (o->rest == Role::None && count > o->fixed.size()) { error(id, QStringLiteral("Too many arguments for %1").arg(n.value)); return {}; }
        if (count < o->fixed.size()) return {};

        Type t{o->result, Effect::Pure, Effect::Unknown, -1, {}};
        switch (o->op) {
        case Op::Run: case Op::Do: {
            const Type b = body(self, n, 0, pure, depth + 1);
            if (o->op == Op::Do) t = b;
            t.effect = b.effect;
            return t;
        }
        case Op::When: {
            expect(n.children[0], expr(self, 0, n.children[0], true, depth + 1), Role::Bool, true);
            t.effect = body(self, n, 1, pure, depth + 1).effect;
            return t;
        }
        case Op::If: {
            expect(n.children[0], expr(self, 0, n.children[0], true, depth + 1), Role::Bool, true);
            const Type a = expr(self, 1, n.children[1], pure, depth + 1);
            const Type b = expr(self, 2, n.children[2], pure, depth + 1);
            if (a.kind == b.kind && a.kind != Kind::Closure) t.kind = a.kind;
            t.effect = join(a.effect, b.effect);
            return t;
        }
        case Op::Let: return let(self, n, pure, depth);
        case Op::Lambda: return lambda(self, n, depth);
        case Op::Call: {
            const Type f = expr(self, 0, n.children[0], pure, depth + 1);
            expect(n.children[0], f, Role::Closure, true);
            for (int i = 1; i < count; ++i)
                expect(n.children[i], expr(self, i, n.children[i], true, depth + 1), Role::Value, true);
            if (f.arity >= 0 && f.arity != count - 1)
                error(id, QStringLiteral("This function takes %1 argument(s), found %2").arg(f.arity).arg(count - 1));
            if (f.result) t = *f.result;
            t.effect = f.callEffect;
            if (pure && t.effect == Effect::Effect) error(id, QStringLiteral("This function plays or edits, so it cannot be called inside a calculation"));
            return t;
        }
        case Op::Map: {
            const Type f = expr(self, 0, n.children[0], true, depth + 1);
            expect(n.children[0], f, Role::Closure, true);
            if (f.arity >= 0 && f.arity != 1) error(n.children[0], QStringLiteral("map needs a function with exactly one input"));
            if (f.callEffect == Effect::Effect) error(n.children[0], QStringLiteral("map needs a function that only calculates"));
            if (f.result && f.result->kind == Kind::Unit) error(n.children[0], QStringLiteral("map needs a function that gives a value"));
            expect(n.children[1], expr(self, 1, n.children[1], true, depth + 1), Role::List, true);
            return t;
        }
        case Op::Play: play(self, n, depth); t.effect = Effect::Effect; break;
        case Op::Rotate:
            aim(self, 0, n.children[0], Role::ListTarget);
            expect(n.children[1], expr(self, 1, n.children[1], true, depth + 1), Role::Integer, true);
            t.effect = Effect::Effect;
            break;
        case Op::Handover:
            for (int i = 0; i < 2; ++i) aim(self, i, n.children[i], Role::ListTarget);
            expect(n.children[2], expr(self, 2, n.children[2], true, depth + 1), Role::PositiveInteger, true);
            t.effect = Effect::Effect;
            break;
        case Op::Swap: case Op::Trade: case Op::Wake: case Op::Park: case Op::Heard: case Op::Since:
            for (int i = 0; i < count; ++i) aim(self, i, n.children[i], roleAt(n, i));
            if (o->effect) t.effect = Effect::Effect;
            break;
        case Op::Share:
            if (parent != 0 || prog->nodes[0].op != Op::Run) error(id, QStringLiteral("share belongs directly inside a run"));
            share(self, n, depth);
            t.effect = Effect::Effect;
            break;
        default:
            if (o->op == Op::List && count > limits::listItems)
                error(id, QStringLiteral("A list can hold at most %1 items").arg(limits::listItems));
            for (int i = 0; i < count; ++i)
                expect(n.children[i], expr(self, i, n.children[i], true, depth + 1), roleAt(n, i), true);
        }
        if (pure && t.effect == Effect::Effect)
            error(id, QStringLiteral("%1 cannot be used inside a calculation").arg(n.value));
        return t;
    }

    QString targetProblem(const NodeId &to, Role role) const {
        if (!doc.has(to)) return QStringLiteral("The target no longer exists");
        const Node &top = doc.at(doc.rootOf(to));
        if (top.tag != Tag::Form || top.value != u"run") return QStringLiteral("The target is not in a run");
        const Node &n = doc.at(to);
        if (role == Role::ListTarget && !(n.tag == Tag::Form && n.value == u"list" && !n.children.isEmpty())) return QStringLiteral("The target is not a list with items in it");
        if (role == Role::NumberTarget && n.tag != Tag::Number) return QStringLiteral("The target is not a number");
        if (role == Role::RunTarget && doc.rootOf(to) != to) return QStringLiteral("The target is not a whole totem");
        return {};
    }

    Type let(quint32 self, const Node &n, bool pure, int depth) {
        const NodeId groupId = n.children[0];
        const Node &g = doc.at(groupId);
        if (g.tag != Tag::Bindings) { error(groupId, QStringLiteral("let needs its bindings first")); return {}; }
        const quint32 gi = addNode(groupId, Op::Bindings, int(g.children.size()), g);
        link(self, 0, gi);
        std::vector<Scope> fresh;
        for (int i = 0; i < g.children.size(); ++i) {
            const Node &b = doc.at(g.children[i]);
            if (b.tag != Tag::Binding || b.children.size() != 2 || doc.at(b.children[0]).tag != Tag::Declaration) {
                error(g.children[i], QStringLiteral("Not a binding"));
                continue;
            }
            const quint32 bi = addNode(g.children[i], Op::Binding, 2, b);
            link(gi, i, bi);
            const QString name = doc.at(b.children[0]).value;
            leaf(bi, 0, b.children[0], Op::Declaration, 0, Kind::Unknown);
            const quint32 decl = quint32(prog->nodes.size() - 1);
            checkName(b.children[0], name, fresh);
            const Type v = expr(bi, 1, b.children[1], true, depth + 3);
            expect(b.children[1], v, Role::Value, true);
            fresh.push_back({name, decl, v});
        }
        return scoped(self, n, fresh, pure, depth);
    }
    Type lambda(quint32 self, const Node &n, int depth) {
        const NodeId groupId = n.children[0];
        const Node &g = doc.at(groupId);
        if (g.tag != Tag::Params) { error(groupId, QStringLiteral("lambda needs its inputs first")); return {}; }
        const quint32 gi = addNode(groupId, Op::Params, int(g.children.size()), g);
        link(self, 0, gi);
        std::vector<Scope> fresh;
        for (int i = 0; i < g.children.size(); ++i) {
            const Node &d = doc.at(g.children[i]);
            if (d.tag != Tag::Declaration) { error(g.children[i], QStringLiteral("Not a name")); continue; }
            leaf(gi, i, g.children[i], Op::Declaration, 0, Kind::Unknown);
            checkName(g.children[i], d.value, fresh);
            fresh.push_back({d.value, quint32(prog->nodes.size() - 1), Type{}});
        }
        const Type b = scoped(self, n, fresh, false, depth);
        Type t;
        t.kind = Kind::Closure;
        t.arity = int(g.children.size());
        t.callEffect = b.effect;
        t.result = std::make_shared<Type>(b);
        prog->nodes[self].num = b.effect == Effect::Effect;
        return t;
    }
    Type scoped(quint32 self, const Node &n, const std::vector<Scope> &fresh, bool pure, int depth) {
        const size_t mark = scope.size();
        scope.insert(scope.end(), fresh.begin(), fresh.end());
        const Type b = body(self, n, 1, pure, depth + 1);
        scope.resize(mark);
        return b;
    }
    void checkName(const NodeId &id, const QString &name, const std::vector<Scope> &fresh) {
        if (!isIdentifier(name) || isReserved(name)) error(id, QStringLiteral("'%1' cannot be used as a name").arg(name));
        for (const Scope &s : fresh)
            if (s.name == name) error(id, QStringLiteral("'%1' is already defined here").arg(name));
    }

    void play(quint32 self, const Node &n, int depth) {
        const NodeId instId = n.children[0];
        const Node &inst = doc.at(instId);
        InstrumentPtr def;
        if (inst.tag == Tag::Hole) error(instId, QStringLiteral("Choose an instrument"));
        else if (inst.tag != Tag::Instrument) error(instId, QStringLiteral("play needs an instrument first"));
        else if (!(def = reg.find(inst.value))) error(instId, QStringLiteral("The instrument '%1' is not installed").arg(inst.value));
        leaf(self, 0, instId, Op::Instrument, 0, Kind::Unknown);
        prog->nodes[self].ref = qint32(prog->instruments.size());
        prog->instruments.push_back(def);
        QSet<QString> seen;
        for (int i = 1; i < n.children.size(); ++i) {
            const NodeId cid = n.children[i];
            const Node &c = doc.at(cid);
            if (c.tag == Tag::Hole) { error(cid, QStringLiteral("Empty slot: needs a control")); continue; }
            if (c.tag != Tag::Control || c.children.size() != 1) { error(cid, QStringLiteral("play takes only labelled controls")); continue; }
            if (seen.contains(c.value)) error(cid, QStringLiteral(":%1 is already set on this play").arg(c.value));
            seen.insert(c.value);
            const int ci = def ? def->controlIndex(c.value) : -1;
            if (def && ci < 0) error(cid, QStringLiteral("%1 has no control named :%2").arg(def->key, c.value));
            const quint32 idx = addNode(cid, Op::Control, 1, c);
            prog->nodes[idx].num = ci;
            link(self, i, idx);
            expect(c.children[0], expr(idx, 0, c.children[0], true, depth + 2), Role::Number, true);
            double v;
            if (ci >= 0 && doc.at(c.children[0]).tag == Tag::Number && parseNumber(doc.at(c.children[0]).value, &v)) {
                const ControlSpec &s = def->controls[ci];
                if (v < s.min || v > s.max)
                    warn(c.children[0], QStringLiteral("Outside %1 to %2 %3, so it is held at the limit").arg(formatNumber(s.min), formatNumber(s.max), s.unit));
            }
        }
    }
};

}

QList<SharedName> sharedNames(const Document &doc) {
    QList<SharedName> out;
    for (const Root &r : doc.roots) {
        const Node &run = doc.at(r.id);
        if (run.tag != Tag::Form || run.value != u"run") continue;
        for (const NodeId &c : run.children) {
            const Node &n = doc.at(c);
            if (n.tag != Tag::Form || n.value != u"share") continue;
            for (const NodeId &b : doc.at(n.children.value(0)).children)
                if (const NodeId decl = doc.at(b).children.value(0); !decl.isNull()) out << SharedName{r.id, decl, doc.at(decl).value};
        }
    }
    return out;
}

QHash<QString, SharedName> namesReaching(const Document &doc, const QList<SharedName> &all, const NodeId &root) {
    QHash<QString, SharedName> out;
    if (all.isEmpty()) return out;
    const auto from = [&](const NodeId &id) { for (const SharedName &s : all) if (s.root == id && !out.contains(s.name)) out.insert(s.name, s); };
    int guard = 0;
    for (NodeId id = root; !id.isNull() && guard++ <= doc.roots.size(); id = doc.root(id) ? doc.root(id)->on : NodeId()) from(id);   // its own, then down the pole
    for (const Root &r : doc.roots) if (r.on.isNull()) from(r.id);                                                                  // then the ground
    return out;
}

static void resolveIn(const Document &doc, const QList<SharedName> &all, const NodeId &root, BindingMap *out) {
    const QHash<QString, SharedName> reach = namesReaching(doc, all, root);
    QList<QPair<QString, NodeId>> scope;
    std::function<void(const NodeId &)> go = [&](const NodeId &id) {
        const Node &n = doc.at(id);
        if (n.tag == Tag::Reference) {
            for (qsizetype i = scope.size(); i-- > 0;)
                if (scope[i].first == n.value) { out->insert(id, scope[i].second); return; }
            if (const auto it = reach.constFind(n.value); it != reach.cend() && !findBuiltin(n.value)) out->insert(id, it->decl);
            return;
        }
        const Node &g = n.children.isEmpty() ? n : doc.at(n.children[0]);
        if (n.tag == Tag::Form && (g.tag == Tag::Bindings || g.tag == Tag::Params) && &g != &n) {
            const qsizetype mark = scope.size();
            QList<QPair<QString, NodeId>> fresh;
            for (const NodeId &c : g.children) {
                const Node &b = doc.at(c);
                if (b.tag == Tag::Declaration) fresh << qMakePair(b.value, c);
                else if (b.children.size() == 2) {
                    go(b.children[1]);
                    fresh << qMakePair(doc.at(b.children[0]).value, b.children[0]);
                }
            }
            scope << fresh;
            for (qsizetype i = 1; i < n.children.size(); ++i) go(n.children[i]);
            scope.resize(mark);
            return;
        }
        for (const NodeId &c : n.children) go(c);
    };
    go(root);
}

void resolveBindings(const Document &doc, const NodeId &root, BindingMap *out) { resolveIn(doc, sharedNames(doc), root, out); }

BindingMap resolveBindings(const Document &doc) {
    BindingMap m;
    const QList<SharedName> all = sharedNames(doc);
    for (const Root &r : doc.roots) resolveIn(doc, all, r.id, &m);
    return m;
}

QList<NodeId> scopeAt(const Document &doc, const NodeId &node) {
    QList<NodeId> out;
    NodeId child = node;
    for (NodeId p = doc.parent(node); !p.isNull(); child = p, p = doc.parent(p)) {
        const Node &n = doc.at(p);
        if (n.tag != Tag::Form || n.children.isEmpty() || n.children[0] == child) continue;
        const Node &g = doc.at(n.children[0]);
        for (const NodeId &c : g.children) {
            if (g.tag == Tag::Params) out << c;
            else if (g.tag == Tag::Bindings && !doc.at(c).children.isEmpty()) out << doc.at(c).children[0];
        }
    }
    if (const QList<SharedName> all = sharedNames(doc); !all.isEmpty())
        for (const SharedName &s : namesReaching(doc, all, doc.rootOf(node)))
            if (!doc.isAncestorOrSelf(doc.parent(s.decl), node)) out << s.decl;      // a value cannot use its own name
    return out;
}

RootCheck compileRoot(const Document &doc, const NodeId &root, const Registry &reg) {
    Compiler c{doc, reg, {}, std::make_shared<Program>(), std::make_shared<Links>(), {}};
    c.prog->rootId = root;
    c.reach = namesReaching(doc, c.shared, root);
    const Node &n = doc.at(root);
    if (n.tag != Tag::Form || n.value != u"run") {
        c.error(root, QStringLiteral("Only a run can be armed"));
        return c.out;
    }
    c.form(0, 0, root, n, false, 1);
    for (const Diagnostic &d : std::as_const(c.out.diagnostics))
        if (d.error) return c.out;
    c.prog->initial = c.links;
    for (size_t i = 0; i < c.prog->nodes.size(); ++i)
        if (c.prog->nodes[i].op == Op::List || c.prog->nodes[i].op == Op::Number) c.prog->targets.insert(c.prog->ids[i], quint32(i));
    c.out.ok = true;
    c.out.program = c.prog;
    return c.out;
}

Kind shallowKind(const Document &doc, const NodeId &id) {
    const Node &n = doc.at(id);
    switch (n.tag) {
    case Tag::Number: return Kind::Number;
    case Tag::Boolean: return Kind::Bool;
    case Tag::Reference: return findBuiltin(n.value) ? Kind::Number : Kind::Unknown;
    case Tag::Form: {
        const OpInfo *o = findOperator(n.value);
        if (!o) return Kind::Unknown;
        if ((o->op == Op::Do || o->op == Op::Let) && !n.children.isEmpty()) {
            if (o->op == Op::Let && n.children.size() < 2) return Kind::Unknown;
            return shallowKind(doc, n.children.last());
        }
        return o->op == Op::Do ? Kind::Unit : o->result;
    }
    default: return Kind::Unknown;
    }
}

QString roleMismatch(const Document &doc, const NodeId &id, Role role) {
    const Node &n = doc.at(id);
    const bool isExpr = n.tag == Tag::Form || n.tag == Tag::Number || n.tag == Tag::Boolean || n.tag == Tag::Reference;
    const QString no = QStringLiteral("This slot needs a %1").arg(roleName(role));
    switch (role) {
    case Role::None: return QStringLiteral("Nothing can go here");
    case Role::Instrument: return n.tag == Tag::Instrument ? QString() : no;
    case Role::Control: return n.tag == Tag::Control ? QString() : no;
    case Role::Bindings: return n.tag == Tag::Bindings ? QString() : no;
    case Role::Params: return n.tag == Tag::Params ? QString() : no;
    case Role::Binding: return n.tag == Tag::Binding ? QString() : no;
    case Role::Declaration: return n.tag == Tag::Declaration ? QString() : no;
    case Role::ListTarget: case Role::NumberTarget: case Role::RunTarget: return n.tag == Tag::Target ? QString() : no;
    default: break;
    }
    if (n.tag == Tag::Form && n.value == u"run") return QStringLiteral("A run cannot go inside another expression");
    if (!isExpr) return no;
    if (role == Role::Body) return {};
    const Kind k = shallowKind(doc, id);
    if (k == Kind::Unit) return QStringLiteral("%1 is an action; this slot needs a %2").arg(n.value, roleName(role));
    if (role == Role::Value || k == Kind::Unknown) return {};
    const Kind want = role == Role::Bool ? Kind::Bool : role == Role::List ? Kind::List : role == Role::Closure ? Kind::Closure : Kind::Number;
    if (k != want) return no;
    double v;
    if ((role == Role::Integer || role == Role::PositiveInteger) && n.tag == Tag::Number && parseNumber(n.value, &v)
        && (!isIntegral(v) || (role == Role::PositiveInteger && v <= 0)))
        return no;
    return {};
}

}
