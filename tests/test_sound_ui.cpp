// The first gesture in the real window with real scsynth.
#include "helpers.h"
#include "ui/window.h"
#include <QApplication>
#include <QSettings>
#include <QTemporaryDir>

#define NEED(cond, why) do { if (!(cond)) { if (REQUIRE_INTEGRATION) QFAIL(why); QSKIP(why); } } while (0)

class TestSoundUi : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void firstGestureWithSound() {
        NEED(!findScsynth().isEmpty(), "scsynth is not installed");
        NEED(QFile::exists(QStringLiteral(RESOURCES "/synthdefs/totems_master_v1.scsyndef")), "the SynthDefs are not built");
        QSettings().setValue("device", qEnvironmentVariable("TOTEMS_TEST_DEVICE"));
        QTemporaryDir data;
        Window w({QStringLiteral(RESOURCES), data.path()});
        w.ask = [](const QString &, const QString &, const QStringList &) { return 1; };
        w.show();
        w.begin();                                                    // as the application starts: Example A, server booting, silent
        Canvas *c = w.canvas;
        c->setFocus();
        QVERIFY(w.perf.stopped());
        QVERIFY2(QTest::qWaitFor([&] { return w.perf.server().state == ServerState::Ready; }, 15000), qPrintable(w.perf.server().detail + w.perf.serverLog()));
        QVERIFY(!w.perf.simulating());
        QList<quint64> heard;
        int voices = 0;
        connect(&w.perf, &Performance::cue, &w, [&](const Report &r) { for (size_t i = 0; i < r.events.size(); ++i) if (r.admitted[i]) heard << r.tick; voices = std::max(voices, w.perf.voices()); });
        const auto at = [&](const QList<int> &p) { return nodeAtPath(c->document(), c->document().roots[0].id, p); };
        const auto pos = [&](const NodeId &id) { const QRectF r = c->screenRect(id); return QPointF(r.x() + 30, r.center().y()).toPoint(); };
        QTest::keyClick(c, Qt::Key_Space);
        QTRY_VERIFY_WITH_TIMEOUT(heard.size() >= 2, 5000);
        const NodeId play = at({0, 1});
        const QPoint from = pos(play), to = pos(at({1}));
        QTest::mousePress(c, Qt::LeftButton, {}, from);
        for (int i = 1; i <= 5; ++i) QTest::mouseMove(c, from + (to - from) * i / 5);
        QTest::mouseRelease(c, Qt::LeftButton, {}, to);
        QCOMPARE(c->document().parent(play), at({1}));
        QTRY_VERIFY(!w.perf.session.dirty(c->document().roots[0].id));
        qsizetype n = heard.size();
        QTRY_VERIFY_WITH_TIMEOUT(heard.size() >= n + 4, 5000);
        for (qsizetype i = n + 1; i < heard.size(); ++i) QCOMPARE(heard[i] % 3, quint64(0));
        QVERIFY(voices > 0);                                          // scsynth itself reported them
        c->trigger("undo");
        QTRY_VERIFY(!w.perf.session.dirty(c->document().roots[0].id));
        n = heard.size();
        QTRY_VERIFY_WITH_TIMEOUT(heard.size() >= n + 3, 5000);
        for (qsizetype i = n + 1; i < heard.size(); ++i) QCOMPARE(heard[i] % 4, quint64(0));
        QTest::keyClick(c, Qt::Key_Space);
        QTRY_VERIFY(w.perf.stopped() && w.perf.voices() == 0);
        QVERIFY(!w.perf.serverLog().contains("late "));
        // Panic, then sound again.
        QTest::keyClick(c, Qt::Key_Space);
        QTRY_VERIFY(w.perf.running());
        QTest::keyClick(c, Qt::Key_Escape);
        QTest::qWait(30);
        QTest::keyClick(c, Qt::Key_Escape);
        QTRY_VERIFY(w.perf.stopped() && w.perf.server().state != ServerState::Ready);
        heard.clear();
        QTest::keyClick(c, Qt::Key_Space);
        QTRY_VERIFY_WITH_TIMEOUT(heard.size() >= 2, 15000);
        w.close();
        QSettings().clear();
    }
    // The acid demo for thirteen bars: every part reaches the server, nothing late, dropped or left behind.
    void acidDemoWithSound() {
        NEED(!findScsynth().isEmpty(), "scsynth is not installed");
        NEED(QFile::exists(QStringLiteral(RESOURCES "/synthdefs/totems_acid_v1.scsyndef")), "the SynthDefs are not built");
        QSettings().setValue("device", qEnvironmentVariable("TOTEMS_TEST_DEVICE"));
        QTemporaryDir data;
        Window w({QStringLiteral(RESOURCES), data.path()});
        w.ask = [](const QString &, const QString &, const QStringList &) { return 1; };
        w.show();
        QVERIFY(w.openFile(QStringLiteral(RESOURCES "/examples/4-acid.totems"), true));
        w.perf.setSimulate(false);
        if (qEnvironmentVariableIsSet("TOTEMS_FLAT")) w.canvas->setRelief(false);
        QSet<QString> parts;
        int notes = 0, refused = 0, voices = 0;
        connect(&w.perf, &Performance::cue, &w, [&](const Report &r) {
            for (size_t i = 0; i < r.events.size(); ++i) { ++notes; refused += !r.admitted[i]; parts << r.events[i].instrument->key; }
            voices = std::max(voices, w.perf.voices());
        });
        w.perf.play();
        QTRY_VERIFY2_WITH_TIMEOUT(w.canvas->tick() >= 208, qPrintable(w.perf.server().detail), 45000);   // into the breakdown, by when every part has played
        qInfo("sent at least %.1f ms ahead, of %d", double(w.perf.stats().minLeadNs) / 1e6, w.perf.lookaheadMs());   // tells our lateness from the server's
        QCOMPARE(parts, (QSet<QString>{"sine", "pad", "kick", "clap", "hat", "acid", "pulse", "noise"}));
        QCOMPARE(refused, 0);
        QCOMPARE(w.perf.omitted(), quint64(0));
        w.perf.stop();
        QTRY_VERIFY(w.perf.stopped() && w.perf.voices() == 0);
        QCOMPARE(w.perf.server().leaked, 0);
        QVERIFY2(!w.perf.serverLog().contains("late ") && !w.perf.serverLog().contains("FAILURE"), qPrintable(w.perf.serverLog()));
        qInfo("%d notes, at most %d voices", notes, voices);
        w.close();
        QSettings().clear();
    }
    // An instrument in the user's own folder: found, sent to the server and heard. TOTEMS_TEST_INSTRUMENT is a manifest's path.
    void importedInstrument() {
        const QFileInfo manifest(qEnvironmentVariable("TOTEMS_TEST_INSTRUMENT"));
        if (!manifest.isFile()) return;                               // optional; see BUILDING.md
        QSettings().setValue("device", qEnvironmentVariable("TOTEMS_TEST_DEVICE"));
        QTemporaryDir data;
        QVERIFY(QDir().mkpath(data.filePath("instruments")));
        for (const QFileInfo &f : manifest.dir().entryInfoList({manifest.completeBaseName() + ".*"}, QDir::Files)) QVERIFY(QFile::copy(f.filePath(), data.filePath("instruments/" + f.fileName())));
        QString why;
        const InstrumentPtr made = Registry::loadPair(manifest.filePath(), &why);
        QVERIFY2(made, qPrintable(why));
        Window w({QStringLiteral(RESOURCES), data.path()});
        w.ask = [](const QString &, const QString &, const QStringList &) { return 1; };
        w.show();
        Project p;
        p.doc = docOf({"(run (when (zmod clock 2) (play " + made->key.toUtf8() + " :freq 330 :dur 0.3)))"});
        QFile f(data.filePath("i.totems"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(saveProject(p)); f.close();
        QVERIFY(w.openFile(f.fileName()));
        QVERIFY2(w.canvas->document().roots[0].armed, qPrintable(w.shownMessage()));
        w.perf.setSimulate(false);
        int notes = 0, voices = 0;
        connect(&w.perf, &Performance::cue, &w, [&](const Report &r) { notes += int(r.events.size()); voices = std::max(voices, w.perf.voices()); });
        w.perf.play();
        QTRY_VERIFY2_WITH_TIMEOUT(notes >= 6, qPrintable(w.perf.server().detail), 15000);
        QVERIFY(voices > 0);
        w.perf.stop();
        QTRY_VERIFY(w.perf.stopped() && w.perf.voices() == 0);
        QCOMPARE(w.perf.server().leaked, 0);
        w.close();
        QSettings().clear();
    }
};
int main(int argc, char **argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QTemporaryDir settings;                               // never the real preferences
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QApplication::setOrganizationName("TotemsTest");
    QApplication::setApplicationName(QStringLiteral("sound-%1").arg(QCoreApplication::applicationPid()));
    TestSoundUi t;
    return QTest::qExec(&t, argc, argv);
}
#include "test_sound_ui.moc"
