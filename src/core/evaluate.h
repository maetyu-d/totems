// Bounded evaluation of a compiled root at one tick (spec §5).
#pragma once
#include "core/validate.h"
#include <array>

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
    bool swap = false;
    quint32 source = 0;             // proposing node
    quint32 a = 0, b = 0;           // program node indices
    double k = 0;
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
    RootOutput run(const Program &, const Links &, const TickContext &, bool allowEdits, const NodeId &watch = {});
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

double randomUnit(quint64 seed, const NodeId &node, quint64 tick, quint32 invocation);
double randomBetween(double lo, double hi, double unit);
double euclidMod(double a, double m);

}
