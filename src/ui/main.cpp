#include "ui/accessible.h"
#include "ui/window.h"
#include <QApplication>
#ifndef Q_OS_WIN
#include <QSocketNotifier>
#include <csignal>
#include <sys/socket.h>
#include <unistd.h>

// Asked to terminate, at logout or from a shell: leave through the event loop, so the sound server is closed too.
static int wake[2] = {-1, -1};
static void onSignal(int) { const char c = 1; (void)!::write(wake[0], &c, 1); }
static void leaveCleanly() {
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, wake)) return;
    auto *n = new QSocketNotifier(wake[1], QSocketNotifier::Read, qApp);
    QObject::connect(n, &QSocketNotifier::activated, qApp, [n] { n->setEnabled(false); QCoreApplication::exit(0); });
    for (int s : {SIGTERM, SIGINT, SIGHUP}) std::signal(s, onSignal);
}
#else
static void leaveCleanly() {}
#endif

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("Totems"));
    QApplication::setApplicationName(QStringLiteral("Totems"));
    QApplication::setApplicationVersion(QStringLiteral(TOTEMS_VERSION));
    totems::installAccessibility();
    totems::Window w(totems::standardPaths());
    w.show();
    leaveCleanly();
    w.begin();
    const QStringList args = QApplication::arguments();
    if (args.size() > 1 && !args[1].startsWith(u'-')) w.openFile(args[1]);
    return QApplication::exec();
}
