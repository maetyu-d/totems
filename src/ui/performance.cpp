#include "ui/performance.h"
#include "ui/activity.h"

namespace totems {

Performance::Performance(Registry reg, QObject *parent) : QObject(parent), session(std::move(reg)) {
    auto b = std::make_unique<ScBackend>();
    backend_ = b.get();
    scheduler_ = std::make_unique<Scheduler>(std::move(b));
    server_ = std::make_unique<Server>(backend_);
    session.setAsync(true);
    session.send = [this](EngineMessage m) {
        if (!scheduler_->post(std::move(m))) { panic(); Q_EMIT notice(QStringLiteral("Too many edits at once, so playback stopped")); }
    };
    connect(&session, &Session::settledChanged, this, [this] { if (starting_) tryStart(); });
    connect(&session, &Session::changed, this, [this] { if (starting_) QTimer::singleShot(0, this, [this] { tryStart(); }); });
    connect(scheduler_.get(), &Scheduler::reportsReady, this, &Performance::drain);
    connect(scheduler_.get(), &Scheduler::stateChanged, this, &Performance::onState);
    connect(server_.get(), &Server::changed, this, [this] {
        const ServerState s = server_->info().state;
        if (s != lastServer_) {
            lastServer_ = s;
            if (s == ServerState::Fault) { starting_ = false; Q_EMIT notice(server_->info().detail); }
        }
        if (starting_) tryStart();
        Q_EMIT transport();
    });
    timer_.setSingleShot(true);
    timer_.setTimerType(Qt::PreciseTimer);
    connect(&timer_, &QTimer::timeout, this, &Performance::release);
    scheduler_->start(QThread::TimeCriticalPriority);
}

Performance::~Performance() {
    session.send = nullptr;
    setPerforming(false);
    scheduler_.reset();     // sends the server its goodbye
    server_.reset();        // and this reaps it
}

void Performance::play() {
    if (running() || starting_) return;
    starting_ = true;
    if (!simulating()) {
        const ServerState s = server_->info().state;
        if (s == ServerState::Offline || s == ServerState::Fault) bootServer();
    }
    tryStart();
    Q_EMIT transport();
}

void Performance::tryStart() {
    if (!starting_ || !session.settled() || state_ != SchedulerCore::State::Stopped) return;
    if (!simulating() && server_->info().state != ServerState::Ready) return;
    scheduler_->play();
}

void Performance::stop() {
    starting_ = false;
    scheduler_->halt();
    sync();
    cues_.clear();
    effective_.clear();
    timer_.stop();
    Q_EMIT transport();
}

void Performance::panic() {
    starting_ = false;
    scheduler_->panic();
    if (!simulating()) server_->panic();
    sync();
    cues_.clear();
    effective_.clear();
    timer_.stop();
    Q_EMIT transport();
}

void Performance::onState(int s, const QString &fault) {
    const auto old = state_;
    state_ = SchedulerCore::State(s);
    setPerforming(!stopped());
    if (state_ == SchedulerCore::State::Running) starting_ = false;
    else if (old == SchedulerCore::State::Running) { sync(); cues_.clear(); effective_.clear(); timer_.stop(); }
    if (!fault.isEmpty()) Q_EMIT notice(fault);
    if (starting_) tryStart();
    Q_EMIT transport();
}

void Performance::setSimulate(bool on) {
    if (!stopped() || on == simulating()) return;
    if (on) shutDownServer();
    backend_->setSimulate(on);
    Q_EMIT transport();
}

void Performance::bootServer() {
    QString e;
    const QList<DefFile> defs = readDefs(session.registry(), masterFile, &e);
    if (defs.isEmpty()) {
        starting_ = false;
        Q_EMIT notice(QStringLiteral("Cannot start sound: ") + e);
        Q_EMIT transport();
        return;
    }
    server_->boot(config, defs);
}

void Performance::shutDownServer() { server_->shutDown(); }

void Performance::setLookaheadMs(int ms) {
    lookahead_ = std::clamp(ms, 20, 200);
    scheduler_->setLookaheadMs(lookahead_);
}

void Performance::drain() {
    Report r;
    bool waiting = false;
    for (const Cue &c : cues_) waiting |= !c.handled;
    while (scheduler_->take(r)) {
        if (r.kind == Report::Settled) { sync(); session.handle(r); waiting = false; continue; }
        if (!running() && state_ != SchedulerCore::State::Stopped) { session.handle(r); continue; }
        for (const Ack &a : r.acks) if (a.ok) for (auto it = a.revisions.cbegin(); it != a.revisions.cend(); ++it) effective_[it.key()] = r.tick;
        Cue c{std::move(r), false};
        // Automatic edits are shown when they are heard. Plain acknowledgements need not wait.
        if (!waiting && c.report.deltas.empty()) { c.handled = true; session.handle(c.report); }
        else waiting = true;
        cues_.push_back(std::move(c));
    }
    release();
}

void Performance::sync() {
    for (Cue &c : cues_) if (!c.handled) { c.handled = true; session.handle(c.report); }
}

void Performance::release() {
    const qint64 offset = qint64(visualOffsetMs) * 1000000;
    while (!cues_.empty()) {
        const qint64 wait = cues_.front().report.onsetNs + offset - realTime().steadyNs();
        if (wait > 0) { timer_.start(int(wait / 1000000) + 1); return; }
        Cue c = std::move(cues_.front());
        cues_.pop_front();
        if (!c.handled) session.handle(c.report);
        effective_.removeIf([&](auto it) { return it.value() <= c.report.tick; });
        Q_EMIT cue(c.report);
    }
}

}
