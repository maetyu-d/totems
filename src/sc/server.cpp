#include "sc/server.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTimer>

namespace totems {

QString findScsynth(const QString &saved) {
    if (!saved.isEmpty()) return QFileInfo(saved).isExecutable() ? saved : QString();
    if (const QString p = QStandardPaths::findExecutable(QStringLiteral("scsynth")); !p.isEmpty()) return p;
    QStringList places;
#if defined(Q_OS_MACOS)
    for (const QString &base : {QStringLiteral("/Applications"), QDir::homePath() + QStringLiteral("/Applications")})
        places << base + QStringLiteral("/SuperCollider.app/Contents/Resources") << base + QStringLiteral("/SuperCollider/SuperCollider.app/Contents/Resources");
#elif defined(Q_OS_WIN)
    const QDir pf(qEnvironmentVariable("ProgramFiles"));
    QStringList found = pf.entryList({QStringLiteral("SuperCollider*")}, QDir::Dirs, QDir::Name | QDir::Reversed);
    for (const QString &d : found) places << pf.filePath(d);
#else
    places << QStringLiteral("/usr/local/bin") << QStringLiteral("/usr/bin");
#endif
    return QStandardPaths::findExecutable(QStringLiteral("scsynth"), places);
}

QList<DefFile> readDefs(const Registry &reg, const QString &masterFile, QString *error) {
    QList<DefFile> out;
    const auto read = [&](const QString &name, const QString &path) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly) || f.size() > osc::kMaxFrame / 2) { *error = QStringLiteral("%1 is not available (%2)").arg(name, path.isEmpty() ? QStringLiteral("not built") : f.errorString()); return false; }
        const QByteArray b = f.readAll();
        const auto info = readSynthDef(b, error);
        if (!info) { *error = name + QStringLiteral(": ") + *error; return false; }
        if (info->name != name) { *error = QStringLiteral("%1 holds a definition named %2").arg(path, info->name); return false; }
        out << DefFile{name, b};
        return true;
    };
    if (!read(QString::fromLatin1(kMasterDef), masterFile)) return {};
    for (const QString &k : reg.keys()) if (!read(reg.find(k)->def, reg.find(k)->file)) return {};
    return out;
}

void ServerProcess::boot(const ServerConfig &c, const QList<DefFile> &defs) {
    terminate();
    config_ = c;
    defs_ = defs;
    attempts_ = 0;
    launch();
}

void ServerProcess::launch() {
    ++attempts_;
    portClash_ = false;
    const int mine = ++generation_;
    const QString program = findScsynth(config_.program);
    if (program.isEmpty()) { backend_->drop(QStringLiteral("scsynth was not found. Choose it in Settings, or use Simulate")); return; }

    QProcess probe;                 // which version, and which flags does it know?
    probe.setProcessChannelMode(QProcess::MergedChannels);
    probe.start(program, {QStringLiteral("-h")});
    probe.waitForFinished(3000);
    const QString help = QString::fromUtf8(probe.readAll());
    probe.start(program, {QStringLiteral("-v")});
    probe.waitForFinished(3000);
    const QString version = QString::fromUtf8(probe.readAll()).section(u'\n', 0, 0).trimmed();
    if (!help.contains(QStringLiteral("-t ")) || !version.contains(QStringLiteral("scsynth"))) {
        backend_->drop(QStringLiteral("%1 is not a usable scsynth").arg(program));
        return;
    }
    QTcpServer pick;                // ask the system for a free loopback port
    pick.listen(QHostAddress::LocalHost, 0);
    const quint16 port = pick.serverPort();
    pick.close();

    QStringList args = {QStringLiteral("-t"), QString::number(port), QStringLiteral("-B"), QStringLiteral("127.0.0.1"), QStringLiteral("-o"), QStringLiteral("2"),
                        QStringLiteral("-i"), QStringLiteral("0"), QStringLiteral("-a"), QStringLiteral("128"), QStringLiteral("-D"), QStringLiteral("0")};
    if (help.contains(QStringLiteral("-R "))) args << QStringLiteral("-R") << QStringLiteral("0");   // do not advertise on the network
    if (!config_.device.isEmpty()) args << QStringLiteral("-H") << config_.device;
    child_ = std::make_unique<QProcess>();
    child_->setProcessChannelMode(QProcess::MergedChannels);
    connect(child_.get(), &QProcess::readyRead, this, [this] {
        while (child_ && child_->canReadLine()) {
            const QString l = QString::fromUtf8(child_->readLine()).trimmed();
            if (l.contains(QStringLiteral("in use"), Qt::CaseInsensitive) || l.contains(QStringLiteral("failed to open TCP"), Qt::CaseInsensitive)) portClash_ = true;
            if (!l.isEmpty()) Q_EMIT log(l);
        }
    });
    connect(child_.get(), &QProcess::finished, this, [this, mine] { if (mine == generation_) exited(); });
    connect(child_.get(), &QProcess::errorOccurred, this, [this, mine](QProcess::ProcessError e) {
        if (mine == generation_ && e == QProcess::FailedToStart) { generation_++; backend_->drop(QStringLiteral("scsynth could not be started")); }
    });
    Q_EMIT log(QStringLiteral("$ %1 %2").arg(program, args.join(u' ')));
    child_->start(program, args, QIODevice::ReadOnly);
    if (!child_->waitForStarted(3000)) return;
    Q_EMIT booted(version, child_->processId());
    backend_->connectTo(port, defs_, mine);
}

void ServerProcess::exited() {
    ++generation_;
    if (portClash_ && attempts_ < 4) { launch(); return; }
    backend_->drop(portClash_ ? QStringLiteral("No free network port for the sound server") : QStringLiteral("The sound server quit unexpectedly"));
}

void ServerProcess::terminate() {
    ++generation_;
    if (!child_) return;
    child_->disconnect(this);
    if (child_->state() != QProcess::NotRunning) { child_->kill(); child_->waitForFinished(2000); }
    child_.reset();
}

void ServerProcess::terminateSession(int session) { if (session == generation_) terminate(); }

void ServerProcess::terminateIn(int ms) {
    QTimer::singleShot(ms, Qt::PreciseTimer, this, [this, g = generation_] {
        if (g != generation_) return;
        terminate();
        backend_->drop({});
    });
}

void ServerProcess::quit() {
    if (child_ && child_->state() != QProcess::NotRunning) {   // the backend has already sent /quit
        child_->disconnect(this);
        if (!child_->waitForFinished(1500)) terminate();
    }
    child_.reset();
}

Server::Server(ScBackend *b, QObject *parent) : QObject(parent), backend_(b), process_(new ServerProcess(b)) {
    qRegisterMetaType<ServerInfo>();
    qRegisterMetaType<ServerConfig>();
    qRegisterMetaType<QList<DefFile>>("QList<totems::DefFile>");
    process_->moveToThread(&control_);
    connect(&control_, &QThread::finished, process_, &QObject::deleteLater);
    connect(process_, &ServerProcess::log, this, [this](const QString &l) {
        log_ += l + u'\n';
        if (log_.size() > 65536) log_ = log_.right(32768);
    });
    connect(process_, &ServerProcess::booted, this, [this](const QString &v, qint64 pid) { version_ = v; pid_ = pid; });
    backend_->onInfo = [this](const ServerInfo &i) {
        QMetaObject::invokeMethod(this, [this, i] {
            info_ = i;
            if (i.state == ServerState::Offline || i.state == ServerState::Fault) pid_ = 0;
            Q_EMIT changed();
        }, Qt::QueuedConnection);
    };
    backend_->onKill = [p = process_](int session) {
        QMetaObject::invokeMethod(p, [p, session] { p->terminateSession(session); }, Qt::QueuedConnection);
    };
    control_.setObjectName(QStringLiteral("server control"));
    control_.start(QThread::HighPriority);
}

Server::~Server() {
    QMetaObject::invokeMethod(process_, &ServerProcess::quit, Qt::BlockingQueuedConnection);
    control_.quit();
    control_.wait();
}

void Server::boot(const ServerConfig &c, const QList<DefFile> &defs) {
    info_ = {};
    info_.state = ServerState::Starting;
    Q_EMIT changed();
    QMetaObject::invokeMethod(process_, [p = process_, c, defs] { p->boot(c, defs); }, Qt::QueuedConnection);
}

void Server::shutDown() {
    QMetaObject::invokeMethod(process_, &ServerProcess::terminate, Qt::QueuedConnection);
    backend_->drop({});
}

void Server::panic() { QMetaObject::invokeMethod(process_, [p = process_] { p->terminateIn(250); }, Qt::QueuedConnection); }

}
