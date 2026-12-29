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
    lastPlayed_.clear();
    before_.clear();
    clock_.reset(bpm_, tpb_);
}

void Engine::stop() {
    running_ = false;
    proposals_.clear();
}

void Engine::dropProposals() {
    const quint64 last = clock_.tick() - 1;
    std::erase_if(proposals_, [last](const Proposal &x) { return x.since == last; });
}

std::vector<Coming> Engine::coming() const {
    std::vector<Coming> out;
    for (const Proposal &x : proposals_) if (x.edit.ahead > 1) out.push_back({x.edit.source, x.edit.a, x.edit.b, x.since, x.due});
    return out;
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
            slots_.clear(); order_.clear(); mutes_.clear(); on_.clear(); lastPlayed_.clear(); locks_.clear(); proposals_.clear();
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
            if (c.removed) { slots_.remove(c.root); lastPlayed_.remove(c.root); continue; }
            Slot s{c.root, c.program, c.program ? c.program->initial : nullptr, c.armed && c.program, ++revision_};
            if (mutes_.contains(c.root)) {
                if (p.seq < mutes_.value(c.root)) s.armed = false;
                else mutes_.remove(c.root);
            }
            ack.revisions.insert(c.root, s.revision);
            slots_.insert(c.root, std::move(s));
        }
        order_ = p.order;
        on_ = p.on;
        ++revision_;
    } else {
        for (const Patch::Change &c : p.changes)
            if (slots_.contains(c.root)) ack.revisions.insert(c.root, slots_.value(c.root).revision);
    }
    r.acks.push_back(std::move(ack));
}

static bool under(const Program &p, const Links &l, quint32 n, quint32 top) {
    for (int guard = 0; guard <= limits::depth * 2; ++guard) {
        if (n == top) return true;
        const qint32 s = l.parentSlot[n];
        if (s < 0) return false;
        n = p.slotOwner[size_t(s)];
    }
    return false;
}

static bool fits(Role role, double v) {
    if (role == Role::Integer) return isIntegral(v);
    if (role == Role::PositiveInteger) return isIntegral(v) && v > 0;
    return true;
}

// Does this piece mean the same anywhere? Not if it uses a name from outside itself.
static bool selfContained(const Program &p, const Links &l, quint32 top) {
    std::vector<quint32> todo{top};
    while (!todo.empty()) {
        const quint32 n = todo.back();
        todo.pop_back();
        const PNode &nd = p.nodes[n];
        if (nd.op == Op::Ground || (nd.op == Op::Local && !under(p, l, quint32(nd.ref), top))) return false;
        for (quint32 i = 0; i < nd.count; ++i) todo.push_back(l.slots[nd.first + i]);
    }
    return true;
}
static int depthTo(const Program &p, const Links &l, quint32 n) {
    int d = 1;
    for (qint32 s = l.parentSlot[n]; s >= 0 && d < 1000; s = l.parentSlot[n]) { n = p.slotOwner[size_t(s)]; ++d; }
    return d;
}
static int heightOf(const Program &p, const Links &l, quint32 n) {
    int h = 0;
    for (quint32 i = 0; i < p.nodes[n].count; ++i) h = std::max(h, heightOf(p, l, l.slots[p.nodes[n].first + i]));
    return h + 1;
}

// A copy of `p` in which the piece at `at` is replaced by the piece at `from` in `q`. Children keep following their parents.
struct Graft {
    const Program &p; const Links &l; quint32 at;
    const Program &q; const Links &m; quint32 from;
    std::shared_ptr<Program> out = std::make_shared<Program>();
    std::shared_ptr<Links> links = std::make_shared<Links>();
    std::vector<qint64> mapP = std::vector<qint64>(p.nodes.size(), -1), mapQ = std::vector<qint64>(q.nodes.size(), -1);

    quint32 copy(const Program &src, const Links &sl, quint32 n, bool guest) {
        const quint32 me = quint32(out->nodes.size());
        PNode nd = src.nodes[n];
        const quint32 first = nd.first;
        (guest ? mapQ : mapP)[n] = me;
        nd.first = quint32(links->slots.size());
        if (nd.op == Op::Local) nd.ref = qint32((guest ? mapQ : mapP)[size_t(nd.ref)]);      // declared earlier, so already placed
        if (nd.op == Op::Play) { out->instruments.push_back(src.instruments[size_t(nd.ref)]); nd.ref = qint32(out->instruments.size() - 1); }
        if (nd.op == Op::Target && nd.ref >= 0) { out->aims.push_back(src.aims[size_t(nd.ref)]); nd.ref = qint32(out->aims.size() - 1); }
        out->nodes.push_back(nd);
        out->ids.push_back(src.ids[n]);
        links->parentSlot.push_back(-1);
        for (quint32 i = 0; i < nd.count; ++i) {
            links->slots.push_back(0);
            out->slotOwner.push_back(me);
            out->slotRole.push_back(src.slotRole[first + i]);
        }
        for (quint32 i = 0; i < nd.count; ++i) {
            const quint32 c = sl.slots[first + i];
            const quint32 k = !guest && c == at ? copy(q, m, from, true) : copy(src, sl, c, guest);
            links->slots[nd.first + i] = k;
            links->parentSlot[k] = qint32(nd.first + i);
        }
        return me;
    }
    ProgramPtr make() {
        out->rootId = p.rootId;
        out->imports = p.imports;                    // a guest uses none
        copy(p, l, 0, false);
        for (auto it = p.shares.cbegin(); it != p.shares.cend(); ++it) out->shares.insert(it.key(), quint32(mapP[*it]));
        for (size_t i = 0; i < out->nodes.size(); ++i)
            if (out->nodes[i].op == Op::List || out->nodes[i].op == Op::Number) out->targets.insert(out->ids[i], quint32(i));
        out->initial = links;
        return out;
    }
};

std::optional<Engine::Found> Engine::find(const NodeId &id) const {
    for (auto it = slots_.cbegin(); it != slots_.cend(); ++it)
        if (it->program)
            if (const auto n = it->program->targets.constFind(id); n != it->program->targets.cend()) return Found{it.key(), *n};
    return {};
}

void Engine::applyProposals(Report &r) {
    std::vector<Proposal> q;
    q.swap(proposals_);
    if (frozen_ || !allowEdits_) return;
    std::vector<NodeId> claims;
    for (const Proposal &x : q) {
        if (x.due > clock_.tick()) { proposals_.push_back(x); continue; }
        const EditRequest &e = x.edit;
        const auto by = slots_.constFind(x.root);
        if (by == slots_.cend() || !by->armed || !by->program) continue;
        const auto skipped = [&](const QString &why) { r.diagnostics << Diagnostic{e.source, QStringLiteral("Edit skipped: ") + why, false}; };
        const auto busy = [&](const NodeId &root) {
            if (patched_.contains(root)) { skipped(QStringLiteral("you changed that totem by hand")); return true; }
            if (locks_.contains(root)) { skipped(QStringLiteral("that totem is being edited")); return true; }
            return false;
        };
        Delta d;
        d.kind = e.kind;
        d.a = e.a;
        d.b = e.b;
        d.source = e.source;
        d.ahead = e.ahead > 1;
        if (e.kind == EditRequest::Wake || e.kind == EditRequest::Park) {
            const bool on = e.kind == EditRequest::Wake;
            const auto it = slots_.find(e.a);
            if (it == slots_.end() || !it->program) { skipped(QStringLiteral("that totem is gone or unfinished")); continue; }
            if (it->armed == on || busy(e.a)) continue;
            if (on && std::count_if(slots_.cbegin(), slots_.cend(), [](const Slot &s) { return s.armed; }) >= limits::armedRoots) { skipped(QStringLiteral("too many totems are armed")); continue; }
            it->armed = on;
            d.root = e.a;
            d.revision = it->revision = ++revision_;
            r.deltas.push_back(d);
            continue;
        }
        const bool two = e.kind != EditRequest::Rotate;
        const auto fa = find(e.a), fb = two ? find(e.b) : fa;
        if (!fa || !fb) { skipped(QStringLiteral("the target is gone")); continue; }
        if (busy(fa->root) || (fb->root != fa->root && busy(fb->root))) continue;
        Slot &A = slots_[fa->root], &B = slots_[fb->root];
        const bool apart = fa->root != fb->root;
        const quint32 a = fa->node, b = fb->node;
        const auto claimed = [&](const Found &f) {
            const Slot &s = slots_[f.root];
            for (const NodeId &c : claims)
                if (const auto n = s.program->targets.constFind(c); n != s.program->targets.cend() && (under(*s.program, *s.links, *n, f.node) || under(*s.program, *s.links, f.node, *n))) return true;
            return false;
        };
        if (claimed(*fa) || (two && claimed(*fb))) { skipped(QStringLiteral("an earlier edit changed the same piece")); continue; }
        const Program &p = *A.program, &p2 = *B.program;
        if (!two) {
            const PNode &n = p.nodes[a];
            if (n.op != Op::List || !n.count) { skipped(QStringLiteral("rotate needs a list with items in it")); continue; }
            claims.push_back(e.a);
            const quint32 k = quint32(euclidMod(e.k, n.count));
            if (!k) continue;
            const auto l = std::make_shared<Links>(*A.links);
            const auto first = l->slots.begin() + n.first;
            std::rotate(first, first + k, first + n.count);
            for (quint32 i = 0; i < n.count; ++i) l->parentSlot[l->slots[n.first + i]] = qint32(n.first + i);
            A.links = l;
            d.k = k;
        } else {
            const Op want = e.kind == EditRequest::Swap ? Op::Number : Op::List;
            if (e.a == e.b || p.nodes[a].op != want || p2.nodes[b].op != want) {
                skipped(want == Op::Number ? QStringLiteral("swap needs two different numbers") : QStringLiteral("trade needs two different lists"));
                continue;
            }
            const size_t sa = size_t(A.links->parentSlot[a]), sb = size_t(B.links->parentSlot[b]);
            if (want == Op::Number && (!fits(p.slotRole[sa], p2.nodes[b].num) || !fits(p2.slotRole[sb], p.nodes[a].num))) { skipped(QStringLiteral("a number would not fit its new place")); continue; }
            if (want == Op::List) {
                if (!apart && (under(p, *A.links, a, b) || under(p, *A.links, b, a))) { skipped(QStringLiteral("one list is inside the other")); continue; }
                if (!selfContained(p, *A.links, a) || !selfContained(p2, *B.links, b)) { skipped(QStringLiteral("a list that uses a name cannot leave its place")); continue; }
                if (depthTo(p, *A.links, a) + heightOf(p2, *B.links, b) - 1 > limits::depth || depthTo(p2, *B.links, b) + heightOf(p, *A.links, a) - 1 > limits::depth) { skipped(QStringLiteral("that would nest too deeply")); continue; }
            }
            claims.push_back(e.a);
            claims.push_back(e.b);
            if (!apart) {
                const auto l = std::make_shared<Links>(*A.links);
                std::swap(l->slots[sa], l->slots[sb]);
                std::swap(l->parentSlot[a], l->parentSlot[b]);
                A.links = l;
            } else {
                const ProgramPtr na = Graft{p, *A.links, a, p2, *B.links, b}.make(), nb = Graft{p2, *B.links, b, p, *A.links, a}.make();
                A.program = na; A.links = na->initial;
                B.program = nb; B.links = nb->initial;
                d.otherRoot = fb->root;
                d.otherRevision = B.revision = ++revision_;
            }
        }
        d.root = fa->root;
        d.revision = A.revision = ++revision_;
        r.deltas.push_back(d);
    }
}

const Shared *Engine::ground(const Program::Import &want, const TickContext &cx, Report &r, size_t depth) {
    const auto it = ground_.constFind(want.decl);
    if (it != ground_.cend()) return it->value.get();       // null while it is being worked out, which stops a circle
    ground_.insert(want.decl, {});
    const auto slot = slots_.constFind(want.root);
    if (slot == slots_.cend() || !slot->program || depth >= size_t(limits::sharedDepth)) return nullptr;
    while (deeper_.size() <= depth) deeper_.push_back(std::make_unique<Evaluator>());
    Others others{&lastPlayed_, false, [&, depth](const Program::Import &i) { return ground(i, cx, r, depth + 1); }};
    RootOutput o;
    const std::optional<Shared> v = deeper_[depth]->share(*slot->program, *slot->links, want.decl, cx, others, &o, watch_);
    r.visits = std::max(r.visits, o.visits);
    r.diagnostics << o.diagnostics;
    if (!o.watched.isEmpty()) r.watched = o.watched;
    Memo &m = ground_[want.decl];
    m.state = Memo::Done;
    if (v) {
        m.value = std::make_shared<const Shared>(*v);
        std::shared_ptr<const Shared> &was = before_[want.decl];
        if (!was || !(*was == *v)) r.stirred.push_back(want.root);
        was = m.value;
    }
    return m.value.get();
}

void Engine::evaluate(Report &r) {
    const TickContext cx{seed_, clock_.tick(), clock_.beat(), clock_.onset(), clock_.bpm(), clock_.tpb()};
    size_t edits = 0;
    QSet<NodeId> playing;
    ground_.clear();
    for (const NodeId &id : order_) {
        const auto it = slots_.constFind(id);
        if (it == slots_.cend() || !it->armed || !it->program) continue;
        const Others others{&lastPlayed_, playing.contains(on_.value(id)), [&](const Program::Import &i) { return ground(i, cx, r, 0); }};
        RootOutput o = evaluator_.run(*it->program, *it->links, cx, allowEdits_, watch_, others);
        r.visits = std::max(r.visits, o.visits);
        r.diagnostics << o.diagnostics;
        if (!o.watched.isEmpty()) r.watched = o.watched;
        if (!o.ok) continue;
        if (r.events.size() + o.events.size() > size_t(limits::tickEvents) || edits + o.edits.size() > size_t(limits::tickEdits)) {
            r.diagnostics << Diagnostic{keyOf(*it->program), QStringLiteral("The whole project is over its limit for one tick, so this Run was skipped"), true};
            continue;
        }
        edits += o.edits.size();
        if (!o.events.empty()) playing.insert(id);
        for (PlayEvent &e : o.events) r.events.push_back(std::move(e));
        if (!frozen_) for (const EditRequest &e : o.edits) {
            // One that is on its way is not called again until it lands.
            if (e.ahead > 1 && std::any_of(proposals_.cbegin(), proposals_.cend(), [&](const Proposal &x) { return x.edit.source == e.source; })) continue;
            proposals_.push_back({id, e, cx.tick, cx.tick + e.ahead});
        }
    }
    for (const NodeId &id : std::as_const(playing)) lastPlayed_.insert(id, cx.tick);     // heard from the next tick on, whatever the order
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
    r.coming = coming();
    clock_.advance();
    return r;
}

}
