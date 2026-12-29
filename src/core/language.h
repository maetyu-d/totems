// The closed operator set. One descriptor table drives parser, validator, chooser and editor (spec §5).
#pragma once
#include "core/model.h"

namespace totems {

enum class Op : quint8 {
    Run, When, If, Do, Let, Lambda, Call, Add, Mul, Sub, Div, Pow, Mod, ZMod, Eq, Lt, Gt, And, Or, Not,
    List, Len, At, Cycle, Map, Rand, Play, Rotate, Swap,
    // Between totems. These words came later, so they stay free to use as names.
    Heard, Since, Below, Share, Wake, Park, Trade, Handover,
    // Leaves and structural nodes, in compiled programs only.
    Number, Boolean, Clock, Beat, Time, Bpm, Tpb, Local, Ground, Bindings, Params, Binding, Declaration, Control,
    Instrument, Target
};

enum class Kind : quint8 { Unknown, Number, Bool, List, Closure, Unit };
QString kindName(Kind);

// What a slot expects.
enum class Role : quint8 {
    None, Number, Integer, PositiveInteger, Bool, List, Closure, Value, Body,
    Instrument, Control, Bindings, Params, Binding, Declaration, ListTarget, NumberTarget, RunTarget
};
QString roleName(Role);

struct OpInfo {
    Op op;
    const char *name;
    QList<Role> fixed;
    Role rest;      // None when the arity is exact
    int restMin;
    Kind result;
    bool effect;
    const char *category;
    const char *help;
    const char *make;  // chooser template; ? is a hole
};

const QList<OpInfo> &operators();
const OpInfo *findOperator(const QString &name);

struct BuiltinInfo { Op op; const char *name; const char *help; };
const QList<BuiltinInfo> &builtins();
const BuiltinInfo *findBuiltin(const QString &name);

bool isReserved(const QString &name);
bool isIdentifier(const QString &name);
bool parseNumber(const QString &lexeme, double *out);
bool isIntegerLexeme(const QString &lexeme);
bool isIntegral(double v);
QString formatNumber(double v);

// The role of child `index` of `parent`; also valid for index == children.size() (append).
Role roleAt(const Node &parent, int index);
// Can another child be inserted at this index, and can the child there be removed without a hole?
bool canInsertAt(const Node &parent, int index);
bool canRemoveAt(const Node &parent, int index);

}
