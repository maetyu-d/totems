// The program: an ordered forest of nodes with persistent identity (spec §4).
#pragma once
#include <QHash>
#include <QList>
#include <QPointF>
#include <QSet>
#include <QString>
#include <QUuid>
#include <functional>

namespace totems {

using NodeId = QUuid;

enum class Tag : quint8 {
    Form, Bindings, Params, Binding, Control, Declaration,
    Reference, Instrument, Number, Boolean, Target, Hole
};
QString tagName(Tag);
bool tagFromName(const QString &, Tag *);

struct Node {
    Tag tag = Tag::Hole;
    QString value;
    QList<NodeId> children;
    bool operator==(const Node &) const = default;
};
using NodeMap = QHash<NodeId, Node>;

struct Root {
    NodeId id;
    double x = 0, y = 0;
    bool armed = false;
    NodeId on = {};                 // the totem this one stands on; null on the ground
    bool operator==(const Root &) const = default;
};

namespace limits {
inline constexpr int nodes = 16384, depth = 64, armedRoots = 128, listItems = 256;
inline constexpr int visits = 4096, frames = 32, rootEvents = 32, rootEdits = 8;
inline constexpr int tickEvents = 128, tickEdits = 32, arenaBytes = 256 * 1024;
inline constexpr int voices = 64;
inline constexpr int sharedDepth = 16, wear = 8, ahead = 1024;     // names worked out from other shared names
inline constexpr double maxInteger = 9007199254740991.0;
}

// A detached tree. Used for lifting, copying and inserting.
struct Subtree {
    NodeId root;
    NodeMap nodes;
};

// Copying is cheap: payloads and child lists are implicitly shared.
struct Document {
    NodeId projectId = QUuid::createUuid();
    quint64 seed = 0;
    int bpm = 120, tpb = 4;
    bool allowEdits = false;
    QList<Root> roots;
    NodeMap nodes;
    QHash<NodeId, NodeId> parents;  // derived; roots are absent

    const Node &at(const NodeId &id) const;
    bool has(const NodeId &id) const { return nodes.contains(id); }
    NodeId parent(const NodeId &id) const { return parents.value(id); }
    NodeId rootOf(NodeId id) const;
    int rootIndex(const NodeId &id) const;
    const Root *root(const NodeId &id) const;
    bool isAncestorOrSelf(const NodeId &ancestor, NodeId id) const;
    int indexInParent(const NodeId &id) const;
    int depthOf(NodeId id) const;
    int treeDepth(const NodeId &id) const;

    void walk(const NodeId &id, const std::function<void(const NodeId &, const Node &)> &) const;
    Subtree extract(const NodeId &id) const;
    void insertNodes(const Subtree &);
    void eraseTree(const NodeId &id);
    void rebuildParents();
    bool sameTree(const Document &other, const NodeId &id) const;
};

// Fresh identities; edit targets that point inside the copy follow it.
Subtree cloneFresh(const Subtree &);

struct ViewState {
    double zoom = 1, panX = 0, panY = 0;
    QList<NodeId> zOrder;
    QSet<NodeId> collapsed;
    QHash<NodeId, QString> origin;   // pieces made in a totem of another material, and which
    QHash<NodeId, int> wear;         // how often a piece has been worked on
};

struct Diagnostic {
    NodeId node;
    QString message;
    bool error = true;
    bool operator==(const Diagnostic &) const = default;
};

}
