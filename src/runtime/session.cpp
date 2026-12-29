#include "runtime/session.h"
#include <QThreadPool>

namespace totems {

namespace {

// Give `doc` the version of these roots found in `from`: trees, positions, arming and relative order.
void adoptRoots(Document &doc, const Document &from, const QSet<NodeId> &roots) {
    for (const NodeId &id : roots) {
        const int i = doc.rootIndex(id);
        if (i >= 0) { doc.roots.removeAt(i); doc.eraseTree(id); }
    }
    for (const NodeId &id : roots) {
        const Root *r = from.root(id);
        if (!r) continue;
        doc.insertNodes(from.extract(id));
        doc.roots << *r;
    }
    // Follow the source order; roots it does not know keep their place at the end.
    std::stable_sort(doc.roots.begin(), doc.roots.end(), [&](const Root &a, const Root &b) {
        const int x = from.rootIndex(a.id), y = from.rootIndex(b.id);
        return (x < 0 ? INT_MAX : x) < (y < 0 ? INT_MAX : y);
    });
}

bool isRun(const Document &d, const NodeId &id) { const Node &n = d.at(id); return n.tag == Tag::Form && n.value == u"run"; }

QList<NodeId> order(const Document &d) { QList<NodeId> o; for (const Root &r : d.roots) o << r.id; return o; }

QList<NodeId> supports(const Document &d) { QList<NodeId> o; for (const Root &r : d.roots) o << r.on; return o; }

// Bases before what stands on them, otherwise as listed.
std::vector<NodeId> playOrder(const Document &d) {
    std::vector<NodeId> out;
    for (const Root &r : d.roots)
        if (r.on.isNull() && isRun(d, r.id)) for (const NodeId &id : poleFrom(d, r.id)) out.push_back(id);
    return out;
}

void takePlaces(Document &d, const Document &target) {
    for (Root &r : d.roots) if (const Root *o = target.root(r.id)) { r.x = o->x; r.y = o->y; r.on = o->on; }
    tidyPoles(d);
}

qsizetype weight(const Document &d) { return d.nodes.size() * 160 + 1024; }

}

Session::Session(Registry reg, QObject *parent) : QObject(parent), registry_(std::move(reg)) {}

Session::~Session() {
    if (pool_) pool_->waitForDone();
}

void Session::setAsync(bool on) {
    if (on && !pool_) { pool_ = new QThreadPool(this); pool_->setMaxThreadCount(1); }
    else if (!on && pool_) { pool_->waitForDone(); delete pool_; pool_ = nullptr; }
}

QSet<NodeId> Session::changedRoots(const Document &a, const Document &b) {
    QSet<NodeId> out;
    for (const Root &r : a.roots) {
        const Root *o = b.root(r.id);
        if (!o || o->armed != r.armed || !a.sameTree(b, r.id)) out.insert(r.id);
    }
    for (const Root &r : b.roots) if (!a.root(r.id)) out.insert(r.id);
    return out;
}

QSet<NodeId> Session::reread(const Document &a, const Document &b) {
    const QList<SharedName> before = sharedNames(a), after = sharedNames(b);
    const auto same = [](const SharedName &x, const SharedName &y) { return x.root == y.root && x.decl == y.decl && x.name == y.name; };
    if (std::equal(before.begin(), before.end(), after.begin(), after.end(), same) && supports(a) == supports(b) && order(a) == order(b)) return {};
    if (before.isEmpty() && after.isEmpty()) return {};
    QSet<NodeId> out;
    for (const Root &r : b.roots) {
        if (!isRun(b, r.id) || !a.root(r.id)) continue;
        BindingMap x, y;
        resolveBindings(a, r.id, &x);
        resolveBindings(b, r.id, &y);
        // One name shared twice is an error in the later totem, so it is read again when either of them changes.
        const bool twice = std::any_of(after.begin(), after.end(), [&](const SharedName &s) {
            const auto again = [&](const QList<SharedName> &l) { return std::any_of(l.begin(), l.end(), [&](const SharedName &o) { return o.name == s.name && o.decl != s.decl; }); };
            return s.root == r.id && (again(before) || again(after));
        });
        if (x != y || twice) out.insert(r.id);
    }
    return out;
}

void Session::remember() {
    const BindingMap now = resolveBindings(draft_);
    for (auto it = now.cbegin(); it != now.cend(); ++it) bindings_.insert(it.key(), it.value());
    if (bindings_.size() > 4 * limits::nodes)   // drop references that no longer exist
        bindings_.removeIf([&](auto it) { return !draft_.has(it.key()); });
}

void Session::pushHistory(Entry e) {
    future_.clear();
    history_ << std::move(e);
    qsizetype total = 0, keep = 0;
    for (qsizetype i = history_.size(); i-- > 0 && keep < 200; ++keep) {
        total += weight(history_[i].before);
        if (total > 64 * 1024 * 1024 && keep) break;
    }
    if (keep < history_.size()) history_.remove(0, history_.size() - keep);
}

EditError Session::apply(const Command &c) {
    rebind_.clear();
    Document next = draft_;
    if (const EditError e = c.run(next); !e.isEmpty()) return e;
    tidyPoles(next);
    if (!c.allowRebind) {
        rebind_ = reboundReferences(bindings_, next);
        if (!rebind_.isEmpty()) {
            QStringList names;
            for (const NodeId &id : std::as_const(rebind_)) if (!names.contains(next.at(id).value)) names << next.at(id).value;
            return QStringLiteral("Here '%1' means a different value").arg(names.join(QStringLiteral("', '")));
        }
    }
    const bool merge = !c.mergeKey.isEmpty() && !history_.isEmpty() && history_.last().mergeKey == c.mergeKey;
    if (!merge) pushHistory({++serial_, c.label, c.mergeKey, draft_, false});
    commit(next, Item{++serial_, history_.last().id, c});
    return {};
}

void Session::commit(const Document &next, const Item &item) {
    const Document before = draft_;
    const QSet<NodeId> touched = changedRoots(before, next) + reread(before, next);
    draft_ = next;
    draft_.bpm = before.bpm;
    draft_.tpb = before.tpb;
    draft_.allowEdits = before.allowEdits;
    draft_.seed = before.seed;
    ++draftRevision_;
    ++seq_;
    if (order(before) != order(draft_) || supports(before) != supports(draft_)) orderDirty_ = true;
    // Silencing never waits for validation.
    for (const Root &r : before.roots) {
        const Root *now = draft_.root(r.id);
        if (!r.armed || (now && now->armed)) continue;
        if (send) send(Mute{r.id, seq_});
        const int i = playing_.rootIndex(r.id);
        if (i >= 0) playing_.roots[i].armed = false;
        ++seq_;
    }
    if (!touched.isEmpty()) {
        Group g;
        g.roots = touched;
        g.items << item;
        addGroup(std::move(g));
        unchecked_ += touched;
    }
    // Positions are not part of the sound; keep the playing mirror's in step.
    for (Root &r : playing_.roots)
        if (const Root *d = draft_.root(r.id); d && !dirty(r.id)) { r.x = d->x; r.y = d->y; r.on = d->on; }
    remember();
    updateLocks();
    requestValidation();
    Q_EMIT changed();
}

void Session::addGroup(Group g) {
    for (qsizetype i = 0; i < groups_.size();) {
        if (groups_[i].roots.intersects(g.roots)) {
            g.roots += groups_[i].roots;
            g.items = groups_[i].items + g.items;
            groups_.removeAt(i);
            i = 0;
        } else ++i;
    }
    std::stable_sort(g.items.begin(), g.items.end(), [](const Item &a, const Item &b) { return a.serial < b.serial; });
    // A scrub is many commands with one meaning; only the last matters.
    for (qsizetype i = g.items.size() - 1; i > 0; --i)
        if (!g.items[i].command.mergeKey.isEmpty() && g.items[i].command.mergeKey == g.items[i - 1].command.mergeKey) g.items.removeAt(i - 1);
    groups_ << std::move(g);
}

bool Session::inFlightHas(const NodeId &root) const {
    if (inFlight_)
        for (const Group &g : inFlight_->groups) if (g.roots.contains(root)) return true;
    return false;
}

bool Session::dirty(const NodeId &root) const {
    for (const Group &g : groups_) if (g.roots.contains(root)) return true;
    return inFlightHas(root);
}

bool Session::held(const NodeId &root) const {
    const Root *p = playing_.root(root);
    if (!p || !(p->armed || feeding_.contains(root))) return false;
    for (const Group &g : groups_)
        if (g.roots.contains(root)) {
            for (const NodeId &id : g.roots) if (unchecked_.contains(id)) return false;
            return !ready(g);
        }
    return false;
}

bool Session::anyHeld() const {
    for (const Root &r : playing_.roots) if (held(r.id)) return true;
    return false;
}

bool Session::ready(const Group &g) const {
    for (const NodeId &id : g.roots) {
        const Root *r = draft_.root(id);
        if (unchecked_.contains(id)) return false;
        if (r && (r->armed || feeding_.contains(id)) && !checks_.value(id).ok) return false;
    }
    return true;
}

bool Session::publishable() const {
    if (orderDirty_) return true;
    for (const Group &g : groups_) if (ready(g)) return true;
    return false;
}

void Session::requestValidation() {
    if (validating_) { validateAgain_ = true; return; }
    if (unchecked_.isEmpty()) { submit(); return; }
    validating_ = true;
    auto job = [doc = draft_, roots = unchecked_, reg = registry_, rev = draftRevision_] {
        Checked c{rev, {}};
        for (const NodeId &id : roots)
            if (isRun(doc, id) && doc.root(id)) c.checks.insert(id, compileRoot(doc, id, reg));
        return c;
    };
    if (pool_) pool_->start([this, job] {
        const Checked c = job();
        QMetaObject::invokeMethod(this, [this, c] { accept(c); }, Qt::QueuedConnection);
    });
    else accept(job());
}

void Session::accept(const Checked &c) {
    validating_ = false;
    if (c.revision != draftRevision_) {         // a newer draft exists; this result is for nobody
        validateAgain_ = false;
        requestValidation();
        return;
    }
    for (const NodeId &id : std::as_const(unchecked_)) {
        if (c.checks.contains(id)) checks_.insert(id, c.checks.value(id));
        else checks_.remove(id);
    }
    unchecked_.clear();
    validateAgain_ = false;
    submit();
    Q_EMIT changed();
}

void Session::submit() {
    if (inFlight_ || validating_ || !unchecked_.isEmpty()) return;
    QList<Group> go;
    for (qsizetype i = 0; i < groups_.size();)
        if (ready(groups_[i])) go << groups_.takeAt(i); else ++i;
    if (go.isEmpty() && !orderDirty_) { Q_EMIT settledChanged(); return; }
    orderDirty_ = false;
    Patch p;
    p.id = ++serial_;
    p.seq = ++seq_;
    for (const Group &g : std::as_const(go))
        for (const NodeId &id : g.roots) {
            Patch::Change c;
            c.root = id;
            c.expected = revisions_.value(id);
            const Root *r = draft_.root(id);
            if (!r || !isRun(draft_, id)) {
                if (!c.expected) continue;       // the engine never knew this piece
                c.removed = true;
            } else {
                c.program = checks_.value(id).program;
                c.armed = r->armed;
            }
            if (c.program && !c.program->shares.isEmpty()) feeding_.insert(id); else feeding_.remove(id);
            p.changes.push_back(std::move(c));
        }
    p.order = playOrder(draft_);
    for (const Root &r : std::as_const(draft_.roots)) if (!r.on.isNull()) p.on.insert(r.id, r.on);
    inFlight_ = InFlight{p.id, draft_, go};
    updateLocks();
    if (send) send(std::move(p));
}

void Session::updateLocks() {
    QSet<NodeId> want = pickup_;
    for (const Group &g : std::as_const(groups_)) want += g.roots;
    if (inFlight_) for (const Group &g : std::as_const(inFlight_->groups)) want += g.roots;
    if (want == sentLocks_) return;
    sentLocks_ = want;
    if (send) send(Locks{want});
}

void Session::setPickup(const QSet<NodeId> &roots) { pickup_ = roots; updateLocks(); }

void Session::place(const QHash<NodeId, QPointF> &where) {
    for (Document *d : {&draft_, &playing_})
        for (Root &r : d->roots) if (const auto it = where.constFind(r.id); it != where.cend()) { r.x = it->x(); r.y = it->y(); }
}

void Session::tie(const NodeId &a, const NodeId &b) {
    const auto join = [&](QSet<NodeId> &g) { if (g.contains(a) || g.contains(b)) { g.insert(a); g.insert(b); } };
    if (inFlight_) for (Group &g : inFlight_->groups) join(g.roots);
    const QList<Group> all = groups_;
    groups_.clear();
    for (Group g : all) { join(g.roots); addGroup(std::move(g)); }
}

void Session::applyDelta(Document &d, const Delta &x) {
    if (x.kind == EditRequest::Wake || x.kind == EditRequest::Park) {
        if (const int i = d.rootIndex(x.a); i >= 0) d.roots[i].armed = x.kind == EditRequest::Wake;
        return;
    }
    if (x.kind == EditRequest::Rotate) {
        if (!d.has(x.a)) return;
        QList<NodeId> &c = d.nodes[x.a].children;
        if (!c.isEmpty()) std::rotate(c.begin(), c.begin() + x.k % c.size(), c.end());
        return;
    }
    const NodeId pa = d.parent(x.a), pb = d.parent(x.b);
    const int ia = d.indexInParent(x.a), ib = d.indexInParent(x.b);
    if (ia < 0 || ib < 0) return;
    d.nodes[pa].children[ia] = x.b;
    d.nodes[pb].children[ib] = x.a;
    d.parents[x.a] = pb;
    d.parents[x.b] = pa;
}

void Session::handle(const Report &r) {
    bool any = false;
    for (const Ack &a : r.acks) {
        if (!inFlight_ || inFlight_->patch != a.patch) continue;
        any = true;
        InFlight f = std::move(*inFlight_);
        inFlight_.reset();
        for (auto it = a.revisions.cbegin(); it != a.revisions.cend(); ++it) revisions_[it.key()] = it.value();
        if (a.ok) {
            QSet<NodeId> all;
            for (const Group &g : std::as_const(f.groups)) all += g.roots;
            QSet<NodeId> muted;                 // parked while the patch was travelling
            for (const Root &x : std::as_const(f.doc.roots))
                if (const Root *now = draft_.root(x.id); x.armed && !(now && now->armed)) muted.insert(x.id);
            adoptRoots(playing_, f.doc, all);
            for (Root &x : playing_.roots) if (muted.contains(x.id)) x.armed = false;
            for (const NodeId &id : std::as_const(all)) if (!playing_.root(id)) revisions_.remove(id);
        } else {
            QSet<NodeId> back;
            for (const Group &g : std::as_const(f.groups)) { back += g.roots; addGroup(g); }     // with anything done to them since
            for (Group &g : groups_) if (g.roots.intersects(back)) rebase(g);
            ++draftRevision_;
        }
    }
    for (const Delta &d : r.deltas) {
        revisions_[d.root] = d.revision;
        if (!d.otherRoot.isNull()) revisions_[d.otherRoot] = d.otherRevision;
        applyDelta(playing_, d);
        any = true;
        if (dirty(d.root) || (!d.otherRoot.isNull() && dirty(d.otherRoot))) {   // the draft's own patch will be stale and rebase onto this
            if (!d.otherRoot.isNull()) tie(d.root, d.otherRoot);
            continue;
        }
        if (history_.isEmpty() || !history_.last().evolution) pushHistory({++serial_, QStringLiteral("automatic edits"), {}, draft_, true});
        applyDelta(draft_, d);
        checks_.remove(d.root);
        checks_.remove(d.otherRoot);
    }
    if (!any) return;
    updateLocks();
    requestValidation();
    Q_EMIT changed();
}

void Session::rebase(Group &g) {
    Document next = draft_;
    adoptRoots(next, playing_, g.roots);
    // The undo point for this group should show what was really playing.
    for (Entry &e : history_)
        if (!g.items.isEmpty() && e.id == g.items.first().entry) adoptRoots(e.before, playing_, g.roots);
    for (const Item &i : std::as_const(g.items))
        if (!i.command.run(next).isEmpty()) {
            Q_EMIT notice(QStringLiteral("An automatic edit collided with yours; your version is kept"));
            unchecked_ += g.roots;
            return;                             // draft stays as the performer left it
        }
    tidyPoles(next);
    draft_ = next;
    unchecked_ += g.roots;
}

void Session::undo() {
    if (history_.isEmpty()) return;
    setFrozen(true);
    Entry e = history_.takeLast();
    const Document target = e.before;
    future_ << Entry{e.id, e.label, {}, draft_, e.evolution};
    const Command c{e.label, [target, roots = changedRoots(draft_, target)](Document &d) {
        adoptRoots(d, target, roots);
        takePlaces(d, target);
        return EditError();
    }};
    Document next = draft_;
    c.run(next);
    commit(next, Item{++serial_, 0, c});
}

void Session::redo() {
    if (future_.isEmpty()) return;
    setFrozen(true);
    Entry e = future_.takeLast();
    const Document target = e.before;
    history_ << Entry{e.id, e.label, {}, draft_, e.evolution};
    const Command c{e.label, [target, roots = changedRoots(draft_, target)](Document &d) {
        adoptRoots(d, target, roots);
        takePlaces(d, target);
        return EditError();
    }};
    Document next = draft_;
    c.run(next);
    commit(next, Item{++serial_, 0, c});
}

void Session::restorePlaying(const NodeId &root) {
    QSet<NodeId> roots;
    for (qsizetype i = 0; i < groups_.size();) {
        if (root.isNull() ? !ready(groups_[i]) : groups_[i].roots.contains(root)) roots += groups_.takeAt(i).roots;
        else ++i;
    }
    if (roots.isEmpty()) return;
    pushHistory({++serial_, QStringLiteral("restore playing version"), {}, draft_, false});
    adoptRoots(draft_, playing_, roots);        // parked roots stay parked: mutes were mirrored into playing_
    ++draftRevision_;
    unchecked_ += roots;
    remember();
    updateLocks();
    requestValidation();
    Q_EMIT changed();
}

void Session::setFrozen(bool on) {
    if (frozen_ == on) return;
    frozen_ = on;
    if (send) send(Freeze{on});
    Q_EMIT changed();
}

void Session::setAllowEdits(bool on) {
    if (draft_.allowEdits == on) return;
    draft_.allowEdits = playing_.allowEdits = on;
    if (send) send(AllowEdits{on});
    Q_EMIT changed();
}

void Session::setBpm(int bpm) {
    draft_.bpm = playing_.bpm = std::clamp(bpm, 20, 300);
    if (send) send(Tempo{draft_.bpm});
    Q_EMIT changed();
}

void Session::setTpb(int tpb) {
    draft_.tpb = playing_.tpb = std::clamp(tpb, 1, 24);
    if (send) send(Subdivision{draft_.tpb});
    Q_EMIT changed();
}

void Session::setRegistry(const Registry &r) {
    registry_ = r;
    for (const Root &x : std::as_const(draft_.roots)) unchecked_.insert(x.id);
    ++draftRevision_;
    // Every run is recompiled against the new definitions.
    QSet<NodeId> runs;
    for (Root &x : draft_.roots) {
        if (!isRun(draft_, x.id)) continue;
        if (x.armed && !compileRoot(draft_, x.id, registry_).ok) {
            x.armed = false;
            if (send) send(Mute{x.id, ++seq_});
            Q_EMIT notice(QStringLiteral("A run was parked because its instrument is missing"));
        }
        runs.insert(x.id);
    }
    if (!runs.isEmpty()) addGroup(Group{runs, {}});
    requestValidation();
    Q_EMIT changed();
}

QStringList Session::load(const Project &p) {
    if (pool_) pool_->waitForDone();
    QStringList problems;
    draft_ = p.doc;
    recovery_ = p.recovery;
    history_.clear(); future_.clear(); groups_.clear(); inFlight_.reset(); checks_.clear();
    unchecked_.clear(); revisions_.clear(); bindings_.clear(); pickup_.clear(); sentLocks_.clear(); feeding_.clear();
    validating_ = validateAgain_ = orderDirty_ = false;
    frozen_ = true;
    ++draftRevision_;
    QSet<NodeId> held;
    if (recovery_) held = changedRoots(draft_, *recovery_);
    for (Root &r : draft_.roots) {
        if (!isRun(draft_, r.id)) continue;
        const RootCheck c = compileRoot(draft_, r.id, registry_);
        if (r.armed && (!c.ok || held.contains(r.id))) {
            r.armed = false;
            for (const Diagnostic &d : c.diagnostics) if (d.error) { problems << d.message; break; }
        }
        checks_.insert(r.id, c);
    }
    playing_ = draft_;
    remember();
    if (send) send(Reset{draft_.seed, draft_.bpm, draft_.tpb, draft_.allowEdits, true});
    QSet<NodeId> all;
    for (const Root &r : std::as_const(draft_.roots)) all.insert(r.id);
    if (!all.isEmpty()) groups_ << Group{all, {}};
    submit();
    Q_EMIT changed();
    return problems;
}

Project Session::project(const ViewState &view) const {
    Project p{draft_, view, instrumentsUsed(draft_, registry_), {}};
    if (recovery_) p.recovery = recovery_;
    else if (!groups_.isEmpty()) {
        // Only an edit that cannot play is unfinished. A complete one merely waiting for its tick is not.
        for (const NodeId &r : changedRoots(draft_, playing_))
            if (draft_.root(r) && isRun(draft_, r) && !compileRoot(draft_, r, registry_).ok) { p.recovery = playing_; break; }
    }
    return p;
}

void Session::restoreRecovery() {
    if (!recovery_) return;
    Document target = *recovery_;
    recovery_.reset();
    const QSet<NodeId> roots = changedRoots(draft_, target);
    for (Root &r : target.roots) if (roots.contains(r.id)) r.armed = false;
    apply({QStringLiteral("restore last playing version"), [target, roots](Document &d) { adoptRoots(d, target, roots); return EditError(); }, {}, true});
}

}
