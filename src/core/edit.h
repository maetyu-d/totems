// Structural edits. Pure functions over a document, addressed by UUID so they can be replayed on newer data.
#pragma once
#include "core/validate.h"
#include <optional>

namespace totems {

struct Place {
    enum Kind { Insert, Replace, Canvas } kind = Canvas;
    NodeId parent;       // Insert: the form or group receiving the child
    NodeId before;       // Insert: sibling to precede; null appends
    NodeId target;       // Replace
    QPointF pos;         // Canvas
    QPointF displaced;   // where a replaced expression is parked

    static Place into(const NodeId &parent, const NodeId &before = {}) { Place p; p.kind = Insert; p.parent = parent; p.before = before; return p; }
    static Place over(const NodeId &target, QPointF displaced = {}) { Place p; p.kind = Replace; p.target = target; p.displaced = displaced; return p; }
    static Place canvas(QPointF pos) { Place p; p.pos = pos; return p; }
};

// Every function returns an empty string on success, or a plain-language reason and leaves the document untouched.
using EditError = QString;

EditError canPlace(const Document &, const Registry &, const Subtree &, const Place &, const NodeId &moving = {});
EditError moveNode(Document &, const Registry &, const NodeId &source, const Place &);
EditError insertTree(Document &, const Registry &, const Subtree &, const Place &);
EditError deleteNode(Document &, const NodeId &);
// Put `node` into the first compatible slot of `wrapper`, which takes its place.
EditError wrapNode(Document &, const Registry &, const NodeId &node, const Subtree &wrapper);
// The first compatible slot of a form for this expression: a hole, else the variadic region.
std::optional<Place> firstSlot(const Document &, const Registry &, const Subtree &, const NodeId &form, const NodeId &moving = {});

EditError setAtom(Document &, const NodeId &, const QString &text);
EditError renameDeclaration(Document &, const NodeId &declaration, const QString &name);
EditError setInstrument(Document &, const Registry &, const NodeId &instrument, const QString &key, QPointF parkAt);
EditError setArmed(Document &, const Registry &, const NodeId &root, bool armed);
EditError setRootPosition(Document &, const NodeId &root, QPointF);
EditError shiftRoot(Document &, const NodeId &root, int delta);
// Poles: a run may stand on another. It goes on top of whatever pole `lower` is in, with everything standing on it.
EditError stackRoot(Document &, const NodeId &upper, const NodeId &lower);
NodeId riderOf(const Document &, const NodeId &root);      // what stands directly on this one
QList<NodeId> poleFrom(const Document &, const NodeId &root);   // this one and everything above it, upwards
void tidyPoles(Document &);                                // drop links that lead nowhere, round in circles, or to a taken place

// References whose existing binding would become a different one. Unbound references are not included.
QList<NodeId> reboundReferences(const BindingMap &before, const Document &after);
QString uniqueName(const Document &, const NodeId &near, const QString &stem);

}
