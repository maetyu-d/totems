// Renders the window offscreen to a PNG, for the guide and for checking the drawing.
// shot OUT.png PROJECT [text scale] [mono|colour] [select|hover|drag|play|add|small|demo]
#include "ui/chooser.h"
#include "ui/window.h"
#include "core/scheme.h"
#include <QApplication>
#include <QDir>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>
using namespace totems;
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir settings;                               // never the real preferences
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QApplication::setOrganizationName("TotemsTest"); QApplication::setApplicationName("Shot");
    const QString state = argc > 5 ? QString(argv[5]) : QStringLiteral("select");
    Window w({QStringLiteral(RESOURCES), settings.path()});
    Canvas *c = w.canvas;
    if (state == "small") w.resize(960, 600);
    w.show();
    if (argc > 3) c->setTextScale(QString(argv[3]).toDouble());
    if (argc > 4) c->setMonochrome(QString(argv[4]) == "mono");
    if (qEnvironmentVariableIsSet("TOTEMS_BLOCKS")) c->setCarved(false);
    if (qEnvironmentVariableIsSet("TOTEMS_QUIET")) c->setQuiet(true);
    if (qEnvironmentVariableIsSet("TOTEMS_FLAT")) c->setRelief(false);
    if (!w.openFile(argv[2], true)) return 1;
    if (state != "demo") c->frame(true);
    const auto at = [&](const QList<int> &p) { return nodeAtPath(c->document(), c->document().roots[0].id, p); };
    const auto pos = [&](const NodeId &id) { const QRectF r = c->screenRect(id); return QPointF(r.x() + std::min(r.width() / 2, 30.0), r.center().y()).toPoint(); };
    if (state == "select" || state == "small") c->select(at({0, 1}));
    if (state == "hover") QTest::mouseMove(c, pos(at({0, 1})));
    if (state == "drag") {
        QTest::mousePress(c, Qt::LeftButton, {}, pos(at({0, 1})));
        QTest::mouseMove(c, pos(at({0, 1})) + QPoint(20, 9));
        QTest::mouseMove(c, pos(at({1})));
    }
    if (state == "add") { c->select(at({1})); c->trigger("new"); }
    if (state == "play" || state == "demo") {
        w.perf.setSimulate(true);
        if (qEnvironmentVariableIsSet("TOTEMS_LIVE")) w.perf.session.setFrozen(false);
        w.perf.play();
        qint64 told = 0;
        double leap = 0, slip = 0, shift = 0, sky = c->skyHour();
        QRectF shade = c->shadowBounds();
        QPointF last = c->sunAt(c->hour());
        const bool trace = qEnvironmentVariableIsSet("TOTEMS_HOUR");
        if (!QTest::qWaitFor([&] {
            const QPointF sun = c->sunAt(c->hour());
            leap = std::max(leap, QLineF(last, sun).length());
            last = sun;
            const QRectF now = c->shadowBounds();
            if (!shade.isEmpty()) slip = std::max({slip, std::abs(now.left() - shade.left()), std::abs(now.right() - shade.right()), std::abs(now.bottom() - shade.bottom())});
            if (trace && !shade.isEmpty() && std::max({std::abs(now.left() - shade.left()), std::abs(now.right() - shade.right()), std::abs(now.bottom() - shade.bottom())}) > 3) std::printf("  tick %lld: shadows from %.0f..%.0f, down to %.0f, to %.0f..%.0f, down to %.0f\n", c->tick(), shade.left(), shade.right(), shade.bottom(), now.left(), now.right(), now.bottom());
            shade = now;
            shift = std::max(shift, std::abs(c->skyHour() - sky));
            sky = c->skyHour();
            if (trace && c->tick() >= told) { std::printf("tick %lld hour %.3f drawn %.3f sun %.0f,%.0f most in a frame: sun %.2f px, shadows %.2f px, sky %.4f\n", c->tick(), c->hour(), c->seenHour(), sun.x(), sun.y(), leap, slip, shift); told += 32; }
            return c->tick() >= std::max(8, qEnvironmentVariableIntValue("TOTEMS_SHOT_TICK"));
        }, 60000)) return 1;
    }
    QApplication::processEvents();
    if (qEnvironmentVariableIsSet("TOTEMS_HOUR")) std::printf("tick %lld hour %.2f\n", c->tick(), c->hour());
    return w.grab().save(argv[1]) ? 0 : 1;
}
