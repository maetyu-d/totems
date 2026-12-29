#include "core/evaluate.h"
#include <QCryptographicHash>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace totems {

double PlayEvent::control(const QString &key) const {
    const int i = instrument ? instrument->controlIndex(key) : -1;
    return i < 0 ? std::nan("") : controls[size_t(i)];
}

double randomUnit(quint64 seed, const NodeId &node, quint64 tick, quint32 invocation) {
    std::array<char, 36> b;
    qToBigEndian(seed, b.data());
    const QByteArray id = node.toRfc4122();
    std::copy(id.begin(), id.end(), b.begin() + 8);
    qToBigEndian(tick, b.data() + 24);
    qToBigEndian(invocation, b.data() + 32);
    const QByteArray h = QCryptographicHash::hash(QByteArrayView(b.data(), qsizetype(b.size())), QCryptographicHash::Sha256);
    return double(qFromBigEndian<quint64>(h.constData()) >> 11) / 9007199254740992.0;
}

double randomBetween(double lo, double hi, double u) {
    if (lo == hi) return lo;
    const double r = lo + (hi - lo) * u;
    return r >= hi ? std::nextafter(hi, lo) : r;
}

double euclidMod(double a, double m) {
    const double r = std::fmod(a, m);
    return r < 0 ? r + m : r + 0.0;
}

namespace {

struct Closure;
struct ListV;
struct Value {
    Kind kind = Kind::Unit;
    union { double num; bool flag; const ListV *list; const Closure *fn; };
    Value() : num(0) {}
    static Value number(double v) { Value r; r.kind = Kind::Number; r.num = v; return r; }
    static Value boolean(bool v) { Value r; r.kind = Kind::Bool; r.flag = v; return r; }
};
struct Env { quint32 decl; Value value; const Env *next; };
struct ListV { quint32 size; const Value *items; };
struct Closure { quint32 node; const Env *env; bool effectful; };

struct EvalError { quint32 node; QString message; };

QString describe(const Value &v) {
    switch (v.kind) {
    case Kind::Number: return formatNumber(v.num);
    case Kind::Bool: return v.flag ? QStringLiteral("true") : QStringLiteral("false");
    case Kind::Closure: return QStringLiteral("function");
    case Kind::List: {
        QStringList s;
        for (quint32 i = 0; i < std::min<quint32>(v.list->size, 8); ++i)
            s << (v.list->items[i].kind == Kind::List ? QStringLiteral("[…]") : describe(v.list->items[i]));
        if (v.list->size > 8) s << QStringLiteral("…");
        return u'[' + s.join(u' ') + u']';
    }
    default: return QStringLiteral("done");
    }
}

}

struct Evaluator::Impl {
    std::unique_ptr<std::byte[]> arena{new std::byte[limits::arenaBytes]};
    size_t used = 0;
    const Program *p = nullptr;
    const Links *l = nullptr;
    const TickContext *cx = nullptr;
    RootOutput *out = nullptr;
    bool allowEdits = false;
    int visits = 0, frames = 0, pure = 0;
    qint64 watch = -1;
    std::vector<std::pair<quint32, quint32>> randCounts;
    const Others *others = nullptr;
    std::vector<std::optional<Value>> fromGround;

    [[noreturn]] static void fail(quint32 n, const QString &m) { throw EvalError{n, m}; }
    void charge(quint32 n, int k = 1) {
        visits += k;
        if (visits > limits::visits) fail(n, QStringLiteral("Too much work for one tick (limit %1 steps)").arg(limits::visits));
    }
    template <class T> T *alloc(quint32 n, size_t count) {
        const size_t at = (used + alignof(T) - 1) & ~(alignof(T) - 1), bytes = sizeof(T) * count;
        if (bytes > size_t(limits::arenaBytes) || at + bytes > size_t(limits::arenaBytes)) fail(n, QStringLiteral("Too much data for one tick"));
        used = at + bytes;
        T *t = reinterpret_cast<T *>(arena.get() + at);
        for (size_t i = 0; i < count; ++i) new (t + i) T{};
        return t;
    }
    quint32 kid(quint32 n, int i) const { return l->slots[p->nodes[n].first + quint32(i)]; }

    double number(quint32 n, const Env *e) {
        const Value v = eval(n, e);
        if (v.kind != Kind::Number) fail(n, QStringLiteral("Expected a number, got %1").arg(kindName(v.kind)));
        return v.num;
    }
    double integer(quint32 n, const Env *e) {
        const double v = number(n, e);
        if (!isIntegral(v)) fail(n, QStringLiteral("Expected a whole number, got %1").arg(formatNumber(v)));
        return v;
    }
    bool boolean(quint32 n, const Env *e) {
        const Value v = eval(n, e);
        if (v.kind != Kind::Bool) fail(n, QStringLiteral("Expected true or false, got %1").arg(kindName(v.kind)));
        return v.flag;
    }
    const ListV *list(quint32 n, const Env *e) {
        const Value v = eval(n, e);
        if (v.kind != Kind::List) fail(n, QStringLiteral("Expected a list, got %1").arg(kindName(v.kind)));
        return v.list;
    }
    const Closure *closure(quint32 n, const Env *e) {
        const Value v = eval(n, e);
        if (v.kind != Kind::Closure) fail(n, QStringLiteral("Expected a function, got %1").arg(kindName(v.kind)));
        return v.fn;
    }
    Value value(quint32 n, const Env *e) {
        const Value v = eval(n, e);
        if (v.kind == Kind::Unit) fail(n, QStringLiteral("Expected a value, but this gives nothing"));
        return v;
    }
    static double finite(quint32 n, double v) {
        if (!std::isfinite(v)) fail(n, QStringLiteral("The result is not a finite number"));
        return v;
    }
    struct Pure {   // effects are refused while one of these is alive
        Impl &i;
        explicit Pure(Impl &x) : i(x) { ++i.pure; }
        ~Pure() { --i.pure; }
    };

    Value body(quint32 n, int from, const Env *e) {
        Value v;
        for (int i = from; i < p->nodes[n].count; ++i) v = eval(kid(n, i), e);
        return v;
    }
    const Env *bind(quint32 n, quint32 decl, Value v, const Env *next) {
        Env *f = alloc<Env>(n, 1);
        *f = Env{decl, v, next};
        return f;
    }
    Value call(quint32 at, const Closure *c, const Value *args, int count) {
        const quint32 params = kid(c->node, 0);
        if (p->nodes[params].count != count)
            fail(at, QStringLiteral("This function takes %1 argument(s), found %2").arg(p->nodes[params].count).arg(count));
        if (pure && c->effectful) fail(at, QStringLiteral("This function plays or edits, so it cannot be called inside a calculation"));
        if (frames >= limits::frames) fail(at, QStringLiteral("Functions are nested more than %1 calls deep").arg(limits::frames));
        const Env *e = c->env;
        for (int i = 0; i < count; ++i) e = bind(at, kid(params, i), args[i], e);
        ++frames;
        const Value v = body(c->node, 1, e);
        --frames;
        return v;
    }
    Value item(quint32 n, const ListV *xs, double index) {
        if (!xs->size) fail(n, QStringLiteral("The list is empty"));
        return xs->items[size_t(euclidMod(index, xs->size))];
    }

    Value eval(quint32 n, const Env *e) {
        charge(n);
        const Value v = step(n, e);
        if (qint64(n) == watch) out->watched = describe(v);
        return v;
    }

    Value step(quint32 n, const Env *e) {
        const PNode &nd = p->nodes[n];
        const int count = nd.count;
        switch (nd.op) {
        case Op::Number: return Value::number(nd.num);
        case Op::Boolean: return Value::boolean(nd.num != 0);
        case Op::Clock: return Value::number(double(cx->tick));
        case Op::Beat: return Value::number(cx->beat);
        case Op::Time: return Value::number(cx->time);
        case Op::Bpm: return Value::number(cx->bpm);
        case Op::Tpb: return Value::number(cx->tpb);
        case Op::Local:
            for (const Env *f = e; f; f = f->next)
                if (f->decl == quint32(nd.ref)) return f->value;
            fail(n, QStringLiteral("This name has no value here"));
        case Op::Ground: {
            std::optional<Value> &v = fromGround[size_t(nd.ref)];
            if (!v) {
                const Program::Import &want = p->imports[size_t(nd.ref)];
                const Shared *s = others->ground ? others->ground(want) : nullptr;
                if (!s) fail(n, QStringLiteral("'%1' has no value now").arg(want.name));
                v = surface(n, *s);
            }
            return *v;
        }
        case Op::Share: return {};                              // worked out when it is asked for
        case Op::Below: return Value::boolean(others->below);
        case Op::Heard: case Op::Since: {
            const NodeId to = aimOf(kid(n, 0));
            const auto it = others->lastPlayed ? others->lastPlayed->constFind(to) : QHash<NodeId, quint64>::const_iterator();
            const bool ever = others->lastPlayed && it != others->lastPlayed->cend();
            const double ago = ever ? double(cx->tick - *it) : 1e6;
            return nd.op == Op::Heard ? Value::boolean(ago == 1) : Value::number(ago);
        }
        case Op::Run: case Op::Do: {
            const Value v = body(n, 0, e);
            return nd.op == Op::Run ? Value() : v;
        }
        case Op::When: {
            bool t;
            { Pure g(*this); t = boolean(kid(n, 0), e); }
            if (t) body(n, 1, e);
            return {};
        }
        case Op::If: {
            bool t;
            { Pure g(*this); t = boolean(kid(n, 0), e); }
            return eval(kid(n, t ? 1 : 2), e);
        }
        case Op::Let: {
            const quint32 g = kid(n, 0);
            const Env *inner = e;
            {
                Pure guard(*this);
                for (int i = 0; i < p->nodes[g].count; ++i) {
                    const quint32 b = kid(g, i);
                    inner = bind(b, kid(b, 0), value(kid(b, 1), e), inner);
                }
            }
            return body(n, 1, inner);
        }
        case Op::Lambda: {
            Closure *c = alloc<Closure>(n, 1);
            *c = Closure{n, e, nd.num != 0};
            Value v;
            v.kind = Kind::Closure;
            v.fn = c;
            return v;
        }
        case Op::Call: {
            const Closure *c = closure(kid(n, 0), e);
            Value *args = alloc<Value>(n, size_t(count));
            {
                Pure g(*this);
                for (int i = 1; i < count; ++i) args[i - 1] = value(kid(n, i), e);
            }
            return call(n, c, args, count - 1);
        }
        case Op::Add: case Op::Mul: {
            double r = nd.op == Op::Add ? 0 : 1;
            for (int i = 0; i < count; ++i) {
                const double v = number(kid(n, i), e);
                r = nd.op == Op::Add ? r + v : r * v;
            }
            return Value::number(finite(n, r));
        }
        case Op::Sub: { const double a = number(kid(n, 0), e), b = number(kid(n, 1), e); return Value::number(finite(n, a - b)); }
        case Op::Div: {
            const double a = number(kid(n, 0), e), b = number(kid(n, 1), e);
            if (b == 0) fail(n, QStringLiteral("Division by zero"));
            return Value::number(finite(n, a / b));
        }
        case Op::Pow: {
            const double a = number(kid(n, 0), e), b = number(kid(n, 1), e);
            return Value::number(b == 0 ? 1.0 : finite(n, std::pow(a, b)));
        }
        case Op::Mod: case Op::ZMod: {
            const double a = integer(kid(n, 0), e), m = integer(kid(n, 1), e);
            if (m <= 0) fail(kid(n, 1), QStringLiteral("Must be above 0"));
            const double r = euclidMod(a, m);
            return nd.op == Op::Mod ? Value::number(r) : Value::boolean(r == 0);
        }
        case Op::Eq: { const double a = number(kid(n, 0), e), b = number(kid(n, 1), e); return Value::boolean(a == b); }
        case Op::Lt: { const double a = number(kid(n, 0), e), b = number(kid(n, 1), e); return Value::boolean(a < b); }
        case Op::Gt: { const double a = number(kid(n, 0), e), b = number(kid(n, 1), e); return Value::boolean(a > b); }
        case Op::And: return Value::boolean(boolean(kid(n, 0), e) && boolean(kid(n, 1), e));
        case Op::Or: return Value::boolean(boolean(kid(n, 0), e) || boolean(kid(n, 1), e));
        case Op::Not: return Value::boolean(!boolean(kid(n, 0), e));
        case Op::List: {
            charge(n);
            Value *items = alloc<Value>(n, size_t(count));
            for (int i = 0; i < count; ++i) items[i] = value(kid(n, i), e);
            return makeList(n, items, quint32(count));
        }
        case Op::Len: return Value::number(list(kid(n, 0), e)->size);
        case Op::At: { const ListV *xs = list(kid(n, 0), e); return item(n, xs, integer(kid(n, 1), e)); }
        case Op::Cycle: return item(n, list(kid(n, 0), e), double(cx->tick));
        case Op::Map: {
            Pure g(*this);
            const Closure *c = closure(kid(n, 0), e);
            const ListV *xs = list(kid(n, 1), e);
            Value *items = alloc<Value>(n, xs->size);
            for (quint32 i = 0; i < xs->size; ++i) {
                charge(n);
                items[i] = call(n, c, xs->items + i, 1);
                if (items[i].kind == Kind::Unit) fail(kid(n, 0), QStringLiteral("map needs a function that gives a value"));
            }
            return makeList(n, items, xs->size);
        }
        case Op::Rand: {
            const double lo = number(kid(n, 0), e), hi = number(kid(n, 1), e);
            if (lo > hi) fail(n, QStringLiteral("The lower bound is above the upper bound"));
            finite(n, hi - lo);
            quint32 k = 0;
            auto it = std::find_if(randCounts.begin(), randCounts.end(), [&](const auto &c) { return c.first == n; });
            if (it == randCounts.end()) randCounts.emplace_back(n, 1);
            else k = it->second++;
            return Value::number(lo == hi ? lo : randomBetween(lo, hi, randomUnit(cx->seed, p->ids[n], cx->tick, k)));
        }
        case Op::Play: return play(n, e);
        case Op::Rotate: case Op::Swap: case Op::Trade: case Op::Handover: case Op::Wake: case Op::Park: return edit(n, e);
        default: fail(n, QStringLiteral("This cannot be evaluated"));
        }
    }

    NodeId aimOf(quint32 target) const { const qint32 r = p->nodes[target].ref; return r < 0 ? NodeId() : p->aims[size_t(r)]; }

    Value surface(quint32 n, const Shared &s) {
        if (s.kind == Kind::Number) return Value::number(s.num);
        if (s.kind == Kind::Bool) return Value::boolean(s.num != 0);
        charge(n, int(s.items.size()) + 1);
        Value *items = alloc<Value>(n, s.items.size());
        for (size_t i = 0; i < s.items.size(); ++i) items[i] = surface(n, s.items[i]);
        return makeList(n, items, quint32(s.items.size()));
    }
    Shared bury(quint32 n, const Value &v) {
        if (v.kind == Kind::Number) return {Kind::Number, v.num, {}};
        if (v.kind == Kind::Bool) return {Kind::Bool, v.flag ? 1.0 : 0.0, {}};
        if (v.kind != Kind::List) fail(n, QStringLiteral("Only numbers, tests and lists can be shared"));
        charge(n, int(v.list->size) + 1);
        Shared s{Kind::List, 0, {}};
        for (quint32 i = 0; i < v.list->size; ++i) s.items.push_back(bury(n, v.list->items[i]));
        return s;
    }

    Value makeList(quint32 n, const Value *items, quint32 size) {
        ListV *l2 = alloc<ListV>(n, 1);
        *l2 = ListV{size, items};
        Value v;
        v.kind = Kind::List;
        v.list = l2;
        return v;
    }

    Value play(quint32 n, const Env *e) {
        if (pure) fail(n, QStringLiteral("play cannot be used inside a calculation"));
        const PNode &nd = p->nodes[n];
        const InstrumentPtr &def = p->instruments[size_t(nd.ref)];
        PlayEvent ev{p->rootId, p->ids[n], def, {}};
        ev.controls.reserve(size_t(def->controls.size()));
        for (const ControlSpec &c : def->controls) ev.controls.push_back(c.def);
        {
            Pure g(*this);
            for (int i = 1; i < nd.count; ++i) {
                const quint32 c = kid(n, i);
                charge(c);
                double v = finite(c, number(kid(c, 0), e));
                const ControlSpec &s = def->controls[int(p->nodes[c].num)];
                if (v < s.min || v > s.max) {
                    const double held = std::clamp(v, s.min, s.max);
                    out->diagnostics << Diagnostic{p->ids[c], QStringLiteral(":%1 is held at the limit %2 %3").arg(s.key, formatNumber(held), s.unit), false};
                    v = held;
                }
                ev.controls[size_t(p->nodes[c].num)] = v;
                if (qint64(c) == watch) out->watched = formatNumber(v) + u' ' + s.unit;
            }
        }
        if (out->events.size() >= size_t(limits::rootEvents)) fail(n, QStringLiteral("More than %1 notes in one tick").arg(limits::rootEvents));
        out->events.push_back(std::move(ev));
        return {};
    }

    Value edit(quint32 n, const Env *e) {
        const Op op = p->nodes[n].op;
        if (pure) fail(n, QStringLiteral("Edits cannot be used inside a calculation"));
        const bool two = op == Op::Swap || op == Op::Trade || op == Op::Handover;
        const quint32 ka = kid(n, 0), kb = two || op == Op::Rotate ? kid(n, 1) : ka;
        EditRequest r{op == Op::Rotate ? EditRequest::Rotate : op == Op::Swap ? EditRequest::Swap : op == Op::Trade || op == Op::Handover ? EditRequest::Trade : op == Op::Wake ? EditRequest::Wake : EditRequest::Park, p->ids[n], aimOf(ka), {}, 0};
        if (op == Op::Rotate) { Pure g(*this); r.k = integer(kb, e); }
        if (two) r.b = aimOf(kb);
        if (op == Op::Handover) {
            Pure g(*this);
            const quint32 kc = kid(n, 2);
            const double v = integer(kc, e);
            if (v < 1 || v > limits::ahead) fail(kc, QStringLiteral("A handover needs from 1 to %1 ticks, got %2").arg(limits::ahead).arg(formatNumber(v)));
            r.ahead = quint64(v);
        }
        if (r.a.isNull() || (two && r.b.isNull())) {
            out->diagnostics << Diagnostic{r.a.isNull() ? p->ids[ka] : p->ids[kb], QStringLiteral("The target is missing, so this edit does nothing"), false};
            return {};
        }
        if (!allowEdits) return {};
        if (out->edits.size() >= size_t(limits::rootEdits)) fail(n, QStringLiteral("More than %1 edits in one tick").arg(limits::rootEdits));
        out->edits.push_back(r);
        return {};
    }
};

Evaluator::Evaluator() : d(std::make_unique<Impl>()) {}
Evaluator::~Evaluator() = default;

void Evaluator::begin(const Program &p, const Links &l, const TickContext &cx, bool allowEdits, const NodeId &watch, const Others &others, RootOutput *out) {
    d->used = 0;
    d->p = &p;
    d->l = &l;
    d->cx = &cx;
    d->out = out;
    d->others = &others;
    d->allowEdits = allowEdits;
    d->visits = d->frames = d->pure = 0;
    d->randCounts.clear();
    d->fromGround.assign(p.imports.size(), {});
    d->watch = -1;
    if (!watch.isNull())
        for (size_t i = 0; i < p.ids.size(); ++i)
            if (p.ids[i] == watch) { d->watch = qint64(i); break; }
}

RootOutput Evaluator::run(const Program &p, const Links &l, const TickContext &cx, bool allowEdits, const NodeId &watch, const Others &others) {
    RootOutput out;
    begin(p, l, cx, allowEdits, watch, others, &out);
    try {
        d->eval(0, nullptr);
    } catch (const EvalError &e) {
        out.ok = false;
        out.events.clear();
        out.edits.clear();
        out.diagnostics << Diagnostic{p.ids[e.node], e.message, true};
    }
    out.visits = d->visits;
    return out;
}

std::optional<Shared> Evaluator::share(const Program &p, const Links &l, const NodeId &decl, const TickContext &cx, const Others &others, RootOutput *out, const NodeId &watch) {
    const auto it = p.shares.constFind(decl);
    if (it == p.shares.cend()) return {};
    begin(p, l, cx, false, watch, others, out);
    d->pure = 1;
    std::optional<Shared> got;
    try {
        const quint32 value = d->kid(*it, 1);
        got = d->bury(value, d->eval(value, nullptr));
    } catch (const EvalError &e) {
        out->ok = false;
        out->diagnostics << Diagnostic{p.ids[e.node], e.message, true};
    }
    out->visits = std::max(out->visits, d->visits);
    return got;
}

}
