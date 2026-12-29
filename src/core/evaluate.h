// Bounded evaluation of a compiled root at one tick (spec §5).
#pragma once
#include "core/validate.h"
#include <array>
#include <functional>
#include <optional>

namespace totems {

struct TickContext {
    quint64 seed = 0, tick = 0;
    double beat = 0, time = 0;
    int bpm = 120, tpb = 4;
};

struct PlayEvent {
    NodeId rootId, playId;
    InstrumentPtr instrument;
    std::vector<double> controls;   // one per instrument control, defaults filled in, clamped
    double control(const QString &key) const;
};

struct EditRequest {
    enum Kind { Rotate, Swap, Trade, Wake, Park } kind = Rotate;
    NodeId source;                  // proposing node
    NodeId a, b;                    // in any totem; for wake and park, the totem
    double k = 0;
    quint64 ahead = 1;              // ticks from now until it happens
};

// A value in the ground: it outlives the evaluation that made it, so other totems can read it.
struct Shared {
    Kind kind = Kind::Number;
    double num = 0;                 // or 1 for true
    std::vector<Shared> items;
    bool operator==(const Shared &) const = default;
};
// What one totem can tell of the others at this tick.
struct Others {
    const QHash<NodeId, quint64> *lastPlayed = nullptr;     // as of the tick before
    bool below = false;                                     // the totem it stands on plays at this tick
    std::function<const Shared *(const Program::Import &)> ground;   // null when the name has no value
};

struct RootOutput {
    bool ok = true;
    std::vector<PlayEvent> events;
    std::vector<EditRequest> edits;
    QList<Diagnostic> diagnostics;
    int visits = 0;
    QString watched;                // display form of the watched node's latest value
};

class Evaluator {
public:
    Evaluator();
    ~Evaluator();
    RootOutput run(const Program &, const Links &, const TickContext &, bool allowEdits, const NodeId &watch = {}, const Others &others = {});
    // The value of a name this program shares. Nothing when it cannot be worked out; the reason is in the diagnostics.
    std::optional<Shared> share(const Program &, const Links &, const NodeId &decl, const TickContext &, const Others &, RootOutput *, const NodeId &watch = {});
private:
    struct Impl;
    void begin(const Program &, const Links &, const TickContext &, bool allowEdits, const NodeId &watch, const Others &, RootOutput *);
    std::unique_ptr<Impl> d;
};

double randomUnit(quint64 seed, const NodeId &node, quint64 tick, quint32 invocation);
double randomBetween(double lo, double hi, double unit);
double euclidMod(double a, double m);

}
