// Plays a project offline through the production engine and scsynth, and measures it. Useful for balancing parts.
// render PROJECT TICKS OUT.wav [the only roots to arm, as 0,4,5]
#include "helpers.h"
#include "sc/server.h"
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <cmath>
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc < 4) return 2;
    Registry reg = Registry::builtin();
    QStringList bad;
    reg.loadDirectory(QStringLiteral(DEFS_DIR), &bad, true);
    QFile f(argv[1]);
    QString e;
    if (!f.open(QIODevice::ReadOnly)) return 2;
    auto project = loadProject(f.readAll(), &e);
    if (!project || !bad.isEmpty()) { printf("%s %s\n", qPrintable(e), qPrintable(bad.join("; "))); return 1; }
    if (argc > 4) { const QList<QByteArray> only = QByteArray(argv[4]).split(','); for (int i = 0; i < project->doc.roots.size(); ++i) project->doc.roots[i].armed = only.contains(QByteArray::number(i)); }
    Engine engine;
    Session session(reg);
    session.send = [&](EngineMessage m) { engine.post(std::move(m)); };
    const QStringList problems = session.load(*project);
    if (qEnvironmentVariableIsSet("TOTEMS_LIVE")) session.setFrozen(false);
    while (auto r = engine.settle()) session.handle(*r);
    int wrong = 0;
    for (const QString &p : problems) { printf("problem: %s\n", qPrintable(p)); ++wrong; }
    const auto at = [](double s) { return quint64(std::llround(s * 4294967296.0)); };
    QByteArray score;
    const auto add = [&](double t, const QList<QByteArray> &m) { score += osc::frame(osc::bundle(at(t), m)); };
    QList<QByteArray> defs;
    for (const DefFile &d : readDefs(reg, QStringLiteral(DEFS_DIR "/totems_master_v1.scsyndef"), &e)) defs << osc::encode({"/d_recv", {d.bytes}});
    add(0, defs);
    add(0, sessionSetup());
    engine.start();
    int node = 1000, notes = 0, visits = 0;
    double end = 0;
    for (int t = 0; t < atoi(argv[2]); ++t) {
        const Report r = engine.seal();
        session.handle(r);
        for (const Diagnostic &d : r.diagnostics) { if (++wrong < 10) printf("tick %d: %s\n", t, qPrintable(d.message)); }
        QList<QByteArray> m;
        for (const PlayEvent &ev : r.events) m << encodeVoice(ev, node++);
        notes += int(m.size());
        visits = std::max(visits, r.visits);
        if (!m.isEmpty()) add(0.1 + r.onset, m);
        end = 0.1 + r.onset;
    }
    add(end + 1.5, {osc::encode({"/n_free", {100}})});     // scsynth 3.14.1 crashes on exit with live synths
    QTemporaryDir dir;
    QFile s(dir.filePath("score.osc"));
    if (!s.open(QIODevice::WriteOnly) || s.write(score) != score.size()) return 1;
    s.close();
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(findScsynth(), {"-N", s.fileName(), "_", QFileInfo(argv[3]).absoluteFilePath(), "48000", "WAV", "int16", "-o", "2", "-i", "0", "-a", "128", "-D", "0"});
    if (!p.waitForFinished(60000) || p.exitCode()) { printf("%s\n", p.readAll().constData()); return 1; }
    const QByteArray log = p.readAll();
    if (log.contains("FAILURE")) { printf("%s\n", log.constData()); return 1; }
    QFile w(argv[3]);
    if (!w.open(QIODevice::ReadOnly)) return 1;
    const QByteArray b = w.readAll();
    const qsizetype data = b.indexOf("data") + 8;
    const qint16 *v = reinterpret_cast<const qint16 *>(b.constData() + data);
    const qsizetype n = (b.size() - data) / 2;
    double peak = 0, sq = 0, dc = 0;
    int hot = 0;
    for (qsizetype i = 0; i < n; ++i) { const double x = v[i] / 32768.0; peak = std::max(peak, std::fabs(x)); sq += x * x; dc += x; hot += std::fabs(x) > 0.89; }
    printf("%d notes, busiest %d visits, %.1f s, peak %.3f, rms %.1f dB, dc %.5f, samples at the limiter %.3f%%, problems %d\n", notes, visits, double(n) / 96000, peak, 10 * std::log10(sq / double(n) + 1e-12), dc / double(n), 100.0 * hot / double(n), wrong);
    return wrong ? 1 : 0;
}
