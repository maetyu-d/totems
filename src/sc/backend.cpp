#include "sc/backend.h"
#include <QHostAddress>
#include <QTcpSocket>
#include <cmath>

namespace totems {

using osc::Message;
static constexpr qint64 kMs = 1000000, kSec = 1000000000;
static constexpr qint64 kMaxBacklog = 256 * 1024;

QString serverStateName(ServerState s) {
    switch (s) {
    case ServerState::Offline: return QStringLiteral("Offline");
    case ServerState::Starting: return QStringLiteral("Starting");
    case ServerState::Connecting: return QStringLiteral("Connecting");
    case ServerState::Loading: return QStringLiteral("Loading");
    case ServerState::Ready: return QStringLiteral("Ready");
    case ServerState::Fault: return QStringLiteral("Fault");
    }
    return {};
}

QByteArray encodeVoice(const PlayEvent &e, qint32 node) {
    Message m{QStringLiteral("/s_new"), {e.instrument->def, node, qint32(1), qint32(101), QStringLiteral("out"), 16.0f}};
    for (int i = 0; i < e.instrument->controls.size(); ++i) m.args << e.instrument->controls[i].key << float(e.controls[size_t(i)]);
    return osc::encode(m);
}

QList<QByteArray> sessionSetup() {
    return {osc::encode({QStringLiteral("/g_new"), {qint32(100), qint32(0), qint32(0)}}),
            osc::encode({QStringLiteral("/g_new"), {qint32(101), qint32(0), qint32(100)}}),
            osc::encode({QStringLiteral("/s_new"), {QString::fromLatin1(kMasterDef), qint32(102), qint32(1), qint32(100),
                                                     QStringLiteral("out"), 0.0f, QStringLiteral("inBus"), 16.0f, QStringLiteral("gain"), 0.5f, QStringLiteral("ceiling"), 0.9f}})};
}

ScBackend::ScBackend() = default;
ScBackend::~ScBackend() = default;

void ScBackend::open() {
    socket_ = std::make_unique<QTcpSocket>();
    socket_->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    QObject::connect(socket_.get(), &QTcpSocket::connected, socket_.get(), [this] {
        if (step_ != Step::Connect) return;
        socket_->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        enter(Step::Status, 5 * kSec);
        send(osc::encode({QStringLiteral("/status"), {}}));
        info(ServerState::Loading);
    });
    QObject::connect(socket_.get(), &QTcpSocket::readyRead, socket_.get(), [this] { receive(); });
    QObject::connect(socket_.get(), &QTcpSocket::disconnected, socket_.get(), [this] {
        if (step_ != Step::None && step_ != Step::Connect) failed(QStringLiteral("The sound server closed the connection"));
    });
}

void ScBackend::close() {
    if (socket_ && socket_->state() == QAbstractSocket::ConnectedState) {
        step_ = Step::None;
        // scsynth 3.14.1 crashes in World_Cleanup if synths are alive when it quits, so free everything and let a few blocks pass.
        send(osc::encode({QStringLiteral("/clearSched"), {}}));
        send(osc::encode({QStringLiteral("/n_free"), {qint32(100)}}));
        send(osc::encode({QStringLiteral("/sync"), {++sync_}}));
        if (socket_->state() == QAbstractSocket::ConnectedState) socket_->waitForBytesWritten(200);
        const qint64 until = realTime().steadyNs() + 300 * kMs;
        for (bool synced = false; !synced && realTime().steadyNs() < until && socket_->state() == QAbstractSocket::ConnectedState;) {
            socket_->waitForReadyRead(20);
            QList<QByteArray> packets;
            if (!deframer_.feed(socket_->readAll(), &packets)) break;
            for (const QByteArray &p : std::as_const(packets))
                if (const auto msgs = osc::decode(p))
                    for (const Message &m : *msgs) synced |= m.address == u"/synced" && m.i(0) == sync_;
        }
        QThread::msleep(20);
        if (socket_->state() == QAbstractSocket::ConnectedState) {
            send(osc::encode({QStringLiteral("/quit"), {}}));
            socket_->waitForBytesWritten(200);
        }
    }
    socket_.reset();
}

void ScBackend::connectTo(quint16 port, const QList<DefFile> &defs, int session) {
    const QMutexLocker l(&mail_);
    request_ = Request{true, false, port, defs, {}, session};
}

void ScBackend::drop(const QString &why) {
    const QMutexLocker l(&mail_);
    request_ = Request{false, true, 0, {}, why, 0};
}

void ScBackend::info(ServerState s, const QString &detail) {
    info_.state = s;
    info_.detail = detail;
    if (onInfo) onInfo(info_);
}

void ScBackend::send(const QByteArray &packet) {
    socket_->write(osc::frame(packet));
    socket_->flush();
    if (socket_->bytesToWrite() > kMaxBacklog) failed(QStringLiteral("The sound server stopped accepting data"));
}

void ScBackend::enter(Step s, qint64 timeout) {
    step_ = s;
    deadline_ = realTime().steadyNs() + timeout;
}

void ScBackend::reset() {
    step_ = Step::None;
    stopping_ = panicking_ = false;
    voices_.clear();
    awaitNodes_.clear();
    missed_ = 0;
    deframer_ = {};
    fault_.clear();
    if (socket_ && socket_->state() != QAbstractSocket::UnconnectedState) socket_->abort();
}

// Tear the session down. Everything pending is forgotten; a new child is needed to go on.
void ScBackend::finish(ServerState s, const QString &detail) {
    reset();
    if (s == ServerState::Fault) fault_ = detail;
    info(s, detail);
    if (onKill) onKill(session_);
}

void ScBackend::failed(const QString &why) {
    if (step_ == Step::None) return;
    if (panicking_) finish(ServerState::Offline, {});
    else finish(ServerState::Fault, why);
}

void ScBackend::receive() {
    if (step_ == Step::None) return;         // close() reads its own last replies
    QList<QByteArray> packets;
    if (!deframer_.feed(socket_->readAll(), &packets)) { failed(QStringLiteral("The sound server sent a corrupt message")); return; }
    for (const QByteArray &p : std::as_const(packets)) {
        const auto msgs = osc::decode(p);
        if (!msgs) { failed(QStringLiteral("The sound server sent a malformed message")); return; }
        for (const Message &m : *msgs) {
            if (step_ == Step::None) return;
            message(m);
        }
    }
}

void ScBackend::sendDef() {
    if (def_ < defs_.size()) {
        enter(Step::Def, 5 * kSec);
        send(osc::encode({QStringLiteral("/d_recv"), {defs_[def_].bytes}}));
    } else {
        enter(Step::DefSync, 5 * kSec);
        send(osc::encode({QStringLiteral("/sync"), {++sync_}}));
    }
}

void ScBackend::message(const Message &m) {
    if (m.address == u"/fail") {
        const QString cmd = m.s(0), text = cmd + QStringLiteral(": ") + m.s(1);
        if (step_ != Step::Up) failed(step_ == Step::Def ? QStringLiteral("Loading %1 failed (%2)").arg(defs_.value(def_).name, text) : text);
        else if (cmd == u"/s_new") failed(QStringLiteral("A note could not be created (%1)").arg(m.s(1)));
        // A /n_free that lost the race with the envelope is harmless.
        return;
    }
    if (m.address == u"/status.reply") {
        missed_ = 0;
        info_.cpu = m.number(5).value_or(0);
        const double rate = m.number(8).value_or(m.number(7).value_or(0));
        const bool fresh = std::fabs(rate - info_.sampleRate) > 0.5;
        info_.sampleRate = rate;
        if (step_ == Step::Status) {
            enter(Step::Notify, 5 * kSec);
            send(osc::encode({QStringLiteral("/notify"), {qint32(1)}}));
        } else if (fresh && step_ == Step::Up) info(info_.state, info_.detail);
        return;
    }
    if (m.address == u"/done") {
        if (step_ == Step::Notify && m.s(0) == u"/notify") { def_ = 0; sendDef(); }
        else if (step_ == Step::Def && m.s(0) == u"/d_recv") { ++def_; sendDef(); }
        return;
    }
    if (m.address == u"/synced") {
        const qint32 token = m.i(0).value_or(-1);
        if (stopping_ && token == stopSync_) {
            voices_.clear();
            if (panicking_) finish(ServerState::Offline, {});
            stopping_ = false;
        } else if (step_ == Step::DefSync && token == sync_) {
            awaitNodes_ = {100, 101, 102};
            enter(Step::Nodes, 5 * kSec);
            for (const QByteArray &b : sessionSetup()) send(b);
        } else if (step_ == Step::NodeSync && token == sync_) {
            step_ = Step::Up;
            statusAt_ = now_ + kSec;
            info(ServerState::Ready);
        }
        return;
    }
    if (m.address == u"/n_go") {
        const qint32 id = m.i(0).value_or(-1);
        if (step_ == Step::Nodes) {
            awaitNodes_.remove(id);
            if (awaitNodes_.isEmpty()) { enter(Step::NodeSync, 5 * kSec); send(osc::encode({QStringLiteral("/sync"), {++sync_}})); }
        } else if (auto it = voices_.find(id); it != voices_.end()) it->active = true;
        return;
    }
    if (m.address == u"/n_end") {
        const qint32 id = m.i(0).value_or(-1);
        if (id >= 100 && id <= 102 && step_ == Step::Up) failed(QStringLiteral("The sound server lost its output stage"));
        else voices_.remove(id);
    }
}

void ScBackend::reap(qint64 now) {
    QList<qint32> dead;
    for (auto it = voices_.begin(); it != voices_.end(); ++it) {
        const qint64 end = it->onset + it->dur + 500 * kMs;
        if (now > end && !it->freed) {
            it->freed = true;
            ++info_.leaked;
            if (!info_.overran.contains(it->def)) info_.overran << it->def;
            send(osc::encode({QStringLiteral("/n_free"), {it.key()}}));
            if (step_ != Step::Up) return;          // send() may have ended the session
        } else if (now > end + kSec) dead << it.key();
    }
    for (qint32 id : std::as_const(dead)) voices_.remove(id);
    if (!dead.isEmpty()) info(info_.state, info_.detail);
}

void ScBackend::pump(qint64 now) {
    now_ = now;
    silent_.pump(now);
    if (mail_.tryLock()) {
        Request r;
        std::swap(r, request_);
        mail_.unlock();
        if (r.drop) {
            if (r.why.isEmpty() || panicking_) finish(ServerState::Offline, {});
            else finish(ServerState::Fault, r.why);
        } else if (r.connect) {
            reset();
            session_ = r.session;
            port_ = r.port;
            defs_ = r.defs;
            nextNode_ = 1000;
            info_.leaked = 0;
            info_.overran.clear();
            enter(Step::Connect, 10 * kSec);
            retryAt_ = 0;
            info(ServerState::Connecting);
        }
    }
    if (step_ == Step::None) return;
    if (step_ == Step::Connect && socket_->state() == QAbstractSocket::UnconnectedState && now >= retryAt_) {
        retryAt_ = now + 100 * kMs;
        socket_->connectToHost(QHostAddress(QHostAddress::LocalHost), port_);
    }
    if (step_ != Step::Up && now > deadline_) {
        static const char *const what[] = {"", "accept a connection", "report its status", "register this app", "load the instruments", "finish loading", "create the output stage", "finish starting"};
        failed(QStringLiteral("The sound server did not %1 in time").arg(QLatin1String(what[int(step_)])));
        return;
    }
    if (stopping_ && now > stopDeadline_) {
        failed(QStringLiteral("The sound server did not confirm Stop, so it was shut down"));
        return;
    }
    if (step_ == Step::Up && now >= statusAt_) {
        statusAt_ = now + kSec;
        if (++missed_ > 3) { failed(QStringLiteral("The sound server stopped responding")); return; }
        send(osc::encode({QStringLiteral("/status"), {}}));
    }
    if (step_ == Step::Up) reap(now);
}

bool ScBackend::ready() const { return simulate_ || (step_ == Step::Up && !panicking_ && nextNode_ < 2000000000); }

std::vector<bool> ScBackend::dispatch(const std::vector<PlayEvent> &events, qint64 onset, qint64 offset, qint64 now) {
    if (simulate_) return silent_.dispatch(events, onset, offset, now);
    std::vector<bool> ok;
    QList<QByteArray> notes;
    static const QString durKey = QStringLiteral("dur");
    for (const PlayEvent &e : events) {
        if (step_ != Step::Up || stopping_ || voices_.size() >= limits::voices) { ++dropped_; ok.push_back(false); continue; }
        const double dur = e.control(durKey);
        const qint32 id = nextNode_++;
        voices_.insert(id, {onset, qint64((std::isnan(dur) ? e.instrument->maxLifetime : dur) * 1e9), e.instrument->def});
        notes << encodeVoice(e, id);
        ok.push_back(true);
    }
    if (!notes.isEmpty()) send(osc::bundle(ntpFromUnixNs(onset + offset), notes));
    return ok;
}

void ScBackend::stop(qint64 now) {
    silent_.stop(now);
    if (step_ != Step::Up || stopping_) return;
    stopping_ = true;
    stopDeadline_ = now + 500 * kMs;
    stopSync_ = ++sync_;
    send(osc::encode({QStringLiteral("/clearSched"), {}}));
    if (step_ == Step::Up) send(osc::encode({QStringLiteral("/g_freeAll"), {qint32(101)}}));
    if (step_ == Step::Up) send(osc::encode({QStringLiteral("/sync"), {stopSync_}}));
}

void ScBackend::panic(qint64 now) {
    silent_.stop(now);
    if (step_ == Step::None) return;
    if (step_ != Step::Up || socket_->bytesToWrite() > 0) {   // cannot be reached at once: end the process
        finish(ServerState::Offline, {});
        return;
    }
    panicking_ = true;
    send(osc::encode({QStringLiteral("/n_set"), {qint32(102), QStringLiteral("gain"), 0.0f}}));
    if (step_ != Step::Up) return;
    stopping_ = false;
    stop(now);
    stopDeadline_ = now + 250 * kMs;
}

}
