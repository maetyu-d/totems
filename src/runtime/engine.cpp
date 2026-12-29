#include "runtime/engine.h"

namespace totems {

static NodeId keyOf(const Program &p) { return p.rootId; }

std::optional<Report> Engine::settle() {
    if (running_ || queue_.empty()) return {};
    Report r;
    applyMessages(r, false);
    r.revision = revision_;
    r.bpm = bpm_;
    return r;
}

void Engine::start() {
    running_ = true;
    proposals_.clear();
    clock_.reset(bpm_, tpb_);
}

void Engine::stop() {
    running_ = false;
    proposals_.clear();
}

void Engine::applyMessages(Report &r, bool boundary) {
    std::vector<EngineMessage> q;
    q.swap(queue_);
    patched_.clear();
    // Mutes outrank everything queued with them.
    for (const EngineMessage &m : q)
        if (auto *x = std::get_if<Mute>(&m)) {
            mutes_[x->root] = std::max(mutes_.value(x->root), x->seq);
            auto it = slots_.find(x->root);
            if (it != slots_.end()) { it->armed = false; patched_.insert(x->root); }
        }
    for (const EngineMessage &m : q) {
        if (auto *x = std::get_if<Patch>(&m)) applyPatch(*x, r);
        else if (auto *x = std::get_if<Locks>(&m)) locks_ = x->roots;
        else if (auto *x = std::get_if<Freeze>(&m)) { frozen_ = x->on; if (x->on) proposals_.clear(); }
        else if (auto *x = std::get_if<AllowEdits>(&m)) { allowEdits_ = x->on; if (!x->on) proposals_.clear(); }
        else if (auto *x = std::get_if<Tempo>(&m)) { bpm_ = x->bpm; if (running_) clock_.setBpm(bpm_); }
        else if (auto *x = std::get_if<Subdivision>(&m)) { if (!running_) tpb_ = x->tpb; }
        else if (auto *x = std::get_if<Watch>(&m)) watch_ = x->node;
        else if (auto *x = std::get_if<Reset>(&m)) {
            if (running_) continue;
            slots_.clear(); order_.clear(); mutes_.clear(); locks_.clear(); proposals_.clear();
            seed_ = x->seed; bpm_ = x->bpm; tpb_ = x->tpb; allowEdits_ = x->allowEdits; frozen_ = x->frozen;
        }
    }
}

void Engine::applyPatch(const Patch &p, Report &r) {
    Ack ack{p.id, true, {}};
    for (const Patch::Change &c : p.changes) {
        const auto it = slots_.constFind(c.root);
        const quint64 have = it == slots_.cend() ? 0 : it->revision;
        if (have != c.expected) ack.ok = false;
    }
    if (ack.ok) {
        for (const Patch::Change &c : p.changes) {
            patched_.insert(c.root);
            if (c.removed) { slots_.remove(c.root); continue; }
            Slot s{c.root, c.program, c.program ? c.program->initial : nullptr, c.armed && c.program, ++revision_};
            if (mutes_.contains(c.root)) {
                if (p.seq < mutes_.value(c.root)) s.armed = false;
                else mutes_.remove(c.root);
            }
            ack.revisions.insert(c.root, s.revision);
            slots_.insert(c.root, std::move(s));
        }
        order_ = p.order;
        ++revision_;
    } else {
        for (const Patch::Change &c : p.changes)
            if (slots_.contains(c.root)) ack.revisions.insert(c.root, slots_.value(c.root).revision);
    }
    r.acks.push_back(std::move(ack));
}

static bool overlaps(const Program &p, const Links &l, quint32 a, quint32 b) {
    auto under = [&](quint32 n, quint32 top) {
        for (int guard = 0; guard <= limits::depth * 2; ++guard) {
            if (n == top) return true;
            const qint32 s = l.parentSlot[n];
            if (s < 0) return false;
            n = p.slotOwner[size_t(s)];
        }
        return false;
    };
    return under(a, b) || under(b, a);
}

static bool fits(Role role, double v) {
    if (role == Role::Integer) return isIntegral(v);
    if (role == Role::PositiveInteger) return isIntegral(v) && v > 0;
    return true;
}

void Engine::applyProposals(Report &r) {
    std::vector<Proposal> q;
    q.swap(proposals_);
    if (frozen_ || !allowEdits_) return;
    struct Claim { NodeId root; quint32 node; };
    std::vector<Claim> claims;
    QHash<NodeId, std::shared_ptr<Links>> changed;
    for (const Proposal &x : q) {
        auto it = slots_.find(x.root);
        const auto skipped = [&](const QString &why) {
            if (it != slots_.end() && it->program) r.diagnostics << Diagnostic{it->program->ids[x.edit.source], QStringLiteral("Edit skipped: ") + why, false};
        };
        if (it == slots_.end() || !it->armed || !it->program) continue;
        if (patched_.contains(x.root)) { skipped(QStringLiteral("you changed this Run by hand")); continue; }
        if (locks_.contains(x.root)) { skipped(QStringLiteral("this Run is being edited")); continue; }
        const Program &p = *it->program;
        std::shared_ptr<Links> &l = changed[x.root];
        if (!l) l = std::make_shared<Links>(*it->links);
        const EditRequest &e = x.edit;
        bool clash = false;
        for (const Claim &c : claims)
            if (c.root == x.root && (overlaps(p, *l, c.node, e.a) || (e.swap && overlaps(p, *l, c.node, e.b)))) clash = true;
        if (clash) { skipped(QStringLiteral("an earlier edit changed the same piece")); continue; }
        Delta d{x.root, p.ids[e.a], e.swap ? p.ids[e.b] : NodeId(), e.swap, 0, 0};
        if (e.swap) {
            if (e.a == e.b || p.nodes[e.a].op != Op::Number || p.nodes[e.b].op != Op::Number) { skipped(QStringLiteral("swap needs two different numbers")); continue; }
            const size_t sa = size_t(l->parentSlot[e.a]), sb = size_t(l->parentSlot[e.b]);
            if (!fits(p.slotRole[sa], p.nodes[e.b].num) || !fits(p.slotRole[sb], p.nodes[e.a].num)) { skipped(QStringLiteral("a number would not fit its new place")); continue; }
            std::swap(l->slots[sa], l->slots[sb]);
            std::swap(l->parentSlot[e.a], l->parentSlot[e.b]);
            claims.push_back({x.root, e.a});
            claims.push_back({x.root, e.b});
        } else {
            const PNode &n = p.nodes[e.a];
            if (n.op != Op::List || !n.count) { skipped(QStringLiteral("rotate needs a list with items in it")); continue; }
            claims.push_back({x.root, e.a});
            const quint32 k = quint32(euclidMod(e.k, n.count));
            if (!k) continue;
            const auto first = l->slots.begin() + n.first;
            std::rotate(first, first + k, first + n.count);
            for (quint32 i = 0; i < n.count; ++i) l->parentSlot[l->slots[n.first + i]] = qint32(n.first + i);
            d.k = k;
        }
        it->links = l;
        d.revision = it->revision = ++revision_;
        r.deltas.push_back(d);
    }
}

void Engine::evaluate(Report &r) {
    const TickContext cx{seed_, clock_.tick(), clock_.beat(), clock_.onset(), clock_.bpm(), clock_.tpb()};
    size_t edits = 0;
    for (const NodeId &id : order_) {
        const auto it = slots_.constFind(id);
        if (it == slots_.cend() || !it->armed || !it->program) continue;
        RootOutput o = evaluator_.run(*it->program, *it->links, cx, allowEdits_, watch_);
        r.visits = std::max(r.visits, o.visits);
        r.diagnostics << o.diagnostics;
        if (!o.watched.isEmpty()) r.watched = o.watched;
        if (!o.ok) continue;
        if (r.events.size() + o.events.size() > size_t(limits::tickEvents) || edits + o.edits.size() > size_t(limits::tickEdits)) {
            r.diagnostics << Diagnostic{keyOf(*it->program), QStringLiteral("The whole project is over its limit for one tick, so this Run was skipped"), true};
            continue;
        }
        edits += o.edits.size();
        for (PlayEvent &e : o.events) r.events.push_back(std::move(e));
        if (!frozen_) for (const EditRequest &e : o.edits) proposals_.push_back({id, e});
    }
}

Report Engine::seal(bool late) {
    Report r;
    r.kind = Report::Tick;
    applyMessages(r, true);
    applyProposals(r);
    r.tick = clock_.tick();
    r.onset = clock_.onset();
    r.bpm = clock_.bpm();
    r.revision = revision_;
    r.late = late;
    if (late) r.omitted = 1;
    else evaluate(r);
    r.admitted.assign(r.events.size(), true);
    clock_.advance();
    return r;
}

}
