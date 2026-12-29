// The performer's side of the program: draft, history, transactions and the mirror of what is playing (spec §3, §6.1).
#pragma once
#include "core/edit.h"
#include "core/project.h"
#include "runtime/engine.h"
#include <QObject>

class QThreadPool;

namespace totems {

struct Command {
    QString label;
    std::function<EditError(Document &)> run;   // must be repeatable: any new IDs are made beforehand
    QString mergeKey = {};                      // same key as the previous command: one undo step
    bool allowRebind = false;
};

class Session : public QObject {
    Q_OBJECT
public:
    explicit Session(Registry reg = Registry::builtin(), QObject *parent = nullptr);
    ~Session() override;

    std::function<void(EngineMessage)> send;          // to the engine
    void setAsync(bool on);                     // validate on a worker thread

    const Document &draft() const { return draft_; }
    const Document &playing() const { return playing_; }
    const Registry &registry() const { return registry_; }
    void setRegistry(const Registry &);

    // Empty on success. If a reference would bind to a different value, fails and rebind() lists the references.
    EditError apply(const Command &);
    const QList<NodeId> &rebind() const { return rebind_; }
    void breakMerge() { if (!history_.isEmpty()) history_.last().mergeKey.clear(); }

    void undo();
    void redo();
    bool canUndo() const { return !history_.isEmpty(); }
    bool canRedo() const { return !future_.isEmpty(); }
    QString undoLabel() const { return history_.isEmpty() ? QString() : history_.last().label; }

    void place(const QHash<NodeId, QPointF> &);  // where poles stand once their sizes are known; not an edit
    void setPickup(const QSet<NodeId> &roots);  // protect roots under a gesture
    void setFrozen(bool);
    bool frozen() const { return frozen_; }
    void setAllowEdits(bool);
    void setBpm(int);
    void setTpb(int);

    bool dirty(const NodeId &root) const;       // draft and playing versions differ
    bool held(const NodeId &root) const;        // playing an earlier version because the draft is incomplete
    bool anyHeld() const;
    void restorePlaying(const NodeId &root = {}); // null restores everything held
    bool settled() const { return !inFlight_ && !validating_ && !validateAgain_ && !publishable(); }

    QList<Diagnostic> diagnostics(const NodeId &root) const { return checks_.value(root).diagnostics; }
    BindingMap bindings() const { return bindings_; }

    // Replace everything. Roots that cannot run are parked and named in the result.
    QStringList load(const Project &);
    Project project(const ViewState &) const;
    bool hasRecovery() const { return recovery_.has_value(); }
    void restoreRecovery();
    void discardRecovery() { recovery_.reset(); }

    void handle(const Report &);                // engine acknowledgements and automatic edits

    static QSet<NodeId> changedRoots(const Document &a, const Document &b);
    static void applyDelta(Document &, const Delta &);

Q_SIGNALS:
    void changed();                             // draft, badges or diagnostics
    void notice(const QString &text);
    void settledChanged();

private:
    struct Entry { quint64 id; QString label, mergeKey; Document before; bool evolution = false; };
    struct Item { quint64 serial; quint64 entry; Command command; };
    struct Group { QSet<NodeId> roots; QList<Item> items; };
    struct InFlight { quint64 patch; Document doc; QList<Group> groups; };
    struct Checked { quint64 revision; QHash<NodeId, RootCheck> checks; };

    void commit(const Document &next, const Item &item);
    void requestValidation();
    void accept(const Checked &);
    bool ready(const Group &) const;
    bool publishable() const;
    void submit();
    void rebase(Group &);
    void updateLocks();
    void addGroup(Group);
    void pushHistory(Entry);
    void remember();
    bool inFlightHas(const NodeId &root) const;
    void tie(const NodeId &a, const NodeId &b);  // these two now change together
    static QSet<NodeId> reread(const Document &a, const Document &b);  // runs whose shared names mean something else

    Registry registry_;
    Document draft_, playing_;
    std::optional<Document> recovery_;
    QList<Entry> history_, future_;
    QList<Group> groups_;
    std::optional<InFlight> inFlight_;
    QHash<NodeId, RootCheck> checks_;
    QSet<NodeId> unchecked_, pickup_, sentLocks_;
    QSet<NodeId> feeding_;                      // runs the engine has that share names, armed or not
    QHash<NodeId, quint64> revisions_;
    BindingMap bindings_;                       // last known binding of every reference, kept while parked
    QList<NodeId> rebind_;
    quint64 draftRevision_ = 0, serial_ = 0, seq_ = 0;
    bool frozen_ = true, validating_ = false, validateAgain_ = false, orderDirty_ = false;
    QThreadPool *pool_ = nullptr;
};

}
