// Joins session, scheduler and sound server, and releases visual cues at their onsets.
#pragma once
#include "runtime/scheduler.h"
#include "runtime/session.h"
#include "sc/server.h"
#include <QTimer>
#include <deque>

namespace totems {

class Performance final : public QObject {
    Q_OBJECT
public:
    explicit Performance(Registry reg, QObject *parent = nullptr);
    ~Performance() override;

    Session session;

    void play();                    // waits for validation and, with sound on, for the server
    void stop();
    void panic();
    void toggle() { running() || starting_ ? stop() : play(); }
    bool running() const { return state_ == SchedulerCore::State::Running; }
    bool starting() const { return starting_; }
    bool stopped() const { return state_ != SchedulerCore::State::Running && state_ != SchedulerCore::State::Stopping; }

    void setSimulate(bool);         // only while stopped
    bool simulating() const { return backend_->simulating(); }
    void bootServer();
    void shutDownServer();
    const ServerInfo &server() const { return server_->info(); }
    QString serverLog() const { return server_->logText(); }
    QString serverVersion() const { return server_->version(); }

    ServerConfig config;
    QString masterFile;
    void setLookaheadMs(int ms);
    int lookaheadMs() const { return lookahead_; }
    int visualOffsetMs = 0;

    // Bring the session fully up to date before a gesture starts.
    void sync();
    // Tick at which this root's last accepted edit is first heard; 0 when already audible.
    quint64 effectiveTick(const NodeId &root) const { return effective_.value(root); }
    int voices() const { return scheduler_->voices(); }
    quint64 dropped() const { return scheduler_->dropped(); }
    quint64 omitted() const { return scheduler_->omitted(); }
    SchedulerStats stats() { return scheduler_->stats(); }

Q_SIGNALS:
    void cue(const totems::Report &);   // at the moment it should be seen
    void transport();                   // running state, tempo or server changed
    void notice(const QString &);

private:
    struct Cue { Report report; bool handled = false; };
    void drain();
    void release();
    void tryStart();
    void onState(int state, const QString &fault);
    ScBackend *backend_;
    std::unique_ptr<Scheduler> scheduler_;
    std::unique_ptr<Server> server_;
    std::deque<Cue> cues_;
    QHash<NodeId, quint64> effective_;
    QTimer timer_;
    SchedulerCore::State state_ = SchedulerCore::State::Stopped;
    bool starting_ = false;
    int lookahead_ = 60;
    ServerState lastServer_ = ServerState::Offline;
};

}
Q_DECLARE_METATYPE(totems::Report)
