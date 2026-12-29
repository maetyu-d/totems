// Validation and compilation of one root into an indexed immutable program.
#pragma once
#include "core/language.h"
#include "core/registry.h"
#include <memory>
#include <vector>

namespace totems {

struct PNode {
    Op op = Op::Number;
    double num = 0;          // literal value, boolean, or control index
    qint32 ref = -1;         // Local: declaration node. Play: instrument index
    quint32 first = 0;       // children live in Links::slots[first, first + count)
    quint16 count = 0;
};

// The mutable-by-copy part of a program: which node sits in which slot.
struct Links {
    std::vector<quint32> slots;
    std::vector<qint32> parentSlot;   // node -> slot index, -1 for the root
};

struct Program {
    NodeId rootId;
    std::vector<PNode> nodes;         // 0 is the root
    std::vector<NodeId> ids;
    std::vector<quint32> slotOwner;   // slot -> owning node; ownership of slots never changes
    std::vector<Role> slotRole;
    std::vector<InstrumentPtr> instruments;
    QHash<NodeId, quint32> targets;   // every node that an edit in this root names
    std::shared_ptr<const Links> initial;
    bool hasEdits = false;
};
using ProgramPtr = std::shared_ptr<const Program>;

struct RootCheck {
    bool ok = false;
    QList<Diagnostic> diagnostics;
    ProgramPtr program;
};

// Reference node -> declaration node, for lexically bound references everywhere in the document.
using BindingMap = QHash<NodeId, NodeId>;
BindingMap resolveBindings(const Document &);
void resolveBindings(const Document &, const NodeId &root, BindingMap *out);
// Declarations visible to an expression at this position, innermost first.
QList<NodeId> scopeAt(const Document &, const NodeId &node);

RootCheck compileRoot(const Document &, const NodeId &root, const Registry &);

// Cheap structural type of an expression, ignoring lexical references.
Kind shallowKind(const Document &, const NodeId &);
// Empty when the subtree may occupy a slot with this role.
QString roleMismatch(const Document &, const NodeId &node, Role role);

}
