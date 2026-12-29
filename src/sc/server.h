// Owns the scsynth child on a control thread, and joins it to the backend (spec §6, §8).
#pragma once
#include "sc/backend.h"
#include <QObject>
#include <QProcess>
#include <QThread>

namespace totems {

struct ServerConfig {
    QString program;                // empty: search
    QString device;                 // empty: system default output
};
QString findScsynth(const QString &saved = {});
// Reads every compiled definition the registry and the master need. Problems are reported per file.
QList<DefFile> readDefs(const Registry &, const QString &masterFile, QString *error);

class ServerProcess final : public QObject {
    Q_OBJECT
public:
    ServerProcess(ScBackend *b) : backend_(b) {}
public Q_SLOTS:
    void boot(const totems::ServerConfig &c, const QList<totems::DefFile> &defs);
    void terminate();               // now; never waits for the server's cooperation
    void terminateSession(int session);
    void terminateIn(int ms);
    void quit();                    // reap before the application leaves
Q_SIGNALS:
    void log(const QString &line);
    void booted(const QString &version, qint64 pid);
private:
    void launch();
    void exited();
    ScBackend *backend_;
    std::unique_ptr<QProcess> child_;
    ServerConfig config_;
    QList<DefFile> defs_;
    int attempts_ = 0, generation_ = 0;
    bool portClash_ = false;
};

class Server final : public QObject {
    Q_OBJECT
public:
    explicit Server(ScBackend *backend, QObject *parent = nullptr);
    ~Server() override;
    void boot(const ServerConfig &, const QList<DefFile> &);
    void shutDown();                // deliberate, silent
    void panic();                   // the independent half of Panic: the child dies even if the scheduler is stuck
    const ServerInfo &info() const { return info_; }
    QString logText() const { return log_; }
    qint64 pid() const { return pid_; }
    QString version() const { return version_; }
Q_SIGNALS:
    void changed();
private:
    ScBackend *backend_;
    QThread control_;
    ServerProcess *process_;
    ServerInfo info_;
    QString log_, version_;
    qint64 pid_ = 0;
};

}
Q_DECLARE_METATYPE(totems::ServerConfig)
Q_DECLARE_METATYPE(totems::ServerInfo)
