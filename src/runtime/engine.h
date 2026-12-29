// The playing forest and its tick semantics (spec §6, §7). Single-threaded; the scheduler or a test owns it.
#pragma once
#include "core/evaluate.h"
#include "runtime/clock.h"
#include <variant>

namespace totems {

struct Patch {
    struct Change {
        NodeId root;
        ProgramPtr program;       // null for removed or incomplete parked roots
        bool armed = false, removed = false;
        quint64 expected = 0;     // revision this change was derived from; 0 when new
    };
    quint64 id = 0, seq = 0;
    std::vector<Change> changes;
    std::vector<NodeId> order;    // evaluation order of every run: whatever stands on another comes after it
    QHash<NodeId, NodeId> on;     // which run stands on which
};
struct Mute { NodeId root; quint64 seq = 0; };
struct Locks { QSet<NodeId> roots; };
struct Freeze { bool on = true; };
struct AllowEdits { bool on = false; };
struct Tempo { int bpm = 120; };
struct Subdivision { int tpb = 4; };
struct Watch { NodeId node; };
struct Reset { quint64 seed = 0; int bpm = 120, tpb = 4; bool allowEdits = false, frozen = true; };
using EngineMessage = std::variant<Patch, Mute, Locks, Freeze, AllowEdits, Tempo, Subdivision, Watch, Reset>;

struct Ack { quint64 patch = 0; bool ok = false; QHash<NodeId, quint64> revisions; };
struct Delta {
    EditRequest::Kind kind = EditRequest::Rotate;
    NodeId root, a, b;            // the run holding a, and the pieces
    qint64 k = 0;
    quint64 revision = 0;
    NodeId source;                // the piece that asked
    NodeId otherRoot;             // the run holding b, when it is a different one
    quint64 otherRevision = 0;
    bool ahead = false;           // called before it happened
};

struct Coming {                   // a handover that has been called and is on its way
    NodeId source, a, b;
    quint64 since = 0, due = 0;
    bool operator==(const Coming &) const = default;
};

struct Report {
    enum Kind { Settled, Tick } kind = Settled;  // Settled: applied while stopped
    quint64 tick = 0, revision = 0;
    double onset = 0;
    int bpm = 120;
    std::vector<Ack> acks;
    std::vector<Delta> deltas;
    std::vector<NodeId> stirred;                 // runs with a shared name that changed at this tick
    std::vector<Coming> coming;                  // every handover on its way after this tick
    std::vector<PlayEvent> events;
    std::vector<bool> admitted;
    QList<Diagnostic> diagnostics;
    int visits = 0;                              // busiest root this tick
    QString watched;
    bool late = false;
    quint64 omitted = 0;                         // ticks skipped, including this one when late
    qint64 onsetNs = 0;                          // steady clock; filled by the scheduler
};

class Engine {
public:
    void post(EngineMessage m) { queue_.push_back(std::move(m)); }
    // Apply queued messages with no tick and no evaluation.
    std::optional<Report> settle();
    void start();
    void stop();
    bool running() const { return running_; }
    Report seal(bool late = false);
    void skip(quint64 ticks) { clock_.advance(ticks); }
    void dropProposals();                        // of the tick just sealed
    std::vector<Coming> coming() const;
    const TickClock &clock() const { return clock_; }
    quint64 revision() const { return revision_; }
    bool frozen() const { return frozen_; }

private:
    struct Slot {
        NodeId id;
        ProgramPtr program;
        std::shared_ptr<const Links> links;
        bool armed = false;
        quint64 revision = 0;
    };
    struct Proposal { NodeId root; EditRequest edit; quint64 since = 0, due = 0; };
    struct Memo { enum State { Working, Done } state = Working; std::shared_ptr<const Shared> value; };
    struct Found { NodeId root; quint32 node = 0; };

    std::optional<Found> find(const NodeId &) const;
    const Shared *ground(const Program::Import &, const TickContext &, Report &, size_t depth);

    void applyMessages(Report &, bool boundary);
    void applyPatch(const Patch &, Report &);
    void applyProposals(Report &);
    void evaluate(Report &);

    std::vector<EngineMessage> queue_;
    QHash<NodeId, Slot> slots_;
    std::vector<NodeId> order_;
    QHash<NodeId, quint64> mutes_;
    QSet<NodeId> locks_, patched_;
    std::vector<Proposal> proposals_;
    TickClock clock_;
    Evaluator evaluator_;
    std::vector<std::unique_ptr<Evaluator>> deeper_;     // one for each shared name being worked out for another
    QHash<NodeId, Memo> ground_;                         // shared names already worked out this tick
    QHash<NodeId, std::shared_ptr<const Shared>> before_;    // and when they were last asked for
    QHash<NodeId, quint64> lastPlayed_;                  // up to the tick before
    QHash<NodeId, NodeId> on_;
    quint64 revision_ = 0, seed_ = 0;
    bool running_ = false, frozen_ = true, allowEdits_ = false;
    int bpm_ = 120, tpb_ = 4;
    NodeId watch_;
};

}
