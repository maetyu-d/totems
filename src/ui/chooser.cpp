#include "ui/chooser.h"
#include "ui/canvas.h"
#include "core/scheme.h"
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

namespace totems {

static Subtree leaf(Tag tag, const QString &value) {
    Subtree t{QUuid::createUuid(), {}};
    t.nodes.insert(t.root, Node{tag, value, {}});
    return t;
}

QList<Choice> choicesFor(const Document &d, const Registry &reg, const Place &pl, const NodeId &near) {
    QList<Choice> out;
    const auto offer = [&](Choice c) { if (canPlace(d, reg, *c.tree, pl).isEmpty()) out << std::move(c); };
    NodeId parent;
    int index = 0;
    if (pl.kind == Place::Replace) { parent = d.parent(pl.target); index = d.indexInParent(pl.target); }
    else if (pl.kind == Place::Insert) { parent = pl.parent; index = pl.before.isNull() ? int(d.at(parent).children.size()) : int(d.at(parent).children.indexOf(pl.before)); }
    const Role role = parent.isNull() ? Role::Body : roleAt(d.at(parent), index);

    if (role == Role::ListTarget || role == Role::NumberTarget || role == Role::RunTarget) {
        out << Choice{QStringLiteral("Pick a target…"), role == Role::RunTarget ? QStringLiteral("then choose a totem") : role == Role::ListTarget ? QStringLiteral("then choose a list in any totem") : QStringLiteral("then choose a number in any totem"), QStringLiteral("Edits"), {}, QStringLiteral("pick")};
        return out;
    }
    if (role == Role::Instrument) {
        for (const QString &k : reg.keys()) offer({k, reg.find(k)->controls.size() ? QStringLiteral("%1 controls").arg(reg.find(k)->controls.size()) : QString(), QStringLiteral("Instruments"), leaf(Tag::Instrument, k), {}});
        return out;
    }
    if (role == Role::Control) {
        const InstrumentPtr def = reg.find(d.at(d.at(parent).children.value(0)).value);
        QSet<QString> used;
        for (const NodeId &c : d.at(parent).children) if (d.at(c).tag == Tag::Control) used.insert(d.at(c).value);
        if (def) for (const ControlSpec &c : def->controls) {
            if (used.contains(c.key)) continue;
            Subtree t = leaf(Tag::Control, c.key);
            const Subtree v = leaf(Tag::Number, formatNumber(c.def));
            t.nodes[t.root].children = {v.root};
            t.nodes.insert(v.nodes);
            offer({u':' + c.key, QStringLiteral("%1 to %2 %3").arg(formatNumber(c.min), formatNumber(c.max), c.unit), QStringLiteral("Controls"), t, {}});
        }
        return out;
    }
    if (role == Role::Binding || role == Role::Declaration) {
        QString name = QStringLiteral("x");
        QSet<QString> used;
        for (const NodeId &c : d.at(parent).children) used.insert(nodeAtPath(d, c, {0}).isNull() ? d.at(c).value : d.at(d.at(c).children[0]).value);
        for (int i = 2; used.contains(name); ++i) name = QStringLiteral("x%1").arg(i);
        if (role == Role::Declaration) offer({name, QStringLiteral("a new input"), QStringLiteral("Names"), leaf(Tag::Declaration, name), {}});
        else {
            Subtree t = leaf(Tag::Binding, {});
            const Subtree n = leaf(Tag::Declaration, name), v = leaf(Tag::Hole, roleName(Role::Value));
            t.nodes[t.root].children = {n.root, v.root};
            t.nodes.insert(n.nodes);
            t.nodes.insert(v.nodes);
            offer({name, QStringLiteral("a new named value"), QStringLiteral("Names"), t, {}});
        }
        return out;
    }
    if (pl.kind != Place::Canvas) {
        QSet<QString> seen;
        const NodeId from = near.isNull() ? parent : near;
        QList<NodeId> scope = scopeAt(d, from);
        if (pl.kind == Place::Insert) {      // inside the form, its own names are visible too
            const Node &g = d.at(d.at(parent).children.value(0));
            if (g.tag == Tag::Params) scope = g.children + scope;
            else if (g.tag == Tag::Bindings) { QList<NodeId> own; for (const NodeId &b : g.children) own << d.at(b).children.value(0); scope = own + scope; }
        }
        for (const NodeId &n : std::as_const(scope)) {
            const QString name = d.at(n).value;
            if (seen.contains(name)) continue;
            seen.insert(name);
            offer({name, QStringLiteral("named here"), QStringLiteral("Names"), leaf(Tag::Reference, name), {}});
        }
    }
    for (const OpInfo &o : operators()) offer({QString::fromLatin1(o.name), QString::fromLatin1(o.help), QString::fromLatin1(o.category), makeTemplate(o.make), {}});
    for (const BuiltinInfo &b : builtins()) offer({QString::fromLatin1(b.name), QString::fromLatin1(b.help), QStringLiteral("Time"), leaf(Tag::Reference, QString::fromLatin1(b.name)), {}});
    for (const char *n : {"1", "0.5"}) offer({QString::fromLatin1(n), QStringLiteral("a number; type any other"), QStringLiteral("Values"), leaf(Tag::Number, QString::fromLatin1(n)), {}});
    for (const char *b : {"true", "false"}) offer({QString::fromLatin1(b), QStringLiteral("a constant"), QStringLiteral("Values"), leaf(Tag::Boolean, QString::fromLatin1(b)), {}});
    return out;
}

std::optional<Choice> typedChoice(const QString &text) {
    if (parseNumber(text, nullptr)) return Choice{text, QStringLiteral("number"), QStringLiteral("Values"), leaf(Tag::Number, text), {}};
    return {};
}

// Each choice looks like the block it makes.
class ChoiceRow final : public QStyledItemDelegate {
public:
    enum { Fill = Qt::UserRole, Ink, Label, Detail, Category };
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return {100, 30}; }
    void paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &i) const override {
        p->save();
        const bool on = o.state & QStyle::State_Selected;
        const QRect r = o.rect;
        if (on) p->fillRect(r, QColor(0x44, 0x44, 0x44));
        QFont mono = Metrics().font;
        mono.setPixelSize(14);
        const QString label = i.data(Label).toString();
        const QRect chip(r.x() + 6, r.y() + 3, std::max(44, int(QFontMetricsF(mono).horizontalAdvance(label)) + 16), r.height() - 6);
        p->fillRect(chip, i.data(Fill).value<QColor>());
        if (on) { p->setPen(QPen(Qt::white, 2)); p->drawRect(chip); }
        p->setFont(mono);
        p->setPen(i.data(Ink).value<QColor>());
        p->drawText(chip, Qt::AlignCenter, label);
        QFont small = o.font;
        small.setPixelSize(12);
        p->setFont(small);
        const QString category = i.data(Category).toString();
        const int w = QFontMetrics(small).horizontalAdvance(category);
        p->setPen(QColor(0xaa, 0xaa, 0xaa));
        p->drawText(r.adjusted(0, 0, -8, 0), Qt::AlignVCenter | Qt::AlignRight, category);
        const int x = std::max(chip.right() + 11, r.x() + 92);
        const QRect d(x, r.y(), r.right() - 16 - w - x, r.height());
        p->setPen(QColor(0xdd, 0xdd, 0xdd));
        p->drawText(d, Qt::AlignVCenter | Qt::AlignLeft, QFontMetrics(small).elidedText(i.data(Detail).toString(), Qt::ElideRight, d.width()));
        p->restore();
    }
};

Chooser::Chooser(QWidget *parent) : QFrame(parent) {
    setObjectName(QStringLiteral("chooser"));
    setStyleSheet(QStringLiteral("#chooser{background:#1b1b1b;border:1px solid #777}QLineEdit{background:#000;color:#fff;border:none;padding:6px;font-size:15px}"
                                 "QListWidget{background:#1b1b1b;color:#eee;border:none;font-size:14px;outline:none}QListWidget::item{padding:4px 6px}"
                                 "QScrollBar:vertical{background:#1b1b1b;width:10px;border:none}QScrollBar::handle:vertical{background:#666;min-height:24px}QScrollBar::add-line,QScrollBar::sub-line,QScrollBar::add-page,QScrollBar::sub-page{background:none;height:0}"
                                 "QListWidget::item:selected{background:#FF9000;color:#000}"));
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(4, 4, 4, 4);
    l->setSpacing(2);
    edit_ = new QLineEdit(this);
    list_ = new QListWidget(this);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setItemDelegate(new ChoiceRow(list_));
    list_->setAccessibleName(QStringLiteral("Choices"));
    l->addWidget(edit_);
    l->addWidget(list_);
    connect(edit_, &QLineEdit::textChanged, this, &Chooser::refill);
    connect(list_, &QListWidget::itemClicked, this, &Chooser::accept);
    edit_->installEventFilter(this);
    hide();
}

void Chooser::open(const QPoint &at, const QString &title, QList<Choice> choices, std::function<bool(const Subtree &)> accepts, std::function<void(const Choice &)> done) {
    all_ = std::move(choices);
    accepts_ = std::move(accepts);
    done_ = std::move(done);
    edit_->clear();
    edit_->setPlaceholderText(title);
    edit_->setAccessibleName(title);
    refill();
    const QSize s(460, std::min(460, 52 + std::max(1, int(all_.size())) * 30));
    const QRect r = parentWidget()->rect().adjusted(6, 6, -6, -38);
    QPoint p = at;
    p.setX(std::clamp(p.x(), r.left(), std::max(r.left(), r.right() - s.width())));
    p.setY(std::clamp(p.y(), r.top(), std::max(r.top(), r.bottom() - s.height())));
    setGeometry(QRect(p, s));
    show();
    raise();
    edit_->setFocus();
}

void Chooser::setQuery(const QString &q) { edit_->setText(q); }

QStringList Chooser::visibleLabels() const {
    QStringList s;
    for (const Choice &c : shown_) s << c.label;
    return s;
}

void Chooser::refill() {
    const QString q = edit_->text().trimmed();
    shown_.clear();
    if (auto t = typedChoice(q); t && accepts_ && accepts_(*t->tree)) shown_ << *t;
    // Names that match exactly or from the start come before matches in the description.
    for (int pass = 0; pass < 4; ++pass)
        for (const Choice &c : std::as_const(all_)) {
            const bool exact = c.label.compare(q, Qt::CaseInsensitive) == 0;
            const bool start = !exact && (c.label.startsWith(q, Qt::CaseInsensitive) || c.label.mid(1).startsWith(q, Qt::CaseInsensitive));
            const bool part = !exact && !start && c.label.contains(q, Qt::CaseInsensitive);
            const bool text = !exact && !start && !part && (c.detail.contains(q, Qt::CaseInsensitive) || c.category.contains(q, Qt::CaseInsensitive));
            if ((pass == 0 && exact) || (pass == 1 && start) || (pass == 2 && part) || (pass == 3 && text)) shown_ << c;
        }
    list_->clear();
    QString last;
    for (const Choice &c : std::as_const(shown_)) {
        auto *item = new QListWidgetItem(c.label + (c.detail.isEmpty() ? QString() : QStringLiteral("   ") + c.detail), list_);
        const Node n = c.tree ? c.tree->nodes.value(c.tree->root) : Node{c.action == u"pick" ? Tag::Target : Tag::Instrument, {}, {}};
        const Look k = lookFor(n.tag, n.value, false, mono);
        item->setData(ChoiceRow::Fill, k.fill);
        item->setData(ChoiceRow::Ink, k.text);
        item->setData(ChoiceRow::Label, c.label);
        item->setData(ChoiceRow::Detail, c.detail);
        item->setData(ChoiceRow::Category, c.category == last ? QString() : c.category);   // named once per run of rows
        last = c.category;
    }
    list_->setCurrentRow(0);
}

void Chooser::accept() {
    const int i = list_->currentRow();
    if (i < 0 || i >= shown_.size()) return;
    const Choice c = shown_[i];
    const auto done = done_;
    dismiss();
    if (done) done(c);
}

void Chooser::dismiss() {
    hide();
    done_ = nullptr;
    Q_EMIT closed();
}

bool Chooser::eventFilter(QObject *o, QEvent *e) {
    if (e->type() == QEvent::KeyPress) {
        auto *k = static_cast<QKeyEvent *>(e);
        const int row = list_->currentRow(), n = list_->count();
        switch (k->key()) {
        case Qt::Key_Down: if (n) list_->setCurrentRow((row + 1) % n); return true;
        case Qt::Key_Up: if (n) list_->setCurrentRow((row + n - 1) % n); return true;
        case Qt::Key_Return: case Qt::Key_Enter: accept(); return true;
        case Qt::Key_Escape: dismiss(); return true;
        default: break;
        }
    }
    if (e->type() == QEvent::FocusOut && isVisible()) QMetaObject::invokeMethod(this, [this] { if (isVisible() && !edit_->hasFocus()) dismiss(); }, Qt::QueuedConnection);
    return QFrame::eventFilter(o, e);
}

}
