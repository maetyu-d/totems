// The totems as an accessible tree, sharing layout rectangles and actions with the canvas (spec §3).
#include "ui/accessible.h"
#include <QAccessible>
#include <QAccessibleWidget>
#include <QPointer>
#include <QWindow>

namespace totems {
namespace {

class CanvasNode;
QAccessibleInterface *nodeInterface(Canvas *c, const NodeId &id);

class CanvasRoot final : public QAccessibleWidget {
public:
    explicit CanvasRoot(Canvas *c) : QAccessibleWidget(c, QAccessible::Tree, QStringLiteral("Totems canvas")), c_(c) {}
    const Document &doc() const { return c_->document(); }
    int childCount() const override { return int(doc().roots.size()) + QAccessibleWidget::childCount(); }
    QAccessibleInterface *child(int i) const override {
        const int n = int(doc().roots.size());
        return i < n ? nodeInterface(c_, doc().roots.value(i).id) : QAccessibleWidget::child(i - n);
    }
    int indexOfChild(const QAccessibleInterface *) const override;
    QAccessibleInterface *childAt(int x, int y) const override {
        const NodeId id = c_->nodeAt(c_->mapFromGlobal(QPoint(x, y)));
        return id.isNull() ? QAccessibleWidget::childAt(x, y) : nodeInterface(c_, id);
    }
    QAccessibleInterface *focusChild() const override { return c_->hasFocus() && !c_->selection().isNull() ? nodeInterface(c_, c_->selection()) : QAccessibleWidget::focusChild(); }
private:
    Canvas *c_;
};

class CanvasNode final : public QAccessibleInterface, public QAccessibleActionInterface {
public:
    CanvasNode(Canvas *c, const NodeId &id) : c_(c), id_(id) {}
    NodeId id() const { return id_; }
    bool isValid() const override { return c_ && c_->document().has(id_); }
    QObject *object() const override { return nullptr; }
    QWindow *window() const override { return c_ ? c_->window()->windowHandle() : nullptr; }
    static QList<NodeId> kids(const Document &d, const NodeId &id) {       // binding and parameter groups are not announced
        QList<NodeId> out;
        for (const NodeId &k : d.at(id).children)
            if (const Tag t = d.at(k).tag; t == Tag::Bindings || t == Tag::Params) out << d.at(k).children; else out << k;
        return out;
    }
    QAccessibleInterface *parent() const override {
        const Document &d = c_->document();
        NodeId p = d.parent(id_);
        while (!p.isNull() && (d.at(p).tag == Tag::Bindings || d.at(p).tag == Tag::Params)) p = d.parent(p);
        return p.isNull() ? QAccessible::queryAccessibleInterface(c_.data()) : nodeInterface(c_, p);
    }
    int childCount() const override { return c_->view.collapsed.contains(id_) ? 0 : int(kids(c_->document(), id_).size()); }
    QAccessibleInterface *child(int i) const override { const auto k = kids(c_->document(), id_); return i >= 0 && i < k.size() ? nodeInterface(c_, k[i]) : nullptr; }
    int indexOfChild(const QAccessibleInterface *o) const override { auto *n = dynamic_cast<const CanvasNode *>(o); return n ? int(kids(c_->document(), id_).indexOf(n->id_)) : -1; }
    QAccessibleInterface *childAt(int x, int y) const override {
        const NodeId hit = c_->nodeAt(c_->mapFromGlobal(QPoint(x, y)));
        return hit != id_ && c_->document().isAncestorOrSelf(id_, hit) ? nodeInterface(c_, hit) : nullptr;
    }
    QRect rect() const override { const QRectF r = c_->screenRect(id_); return r.isEmpty() ? QRect() : QRect(c_->mapToGlobal(r.topLeft().toPoint()), r.size().toSize()); }
    QAccessible::Role role() const override { return QAccessible::TreeItem; }
    QAccessible::State state() const override {
        const Node &n = c_->document().at(id_);
        QAccessible::State s;
        s.selectable = s.focusable = true;
        s.selected = c_->selection() == id_;
        s.focused = s.selected && c_->hasFocus();
        s.expandable = n.tag == Tag::Form && !n.children.isEmpty();
        s.collapsed = c_->view.collapsed.contains(id_);
        s.expanded = s.expandable && !s.collapsed;
        s.offscreen = c_->screenRect(id_).isEmpty() || !QRectF(c_->rect()).intersects(c_->screenRect(id_));
        if (const Root *r = c_->document().root(id_)) { s.checkable = n.value == u"run"; s.checked = r->armed; }
        return s;
    }
    QString text(QAccessible::Text t) const override {
        const Document &d = c_->document();
        const Node &n = d.at(id_);
        if (t == QAccessible::Name) {
            QString s = nodeLabel(d, id_);
            if (const Root *r = d.root(id_); r && n.value == u"run") { s += r->armed ? QStringLiteral(", armed") : QStringLiteral(", parked"); if (!r->on.isNull()) s += QStringLiteral(", standing on ") + totemName(d, r->on); }
            if (const auto k = kids(d, id_).size()) s += QStringLiteral(", %1 inside").arg(k);
            return s;
        }
        if (t == QAccessible::Value) return n.children.isEmpty() ? n.value : n.tag == Tag::Control ? d.at(n.children[0]).value : QString();
        if (t == QAccessible::Description) {
            const QString problem = c_->problemAt(id_);
            if (!problem.isEmpty()) return QStringLiteral("Problem: ") + problem;
            if (const OpInfo *o = n.tag == Tag::Form ? findOperator(n.value) : nullptr) return QString::fromLatin1(o->help);
        }
        return {};
    }
    void setText(QAccessible::Text t, const QString &v) override {
        if (t == QAccessible::Value) c_->setValue(id_, v);
    }
    void *interface_cast(QAccessible::InterfaceType t) override { return t == QAccessible::ActionInterface ? static_cast<QAccessibleActionInterface *>(this) : nullptr; }

    QStringList actionNames() const override {
        c_->select(id_);
        QStringList s{setFocusAction()};
        for (const CanvasAction &a : c_->actions()) if (a.enabled) s << a.id;
        return s;
    }
    QString localizedActionName(const QString &id) const override {
        for (const CanvasAction &a : c_->actions()) if (a.id == id) return a.text;
        return QAccessibleActionInterface::localizedActionName(id);
    }
    QString localizedActionDescription(const QString &id) const override { return localizedActionName(id); }
    void doAction(const QString &id) override {
        c_->setFocus();
        c_->select(id_);
        if (id != setFocusAction()) c_->trigger(id);
    }
    QStringList keyBindingsForAction(const QString &id) const override {
        for (const CanvasAction &a : c_->actions()) if (a.id == id && !a.key.isEmpty()) return {a.key};
        return {};
    }
private:
    QPointer<Canvas> c_;
    NodeId id_;
};

int CanvasRoot::indexOfChild(const QAccessibleInterface *o) const {
    if (auto *n = dynamic_cast<const CanvasNode *>(o)) return doc().rootIndex(n->id());
    const int i = QAccessibleWidget::indexOfChild(o);
    return i < 0 ? i : i + int(doc().roots.size());
}

// Qt owns registered interfaces; one per node and canvas, dropped when the node is gone.
struct Cache { QHash<NodeId, QAccessible::Id> ids; };
QHash<Canvas *, Cache> caches;

QAccessibleInterface *nodeInterface(Canvas *c, const NodeId &id) {
    Cache &k = caches[c];
    if (k.ids.size() > 2 * c->document().nodes.size() + 64)
        k.ids.removeIf([&](auto it) { if (c->document().has(it.key())) return false; QAccessible::deleteAccessibleInterface(it.value()); return true; });
    if (const auto it = k.ids.constFind(id); it != k.ids.cend()) return QAccessible::accessibleInterface(*it);
    auto *n = new CanvasNode(c, id);
    k.ids.insert(id, QAccessible::registerAccessibleInterface(n));
    return n;
}

}

void installAccessibility() {
    QAccessible::installFactory([](const QString &, QObject *o) -> QAccessibleInterface * {
        auto *c = qobject_cast<Canvas *>(o);
        return c ? new CanvasRoot(c) : nullptr;
    });
}

void forgetAccessibility(Canvas *c) {
    for (QAccessible::Id id : std::as_const(caches[c].ids)) QAccessible::deleteAccessibleInterface(id);
    caches.remove(c);
}

}
