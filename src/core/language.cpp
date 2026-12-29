#include "core/language.h"
#include <QRegularExpression>
#include <cmath>

namespace totems {

QString kindName(Kind k) {
    switch (k) {
    case Kind::Number: return QStringLiteral("a number");
    case Kind::Bool: return QStringLiteral("a true/false test");
    case Kind::List: return QStringLiteral("a list");
    case Kind::Closure: return QStringLiteral("a function");
    case Kind::Unit: return QStringLiteral("an action");
    default: return QStringLiteral("a value");
    }
}

QString roleName(Role r) {
    switch (r) {
    case Role::Number: return QStringLiteral("number");
    case Role::Integer: return QStringLiteral("whole number");
    case Role::PositiveInteger: return QStringLiteral("whole number above 0");
    case Role::Bool: return QStringLiteral("test");
    case Role::List: return QStringLiteral("list");
    case Role::Closure: return QStringLiteral("function");
    case Role::Value: return QStringLiteral("value");
    case Role::Body: return QStringLiteral("body");
    case Role::Instrument: return QStringLiteral("instrument");
    case Role::Control: return QStringLiteral("control");
    case Role::Bindings: return QStringLiteral("bindings");
    case Role::Params: return QStringLiteral("parameters");
    case Role::Binding: return QStringLiteral("binding");
    case Role::Declaration: return QStringLiteral("name");
    case Role::ListTarget: return QStringLiteral("list target");
    case Role::NumberTarget: return QStringLiteral("number target");
    case Role::RunTarget: return QStringLiteral("totem target");
    case Role::None: break;
    }
    return QStringLiteral("nothing");
}

const QList<OpInfo> &operators() {
    using R = Role;
    static const QList<OpInfo> table = {
        {Op::Run, "run", {}, R::Body, 0, Kind::Unit, true, "Structure", "Evaluated once every tick while armed", "(run)"},
        {Op::When, "when", {R::Bool}, R::Body, 0, Kind::Unit, false, "Structure", "Do the body only when the test is true", "(when (zmod clock 4))"},
        {Op::If, "if", {R::Bool, R::Body, R::Body}, R::None, 0, Kind::Unknown, false, "Structure", "Choose one of two branches", "(if ? ? ?)"},
        {Op::Do, "do", {}, R::Body, 0, Kind::Unknown, false, "Structure", "Several expressions in order", "(do)"},
        {Op::Let, "let", {R::Bindings}, R::Body, 1, Kind::Unknown, false, "Structure", "Name a value for use inside", "(let ((x ?)) ?)"},
        {Op::Lambda, "lambda", {R::Params}, R::Body, 1, Kind::Closure, false, "Functions", "A function with named inputs", "(lambda (x) ?)"},
        {Op::Call, "call", {R::Closure}, R::Value, 0, Kind::Unknown, false, "Functions", "Use a function", "(call ?)"},
        {Op::Add, "+", {}, R::Number, 2, Kind::Number, false, "Arithmetic", "Add", "(+ ? ?)"},
        {Op::Mul, "*", {}, R::Number, 2, Kind::Number, false, "Arithmetic", "Multiply", "(* ? ?)"},
        {Op::Sub, "-", {R::Number, R::Number}, R::None, 0, Kind::Number, false, "Arithmetic", "Subtract", "(- ? ?)"},
        {Op::Div, "/", {R::Number, R::Number}, R::None, 0, Kind::Number, false, "Arithmetic", "Divide", "(/ ? ?)"},
        {Op::Pow, "pow", {R::Number, R::Number}, R::None, 0, Kind::Number, false, "Arithmetic", "Raise a to the power b", "(pow ? ?)"},
        {Op::Mod, "mod", {R::Integer, R::PositiveInteger}, R::None, 0, Kind::Number, false, "Rhythm", "Remainder: counts 0 to m-1", "(mod clock 8)"},
        {Op::ZMod, "zmod", {R::Integer, R::PositiveInteger}, R::None, 0, Kind::Bool, false, "Rhythm", "True every m-th tick", "(zmod clock 4)"},
        {Op::Eq, "=", {R::Number, R::Number}, R::None, 0, Kind::Bool, false, "Logic", "Are two numbers equal", "(= ? ?)"},
        {Op::Lt, "<", {R::Number, R::Number}, R::None, 0, Kind::Bool, false, "Logic", "Is a less than b", "(< ? ?)"},
        {Op::Gt, ">", {R::Number, R::Number}, R::None, 0, Kind::Bool, false, "Logic", "Is a greater than b", "(> ? ?)"},
        {Op::And, "and", {R::Bool, R::Bool}, R::None, 0, Kind::Bool, false, "Logic", "Both are true", "(and ? ?)"},
        {Op::Or, "or", {R::Bool, R::Bool}, R::None, 0, Kind::Bool, false, "Logic", "Either is true", "(or ? ?)"},
        {Op::Not, "not", {R::Bool}, R::None, 0, Kind::Bool, false, "Logic", "Opposite of a test", "(not ?)"},
        {Op::List, "list", {}, R::Value, 0, Kind::List, false, "Lists", "An ordered list of values", "(list 1 2 3)"},
        {Op::Len, "len", {R::List}, R::None, 0, Kind::Number, false, "Lists", "How many items", "(len ?)"},
        {Op::At, "at", {R::List, R::Integer}, R::None, 0, Kind::Unknown, false, "Lists", "Item i, wrapping around", "(at ? clock)"},
        {Op::Cycle, "cycle", {R::List}, R::None, 0, Kind::Unknown, false, "Lists", "Step through a list, one item per tick", "(cycle (list 110 165 220))"},
        {Op::Map, "map", {R::Closure, R::List}, R::None, 0, Kind::List, false, "Lists", "Apply a function to every item", "(map (lambda (x) x) ?)"},
        {Op::Rand, "rand", {R::Number, R::Number}, R::None, 0, Kind::Number, false, "Arithmetic", "A repeatable random number between two bounds", "(rand 0 1)"},
        {Op::Play, "play", {R::Instrument}, R::Control, 0, Kind::Unit, true, "Sound", "Play one note at this tick", "(play sine)"},
        {Op::Rotate, "rotate", {R::ListTarget, R::Integer}, R::None, 0, Kind::Unit, true, "Edits", "Rotate a list, here or in another totem, by k places", "(rotate ? 1)"},
        {Op::Swap, "swap", {R::NumberTarget, R::NumberTarget}, R::None, 0, Kind::Unit, true, "Edits", "Exchange two numbers, here or in other totems", "(swap ? ?)"},
        {Op::Heard, "heard", {R::RunTarget}, R::None, 0, Kind::Bool, false, "Totems", "Did that totem play on the tick before this one", "(heard ?)"},
        {Op::Since, "since", {R::RunTarget}, R::None, 0, Kind::Number, false, "Totems", "Ticks since that totem last played; a million if it has not", "(since ?)"},
        {Op::Below, "below", {}, R::None, 0, Kind::Bool, false, "Totems", "Does the totem this one stands on play now", "(below)"},
        {Op::Share, "share", {R::Bindings}, R::None, 0, Kind::Unit, true, "Totems", "Name values for every totem to use", "(share ((x ?)))"},
        {Op::Wake, "wake", {R::RunTarget}, R::None, 0, Kind::Unit, true, "Edits", "Arm a totem from the next tick", "(wake ?)"},
        {Op::Park, "park", {R::RunTarget}, R::None, 0, Kind::Unit, true, "Edits", "Park a totem from the next tick", "(park ?)"},
        {Op::Trade, "trade", {R::ListTarget, R::ListTarget}, R::None, 0, Kind::Unit, true, "Edits", "Exchange two lists, here or in other totems", "(trade ? ?)"},
        {Op::Handover, "handover", {R::ListTarget, R::ListTarget, R::PositiveInteger}, R::None, 0, Kind::Unit, true, "Edits", "Exchange two lists this many ticks from now, on the beat, in full view", "(handover ? ? 16)"},
    };
    return table;
}

const OpInfo *findOperator(const QString &name) {
    static const QHash<QString, const OpInfo *> index = [] {
        QHash<QString, const OpInfo *> h;
        for (const OpInfo &o : operators()) h.insert(QString::fromLatin1(o.name), &o);
        return h;
    }();
    return index.value(name);
}

const QList<BuiltinInfo> &builtins() {
    static const QList<BuiltinInfo> table = {
        {Op::Clock, "clock", "Tick number, from 0"},
        {Op::Beat, "beat", "Beats since the start, with fraction"},
        {Op::Time, "time", "Seconds since the start"},
        {Op::Bpm, "bpm", "Current tempo"},
        {Op::Tpb, "tpb", "Ticks per beat"},
    };
    return table;
}

const BuiltinInfo *findBuiltin(const QString &name) {
    for (const BuiltinInfo &b : builtins())
        if (name == QLatin1String(b.name)) return &b;
    return nullptr;
}

bool isReserved(const QString &n) {
    const OpInfo *o = findOperator(n);
    return (o && o->op < Op::Heard) || findBuiltin(n) || n == u"true" || n == u"false" || n == u"target";
}

bool isIdentifier(const QString &n) {
    static const QRegularExpression re(QStringLiteral("\\A[A-Za-z][A-Za-z0-9_-]*\\z"));
    return n.size() <= 256 && re.match(n).hasMatch();
}

bool parseNumber(const QString &lexeme, double *out) {
    static const QRegularExpression re(QStringLiteral("\\A-?[0-9]+([.][0-9]+)?([eE][+-]?[0-9]+)?\\z"));
    if (lexeme.size() > 400 || !re.match(lexeme).hasMatch()) return false;
    bool ok = false;
    const double v = lexeme.toDouble(&ok);  // C locale; false on overflow
    // Underflow to zero is reported as failure too, but it is a finite value.
    if (!ok && !(v == 0.0)) return false;
    if (!std::isfinite(v)) return false;
    if (out) *out = v;
    return true;
}

bool isIntegerLexeme(const QString &l) { return !l.contains(u'.') && !l.contains(u'e') && !l.contains(u'E'); }

bool isIntegral(double v) { return std::isfinite(v) && std::trunc(v) == v && std::fabs(v) <= limits::maxInteger; }

QString formatNumber(double v) {
    return QString::number(v, 'g', 6);
}

Role roleAt(const Node &p, int i) {
    if (i < 0) return Role::None;
    switch (p.tag) {
    case Tag::Form: {
        const OpInfo *o = findOperator(p.value);
        if (!o) return Role::None;
        return i < o->fixed.size() ? o->fixed[i] : o->rest;
    }
    case Tag::Bindings: return Role::Binding;
    case Tag::Params: return Role::Declaration;
    case Tag::Binding: return i == 0 ? Role::Declaration : i == 1 ? Role::Value : Role::None;
    case Tag::Control: return i == 0 ? Role::Number : Role::None;
    default: return Role::None;
    }
}

bool canInsertAt(const Node &p, int i) {
    if (i < 0 || i > p.children.size()) return false;
    if (p.tag == Tag::Bindings || p.tag == Tag::Params) return true;
    if (p.tag != Tag::Form) return false;
    const OpInfo *o = findOperator(p.value);
    return o && o->rest != Role::None && i >= o->fixed.size();
}

bool canRemoveAt(const Node &p, int i) {
    if (!canInsertAt(p, i) || i >= p.children.size()) return false;
    if (p.tag != Tag::Form) return true;
    const OpInfo *o = findOperator(p.value);
    return p.children.size() - o->fixed.size() > o->restMin;
}

}
