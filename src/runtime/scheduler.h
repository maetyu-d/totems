// The dispatch loop: absolute deadlines, late ticks, stop and fault handling (spec §6).
#pragma once
#include "runtime/engine.h"
#include <QThread>
#include <atomic>
#include <functional>
#include <memory>

namespace totems {

// Bounded single-producer/single-consumer queue.
template <class T, size_t N> class Ring {
public:
    bool push(T v) {
        const size_t h = head_.load(std::memory_order_relaxed), n = (h + 1) % N;
        if (n == tail_.load(std::memory_order_acquire)) return false;
        items_[h] = std::move(v);
        head_.store(n, std::memory_order_release);
        return true;
    }
    bool pop(T &out) {
        const size_t t = tail_.load(std::memory_order_relaxed);
        if (t == head_.load(std::memory_order_acquire)) return false;
        out = std::move(items_[t]);
        items_[t] = T();
        tail_.store((t + 1) % N, std::memory_order_release);
        return true;
    }
private:
    std::array<T, N> items_;
    std::atomic<size_t> head_{0}, tail_{0};
};

// Where admitted events go. Lives on the scheduler thread.
class Backend {
public:
    virtual ~Backend() = default;
    virtual void open() {}                                   // on the scheduler thread
    virtual void close() {}
    virtual void pump(qint64 nowNs) = 0;                     // service I/O; must not block
    virtual bool ready() const = 0;
    virtual bool idle() const = 0;                           // nothing left over from the last stop
    virtual QString fault() const { return {}; }             // non-empty: playback must end
    // Returns which events were given a voice, in order.
    virtual std::vector<bool> dispatch(const std::vector<PlayEvent> &, qint64 onsetNs, qint64 systemOffsetNs, qint64 nowNs) = 0;
    virtual void stop(qint64 nowNs) = 0;
    virtual void panic(qint64 nowNs) = 0;
    virtual int voices() const = 0;
    virtual quint64 dropped() const = 0;
};

// Same limits as the server backend, with lifetimes taken from the declared duration.
class SilentBackend final : public Backend {
public:
    void pump(qint64 now) override;
    bool ready() const override { return true; }
    bool idle() const override { return true; }
    std::vector<bool> dispatch(const std::vector<PlayEvent> &, qint64, qint64, qint64) override;
    void stop(qint64) override { ends_.clear(); }
    void panic(qint64) override { ends_.clear(); }
    int voices() const override { return int(ends_.size()); }
    quint64 dropped() const override { return dropped_; }
private:
    std::vector<qint64> ends_;
    quint64 dropped_ = 0;
};

struct SchedulerStats {
    quint64 ticks = 0, omitted = 0, dropped = 0;
    std::vector<qint64> dispatchNs;                          // work per tick, newest last, bounded
    qint64 minLeadNs = INT64_MAX;
};

// All scheduling decisions, with no thread and an injected clock.
class SchedulerCore {
public:
    enum class State { Stopped, Running, Stopping, Fault };
    explicit SchedulerCore(TimeSource &t) : time_(t) {}
    Engine engine;
    std::function<bool(Report)> publish;                     // false when the consumer is not keeping up
    void setBackend(Backend *b) { backend_ = b; }
    void setLookaheadMs(int ms) { if (state_ != State::Running) lookaheadNs_ = qint64(std::clamp(ms, 20, 200)) * 1000000; }
    bool start();
    void stop();
    void panic();
    void fault(const QString &why);
    // Do everything due now. Returns the steady time of the next deadline.
    qint64 step();
    State state() const { return state_; }
    QString faultText() const { return fault_; }
    const SchedulerStats &stats() const { return stats_; }
    static constexpr qint64 kMinLeadNs = 5000000;
private:
    void tick();
    bool checkClocks();
    TimeSource &time_;
    Backend *backend_ = nullptr;
    State state_ = State::Stopped;
    QString fault_;
    qint64 lookaheadNs_ = 60000000, originNs_ = 0;
    qint64 offsetNs_ = 0, lastOffsetNs_ = 0, lastStepNs_ = 0;
    SchedulerStats stats_;
};

// Runs a SchedulerCore on its own thread and carries messages both ways.
class Scheduler final : public QThread {
    Q_OBJECT
public:
    explicit Scheduler(std::unique_ptr<Backend> backend, QObject *parent = nullptr);
    ~Scheduler() override;
    // UI thread only.
    bool post(EngineMessage m);
    bool take(Report &r) { return reports_.pop(r); }
    void play() { request_ |= kStart; }
    void halt() { request_ |= kStop; }
    void panic() { panic_ = true; }                          // seen within a millisecond even if queues are full
    void setLookaheadMs(int ms) { lookahead_ = ms; }
    SchedulerCore::State state() const { return state_; }
    int voices() const { return voices_; }
    quint64 dropped() const { return dropped_; }
    quint64 omitted() const { return omitted_; }
    SchedulerStats stats();                                  // copy, for soak measurements

Q_SIGNALS:
    void reportsReady();
    void stateChanged(int state, const QString &fault);

protected:
    void run() override;

private:
    enum { kStart = 1, kStop = 2 };
    std::unique_ptr<Backend> backend_;
    Ring<EngineMessage, 1024> inbox_;
    Ring<Report, 1024> reports_;
    std::atomic<int> request_{0}, voices_{0}, lookahead_{60};
    std::atomic<bool> panic_{false}, quit_{false}, wantStats_{false};
    std::atomic<quint64> dropped_{0}, omitted_{0};
    std::atomic<SchedulerCore::State> state_{SchedulerCore::State::Stopped};
    SchedulerStats statsCopy_;
};

}
