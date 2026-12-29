// The carved look: each totem is one piece of material, and its code is cut into it. Only the drawing differs from the
// block look. Aiming, dragging and layout go by layoutOf() in both.
#include "ui/canvas.h"
#include <QPainter>
#include <QPainterPath>
#include <cmath>

namespace totems {

static constexpr double kReach = 46, kNeck = 12;            // world pixels: how far a list's ridges swell out of the totem, or draw in
static constexpr double kCheek = 19;                       // the side of a face
static constexpr double kFar = 0.6;                        // below this zoom, words may be left out

static void fill(QPainter &p, const QRect &r, const QBrush &b) { if (b.style() == Qt::SolidPattern) p.fillRect(r, b.color()); else p.fillRect(r, b); }
static QColor mix(const QColor &a, const QColor &b, int part) {
    const auto f = [part](int x, int y) { return (x * (255 - part) + y * part) / 255; };
    return QColor(f(a.red(), b.red()), f(a.green(), b.green()), f(a.blue(), b.blue()));
}

// ---- Materials ------------------------------------------------------------------------------------------------

enum Grain { Plain, Speckle, Wood, Brushed, Veined };
struct Matter { const char *name; QColor face; Grain grain; const char *sound; };
static const Matter kMatter[] = {
    {"clay", QColor(176, 112, 84), Plain, ""},             // loose pieces
    {"marble", QColor(218, 214, 204), Veined, ""},         // totems that make no sound of their own
    {"basalt", QColor(86, 86, 96), Speckle, "kick"},
    {"limestone", QColor(206, 190, 158), Speckle, "clap"},
    {"copper", QColor(196, 114, 74), Brushed, "hat"},
    {"brass", QColor(208, 164, 62), Brushed, "acid"},
    {"ash", QColor(222, 190, 144), Wood, "sine"},
    {"cedar", QColor(166, 82, 52), Wood, "pulse"},
    {"jade", QColor(96, 146, 126), Veined, "pad"},
    {"flint", QColor(112, 108, 130), Speckle, "noise"},
    {"oak", QColor(156, 116, 72), Wood, nullptr},          // the rest are for imported sounds
    {"slate", QColor(98, 114, 134), Speckle, nullptr},
    {"iron", QColor(132, 126, 122), Brushed, nullptr},
};
static constexpr int kClay = 0, kMarble = 1, kSpare = 10, kKinds = int(std::size(kMatter));

int Canvas::materialFor(const Document &d, const NodeId &root) {
    if (d.at(root).value != u"run" || d.at(root).tag != Tag::Form) return kClay;
    QString sound;
    d.walk(root, [&](const NodeId &, const Node &n) { if (sound.isEmpty() && n.tag == Tag::Instrument) sound = n.value; });
    if (sound.isEmpty()) return kMarble;
    for (int i = 0; i < kSpare; ++i) if (sound == QLatin1String(kMatter[i].sound)) return i;
    uint h = 7;
    for (const QChar c : sound) h = h * 31 + c.unicode();
    return kSpare + int(h % uint(kKinds - kSpare));
}

QString Canvas::materialName(int m) { return QString::fromLatin1(kMatter[std::clamp(m, 0, kKinds - 1)].name); }

int Canvas::materialOf(const NodeId &id, const NodeId &root) const {
    if (const auto it = view.origin.constFind(id); it != view.origin.cend())
        for (int i = 0; i < kKinds; ++i) if (*it == QLatin1String(kMatter[i].name)) return i;
    if (const auto it = made_.constFind(root); it != made_.cend()) return *it;
    return made_.value(doc().rootOf(id), kClay);
}

// Pieces keep the material of the totem they were made in, and those that are worked on grow smooth.
void Canvas::remember(const Document &was, const Document &d) {
    for (const Root &r : d.roots) {
        if (was.sameTree(d, r.id)) continue;
        const int own = materialFor(d, r.id);
        QHash<NodeId, int> from;
        d.walk(r.id, [&](const NodeId &id, const Node &n) {
            if (!was.has(id)) return;
            if (n.value != was.at(id).value && (n.tag == Tag::Number || n.tag == Tag::Form)) {
                qint64 &last = wornAt_[id];
                const qint64 now = realTime().steadyNs();
                if (!last || now - last > 1000000000) view.wear[id] = std::min(view.wear.value(id) + 1, limits::wear);     // a scrub is one touch
                last = now;
            }
            const NodeId old = was.rootOf(id);
            if (old == r.id) return;
            if (!from.contains(old)) from.insert(old, materialFor(was, old));
            if (!view.origin.contains(id)) view.origin.insert(id, materialName(from[old]));
        });
        d.walk(r.id, [&](const NodeId &id, const Node &) { if (view.origin.value(id) == materialName(own)) view.origin.remove(id); });
    }
    view.origin.removeIf([&](auto it) { return !d.has(it.key()); });
    view.wear.removeIf([&](auto it) { return !d.has(it.key()); });
    made_.clear();
    for (const Root &r : d.roots) made_.insert(r.id, materialFor(d, r.id));
}

// ---- Light ----------------------------------------------------------------------------------------------------

// One light for everything: dawn while the music is quiet, day as it fills out, dusk, and night when it is loudest.
Canvas::Light Canvas::light(double hour) const {
    struct Hour { double at; QColor top, low, far, near, turf, bed, tint; double lean, dark; };
    static const Hour hours[] = {
        {0.00, {44, 48, 78}, {196, 124, 98}, {104, 80, 94}, {70, 58, 70}, {146, 114, 78}, {92, 66, 50}, {255, 226, 206}, 1.15, 0.42},
        {0.35, {58, 98, 134}, {126, 156, 168}, {88, 116, 132}, {66, 88, 92}, {126, 134, 82}, {100, 76, 54}, {255, 252, 244}, 0.25, 0.36},
        {0.70, {60, 44, 84}, {198, 92, 62}, {98, 56, 76}, {64, 40, 54}, {128, 84, 58}, {82, 52, 42}, {250, 204, 180}, -1.15, 0.45},
        {1.00, {8, 10, 24}, {24, 32, 58}, {16, 21, 38}, {11, 14, 25}, {46, 54, 62}, {32, 30, 36}, {168, 180, 222}, -0.5, 0.5},
    };
    const double h = std::clamp(calm_ ? 0.3 : hour, 0.0, 1.0);
    int i = 0;
    while (i < 2 && h > hours[i + 1].at) ++i;
    const Hour &a = hours[i], &b = hours[i + 1];
    const double t = std::clamp((h - a.at) / (b.at - a.at), 0.0, 1.0);
    const auto c = [&](const QColor &x, const QColor &y) { const QColor m = mix(x, y, int(255 * t)); const int g = qGray(m.rgb()); return mono_ ? QColor(g, g, g) : m; };
    const auto n = [&](double x, double y) { return x + (y - x) * t; };
    return {c(a.top, b.top), c(a.low, b.low), c(a.far, b.far), c(a.near, b.near), c(a.turf, b.turf), c(a.bed, b.bed), c(a.tint, b.tint),
            n(a.lean, b.lean), n(a.dark, b.dark), std::clamp((h - 0.72) / 0.28, 0.0, 1.0)};
}

void Canvas::listen(const Report &r) {
    for (size_t i = 0; i < r.events.size(); ++i) if (r.admitted[i]) beatLoud_ += r.events[i].control("amp");
    if (r.tick % quint64(std::max(1, doc().tpb))) return;
    loud_ += (beatLoud_ - loud_) * 0.22;                   // a bar or so to come round
    beatLoud_ = 0;
    const double hour = std::clamp(std::log2(1 + loud_) / std::log2(1 + kNight), 0.0, 1.0);
    if (std::abs(hour - goal_) < 0.04) return;             // not for every small change
    goal_ = hour;
    dawn();
}

void Canvas::rest() {
    loud_ = beatLoud_ = goal_ = 0;
    dawn();
}

// Towards the goal at a pace set in beats, so it goes with the tempo: slow to start, slow to stop, and never a jump.
void Canvas::sail(double &hour, double &pace, double goal, double beats) {
    constexpr double most = 0.012, far = 6, turn = 1.5;    // of the way from dawn to night in a beat, and beats to settle and to turn
    for (; beats > 0; beats -= 0.05) {
        const double b = std::min(beats, 0.05);
        pace += (std::clamp((goal - hour) / far, -most, most) - pace) * (1 - std::exp(-b / turn));
        hour += pace * b;
    }
    if (std::abs(goal - hour) < 0.00003 && std::abs(pace) < 0.00003) { hour = goal; pace = 0; }
    hour = std::clamp(hour, 0.0, 1.0);
}

// The sun, the shadows and the sky move in every frame. Drawing every totem in a new light takes longer than a frame, and would
// hold up the notes, so that is made ready a strip at a time, between frames, and shown when it is done.
void Canvas::dawn() {
    if (!carved() || calm_ || dawn_.isActive() || (hour_ == goal_ && seen_ == hour_)) return;
    sailedAt_ = realTime().steadyNs();
    dawn_.start();
}

void Canvas::dawnStep() {
    if (!carved() || calm_ || (hour_ == goal_ && pace_ == 0 && seen_ == hour_)) { dawn_.stop(); strip_ = -1; return; }
    // The sun and the moon move in every frame, by the tempo of this very tick, or by the project's when nothing plays.
    const qint64 t = realTime().steadyNs();
    const double beat = tick_ >= 0 && tickNs_ > 0 ? tickNs_ * std::max(1, doc().tpb) : 60e9 / std::max(1, doc().bpm);
    QRegion changed = heavens();
    sail(hour_, pace_, goal_, std::min(double(t - sailedAt_), 3e7) / beat);     // after a late frame it goes on from where it was, and does not leap to catch up
    sailedAt_ = t;
    if (!isVisible()) return;
    if (stale_) { strip_ = -1; update(); return; }         // the next paint draws it all anyway
    changed += heavens();
    const bool there = hour_ == goal_ && pace_ == 0;
    // Shadows move more slowly than the sun, so they are drawn again once they have moved by a part of a pixel.
    const QPointF cast = slant(hour_) - cast_;
    if (std::max(std::abs(cast.x()), std::abs(cast.y())) * tall_ * view.zoom >= 0.4 || (there && !cast.isNull())) {
        changed += shaded();
        castShadows();
        changed += shaded();
    }
    // And the sky once its colours have moved by the least that can be seen.
    const Light a = light(hour_), b = light(skyHour_);
    const auto apart = [](const QColor &x, const QColor &y) { return std::max({std::abs(x.red() - y.red()), std::abs(x.green() - y.green()), std::abs(x.blue() - y.blue())}); };
    if (std::max({apart(a.top, b.top), apart(a.low, b.low), apart(a.turf, b.turf), apart(a.bed, b.bed), apart(a.far, b.far), apart(a.near, b.near)}) >= 2 || std::abs(a.night - b.night) > 0.01 || (there && hour_ != skyHour_)) {
        skyHour_ = hour_;
        update();
    } else update(changed);
    if (!layered_ || totems_.size() != size() * devicePixelRatioF()) { strip_ = -1; return; }
    constexpr int strips = 10;
    if (strip_ < 0) {
        if (std::abs(seen_ - hour_) < 0.006 && hour_ != goal_) return;
        if (seen_ == hour_) return;
        coming_ = hour_;
        if (next_.size() != totems_.size()) { next_ = QPixmap(totems_.size()); next_.setDevicePixelRatio(devicePixelRatioF()); }
        next_.fill(Qt::transparent);
        strip_ = 0;
        return;
    }
    const Light k = light(coming_), now = light(seen_);
    const QRegion before = clip_;
    tint_ = k.tint;
    lean_ = k.lean;
    {
        const int a = width() * strip_ / strips, b = width() * (strip_ + 1) / strips;
        const QRect part(a, 0, b - a, height());
        clip_ = QRegion(part);
        QPainter q(&next_);
        q.setClipRect(part);
        paintResting(q);
    }
    clip_ = before;
    tint_ = now.tint;
    lean_ = now.lean;
    if (++strip_ < strips) return;
    strip_ = -1;
    std::swap(totems_, next_);
    seen_ = coming_;
    update();
}

QColor Canvas::toneOf(const NodeId &root) const {
    const QColor c = kMatter[materialOf(root, root)].face;
    return mono_ ? QColor(qGray(c.rgb()), qGray(c.rgb()), qGray(c.rgb())) : c;
}

static QColor under(const QColor &c, const QColor &by) { return QColor(c.red() * by.red() / 255, c.green() * by.green() / 255, c.blue() * by.blue() / 255); }

QColor Canvas::faceOf(int material, int depth, bool dim) const {
    QColor c = kMatter[material].face;
    if (mono_) c = QColor(qGray(c.rgb()), qGray(c.rgb()), qGray(c.rgb()));
    c = under(mix(c, Qt::black, std::min(depth, 6) * 15), tint_);
    return dim ? mix(c, mono_ ? QColor(28, 28, 28) : QColor(26, 28, 34), 118) : c;
}

// The colours of the block look, moved apart: no two are alike in brightness, so they differ at dusk, from afar, and to eyes
// that do not tell hues apart. The light tints them only a little.
QColor Canvas::paintOf(Tag tag, const QString &value, bool dim) const {
    QColor c;
    switch (tag) {
    case Tag::Instrument: case Tag::Control: c = QColor(255, 214, 10); break;
    case Tag::Number: c = isIntegerLexeme(value) ? QColor(222, 38, 38) : QColor(56, 172, 246); break;
    default: c = QColor(104, 40, 184);
    }
    if (mono_) c = QColor(qGray(c.rgb()), qGray(c.rgb()), qGray(c.rgb()));
    c = mix(c, under(c, tint_), 90);
    return dim ? mix(c, mono_ ? QColor(28, 28, 28) : QColor(26, 28, 34), 84) : c;
}

// Panels are painted by what the operation does. One inside another of its own kind is a shade darker.
int Canvas::kindOf(const QString &op) {
    static const QHash<QString, int> kinds = [] {
        const QHash<QByteArray, int> by{{"Structure", 0}, {"Functions", 0}, {"Rhythm", 1}, {"Logic", 2}, {"Arithmetic", 3}, {"Lists", 4}, {"Sound", 5}, {"Edits", 6}, {"Totems", 7}};
        QHash<QString, int> k;
        for (const OpInfo &o : operators()) k.insert(QString::fromLatin1(o.name), by.value(o.category, 0));
        return k;
    }();
    return kinds.value(op, 0);
}

QColor Canvas::panelOf(int kind, bool inner, bool dim) const {
    static const QColor paints[] = {{238, 124, 24}, {18, 150, 150}, {70, 156, 66}, {222, 104, 156}, {46, 74, 146}, {132, 58, 22}, {234, 226, 204}, {142, 146, 48}};
    QColor c = paints[std::clamp(kind, 0, int(std::size(paints)) - 1)];
    if (inner) c = mix(c, Qt::black, 52);
    if (mono_) c = QColor(qGray(c.rgb()), qGray(c.rgb()), qGray(c.rgb()));
    c = mix(c, under(c, tint_), 130);
    return dim ? mix(c, mono_ ? QColor(28, 28, 28) : QColor(26, 28, 34), 100) : c;
}

QColor Canvas::inkOn(const QColor &c) {
    const auto lin = [](int v) { const double s = v / 255.0; return s <= 0.03928 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4); };
    const double l = 0.2126 * lin(c.red()) + 0.7152 * lin(c.green()) + 0.0722 * lin(c.blue());
    return l > 0.19 ? QColor(18, 13, 10) : QColor(252, 246, 236);
}

// The face of a material as a small tile, so that grain costs no more than a plain fill.
QBrush Canvas::grainOf(int material, const QColor &face) const {
    const Grain g = kMatter[material].grain;
    if (g == Plain || view.zoom < 0.4) return face;
    const quint64 key = quint64(material) << 32 | face.rgb();
    if (const auto it = grains_.constFind(key); it != grains_.cend()) return *it;
    if (grains_.size() > 400) grains_.clear();
    constexpr int n = 96;
    QImage tile(n, n, QImage::Format_RGB32);
    const auto noise = [](int x, int y) { quint32 h = quint32(x) * 374761393u + quint32(y) * 668265263u; h = (h ^ (h >> 13)) * 1274126177u; return int((h ^ (h >> 16)) % 1000); };
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
        double v = 0;                                      // -1 to 1
        if (g == Speckle) { const int k = noise(x, y); v = k > 965 ? 1 : k < 45 ? -1 : (noise(x / 3, y / 3) - 500) / 1600.0; }
        else if (g == Wood) { const int at = (x + int(std::lround(2 * std::sin(2 * M_PI * y / n)))+ n) % n; v = (noise(at, 5) - 500) / 700.0 + (noise(at / 7, 9) - 500) / 900.0; }
        else if (g == Brushed) v = (noise(3, y) - 500) / 800.0 + (noise(x / 24, y) - 500) / 1500.0;
        else { const double w = std::sin(2 * M_PI * (x + y) / n + 1.6 * std::sin(2 * M_PI * y / n) + 0.9 * std::sin(4 * M_PI * x / n)); v = w > 0.95 ? -1.3 : (noise(x / 2, y / 2) - 500) / 2500.0; }
        const int by = int(std::lround(std::clamp(v, -1.3, 1.0) * 11));
        tile.setPixel(x, y, qRgb(std::clamp(face.red() + by, 0, 255), std::clamp(face.green() + by, 0, 255), std::clamp(face.blue() + by, 0, 255)));
    }
    return *grains_.insert(key, QBrush(QPixmap::fromImage(tile)));
}

// ---- The outline ----------------------------------------------------------------------------------------------

bool Canvas::ridge(const Document &d, const RootLayout &l, int i) {
    const Box &b = l.boxes[size_t(i)];
    if (b.tag != Tag::Number || b.level < 0 || b.style != Box::Atom) return false;
    const Node &up = d.at(d.parent(b.id));
    return up.tag == Tag::Form && up.value == u"list";
}

// From top to bottom, as wide as it is there. A list swells and narrows with its numbers, like turned wood.
std::vector<Canvas::Band> Canvas::outline(const Document &d, const RootLayout &l, int from) const {
    std::vector<Band> out;
    if (l.boxes.empty()) return out;
    const Box &top = l.boxes[size_t(from)];
    const QRectF r = top.rect;
    const bool whole = top.tag == Tag::Form && d.at(top.id).value == u"run";
    double y = r.top();
    for (int i = from + 1; i < top.end; ++i) {
        if (!ridge(d, l, i)) continue;
        const QRectF at = l.boxes[size_t(i)].rect;
        const double v = std::clamp((l.boxes[size_t(i)].level - 0.12) / 0.88, 0.0, 1.0), swell = whole ? -kNeck + (kReach + kNeck) * v : -3 + 13 * v;
        if (at.top() > y + 0.01) out.push_back({QRectF(r.left(), y, r.width(), at.top() - y), -1});
        out.push_back({QRectF(r.left() - swell, at.top(), r.width() + 2 * swell, at.height()), i});
        y = at.bottom();
    }
    if (r.bottom() > y + 0.01) out.push_back({QRectF(r.left(), y, r.width(), r.bottom() - y), -1});
    return out;
}

// ---- Carving --------------------------------------------------------------------------------------------------

// A mask on the side of the totem. The eyes are slits until it sounds, and each sound has its own.
static void paintEye(QPainter &p, const QPointF &c, double s, double open, const QString &sound, const QColor &ink, const QColor &glow) {
    if (open <= 0.02) {
        p.setPen(QPen(ink, std::max(1.0, s * 0.28), Qt::SolidLine, Qt::RoundCap));
        p.drawLine(c - QPointF(s * 0.8, 0), c + QPointF(s * 0.8, 0));
        return;
    }
    const double h = s * (0.35 + 0.65 * open);
    p.setPen(QPen(ink, std::max(1.0, s * 0.2)));
    p.setBrush(glow);
    if (sound == u"acid") { const QPointF q[] = {{c.x() - s, c.y()}, {c.x(), c.y() - h}, {c.x() + s, c.y()}, {c.x(), c.y() + h}}; p.drawPolygon(q, 4); }
    else if (sound == u"pulse" || sound == u"clap") p.drawRect(QRectF(c.x() - s * 0.85, c.y() - h * 0.85, s * 1.7, h * 1.7));
    else if (sound == u"hat" || sound == u"noise") { const QPointF q[] = {{c.x() - s, c.y() - h * 0.7}, {c.x() + s, c.y() - h * 0.7}, {c.x(), c.y() + h}}; p.drawPolygon(q, 3); }
    else p.drawEllipse(c, s, h);
    p.setPen(Qt::NoPen);
    p.setBrush(ink);
    p.drawEllipse(c, s * 0.3, s * 0.3);
    p.setBrush(Qt::NoBrush);
}

double Canvas::sounding(const NodeId &play) const {
    if (calm_ || resting_) return 0;
    const auto it = strikes_.constFind(play);
    return it == strikes_.cend() || it->push <= 0 ? 0 : it->lift / it->push * (0.4 + 0.6 * std::min(1.0, it->push / 11));
}

void Canvas::paintCarved(QPainter &p, const Document &d, const RootLayout &l, QPointF o, double alpha, const NodeId &ghost, bool dim, int from, int depth) const {
    if (l.boxes.empty()) return;
    p.save();
    p.setOpacity(alpha);
    const QRect near = clip_.boundingRect();
    const auto drawn = [&](const QRect &r) { return r.intersects(near) && clip_.intersects(r); };
    const auto at = [&](const QRectF &r) { return px(r.translated(o)); };
    const Box &top = l.boxes[size_t(from)];
    const size_t to = size_t(top.end);
    const bool whole = top.tag == Tag::Form && d.at(top.id).value == u"run";
    const int e = view.zoom >= 0.25 ? std::clamp(int(std::lround(2.2 * view.zoom)), 1, 5) : 0;
    const bool words = !hushed();
    const bool playing = tick_ >= 0 && !calm_ && !dim && !resting_;
    const QColor glow = mono_ ? QColor(255, 255, 255) : QColor(255, 212, 112);
    const std::vector<Band> bands = outline(d, l, from);
    const auto polish = [&](QColor c, const NodeId &id) { const int w = view.wear.value(id); return w ? mix(c, QColor(255, 250, 236), 18 + 9 * w) : c; };
    std::vector<QRect> spans;
    for (const Band &b : bands) spans.push_back(at(b.rect));
    p.setBrushOrigin(at(top.rect).topLeft());

    // The numbers being read, by box.
    QSet<int> read;
    if (playing) for (size_t i = size_t(from); i < to; ++i) if (const Box &b = l.boxes[i]; b.stepped && !b.collapsed) {
        const Node &n = d.at(b.id);
        if (const int k = l.find(n.children.value(tick_ / b.hold % n.children.size())); k >= 0) read.insert(k);
    }

    // Over the kept picture, only what is sounding is drawn: the ridges being read, open mouths with all that is in them, and steps.
    std::vector<char> want(l.boxes.size(), !sounded_);
    QRegion fresh;                                         // what has been filled, and so needs its shading
    if (sounded_) for (size_t i = size_t(from); i < to; ++i) {
        const Box &b = l.boxes[i];
        if (read.contains(int(i))) want[i] = 1;
        if (b.tag == Tag::Form && d.at(b.id).value == u"play" && sounding(b.id) > 0) std::fill(want.begin() + qint64(i), want.begin() + b.end, char(1));
    }

    // The far side, down and to the right.
    const QColor body = faceOf(materialOf(top.id, l.root), 0, dim);
    if (depth > 0 && !sounded_) for (const int s : {depth, depth / 2}) {
        if (s < 1) continue;
        for (const QRect &r : spans) if (const QRect q = r.translated(s, s); drawn(q)) p.fillRect(q, mix(body, Qt::black, s == depth ? 170 : 130));
    }
    // Cheeks, behind the body.
    struct Mask { QPointF left, right; double r; NodeId id; QString sound; QColor face; };
    std::vector<Mask> masks;
    if (whole) for (size_t i = size_t(from); i < to; ++i) {
        const Box &b = l.boxes[i];
        const Node &n = d.at(b.id);
        if (b.tag != Tag::Form || n.value != u"play" || !want[i]) continue;
        const bool folded = b.collapsed || b.rect.height() < 40;
        const double r = folded ? 10 : kCheek, y = b.header.center().y() + (folded ? 0 : b.header.height() * 0.6);
        const QRectF t = top.rect;
        const Mask m{toScreen(o + QPointF(t.left(), y)), toScreen(o + QPointF(t.right(), y)), r * view.zoom, b.id, d.at(n.children.value(0)).value, polish(faceOf(materialOf(b.id, l.root), 0, dim), b.id)};
        const int k = int(std::ceil(m.r * 1.3)) + 3;
        if (!drawn(QRect(int(m.left.x()) - k, int(m.left.y()) - k, int(m.right.x() - m.left.x()) + 2 * k, 2 * k))) continue;
        masks.push_back(m);
    }
    p.setRenderHint(QPainter::Antialiasing);
    if (!sounded_) for (const Mask &m : masks) for (const QPointF &c : {m.left, m.right}) {
        p.setPen(Qt::NoPen);
        p.setBrush(mix(m.face, Qt::black, 150));
        p.drawEllipse(c + QPointF(1, 1) * std::max(1.0, 3 * view.zoom), m.r * 1.25, m.r);
        p.setBrush(mix(m.face, Qt::white, 26));
        p.drawEllipse(c, m.r * 1.25, m.r);
    }
    p.setBrush(Qt::NoBrush);
    p.setRenderHint(QPainter::Antialiasing, false);

    // The body, then what is cut into it, outermost first.
    const QBrush skin = grainOf(materialOf(top.id, l.root), body);
    if (!sounded_) for (size_t i = 0; i < bands.size(); ++i) if (bands[i].box < 0 && drawn(spans[i])) fill(p, spans[i], skin);
    std::vector<int> level(l.boxes.size(), 0);             // how many forms deep
    std::vector<QColor> face(l.boxes.size(), body);
    std::vector<QColor> paint(l.boxes.size());             // under the words, where a piece is painted
    std::vector<double> split(l.boxes.size(), -1);         // how far a groove is filled
    std::vector<int> kind(l.boxes.size(), -1);             // of the panel a piece is in
    std::vector<char> inner(l.boxes.size(), 0);
    const int own = materialOf(top.id, l.root);
    // What is set into the panels is painted over the shading, so that it stays clear.
    const auto coat = [&](const Node &n, const NodeId &id) { return polish(paintOf(n.tag, n.value, dim), id); };
    struct Coat { QRect at; QColor colour; bool round; };
    std::vector<Coat> coats;
    size_t next = 0;                                       // band
    for (size_t i = size_t(from); i < to; ++i) {
        const Box &b = l.boxes[i];
        const Node &n = d.at(b.id);
        const bool first = int(i) == from;
        if (!first && b.parent >= from) { level[i] = level[size_t(b.parent)] + (b.style == Box::Form); face[i] = face[size_t(b.parent)]; kind[i] = kind[size_t(b.parent)]; inner[i] = inner[size_t(b.parent)]; }
        if (b.style == Box::Group) continue;
        const QRect r = at(b.rect);
        const int made = materialOf(b.id, l.root);
        if (ridge(d, l, int(i)) && !first) {
            while (next < bands.size() && bands[next].box != int(i)) ++next;
            if (next >= bands.size()) { next = 0; continue; }
            const bool now = read.contains(int(i));
            const QColor c = now ? glow : polish(mix(faceOf(made, 0, dim), Qt::white, 20), b.id);
            paint[i] = now ? glow : coat(n, b.id);
            face[i] = paint[i];
            const QRect q = spans[next];
            if (!want[i] || !drawn(q)) continue;
            if (sounded_) fresh += q;
            fill(p, q, now ? QBrush(c) : grainOf(made, c));
            const int f = std::max(1, std::min(e ? e : 1, q.height() / 4)), cap = std::max(1, int(std::lround(9 * view.zoom)));
            if (!now) p.fillRect(q.adjusted(cap, 0, -cap, 0), paint[i]);                  // the ends stay bare
            if (q.height() >= 3) {
                if (!now) { const QRect m = q.adjusted(cap, 0, -cap, 0); p.fillRect(QRect(m.x(), m.y(), m.width(), f), mix(paint[i], Qt::white, 90)); p.fillRect(QRect(m.x(), m.y() + m.height() - f, m.width(), f), mix(paint[i], Qt::black, 120)); }
                for (const QRect &s : now ? QList<QRect>{q} : QList<QRect>{QRect(q.x(), q.y(), cap, q.height()), QRect(q.x() + q.width() - cap, q.y(), cap, q.height())}) {
                    p.fillRect(QRect(s.x(), s.y(), s.width(), f), mix(c, Qt::white, 90));
                    p.fillRect(QRect(s.x(), s.y() + s.height() - f, s.width(), f), mix(c, Qt::black, 120));
                }
            }
            continue;
        }
        if (b.style == Box::Form && !(first && whole)) {   // a niche: in shade under its upper edge, lit along the lower
            const int k = kindOf(n.value);
            inner[i] = k == kind[i] && !inner[i];
            kind[i] = k;
            QColor c = polish(panelOf(k, inner[i], dim), b.id);
            const bool voice = n.value == u"play";
            const double open = voice ? sounding(b.id) : 0;
            if (open > 0) c = mix(c, glow, int(235 * open));
            face[i] = c;
            if (!want[i] || !drawn(r)) { if (sounded_ && b.cells > 1 && !b.collapsed && drawn(r)) paintSteps(p, b, r, {c, inkOn(c)}); continue; }
            if (sounded_) fresh += r;
            const int f = std::max(e, r.height() > 5 ? 1 : 0), rim = first || made != own ? std::max(1, int(std::lround(4 * view.zoom))) : 0;
            if (rim) p.fillRect(r, polish(faceOf(made, 0, dim), b.id));                    // loose, or from another totem: its own material shows round it
            p.fillRect(r.adjusted(rim, rim, -rim, -rim), c);
            if (f && r.width() > 3 * f) {
                p.fillRect(QRect(r.x(), r.y(), r.width(), f), mix(c, Qt::black, 125));
                p.fillRect(QRect(r.x(), r.y() + f, f, r.height() - f), mix(c, Qt::black, 95));
                p.fillRect(QRect(r.x() + f, r.y() + r.height() - f, r.width() - f, f), mix(c, Qt::white, 62));
                p.fillRect(QRect(r.x() + r.width() - f, r.y() + f, f, r.height() - 2 * f), mix(c, Qt::white, 36));
            }
            if (view.wear.value(b.id) && words) { const QRect h = at(b.header); p.fillRect(QRect(h.x() + 2 * f, h.y() + 2 * f, h.width() / 2, std::max(1, f / 2)), mix(c, Qt::white, 150)); }
        } else if (first && b.style == Box::Atom) face[i] = body;
        if (!want[i] || !drawn(r)) continue;
        const QColor c = face[i], ink = inkOn(c);
        if (b.style == Box::Atom && b.level >= 0 && b.tag == Tag::Number) {              // a groove with an inlay as long as the number is big
            const QColor in = coat(n, b.id), bed = mix(c, Qt::black, 110);
            const int x = std::max(2 * std::max(1, e), int(std::lround(b.level * r.width())));
            p.fillRect(r, bed);
            p.fillRect(QRect(r.x(), r.y(), r.width(), std::max(1, e)), mix(bed, Qt::black, 90));
            const QRect q(r.x(), r.y() + e, x, std::max(1, r.height() - 2 * e));
            coats.push_back({q, in, false});
            paint[i] = in;
            face[i] = bed;
            split[i] = b.rect.x() + x / view.zoom;         // the words change colour here
        } else if (n.tag == Tag::Hole && words) {
            p.fillRect(r, mix(c, Qt::black, 70));
            face[i] = mix(c, Qt::black, 70);
            p.setPen(QPen(inkOn(face[i]), 1, Qt::DashLine));
            p.drawRect(r.adjusted(1, 1, -2, -2));
        }
        else if (n.tag != Tag::Form && n.tag != Tag::Hole && !b.text.isEmpty()) {
            paint[i] = coat(n, b.id);
            const QRectF s = b.style == Box::Atom ? b.rect.adjusted(2, 1.5, -2, -1.5) : QRectF(b.textX - 6, b.header.y() + 1.5, metrics_->advance(b.text) + 12, b.header.height() - 3);
            const QRect t = at(s);
            const bool name = n.tag != Tag::Number && n.tag != Tag::Control && n.tag != Tag::Instrument;
            coats.push_back({t, paint[i], name});          // names are rounded, so that they are known by shape as well
        }
        if (!b.gap.isNull() && words) { p.setPen(QPen(ink, 1, Qt::DashLine)); p.drawRect(at(b.gap).adjusted(1, 1, -2, -3)); }
        if (b.cells > 1 && !b.collapsed) paintSteps(p, b, r, {c, ink});
    }

    // Hewn round in facets, from the light into the shade.
    if (!spans.empty()) {
        const QRect t = at(top.rect);
        const double side = std::clamp(lean_ / 0.3, -1.0, 1.0);            // 1: all the light is on the left. It goes over by degrees.
        const auto facet = [&](const QRect &r) {
            const int a = t.width() / 10, b = t.width() / 4, x = r.x(), end = r.x() + r.width();
            const auto strip = [&](int from, int to, const QColor &c) { const int f = std::max(from, x), g = std::min(to, end); if (g > f) p.fillRect(QRect(f, r.y(), g - f, r.height()), c); };
            const auto lit = [](double v, int bright, int dark) { return v > 0 ? QColor(255, 246, 226, int(std::lround(bright * v))) : QColor(0, 0, 0, int(std::lround(-dark * v))); };
            strip(x, t.x() + a, lit(side, 46, 92));
            strip(t.x() + a, t.x() + b, lit(side, 20, 44));
            strip(t.x() + t.width() - b, t.x() + t.width() - a, lit(-side, 20, 44));
            strip(t.x() + t.width() - a, end, lit(-side, 46, 92));
        };
        if (sounded_) for (const QRect &r : fresh) facet(r);
        else for (const QRect &r : spans) if (drawn(r)) facet(r);
    }
    // The paint, each piece with a dark edge to part it from the material and from the next.
    for (const Coat &k : coats) {
        const QColor rim = mix(k.colour, Qt::black, 175);
        if (k.round && k.at.height() >= 8) {
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(rim, std::max(1.0, 1.2 * view.zoom)));
            p.setBrush(k.colour);
            const QRectF t = QRectF(k.at).adjusted(0.5, 0.5, -0.5, -0.5);
            p.drawRoundedRect(t, t.height() / 2, t.height() / 2);
            p.setBrush(Qt::NoBrush);
            p.setRenderHint(QPainter::Antialiasing, false);
            continue;
        }
        const int w = k.at.height() >= 8 && k.at.width() >= 6 ? std::max(1, int(std::lround(1.2 * view.zoom))) : 0;
        if (w) p.fillRect(k.at, rim);
        p.fillRect(k.at.adjusted(w, w, -w, -w), k.colour);
    }
    p.setRenderHint(QPainter::Antialiasing);
    for (const Mask &m : masks) {
        const double open = sounding(m.id), s = std::max(m.r * 0.5, open > 0 ? 3.0 : 1.2);
        if (sounded_) for (const int side : {-1, 1}) {        // over the slits in the kept picture
            p.setPen(Qt::NoPen);
            p.setBrush(mix(m.face, Qt::white, 26));
            p.drawEllipse((side < 0 ? m.left : m.right) + QPointF(side * m.r * 0.62, 0), m.r * 0.52, m.r * 0.52);
        }
        for (const int side : {-1, 1}) paintEye(p, (side < 0 ? m.left : m.right) + QPointF(side * m.r * 0.62, 0), s, open, m.sound, inkOn(mix(m.face, Qt::white, 26)), glow);
    }

    // Inscriptions.
    if (words) {
        p.setTransform(QTransform(view.zoom, 0, 0, view.zoom, toScreen(o).x(), toScreen(o).y()));
        p.setFont(metrics_->font);
        for (size_t i = size_t(from); i < to;) {
            const Box &b = l.boxes[i];
            if (b.style != Box::Group && !drawn(at(b.rect).adjusted(-40, -2, 40, 2))) { i = size_t(b.end); continue; }
            const size_t me = i++;
            if (!want[me]) continue;
            if (b.style == Box::Group || (b.text.isEmpty() && !b.foldable) || !drawn(at(b.header.united(b.gap)).adjusted(-2, -2, 2, 2))) continue;
            const Node &n = d.at(b.id);
            const QColor c = inkOn(paint[me].isValid() ? paint[me] : face[me]);
            p.setPen(c);
            const auto write = [&] { for (const QGlyphRun &g : metrics_->glyphs(b.text)) p.drawGlyphRun(QPointF(b.textX, b.header.y() + metrics_->ascent), g); };
            if (split[me] >= 0) {                          // dark on a light inlay, and light on the dark beyond it
                const QColor beyond = inkOn(face[me]);
                const double x = split[me];
                if (x <= b.textX || beyond == c) { p.setPen(beyond); write(); }
                else if (x >= b.textX + metrics_->advance(b.text)) write();
                else for (const bool in : {true, false}) {
                    p.save();
                    p.setClipRect(in ? QRectF(b.rect.x() - 4, b.rect.y(), x - b.rect.x() + 4, b.rect.height()) : QRectF(x, b.rect.y(), b.rect.right() - x + 60, b.rect.height()), Qt::IntersectClip);
                    p.setPen(in ? c : beyond);
                    write();
                    p.restore();
                }
            } else write();
            if (!b.gap.isNull()) for (const QGlyphRun &g : metrics_->glyphs(QStringLiteral("+ add"))) p.drawGlyphRun(QPointF(b.gap.x() + metrics_->pad, b.gap.y() + metrics_->ascent), g);
            if (b.foldable) {
                const double x = b.header.x() + 11, y = b.header.center().y();
                const QPointF down[] = {{x - 4, y - 2.5}, {x + 4, y - 2.5}, {x, y + 3}}, side[] = {{x - 2.5, y - 4}, {x - 2.5, y + 4}, {x + 3, y}};
                p.setPen(Qt::NoPen);
                p.setBrush(c);
                p.drawPolygon(b.collapsed ? side : down, 3);
                p.setBrush(Qt::NoBrush);
            }
            if (const OpInfo *op = n.tag == Tag::Form && !doc().allowEdits ? findOperator(n.value) : nullptr; op && qstrcmp(op->category, "Edits") == 0) {
                p.setPen(QPen(c, 2));
                p.drawLine(QPointF(b.textX - 3, b.header.bottom() - 4), QPointF(b.header.right() - 4, b.header.top() + 4));
            }
        }
    }
    p.restore();
    if (const int g = ghost.isNull() ? -1 : l.find(ghost); g >= 0) {                     // an empty socket
        const QRect r = at(l.boxes[size_t(g)].rect);
        p.fillRect(r, QColor(12, 9, 7, 190));
        p.setPen(QPen(Qt::white, 1, Qt::DotLine));
        p.drawRect(r.adjusted(0, 0, -1, -1));
    }
}

bool Canvas::hushed() const { return carved() && quiet_ && view.zoom < kFar; }

// Everything of this row that a note can change: the ridge right across the totem, and the sides of a mask.
QRectF Canvas::across(const RootLayout &l, const QRectF &part) const {
    if (!carved() || l.boxes.empty()) return part;
    const QRectF b = l.bounds();
    const double out = kReach + 10;
    return QRectF(b.left() - out, part.top() - kCheek, b.width() + 2 * out, part.height() + 2 * kCheek);
}

// ---- Sky and shadow -------------------------------------------------------------------------------------------

void Canvas::paintSky(QPainter &p, const Light &k) const {
    const double foot = height() * 0.9;
    QLinearGradient g(0, 0, 0, foot);
    g.setColorAt(0, k.top);
    g.setColorAt(1, k.low);
    p.fillRect(rect(), g);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    if (k.night > 0) {
        for (int i = 0; i < 90; ++i) {
            const quint32 h = quint32(i + 1) * 2654435761u;
            QColor c(255, 255, 255, int(k.night * (70 + h % 150)));
            p.setBrush(c);
            const double s = 0.6 + (h >> 8) % 10 / 10.0;
            const QPointF at((h >> 5) % 1999 / 1999.0 * width(), (h >> 13) % 997 / 997.0 * height() * 0.62);
            if (!clip_.contains(at.toPoint()) && !clip_.intersects(QRect(at.toPoint() - QPoint(3, 3), QSize(7, 7)))) continue;
            p.drawEllipse(at, s, s);
        }
    }
    p.setBrush(Qt::NoBrush);
    p.setRenderHint(QPainter::Antialiasing, false);
}

static double nightAt(double hour) { return std::clamp((hour - 0.72) / 0.28, 0.0, 1.0); }

// A value over the day, through four of its hours, without a corner.
static double along(double hour, const double (&v)[4]) {
    static const double at[] = {0, 0.35, 0.7, 1};
    const double h = std::clamp(hour, 0.0, 1.0);
    int i = 0;
    while (i < 2 && h > at[i + 1]) ++i;
    const auto slope = [&](int n) { const int a = std::max(0, n - 1), b = std::min(3, n + 1); return (v[b] - v[a]) / (at[b] - at[a]); };
    const double w = at[i + 1] - at[i], t = (h - at[i]) / w, u = t * t, s = u * t;
    return (2 * s - 3 * u + 1) * v[i] + (s - 2 * u + t) * w * slope(i) + (3 * u - 2 * s) * v[i + 1] + (s - u) * w * slope(i + 1);
}

// One arc, and down behind the mesas.
QPointF Canvas::sunAt(double hour) const { return {width() * along(hour, {0.13, 0.42, 0.76, 0.96}), height() * along(hour, {0.56, 0.13, 0.42, 0.8})}; }

// It comes up where the sun did.
QPointF Canvas::moonAt(double hour) const {
    const double n = nightAt(hour);
    return {width() * (0.12 + 0.16 * n), height() * (0.72 - 0.54 * std::sin(n * M_PI / 2))};
}

static constexpr double kHalo = 150, kMoon = 17;

QRegion Canvas::heavens() const {
    const double h = calm_ ? 0.3 : hour_;
    const auto round = [](const QPointF &c, double r) { return QRectF(c.x() - r, c.y() - r, 2 * r, 2 * r).toAlignedRect().adjusted(-1, -1, 1, 1); };
    QRegion out;
    if (nightAt(h) < 1) out += round(sunAt(h), kHalo);
    if (nightAt(h) > 0) out += round(moonAt(h), kMoon);
    return out & rect();
}

void Canvas::paintHeavens(QPainter &p) const {
    const double h = calm_ ? 0.3 : hour_, night = nightAt(h), shine = 1 - night;
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    if (shine > 0) {
        const QPointF sun = sunAt(h);
        // The glow is kept as a picture, for working it out in every frame costs more than all the rest. It has no edge, so whole pixels will do.
        const double s = devicePixelRatioF();
        if (const int side = int(2 * kHalo * s); halo_.width() != side || haloMono_ != mono_) {
            halo_ = QPixmap(side, side);
            halo_.setDevicePixelRatio(s);
            halo_.fill(Qt::transparent);
            haloMono_ = mono_;
            QRadialGradient glow(QPointF(kHalo, kHalo), kHalo);
            glow.setColorAt(0, mono_ ? QColor(228, 228, 228, 110) : QColor(255, 226, 170, 110));
            glow.setColorAt(1, mono_ ? QColor(228, 228, 228, 0) : QColor(255, 210, 150, 0));
            QPainter q(&halo_);
            q.fillRect(QRectF(0, 0, 2 * kHalo, 2 * kHalo), glow);
        }
        p.setOpacity(shine);
        p.drawPixmap(QPointF(std::round((sun.x() - kHalo) * s) / s, std::round((sun.y() - kHalo) * s) / s), halo_);
        p.setOpacity(1);
        p.setBrush(mono_ ? QColor(240, 240, 240, int(255 * shine)) : QColor(255, 232, 182, int(255 * shine)));
        p.drawEllipse(sun, 24, 24);
    }
    if (night > 0) {
        const QPointF moon = moonAt(h);
        QPainterPath disc, bite;
        disc.addEllipse(moon, kMoon, kMoon);
        bite.addEllipse(moon + QPointF(8, -5), 15, 15);
        p.setBrush(mono_ ? QColor(230, 230, 230, int(235 * std::min(1.0, night * 3))) : QColor(226, 230, 240, int(235 * std::min(1.0, night * 3))));
        p.drawPath(disc - bite);
    }
    p.setBrush(Qt::NoBrush);
    p.setRenderHint(QPainter::Antialiasing, false);
}

// Each totem's outline laid over the ground, away from the light.
void Canvas::shapeShadows() {
    shapes_.clear();
    tall_ = 0;
    for (const Root &r : doc().roots) {
        const double up = stood(r.id);
        if (up <= 0) continue;
        NodeId base = r.id;
        for (int i = 0; i < 256 && doc().root(base) && !doc().root(base)->on.isNull(); ++i) base = doc().root(base)->on;
        const Root *b = doc().root(base);
        if (!b) continue;
        Shape shape{b->y + layoutOf(base).bounds().bottom() + 14, up, {}};
        for (const Band &s : outline(doc(), layoutOf(r.id), 0)) shape.bands.push_back(s.rect.translated(r.x, r.y));
        for (const QRectF &s : shape.bands) tall_ = std::max(tall_, (shape.foot - s.top()) * up);
        if (!shape.bands.empty()) shapes_.push_back(std::move(shape));
    }
}

// How far a shadow goes sideways, and down, for every pixel of height.
QPointF Canvas::slant(double hour) {
    const double reach = along(hour, {0.34, 0.2, 0.34, 0.26});
    return {along(hour, {1.15, 0.25, -1.15, -0.5}) * reach, reach};
}

// Every row of a shadow is a row of its totem, moved sideways. So it is worked out row by row, which takes a small part of the time
// that filling the outlines does, and it can be done in every frame.
void Canvas::castShadows() {
    cast_ = slant(calm_ ? 0.3 : hour_);
    const double lean = cast_.x(), reach = cast_.y();
    const double s = devicePixelRatioF(), zoom = view.zoom;
    QRectF all;
    for (const Shape &f : shapes_) for (const QRectF &b : f.bands) {
        const double top = (f.foot - b.top()) * f.up, low = (f.foot - b.bottom()) * f.up;
        const double x0 = std::min(top, low) * lean, x1 = std::max(top, low) * lean;
        all |= QRectF(QPointF(b.left() + std::min(x0, x1), f.foot + low * reach), QPointF(b.right() + std::max(x0, x1), f.foot + top * reach));
    }
    shadow_ = all.isEmpty() ? QRectF() : QRectF(toScreen(all.topLeft()), toScreen(all.bottomRight()));
    const QRect on = (shadow_ & QRectF(rect())).toAlignedRect().adjusted(-1, -1, 1, 1) & rect();
    shadeAt_ = on.topLeft();
    if (shadow_.isEmpty() || on.isEmpty()) { shade_ = {}; return; }
    const QSize size(int(std::ceil(on.width() * s)), int(std::ceil(on.height() * s)));
    if (shade_.size() != size) shade_ = QImage(size, QImage::Format_ARGB32_Premultiplied);
    shade_.setDevicePixelRatio(s);
    const double dark = light(hour_).dark;
    QRgb tone[256];
    for (int i = 0; i < 256; ++i) tone[i] = qPremultiply(mono_ ? qRgba(5, 5, 5, int(i * dark)) : qRgba(4, 4, 14, int(i * dark)));
    constexpr int fine = 3;                                // looks at each row, for soft edges
    const int w = size.width();
    std::vector<float> edge(size_t(w) + 2);
    std::vector<std::pair<double, double>> spans;
    std::vector<int> at;                                   // the band each shape has come to. Further down is higher up the totem.
    for (const Shape &f : shapes_) at.push_back(int(f.bands.size()) - 1);
    for (int row = 0; row < size.height(); ++row) {
        std::fill(edge.begin(), edge.end(), 0.f);
        bool any = false;
        for (int k = 0; k < fine; ++k) {
            const double y = ((row + (k + 0.5) / fine) / s + on.y() - view.panY) / zoom;
            spans.clear();
            for (size_t i = 0; i < shapes_.size(); ++i) {
                const Shape &f = shapes_[i];
                const double h = (y - f.foot) / reach, was = f.foot - h / f.up;
                while (at[i] >= 0 && was < f.bands[size_t(at[i])].top()) --at[i];
                if (h < 0 || at[i] < 0 || was >= f.bands[size_t(at[i])].bottom()) continue;
                const QRectF &b = f.bands[size_t(at[i])];
                const auto px = [&](double x) { return std::clamp(((x + h * lean) * zoom + view.panX - on.x()) * s, 0.0, double(w)); };
                const double a = px(b.left()), z = px(b.right());
                if (z > a) spans.push_back({a, z});
            }
            if (spans.empty()) continue;
            any = true;
            std::sort(spans.begin(), spans.end());         // where shadows meet they do not darken twice
            const auto turn = [&](double x, float by) { const int n = int(x); const float part = float(x - n); edge[size_t(n)] += by * (1 - part); edge[size_t(n) + 1] += by * part; };
            double a = spans[0].first, z = spans[0].second;
            for (const auto &[l, r] : spans) { if (l > z) { turn(a, 1); turn(z, -1); a = l; } z = std::max(z, r); }
            turn(a, 1);
            turn(z, -1);
        }
        QRgb *out = reinterpret_cast<QRgb *>(shade_.scanLine(row));
        if (!any) { std::fill(out, out + w, 0u); continue; }
        float cover = 0;
        for (int x = 0; x < w; ++x) { cover += edge[size_t(x)]; out[x] = tone[std::clamp(int(cover * (255.f / fine) + 0.5f), 0, 255)]; }
    }
}

// The ground that shadows lie on. They do not lie on the sky.
QRegion Canvas::shaded() const { return earth() & (shadow_ & QRectF(rect())).toAlignedRect().adjusted(-1, -1, 1, 1); }

QRegion Canvas::earth() const {
    QRegion below;
    for (const Ground &g : ground()) {
        const auto side = [&](double x) { return int(std::lround(std::clamp(toScreen(QPointF(x, 0)).x(), -9.0, width() + 9.0))); };
        const int top = int(std::lround(std::clamp(toScreen(QPointF(0, g.y)).y(), 0.0, height() + 9.0)));
        below += QRect(side(g.from), top, side(g.to) - side(g.from), height() - top) & rect();
    }
    return below;
}

// Land and shadows.
void Canvas::paintEarth(QPainter &p, const Light &k) const {
    paintLand(p, &k);
    const QRegion ground = shaded() & clip_;
    if (ground.isEmpty() || shade_.isNull()) return;
    p.save();
    p.setClipRegion(ground, p.hasClipping() ? Qt::IntersectClip : Qt::ReplaceClip);
    p.drawImage(shadeAt_, shade_);
    p.restore();
}

// At rest the totems only change with the view, the hour and themselves, so a picture of them is kept, and a note repaints no
// more than the rows it is heard in. The sky, the sun, the land and the shadows behind them are drawn every time.
void Canvas::paintResting(QPainter &q) {
    resting_ = true;
    for (const NodeId &id : std::as_const(view.zOrder))
        if (const Root *r = doc().root(id)) {
            if (const auto moved = handled(id)) paintRoot(q, *r, *moved, true);
            else paintRoot(q, *r, layoutOf(id), false);
        }
    resting_ = false;
}

void Canvas::paintScene(QPainter &p) {
    const bool moving = slide_.at || !parts_.isEmpty() || rising();
    const bool lifted = (mode_ == Mode::Drag || mode_ == Mode::Pickup) && !copy_;
    const Scene want{size(), devicePixelRatioF(), view.zoom, view.panX, view.panY, calm_, mono_, hushed(), doc().rootOf(selected_), doc().rootOf(over_), lifted ? carried_ : NodeId()};
    const QRegion all = clip_;
    const double s = devicePixelRatioF();
    const auto show = [&](const QPixmap &from, const QRegion &part) { for (const QRect &r : part) p.drawPixmap(QRectF(r), from, QRectF(r.x() * s, r.y() * s, r.width() * s, r.height() * s)); };
    const bool anew = moving || stale_ || !(want == scene_);
    const qint64 t = realTime().steadyNs();
    bool make = !layered_ && t - anewAt_ > 80000000;
    if (anew) {
        make = t - anewAt_ > 150000000;                    // not while the view is on the move, for every frame would make it again
        layered_ = false;
        anewAt_ = t;
        scene_ = want;
        stale_ = moving;
        seen_ = skyHour_ = hour_;
        strip_ = -1;
        shapeShadows();
        castShadows();
        if (!(QRegion(rect()) - all).isEmpty()) update();
    }
    const Light k = light(seen_);
    tint_ = k.tint;
    lean_ = k.lean;
    if (make) {
        if (totems_.size() != size() * s) totems_ = QPixmap(size() * s);
        totems_.setDevicePixelRatio(s);
        totems_.fill(Qt::transparent);
        clip_ = QRegion(rect());
        { QPainter q(&totems_); paintResting(q); }
        clip_ = all;
        layered_ = true;
    }
    const Light behind = light(skyHour_);
    if (const QRegion sky = all - earth(); !sky.isEmpty()) {                             // not where the ground hides it
        p.save();
        p.setClipRegion(sky, Qt::ReplaceClip);
        paintSky(p, behind);
        if (sky.intersects(heavens())) paintHeavens(p);
        p.restore();
    }
    paintEarth(p, behind);
    if (layered_) {                                        // only where there is something on it: Qt spreads large blends over every core, which the sound server needs too
        QRegion filled;
        for (const Root &r : doc().roots) filled += px((handled(r.id) ? handled(r.id)->bounds() | layoutOf(r.id).bounds() : layoutOf(r.id).bounds()).translated(r.x, r.y).adjusted(-90, -60, 170, 60)).adjusted(-12, -12, 12, 12);
        show(totems_, all & filled);
    }
    else paintResting(p);
    // Whatever is sounding or being read, over its own bed.
    if ((tick_ >= 0 || !strikes_.isEmpty()) && !calm_ && !moving) {
        sounded_ = true;
        for (const NodeId &id : std::as_const(view.zOrder))
            if (const Root *r = doc().root(id); r && r->armed) {
                const RootLayout &l = layoutOf(id);
                if (clip_.intersects(px(l.bounds().translated(r->x, r->y).adjusted(-60, -4, 60, 4)))) paintCarved(p, doc(), l, QPointF(r->x, r->y), 1, lifted ? carried_ : NodeId(), false, 0, 0);
            }
        sounded_ = false;
    }
    paintRoots(p);
    for (const NodeId &id : std::as_const(view.zOrder))
        if (const Root *r = doc().root(id)) { const auto moved = handled(id); paintMarks(p, *r, moved ? *moved : layoutOf(id), {}); }
}

}
