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
    qint32 ref = -1;         // Local: declaration node. Play: instrument index. Ground: import index. Target: index into aims, -1 when missing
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
    struct Import { NodeId root, decl; QString name; };
    std::vector<Import> imports;      // names used here that another totem, or this one, shares
    std::vector<NodeId> aims;         // what the targets here point at, in any totem
    QHash<NodeId, quint32> shares;    // declaration -> binding node, for the names this one shares
    QHash<NodeId, quint32> targets;   // every list and number, which an edit anywhere may name
    std::shared_ptr<const Links> initial;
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
// Names shared between totems. One standing on another shares only with those above it; any other shares with everyone.
struct SharedName { NodeId root, decl; QString name; };
QList<SharedName> sharedNames(const Document &);
QHash<QString, SharedName> namesReaching(const Document &, const QList<SharedName> &, const NodeId &root);

// Declarations visible to an expression at this position, innermost first.
QList<NodeId> scopeAt(const Document &, const NodeId &node);

RootCheck compileRoot(const Document &, const NodeId &root, const Registry &);

// Cheap structural type of an expression, ignoring lexical references.
Kind shallowKind(const Document &, const NodeId &);
// Empty when the subtree may occupy a slot with this role.
QString roleMismatch(const Document &, const NodeId &node, Role role);

}
