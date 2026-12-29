#include "runtime/scheduler.h"
#include <QAbstractEventDispatcher>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#ifdef Q_OS_WIN
#include <windows.h>
#include <timeapi.h>
#endif

namespace totems {

void SilentBackend::pump(qint64 now) { std::erase_if(ends_, [now](qint64 e) { return e <= now; }); }

std::vector<bool> SilentBackend::dispatch(const std::vector<PlayEvent> &events, qint64 onset, qint64, qint64) {
    std::vector<bool> ok;
    for (const PlayEvent &e : events) {
        if (ends_.size() >= size_t(limits::voices)) { ++dropped_; ok.push_back(false); continue; }
        const double dur = e.control(QStringLiteral("dur"));
        ends_.push_back(onset + qint64((std::isnan(dur) ? e.instrument->maxLifetime : dur) * 1e9));
        ok.push_back(true);
    }
    return ok;
}

bool SchedulerCore::start() {
    if (state_ != State::Stopped || !backend_ || !backend_->ready() || !backend_->idle()) return false;
    while (auto r = engine.settle()) if (publish) publish(std::move(*r));
    engine.start();
    const qint64 now = time_.steadyNs();
    originNs_ = now + std::max<qint64>(100000000, lookaheadNs_ + 10000000);
    offsetNs_ = lastOffsetNs_ = time_.systemNs() - now;
    lastStepNs_ = now;
    state_ = State::Running;
    return true;
}

void SchedulerCore::stop() {
    if (state_ != State::Running) return;
    engine.stop();
    if (backend_) backend_->stop(time_.steadyNs());
    state_ = State::Stopping;
}

void SchedulerCore::panic() {
    engine.stop();
    if (backend_) backend_->panic(time_.steadyNs());
    state_ = State::Stopping;
}

void SchedulerCore::fault(const QString &why) {
    engine.stop();
    if (backend_ && state_ != State::Fault) backend_->panic(time_.steadyNs());
    fault_ = why;
    state_ = State::Fault;
}

bool SchedulerCore::checkClocks() {
    const qint64 now = time_.steadyNs(), offset = time_.systemNs() - now;
    const bool jumped = std::llabs(offset - lastOffsetNs_) > 50000000;
    const bool slept = now - lastStepNs_ > 2000000000;
    lastOffsetNs_ = offset;
    lastStepNs_ = now;
    if (!jumped && !slept) return true;
    fault(slept ? QStringLiteral("The computer slept or stalled, so playback stopped") : QStringLiteral("The system clock jumped, so playback stopped"));
    return false;
}

void SchedulerCore::tick() {
    const auto onsetNs = [&](quint64 ahead) { return originNs_ + qint64(std::llround(engine.clock().onset(ahead) * 1e9)); };
    const qint64 begin = time_.steadyNs(), due = onsetNs(0);
    // Follow slow drift between the clocks by at most 0.1 ms a tick. Only the timetag moves, never the deadline.
    offsetNs_ += std::clamp<qint64>(time_.systemNs() - begin - offsetNs_, -100000, 100000);
    Report r;
    if (due - begin < kMinLeadNs) {
        r = engine.seal(true);
        while (onsetNs(0) - begin < kMinLeadNs) { engine.skip(1); ++r.omitted; }
        stats_.omitted += r.omitted;
    } else {
        r = engine.seal(false);
        const qint64 now = time_.steadyNs();
        stats_.minLeadNs = std::min(stats_.minLeadNs, due - now);
        if (due - now < kMinLeadNs) {            // evaluation itself ran out of time
            engine.dropProposals();
            r.coming = engine.coming();
            r.events.clear();
            r.admitted.clear();
            r.late = true;
            r.omitted = 1;
            ++stats_.omitted;
        } else if (!r.events.empty()) {
            r.admitted = backend_->dispatch(r.events, due, offsetNs_, now);
        }
    }
    ++stats_.ticks;
    stats_.dropped = backend_->dropped();
    if (stats_.dispatchNs.size() >= 65536) stats_.dispatchNs.erase(stats_.dispatchNs.begin(), stats_.dispatchNs.begin() + 32768);
    stats_.dispatchNs.push_back(time_.steadyNs() - begin);
    r.onsetNs = due;
    if (publish && !publish(std::move(r))) fault(QStringLiteral("The display stopped keeping up, so playback stopped"));
}

qint64 SchedulerCore::step() {
    const qint64 now = time_.steadyNs();
    if (backend_) {
        backend_->pump(now);
        if (const QString f = backend_->fault(); !f.isEmpty() && state_ != State::Fault) fault(f);
        else if (f.isEmpty() && state_ == State::Fault && backend_->ready() && backend_->idle()) { fault_.clear(); state_ = State::Stopped; }
        if (state_ == State::Stopping && backend_->idle()) state_ = State::Stopped;
    }
    if (state_ != State::Running) {
        while (auto r = engine.settle()) if (publish) publish(std::move(*r));
        return now + 2000000;
    }
    if (!checkClocks()) return now;
    while (state_ == State::Running) {
        const qint64 deadline = originNs_ + qint64(std::llround(engine.clock().onset() * 1e9)) - lookaheadNs_;
        if (time_.steadyNs() < deadline) return deadline;
        tick();
    }
    return now;
}

Scheduler::Scheduler(std::unique_ptr<Backend> backend, QObject *parent) : QThread(parent), backend_(std::move(backend)) {
    setStackSize(8 * 1024 * 1024);
}

Scheduler::~Scheduler() {
    quit_ = true;
    wait();
}

bool Scheduler::post(EngineMessage m) { return inbox_.push(std::move(m)); }

SchedulerStats Scheduler::stats() {
    wantStats_ = true;
    for (int i = 0; i < 1000 && wantStats_ && isRunning(); ++i) QThread::msleep(1);
    return statsCopy_;
}

void Scheduler::run() {
#ifdef Q_OS_WIN
    timeBeginPeriod(1);
#endif
    SchedulerCore core(realTime());
    core.setBackend(backend_.get());
    bool woke = false;
    core.publish = [&](Report r) { woke = true; return reports_.push(std::move(r)); };
    backend_->open();
    auto last = SchedulerCore::State::Stopped;
    while (!quit_) {
        if (panic_.exchange(false)) core.panic();
        EngineMessage m;
        while (inbox_.pop(m)) core.engine.post(std::move(m));
        const int req = request_.exchange(0);
        core.setLookaheadMs(lookahead_);
        if (req & kStop) core.stop();
        if (req & kStart) core.start();
        QAbstractEventDispatcher::instance()->processEvents(QEventLoop::AllEvents);
        const qint64 deadline = core.step();
        voices_ = backend_->voices();
        dropped_ = core.stats().dropped;
        omitted_ = core.stats().omitted;
        if (wantStats_) { statsCopy_ = core.stats(); wantStats_ = false; }
        if (core.state() != last) {
            last = core.state();
            state_ = last;
            Q_EMIT stateChanged(int(last), core.faultText());
        }
        if (woke) { woke = false; Q_EMIT reportsReady(); }
        // Wait toward the absolute deadline in slices of at most 1 ms so replies and Panic are seen promptly.
        const qint64 now = realTime().steadyNs();
        const qint64 wait = std::min<qint64>(deadline - now, last == SchedulerCore::State::Running ? 1000000 : 3000000);
        if (wait > 0) std::this_thread::sleep_for(std::chrono::nanoseconds(wait));
    }
    core.stop();
    backend_->close();
#ifdef Q_OS_WIN
    timeEndPeriod(1);
#endif
}

}
