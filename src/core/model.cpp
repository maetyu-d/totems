#include "core/model.h"

namespace totems {

static const char *const kTags[] = {"form", "bindings", "params", "binding", "control", "declaration",
                                    "reference", "instrument", "number", "boolean", "target", "hole"};

QString tagName(Tag t) { return QString::fromLatin1(kTags[int(t)]); }

bool tagFromName(const QString &s, Tag *out) {
    for (int i = 0; i < int(std::size(kTags)); ++i)
        if (s == QLatin1String(kTags[i])) { *out = Tag(i); return true; }
    return false;
}

const Node &Document::at(const NodeId &id) const {
    static const Node missing;
    auto it = nodes.constFind(id);
    return it == nodes.cend() ? missing : *it;
}

NodeId Document::rootOf(NodeId id) const {
    if (!has(id)) return {};
    for (int i = 0; i <= nodes.size(); ++i) {
        const NodeId p = parent(id);
        if (p.isNull()) return id;
        id = p;
    }
    return {};
}

int Document::rootIndex(const NodeId &id) const {
    for (int i = 0; i < roots.size(); ++i)
        if (roots[i].id == id) return i;
    return -1;
}

const Root *Document::root(const NodeId &id) const {
    const int i = rootIndex(id);
    return i < 0 ? nullptr : &roots[i];
}

bool Document::isAncestorOrSelf(const NodeId &ancestor, NodeId id) const {
    while (!id.isNull()) {
        if (id == ancestor) return true;
        id = parent(id);
    }
    return false;
}

int Document::indexInParent(const NodeId &id) const {
    const NodeId p = parent(id);
    return p.isNull() ? -1 : int(at(p).children.indexOf(id));
}

int Document::depthOf(NodeId id) const {
    int d = 0;
    while (!(id = parent(id)).isNull()) ++d;
    return d;
}

int Document::treeDepth(const NodeId &id) const {
    int best = 0;
    for (const NodeId &c : at(id).children) best = std::max(best, treeDepth(c));
    return best + 1;
}

void Document::walk(const NodeId &id, const std::function<void(const NodeId &, const Node &)> &fn) const {
    auto it = nodes.constFind(id);
    if (it == nodes.cend()) return;
    fn(id, *it);
    for (const NodeId &c : it->children) walk(c, fn);
}

Subtree Document::extract(const NodeId &id) const {
    Subtree s{id, {}};
    walk(id, [&](const NodeId &n, const Node &node) { s.nodes.insert(n, node); });
    return s;
}

void Document::insertNodes(const Subtree &s) {
    for (auto it = s.nodes.cbegin(); it != s.nodes.cend(); ++it) {
        nodes.insert(it.key(), it.value());
        for (const NodeId &c : it->children) parents.insert(c, it.key());
    }
}

void Document::eraseTree(const NodeId &id) {
    const QList<NodeId> kids = at(id).children;
    for (const NodeId &c : kids) eraseTree(c);
    nodes.remove(id);
    parents.remove(id);
}

void Document::rebuildParents() {
    parents.clear();
    for (auto it = nodes.cbegin(); it != nodes.cend(); ++it)
        for (const NodeId &c : it->children) parents.insert(c, it.key());
}

bool Document::sameTree(const Document &o, const NodeId &id) const {
    auto a = nodes.constFind(id), b = o.nodes.constFind(id);
    if (a == nodes.cend() || b == o.nodes.cend()) return a == nodes.cend() && b == o.nodes.cend();
    if (!(*a == *b)) return false;
    for (const NodeId &c : a->children)
        if (!sameTree(o, c)) return false;
    return true;
}

Subtree cloneFresh(const Subtree &s) {
    QHash<NodeId, NodeId> map;
    for (auto it = s.nodes.cbegin(); it != s.nodes.cend(); ++it) map.insert(it.key(), QUuid::createUuid());
    Subtree out{map.value(s.root), {}};
    for (auto it = s.nodes.cbegin(); it != s.nodes.cend(); ++it) {
        Node n = it.value();
        for (NodeId &c : n.children) c = map.value(c);
        if (n.tag == Tag::Target) {
            const NodeId t = map.value(NodeId::fromString(n.value));
            if (!t.isNull()) n.value = t.toString(QUuid::WithoutBraces);
        }
        out.nodes.insert(map.value(it.key()), n);
    }
    return out;
}

}
