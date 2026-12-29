#include "core/edit.h"
#include <algorithm>

namespace totems {
namespace {

QString limitError(const Document &d, const NodeId &changedRoot) {
    if (d.nodes.size() > limits::nodes) return QStringLiteral("The project is full (%1 nodes)").arg(limits::nodes);
    if (!changedRoot.isNull() && d.treeDepth(changedRoot) > limits::depth) return QStringLiteral("That would nest deeper than %1 levels").arg(limits::depth);
    return {};
}

Node holeFor(const Node &parent, int index) { return Node{Tag::Hole, roleName(roleAt(parent, index)), {}}; }

// Unlinks a subtree from its parent or the root list, leaving a hole where one is required. Nodes stay in the map.
void detach(Document &d, const NodeId &id) {
    const NodeId p = d.parent(id);
    if (p.isNull()) {
        const int r = d.rootIndex(id);
        if (r < 0) return;
        const NodeId under = d.roots.takeAt(r).on;
        for (Root &o : d.roots) if (o.on == id) o.on = under;   // what stood on it settles onto what it stood on
        return;
    }
    Node &pn = d.nodes[p];
    const int i = int(pn.children.indexOf(id));
    if (canRemoveAt(pn, i)) {
        pn.children.removeAt(i);
    } else {
        const NodeId h = QUuid::createUuid();
        d.nodes.insert(h, holeFor(pn, i));
        d.nodes[p].children[i] = h;
        d.parents.insert(h, p);
    }
    d.parents.remove(id);
}

void parkRoot(Document &d, const NodeId &id, QPointF pos) {
    d.parents.remove(id);
    d.roots << Root{id, pos.x(), pos.y(), false};
}

NodeId sameControl(const Document &d, const NodeId &play, const QString &key, const NodeId &except) {
    for (const NodeId &c : d.at(play).children)
        if (c != except && d.at(c).tag == Tag::Control && d.at(c).value == key) return c;
    return {};
}

EditError slotCheck(const Document &all, const Registry &reg, const Node &item, const NodeId &itemId, const NodeId &parent, int index) {
    const Node &p = all.at(parent);
    const Role role = roleAt(p, index);
    const QString why = roleMismatch(all, itemId, role);
    if (!why.isEmpty()) return why;
    if (role == Role::Control) {
        const Node &inst = all.at(p.children.value(0));
        const InstrumentPtr def = inst.tag == Tag::Instrument ? reg.find(inst.value) : nullptr;
        if (def && def->controlIndex(item.value) < 0) return QStringLiteral("%1 has no control named :%2").arg(def->key, item.value);
    }
    return {};
}

// Attach nodes already present in the map but owned by nobody.
void attach(Document &d, const NodeId &id, const Place &pl) {
    if (pl.kind == Place::Canvas) { parkRoot(d, id, pl.pos); return; }
    if (pl.kind == Place::Replace) {
        const NodeId p = d.parent(pl.target);
        const int i = d.indexInParent(pl.target);
        d.nodes[p].children[i] = id;
        d.parents.insert(id, p);
        d.parents.remove(pl.target);
        if (d.at(pl.target).tag == Tag::Hole) d.nodes.remove(pl.target);
        else parkRoot(d, pl.target, pl.displaced);
        return;
    }
    if (d.at(id).tag == Tag::Control) {
        const NodeId dup = sameControl(d, pl.parent, d.at(id).value, id);
        if (!dup.isNull()) { attach(d, id, Place::over(dup, pl.displaced)); return; }
    }
    Node &pn = d.nodes[pl.parent];
    const qsizetype i = pl.before.isNull() ? pn.children.size() : pn.children.indexOf(pl.before);
    pn.children.insert(i < 0 ? pn.children.size() : i, id);
    d.parents.insert(id, pl.parent);
}

}

EditError canPlace(const Document &d, const Registry &reg, const Subtree &t, const Place &pl, const NodeId &moving) {
    if (pl.kind == Place::Canvas) return {};
    Document probe = d;   // shallow; only the lookup of the carried tree needs it
    if (moving.isNull()) probe.insertNodes(t);
    const Node &item = probe.at(t.root);
    NodeId parent;
    int index;
    if (pl.kind == Place::Replace) {
        if (!d.has(pl.target)) return QStringLiteral("The destination no longer exists");
        if (!moving.isNull() && d.isAncestorOrSelf(moving, pl.target)) return QStringLiteral("An expression cannot go inside itself");
        parent = d.parent(pl.target);
        if (parent.isNull()) return QStringLiteral("Drop beside this piece, or into one of its slots");
        index = d.indexInParent(pl.target);
        if (d.at(pl.target).tag == Tag::Bindings || d.at(pl.target).tag == Tag::Params) return QStringLiteral("This part cannot be replaced");
        if (d.at(parent).tag == Tag::Binding && index == 0) return QStringLiteral("Rename this instead of replacing it");
        if (item.tag == Tag::Control) {
            const NodeId dup = sameControl(d, parent, item.value, moving);
            if (!dup.isNull() && dup != pl.target) return QStringLiteral(":%1 is already set on this play").arg(item.value);
        }
    } else {
        if (!d.has(pl.parent)) return QStringLiteral("The destination no longer exists");
        if (!moving.isNull() && d.isAncestorOrSelf(moving, pl.parent)) return QStringLiteral("An expression cannot go inside itself");
        parent = pl.parent;
        const Node &pn = d.at(parent);
        index = pl.before.isNull() ? int(pn.children.size()) : int(pn.children.indexOf(pl.before));
        if (index < 0) return QStringLiteral("The destination no longer exists");
        if (!canInsertAt(pn, index)) return QStringLiteral("There is no room for another piece here");
        if (pn.tag == Tag::Form && pn.value == u"list" && pn.children.size() >= limits::listItems && d.parent(moving) != parent)
            return QStringLiteral("A list can hold at most %1 items").arg(limits::listItems);
        if (item.tag == Tag::Binding || item.tag == Tag::Declaration) {
            const QString name = item.tag == Tag::Declaration ? item.value : probe.at(item.children.value(0)).value;
            for (const NodeId &c : pn.children) {
                if (c == moving) continue;
                const Node &o = d.at(c);
                if ((o.tag == Tag::Declaration ? o.value : d.at(o.children.value(0)).value) == name)
                    return QStringLiteral("'%1' is already defined here").arg(name);
            }
        }
    }
    return slotCheck(probe, reg, item, t.root, parent, index);
}

EditError moveNode(Document &doc, const Registry &reg, const NodeId &src, const Place &pl) {
    if (!doc.has(src)) return QStringLiteral("That piece no longer exists");
    const Tag tag = doc.at(src).tag;
    const NodeId oldParent = doc.parent(src);
    if (tag == Tag::Bindings || tag == Tag::Params || tag == Tag::Hole) return QStringLiteral("This part cannot be moved on its own");
    if (tag == Tag::Declaration && doc.at(oldParent).tag == Tag::Binding) return QStringLiteral("Move the whole binding instead");
    if (pl.kind == Place::Canvas && oldParent.isNull()) return setRootPosition(doc, src, pl.pos);
    if ((pl.kind == Place::Replace && pl.target == src) || (pl.kind == Place::Insert && pl.before == src)) return {};
    const Subtree t = doc.extract(src);
    if (const EditError e = canPlace(doc, reg, t, pl, src); !e.isEmpty()) return e;
    Document d = doc;
    if (pl.kind == Place::Insert && pl.parent == oldParent) {   // reorder in place; never opens a hole
        QList<NodeId> &kids = d.nodes[oldParent].children;
        kids.removeOne(src);
        const qsizetype i = pl.before.isNull() ? kids.size() : kids.indexOf(pl.before);
        kids.insert(i < 0 ? kids.size() : i, src);
        doc = d;
        return {};
    }
    detach(d, src);
    attach(d, src, pl);
    if (const EditError e = limitError(d, d.rootOf(src)); !e.isEmpty()) return e;
    doc = d;
    return {};
}

EditError insertTree(Document &doc, const Registry &reg, const Subtree &t, const Place &pl) {
    if (const EditError e = canPlace(doc, reg, t, pl); !e.isEmpty()) return e;
    Document d = doc;
    d.insertNodes(t);
    attach(d, t.root, pl);
    if (const EditError e = limitError(d, d.rootOf(t.root)); !e.isEmpty()) return e;
    doc = d;
    return {};
}

EditError deleteNode(Document &doc, const NodeId &id) {
    if (!doc.has(id)) return QStringLiteral("That piece no longer exists");
    const Node n = doc.at(id);
    const NodeId p = doc.parent(id);
    if (n.tag == Tag::Bindings || n.tag == Tag::Params) return QStringLiteral("This part cannot be deleted on its own");
    if (n.tag == Tag::Declaration && doc.at(p).tag == Tag::Binding) return deleteNode(doc, p);
    if (n.tag == Tag::Hole) {
        if (!canRemoveAt(doc.at(p), doc.indexInParent(id))) return QStringLiteral("This slot is required");
    }
    detach(doc, id);
    doc.eraseTree(id);
    return {};
}

std::optional<Place> firstSlot(const Document &d, const Registry &reg, const Subtree &t, const NodeId &form, const NodeId &moving) {
    const Node &f = d.at(form);
    for (const NodeId &c : f.children)
        if (d.at(c).tag == Tag::Hole && canPlace(d, reg, t, Place::over(c), moving).isEmpty()) return Place::over(c);
    if (canPlace(d, reg, t, Place::into(form), moving).isEmpty()) return Place::into(form);
    for (const NodeId &c : f.children) {   // a control row or a group of names inside this form
        const Tag tag = d.at(c).tag;
        if (tag == Tag::Control || tag == Tag::Binding || tag == Tag::Bindings || tag == Tag::Params)
            if (auto p = firstSlot(d, reg, t, c, moving)) return p;
    }
    return {};
}

EditError wrapNode(Document &doc, const Registry &reg, const NodeId &node, const Subtree &wrapper) {
    if (!doc.has(node)) return QStringLiteral("That piece no longer exists");
    Document d = doc;
    d.insertNodes(wrapper);
    const NodeId p = d.parent(node);
    const Root old = p.isNull() ? *doc.root(node) : Root{};
    if (!p.isNull())
        if (const EditError e = slotCheck(d, reg, d.at(wrapper.root), wrapper.root, p, d.indexInParent(node)); !e.isEmpty()) return e;
    const Subtree t = d.extract(node);
    const auto slot = firstSlot(d, reg, t, wrapper.root);
    if (!slot) return QStringLiteral("%1 has no slot for this").arg(d.at(wrapper.root).value);
    if (p.isNull()) {
        const int i = d.rootIndex(node);
        d.roots[i] = Root{wrapper.root, old.x, old.y, false};
    } else {
        d.nodes[p].children[d.indexInParent(node)] = wrapper.root;
        d.parents.insert(wrapper.root, p);
        d.parents.remove(node);
    }
    attach(d, node, *slot);
    if (const EditError e = limitError(d, d.rootOf(node)); !e.isEmpty()) return e;
    doc = d;
    return {};
}

EditError setAtom(Document &doc, const NodeId &id, const QString &raw) {
    const QString text = raw.trimmed();
    if (!doc.has(id)) return QStringLiteral("That piece no longer exists");
    const Node old = doc.at(id);
    if (old.tag == Tag::Declaration) return renameDeclaration(doc, id, text);
    if (old.tag != Tag::Number && old.tag != Tag::Boolean && old.tag != Tag::Reference && old.tag != Tag::Hole)
        return QStringLiteral("This cannot be typed over");
    Node n;
    if (parseNumber(text, nullptr)) n = {Tag::Number, text, {}};
    else if (text == u"true" || text == u"false") n = {Tag::Boolean, text, {}};
    else if (findBuiltin(text) || (isIdentifier(text) && !isReserved(text))) n = {Tag::Reference, text, {}};
    else return text.isEmpty() ? QStringLiteral("Type a number or a name") : QStringLiteral("'%1' is not a number or a name").arg(text);
    if (n.tag == Tag::Reference && !findBuiltin(text)) {
        bool found = false;
        for (const NodeId &d : scopeAt(doc, id)) found |= doc.at(d).value == text;
        if (!found) return QStringLiteral("Nothing here is named '%1'").arg(text);
    }
    Document d = doc;
    d.nodes[id] = n;
    const NodeId p = doc.parent(id);
    if (!p.isNull())
        if (const QString why = roleMismatch(d, id, roleAt(d.at(p), d.indexInParent(id))); !why.isEmpty()) return why;
    doc = d;
    return {};
}

EditError renameDeclaration(Document &doc, const NodeId &decl, const QString &name) {
    if (doc.at(decl).tag != Tag::Declaration) return QStringLiteral("Only a named value can be renamed");
    if (!isIdentifier(name)) return QStringLiteral("Names start with a letter and use letters, digits, - and _");
    if (isReserved(name)) return QStringLiteral("'%1' is a reserved name").arg(name);
    const NodeId p = doc.parent(decl);
    const NodeId group = doc.at(p).tag == Tag::Binding ? doc.parent(p) : p;
    for (const NodeId &c : doc.at(group).children) {
        const NodeId other = doc.at(c).tag == Tag::Declaration ? c : doc.at(c).children.value(0);
        if (other != decl && doc.at(other).value == name) return QStringLiteral("'%1' is already defined here").arg(name);
    }
    const BindingMap before = resolveBindings(doc);
    Document d = doc;
    d.nodes[decl].value = name;
    for (auto it = before.cbegin(); it != before.cend(); ++it)
        if (it.value() == decl) d.nodes[it.key()].value = name;
    // Renaming must neither lose, steal nor adopt a reference.
    if (resolveBindings(d) != before) return QStringLiteral("'%1' would clash with another use of that name").arg(name);
    doc = d;
    return {};
}

EditError setInstrument(Document &doc, const Registry &reg, const NodeId &id, const QString &key, QPointF parkAt) {
    const InstrumentPtr def = reg.find(key);
    if (!def) return QStringLiteral("The instrument '%1' is not installed").arg(key);
    const NodeId play = doc.parent(id);
    if (doc.at(id).tag != Tag::Instrument && doc.at(id).tag != Tag::Hole) return QStringLiteral("This is not an instrument");
    doc.nodes[id] = Node{Tag::Instrument, key, {}};
    if (doc.at(play).tag != Tag::Form) return {};
    const QList<NodeId> kids = doc.at(play).children;
    for (const NodeId &c : kids)
        if (doc.at(c).tag == Tag::Control && def->controlIndex(doc.at(c).value) < 0) {
            detach(doc, c);
            parkRoot(doc, c, parkAt);
            parkAt.ry() += 72;
        }
    return {};
}

EditError setArmed(Document &doc, const Registry &reg, const NodeId &root, bool armed) {
    const int i = doc.rootIndex(root);
    if (i < 0) return QStringLiteral("Only a whole piece can be armed");
    if (armed && !doc.roots[i].armed) {
        const RootCheck c = compileRoot(doc, root, reg);
        for (const Diagnostic &d : c.diagnostics)
            if (d.error) return QStringLiteral("Cannot arm yet: ") + d.message;
        int n = 0;
        for (const Root &r : std::as_const(doc.roots)) n += r.armed;
        if (n >= limits::armedRoots) return QStringLiteral("At most %1 runs can be armed").arg(limits::armedRoots);
    }
    doc.roots[i].armed = armed;
    return {};
}

EditError setRootPosition(Document &doc, const NodeId &root, QPointF p) {
    const int i = doc.rootIndex(root);
    if (i < 0) return QStringLiteral("That piece no longer exists");
    doc.roots[i].on = {};                       // taken off its pole; whatever stands on it comes along
    doc.roots[i].x = p.x();
    doc.roots[i].y = p.y();
    return {};
}

EditError shiftRoot(Document &doc, const NodeId &root, int delta) {
    const int i = doc.rootIndex(root), j = i + delta;
    if (i < 0) return QStringLiteral("Only whole pieces have an order");
    if (j < 0 || j >= doc.roots.size()) return delta < 0 ? QStringLiteral("Already first") : QStringLiteral("Already last");
    doc.roots.move(i, j);
    return {};
}

NodeId riderOf(const Document &d, const NodeId &root) {
    for (const Root &r : d.roots) if (!root.isNull() && r.on == root) return r.id;
    return {};
}

QList<NodeId> poleFrom(const Document &d, const NodeId &root) {
    QList<NodeId> out;
    for (NodeId id = root; !id.isNull() && !out.contains(id); id = riderOf(d, id)) out << id;
    return out;
}

void tidyPoles(Document &d) {
    const auto isRun = [&](const NodeId &id) { return d.rootIndex(id) >= 0 && d.at(id).tag == Tag::Form && d.at(id).value == u"run"; };
    QSet<NodeId> taken;
    for (Root &r : d.roots) {
        if (r.on.isNull()) continue;
        bool ok = isRun(r.id) && isRun(r.on) && !taken.contains(r.on);
        NodeId at = r.on;
        for (qsizetype i = 0; ok && !at.isNull(); ++i) {
            if (at == r.id || i > d.roots.size()) ok = false;
            else at = d.root(at) ? d.root(at)->on : NodeId();
        }
        if (ok) taken.insert(r.on);
        else r.on = {};
    }
}

EditError stackRoot(Document &doc, const NodeId &upper, const NodeId &lower) {
    const auto isRun = [&](const NodeId &id) { return doc.rootIndex(id) >= 0 && doc.at(id).tag == Tag::Form && doc.at(id).value == u"run"; };
    if (!isRun(upper) || !isRun(lower)) return QStringLiteral("Only whole runs can stand on each other");
    const QList<NodeId> above = poleFrom(doc, upper), pole = poleFrom(doc, lower);
    if (above.contains(lower)) return QStringLiteral("That one already stands on this");
    if (pole.contains(upper)) return QStringLiteral("It already stands there");
    doc.roots[doc.rootIndex(upper)].on = pole.last();
    return {};
}

QList<NodeId> reboundReferences(const BindingMap &before, const Document &after) {
    const BindingMap now = resolveBindings(after);
    QList<NodeId> out;
    for (auto it = before.cbegin(); it != before.cend(); ++it) {
        const auto n = now.constFind(it.key());
        if (n != now.cend() && *n != it.value()) out << it.key();
    }
    return out;
}

QString uniqueName(const Document &d, const NodeId &near, const QString &stem) {
    QSet<QString> used;
    for (const NodeId &n : scopeAt(d, near)) used.insert(d.at(n).value);
    d.walk(near, [&](const NodeId &, const Node &n) { if (n.tag == Tag::Declaration) used.insert(n.value); });
    if (!used.contains(stem)) return stem;
    for (int i = 2;; ++i)
        if (const QString s = stem + QString::number(i); !used.contains(s)) return s;
}

}
