// Films a project playing, frame by frame, at 1920 x 1080 and 60 frames a second, however slow the computer is. No sound: see render.cpp.
// film PROJECT TICKS 'COMMAND'     each frame goes to COMMAND's input as raw BGRA
// film PROJECT stills PREFIX       one picture of each shot, without playing
// The picture cuts at every section, from 79% to the whole piece and back. Settings, from the environment:
// FILM_SECTION   ticks in a section, 64 if not given
// FILM_MIDDLE    which totem is in the middle of each section's near shot, counted from 0, as 5,3,3
// FILM_FROM, FILM_TO    film only these sections, from the first up to but not including the second, so that several can be made at once
// FILM_WIDE      1 to begin with the whole piece
// FILM_GROUND    how much ground a near shot shows, 100 if not given; less shows more of the totems
// TOTEMS_LIVE    edits are live
#include "ui/window.h"
#include <QApplication>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>
#include <atomic>
#include <chrono>
#include <cstdio>
using namespace totems;

// Runs like the real clock, but never past the frame being made.
struct FilmClock final : TimeSource {
    static qint64 now() { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    std::atomic<qint64> from{now()}, base{1000000000000}, limit{INT64_MAX};
    qint64 steadyNs() override { return std::min(base + (now() - from), limit.load()); }
    qint64 systemNs() override { return steadyNs() + 1700000000000000000; }
};

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    FilmClock clock;
    replaceRealTime(&clock);
    QApplication app(argc, argv);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QApplication::setOrganizationName("TotemsTest"); QApplication::setApplicationName("Film");
    Window w({QStringLiteral(RESOURCES), settings.path()});
    Canvas *c = w.canvas;
    w.resize(1920, 1080);
    w.show();
    w.resize(1920 + 1920 - c->width(), 1080 + 1080 - c->height());
    QApplication::processEvents();
    if (!w.openFile(argv[1], true)) return 1;
    c->setHelpers(false);
    c->select({});
    const auto setting = [](const char *n, int other) { return qEnvironmentVariableIsSet(n) ? qEnvironmentVariableIntValue(n) : other; };
    const int first = setting("FILM_FROM", 0), beyond = setting("FILM_TO", 1000), length = std::max(1, setting("FILM_SECTION", 64));
    // Where each near shot looks: the totem in the middle, by its place from the left.
    QList<int> middle{5, 3, 3, 3, 5, 4, 4, 4, 3, 5};
    if (qEnvironmentVariableIsSet("FILM_MIDDLE")) { middle.clear(); for (const QString &s : qEnvironmentVariable("FILM_MIDDLE").split(u',')) middle << s.toInt(); }
    const auto shoot = [&](int section) {
        if ((section + setting("FILM_WIDE", 0)) % 2) { c->frame(true); return; }
        const Root &r = c->document().roots[std::min(middle[section % middle.size()], int(c->document().roots.size()) - 1)];
        const QRectF b = c->layoutOf(r.id).bounds().translated(r.x, r.y);
        c->view.zoom = 0.79;
        c->centreOn({b.center().x(), b.bottom() + setting("FILM_GROUND", 100) - 480 / 0.79});
    };
    const auto look = [&] { return c->grab().toImage().convertToFormat(QImage::Format_RGB32); };
    if (look().size() != QSize(1920, 1080)) { std::fprintf(stderr, "the canvas is %d x %d\n", c->width(), c->height()); return 1; }
    if (QString(argv[2]) == "stills") {
        for (int i = 0; i < c->document().roots.size(); ++i) { const Root &r = c->document().roots[i]; const QRectF b = c->layoutOf(r.id).bounds().translated(r.x, r.y); std::printf("%d: %.0f,%.0f %.0f x %.0f\n", i, b.x(), b.y(), b.width(), b.height()); }
        for (const int s : {0, 1, 2, 8}) { shoot(s); look().save(QStringLiteral("%1-%2.png").arg(argv[3]).arg(s)); std::printf("%d: %.3f\n", s, c->view.zoom); }
        return 0;
    }
    int notes = 0;
    qint64 onset = 0;
    QObject::connect(&w.perf, &Performance::cue, &w, [&](const Report &r) { if (!r.tick) onset = r.onsetNs; notes += int(r.events.size()); });
    w.perf.setSimulate(true);
    if (qEnvironmentVariableIsSet("TOTEMS_LIVE")) w.perf.session.setFrozen(false);
    FILE *out = popen(argv[3], "w");
    if (!out) return 1;
    shoot(first);
    w.perf.play();
    const int last = atoi(argv[2]);
    int section = first, frames = 0, made = 0;
    // Cuts go by the frame, so that films of different sections join exactly.
    const double each = length * 60.0 / (c->document().bpm * c->document().tpb) * 60;
    qint64 begun = 0;
    clock.limit = clock.steadyNs();
    const qint64 zero = clock.limit;
    for (qint64 n = 1; n < 60 * 600; ++n) {
        clock.from = FilmClock::now();
        clock.base = clock.limit.load();
        clock.limit = zero + n * 1000000000 / 60;
        while (clock.steadyNs() < clock.limit) QApplication::processEvents(QEventLoop::AllEvents, 1);
        for (const qint64 until = FilmClock::now() + 20000000; FilmClock::now() < until;) { QApplication::processEvents(QEventLoop::AllEvents, 1); QTest::qSleep(1); }      // every timer comes round once more
        if (c->tick() < 0) continue;
        if (c->tick() >= last) break;
        if (!frames) begun = clock.limit;
        int now = 0;
        while (frames >= std::llround((now + 1) * each)) ++now;
        if (now >= beyond) break;
        if (now != section && now >= first) { section = now; shoot(now); std::fprintf(stderr, "section %d at frame %d, %.3f s, tick %lld\n", now, frames, frames / 60.0, (long long)c->tick()); }
        ++frames;
        if (now < first) continue;
        ++made;
        const QImage i = look();
        if (std::fwrite(i.constBits(), 1, size_t(i.sizeInBytes()), out) != size_t(i.sizeInBytes())) return 1;
    }
    const int bad = pclose(out);
    std::fprintf(stderr, "%d frames of %d, %d notes, begun %.4f s after the first onset, %llu ticks left out\n", made, frames, notes, double(begun - onset) / 1e9, w.perf.omitted());
    return bad || w.perf.omitted() ? 1 : 0;
}
