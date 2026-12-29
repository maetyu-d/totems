#include "ui/canvas.h"
#include "core/scheme.h"
#include "ui/accessible.h"
#include "ui/chooser.h"
#include "ui/navigator.h"
#include <QAccessible>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <cmath>

namespace totems {

static const QColor kCanvas(0x09, 0x09, 0x09);
static constexpr qint64 kFlashNs = 100000000;
static constexpr qint64 kStrikeNs = 180000000;             // how long a struck block takes to fall back
static constexpr qint64 kSlideNs = 240000000;              // a dropped piece falling into place, and its neighbours with it
static constexpr double kFall = 0.55;                      // the part of that before it lands
static constexpr double kPart = 10, kHeld = 9;             // world pixels: room made at a drop, and height of a carried piece
static constexpr double kPlinth = 14, kApron = 12;         // world pixels: how high, and how far past the totem
static constexpr double kCollar = 10;                      // stone between two totems in a pole
static constexpr qint64 kRunNs = 300000000;                // light going from one totem to another
static constexpr int kFlightBeats = 4;                      // how long a piece takes to go over when nobody called it ahead
static constexpr qint64 kRingNs = 420000000;               // the mark of a landing
static constexpr double kStepLift = 4, kMostLift = 11;     // world pixels

Look lookFor(Tag tag, const QString &value, bool odd, bool mono) {
    if (mono) switch (tag) {
        case Tag::Form: return odd ? Look{QColor(0x5a, 0x5a, 0x5a), Qt::white} : Look{QColor(0xe6, 0xe6, 0xe6), Qt::black};
        case Tag::Control: case Tag::Instrument: return {QColor(0xc4, 0xc4, 0xc4), Qt::black};
        case Tag::Hole: return {kCanvas, Qt::white};
        case Tag::Binding: case Tag::Declaration: case Tag::Reference: return {QColor(0x3a, 0x3a, 0x3a), Qt::white};
        default: return {QColor(0x24, 0x24, 0x24), Qt::white};
    }
    switch (tag) {
    case Tag::Form: return odd ? Look{QColor(0xBD, 0x49, 0x00), Qt::white} : Look{QColor(0xFF, 0x90, 0x00), Qt::black};
    case Tag::Binding: case Tag::Declaration: case Tag::Reference: case Tag::Boolean: case Tag::Target: return {QColor(0x66, 0x34, 0xBD), Qt::white};
    case Tag::Number: return isIntegerLexeme(value) ? Look{QColor(0xC9, 0x16, 0x36), Qt::white} : Look{QColor(0x17, 0x4B, 0xC0), Qt::white};
    case Tag::Instrument: case Tag::Control: return {QColor(0xFF, 0xCF, 0x00), Qt::black};
    default: return {kCanvas, Qt::white};
    }
}
static Look lookOf(const Box &b, const Node &n, bool mono) { return lookFor(n.tag, n.value, b.depth % 2, mono); }

// Solid mixtures: with thousands of blocks in view, blending fills costs more than the rest of the painting.
static QColor mix(const QColor &a, const QColor &b, int part) {
    const auto f = [part](int x, int y) { return (x * (255 - part) + y * part) / 255; };
    return QColor(f(a.red(), b.red()), f(a.green(), b.green()), f(a.blue(), b.blue()));
}
static Look dimmed(const Look &k, bool lying) { const int by = lying ? 90 : 60; return {mix(k.fill, kCanvas, by), mix(k.text, kCanvas, by)}; }

// The shape of one of the supplied sounds, for the free end of its Play header. Imported instruments have none.
static QPolygonF waveOf(const QString &instrument) {
    QPolygonF w;
    if (instrument == u"sine") for (int i = 0; i <= 16; ++i) w << QPointF(i / 16.0, -std::sin(i / 16.0 * 4 * M_PI));
    else if (instrument == u"pulse") w << QPointF(0, 1) << QPointF(0, -1) << QPointF(0.2, -1) << QPointF(0.2, 1) << QPointF(0.5, 1) << QPointF(0.5, -1) << QPointF(0.7, -1) << QPointF(0.7, 1) << QPointF(1, 1);
    else if (instrument == u"acid") w << QPointF(0, 1) << QPointF(0.33, -1) << QPointF(0.33, 1) << QPointF(0.67, -1) << QPointF(0.67, 1) << QPointF(1, -1) << QPointF(1, 1);
    else if (instrument == u"kick") for (int i = 0; i <= 24; ++i) w << QPointF(i / 24.0, -std::sin(std::sqrt(i / 24.0) * 6 * M_PI) * (1 - i / 24.0));
    else if (instrument == u"clap") for (int i = 0; i < 4; ++i) w << QPointF(i * 0.18, 1) << QPointF(i * 0.18, -1) << QPointF(i < 3 ? i * 0.18 + 0.15 : 1, 1);
    else if (instrument == u"hat") w << QPointF(0, 1) << QPointF(0, -1) << QPointF(0.12, 0.2) << QPointF(0.3, 0.7) << QPointF(1, 1);
    else if (instrument == u"pad") for (int i = 0; i <= 16; ++i) w << QPointF(i / 16.0, 1 - 2 * std::sin(i / 16.0 * M_PI));
    else if (instrument == u"noise") { const double y[] = {0.1, -0.7, 0.5, -0.2, 1, -1, 0.3, -0.5, 0.8, -0.9, 0.2, 0.7, -0.4}; for (int i = 0; i < 13; ++i) w << QPointF(i / 12.0, y[i]); }
    return w;
}

Canvas::Canvas(Performance *p, QWidget *parent) : QWidget(parent), perf_(p), metrics_(std::make_unique<Metrics>()) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAccessibleName(QStringLiteral("Totems canvas"));
    setMinimumSize(320, 240);
    dawn_.setInterval(16);
    dawn_.setTimerType(Qt::PreciseTimer);
    connect(&dawn_, &QTimer::timeout, this, &Canvas::dawnStep);
    chooser_ = new Chooser(this);
    nav_ = new Navigator(this);
    chooser_->raise();
    editor_ = new QLineEdit(this);
    editor_->hide();
    editor_->installEventFilter(this);
    editor_->setStyleSheet(QStringLiteral("QLineEdit{background:#fff;color:#000;border:2px solid #000;padding:0 4px;selection-background-color:#FF9000}"));
    connect(chooser_, &Chooser::closed, this, [this] { setFocus(); });
    connect(&perf_->session, &Session::changed, this, &Canvas::refresh);
    connect(&perf_->session, &Session::notice, this, &Canvas::say);
    connect(this, &Canvas::viewChanged, this, &Canvas::placeNavigator);
    connect(perf_, &Performance::cue, this, &Canvas::onCue);
    connect(perf_, &Performance::transport, this, [this] {
        if (perf_->running() || perf_->starting()) return;
        rest();
        if (!flights_.isEmpty() || !rings_.isEmpty()) { flights_.clear(); rings_.clear(); update(); }
        if (tick_ >= 0) { tick_ = -1; update(); }
        if (flash_.isEmpty() && counts_.isEmpty() && live_.isEmpty() && watched_.isEmpty()) return;
        flash_.clear(); strikes_.clear(); counts_.clear(); live_.clear(); liveTick_.clear(); watched_.clear();
        update();
        Q_EMIT statusChanged();
    });
    fade_.setSingleShot(true);
    fade_.setTimerType(Qt::PreciseTimer);
    connect(&fade_, &QTimer::timeout, this, &Canvas::settle);
    hand_.setSingleShot(true);
    hand_.setTimerType(Qt::PreciseTimer);
    connect(&hand_, &QTimer::timeout, this, &Canvas::handle);
    edge_.setInterval(16);
    connect(&edge_, &QTimer::timeout, this, [this] {
        const double d = 9;
        double dx = 0, dy = 0;
        if (cursor_.x() < 24) dx = d; else if (cursor_.x() > width() - 24) dx = -d;
        if (cursor_.y() < 24) dy = d; else if (cursor_.y() > height() - 24) dy = -d;
        view.panX += dx;
        view.panY += dy;
        drop_ = dropAt(toWorld(cursor_));
        update();
    });
    confirm = [this](const QString &q) {
        QMessageBox b(QMessageBox::Question, QStringLiteral("Rebind?"), q, QMessageBox::NoButton, this);
        QPushButton *yes = b.addButton(QStringLiteral("Rebind"), QMessageBox::AcceptRole);
        b.addButton(QMessageBox::Cancel);
        b.exec();
        return b.clickedButton() == yes;
    };
}

Canvas::~Canvas() { forgetAccessibility(this); }

// ---- State ----------------------------------------------------------------------------------------------------

const RootLayout &Canvas::layoutOf(const NodeId &root) const {
    auto it = layouts_.find(root);
    if (it == layouts_.end()) it = layouts_.insert(root, layoutRoot(doc(), root, view.collapsed, *metrics_)), annotate(doc(), reg(), *it);
    return *it;
}

const Box *Canvas::box(const NodeId &id) const {
    const NodeId r = doc().rootOf(id);
    if (r.isNull()) return nullptr;
    const RootLayout &l = layoutOf(r);
    const int i = l.find(id);
    return i < 0 ? nullptr : &l.boxes[size_t(i)];
}

void Canvas::refresh() {
    const Document &d = doc();
    remember(shown_, d);
    stale_ = true;
    if (layouts_.removeIf([&](auto it) { return !d.root(it.key()) || !shown_.sameTree(d, it.key()); }))
        for (const NodeId &id : std::as_const(crossing_)) layouts_.remove(id);
    restack();
    shown_ = d;
    view.zOrder.removeIf([&](const NodeId &id) { return d.rootIndex(id) < 0; });
    for (const Root &r : d.roots) if (!view.zOrder.contains(r.id)) view.zOrder << r.id;
    stood_.removeIf([&](auto it) { return !d.root(it.key()); });
    for (const Root &r : d.roots) if (!stood_.contains(r.id)) stood_.insert(r.id, r.armed ? 1 : 0);   // only a change is seen to happen
    problems_.clear();
    bound_ = resolveBindings(d);
    links_.clear();
    crossing_.clear();
    const auto link = [&](Link::Kind kind, const NodeId &from, const NodeId &to) {
        if (from == to || from.isNull() || to.isNull()) return;
        Link l{kind, from, to};
        if (links_.contains(l)) return;
        int lanes = 0;
        for (const Link &o : std::as_const(links_)) { if (o.kind == kind && o.from == from) l.lane = o.lane; lanes = std::max(lanes, o.lane + 1); }
        if (std::none_of(links_.cbegin(), links_.cend(), [&](const Link &o) { return o.kind == kind && o.from == from; })) l.lane = lanes;
        links_ << l;
    };
    for (const Root &r : d.roots) {
        for (const Diagnostic &x : perf_->session.diagnostics(r.id)) if (!problems_.contains(x.node) || x.error) problems_.insert(x.node, x);
        d.walk(r.id, [&](const NodeId &id, const Node &n) {
            if (n.tag == Tag::Reference && !findBuiltin(n.value) && !bound_.contains(id) && !problems_.contains(id))
                problems_.insert(id, {id, QStringLiteral("Nothing here is named '%1'").arg(n.value), true});
            if (n.tag == Tag::Reference) {
                if (const NodeId from = d.rootOf(bound_.value(id)); !from.isNull() && from != r.id) { crossing_.insert(r.id); link(Link::Shared, from, r.id); }
            } else if (n.tag == Tag::Target) {
                crossing_.insert(r.id);
                const NodeId to = NodeId::fromString(n.value), other = d.has(to) ? d.rootOf(to) : NodeId();
                const QString &op = d.at(d.parent(id)).value;
                if (d.at(other).value != u"run") return;
                if (op == u"heard" || op == u"since") link(Link::Heard, other, r.id); else link(Link::Edits, r.id, other);
            }
        });
    }
    if (!selected_.isNull() && !d.has(selected_)) select({});
    if (!editing_.isNull() && !d.has(editing_)) closeEditor();
    if ((mode_ == Mode::Drag || mode_ == Mode::Pickup) && !copy_ && !d.has(carried_)) cancel();
    if (mode_ == Mode::Drag || mode_ == Mode::Pickup) findWelcomes();
    placeNavigator();
    update();
    Q_EMIT statusChanged();
}

void Canvas::projectLoaded(const ViewState &v, bool fit) {
    cancel();
    layouts_.clear();
    view = v;
    shown_ = {};                                           // another project: nothing in it has been moved or worked on yet
    wornAt_.clear();
    rest();
    hour_ = seen_ = skyHour_ = pace_ = 0;                             // another piece begins at dawn
    selected_ = {};
    refresh();
    if (fit) frame(true);
    update();
    Q_EMIT viewChanged();
}

void Canvas::setTextScale(double s) {
    textScale_ = std::clamp(s, 0.75, 2.0);
    metrics_ = std::make_unique<Metrics>(textScale_);
    layouts_.clear();
    stale_ = true;
    restack();
    update();
}
void Canvas::setMonochrome(bool on) { mono_ = on; chooser_->mono = on; update(); }
void Canvas::setReducedMotion(bool on) { stale_ = true; slide_ = {}; parts_.clear(); calm_ = on; flights_.clear(); rings_.clear(); for (auto &l : lit_) l.clear(); counts_.clear(); flash_.clear(); strikes_.clear(); update(); }

void Canvas::setHelpers(bool on) { helpers_ = on; placeNavigator(); over_ = overMark_ = {}; overQuick_.clear(); update(); }

void Canvas::say(const QString &s) { Q_EMIT message(s); }

bool Canvas::editingText() const { return editor_->isVisible() || chooser_->isVisible(); }

void Canvas::select(const NodeId &id) {
    if (id == selected_) return;
    selected_ = id;
    watched_.clear();
    perf_->session.send(Watch{id});
    if (QAccessible::isActive()) { QAccessibleEvent e(this, QAccessible::Focus); QAccessible::updateAccessibility(&e); }
    update();
    Q_EMIT statusChanged();
}

bool Canvas::run(const QString &label, std::function<EditError(Document &)> fn, const QString &mergeKey) {
    perf_->sync();
    Command c{label, std::move(fn), mergeKey};
    EditError e = perf_->session.apply(c);
    if (!e.isEmpty() && !perf_->session.rebind().isEmpty()) {
        if (!confirm(e + QStringLiteral(". Rebind it to the value found here?"))) { say(QStringLiteral("Nothing was moved")); return false; }
        c.allowRebind = true;
        e = perf_->session.apply(c);
    }
    if (!e.isEmpty()) { say(e); return false; }
    return true;
}

// ---- Geometry -------------------------------------------------------------------------------------------------

QRect Canvas::px(const QRectF &w) const {   // rounding both edges keeps neighbours flush at any zoom
    const QPointF a = toScreen(w.topLeft()), b = toScreen(w.bottomRight());
    const int x = qRound(a.x()), y = qRound(a.y());
    return QRect(x, y, qRound(b.x()) - x, qRound(b.y()) - y);
}

QRectF Canvas::screenRectOf(const NodeId &root, const QRectF &local) const {
    const Root *r = doc().root(root);
    return r ? QRectF(px(local.translated(r->x, r->y))) : QRectF();
}

QRectF Canvas::screenRect(const NodeId &id) const {
    const Box *b = box(id);
    return b ? screenRectOf(doc().rootOf(id), b->header) : QRectF();
}

NodeId Canvas::nodeAt(QPointF s) const {
    const QPointF w = toWorld(s);
    for (qsizetype i = view.zOrder.size(); i-- > 0;) {
        const Root *r = doc().root(view.zOrder[i]);
        if (!r) continue;
        const RootLayout &l = layoutOf(r->id);
        const int k = l.hit(w - QPointF(r->x, r->y));
        if (k >= 0) return l.boxes[size_t(k)].id;
    }
    return {};
}

bool Canvas::hitMark(QPointF w, NodeId *root) const {
    for (qsizetype i = view.zOrder.size(); i-- > 0;) {
        const Root *r = doc().root(view.zOrder[i]);
        if (r && layoutOf(r->id).mark(*metrics_).contains(w - QPointF(r->x, r->y))) { *root = r->id; return true; }
    }
    return false;
}

QRectF Canvas::scrubHandle(const NodeId &id) const {
    if (doc().at(id).tag != Tag::Number) return {};
    const QRectF r = screenRect(id);
    const double w = std::max(8.0, 10 * view.zoom);
    return r.isEmpty() ? r : QRectF(r.right() - w, r.top(), w, r.height());
}

QPointF Canvas::freeSpot(const NodeId &near, double y) const {
    const Root *r = doc().root(near);
    if (!r) return openSpot();
    QRectF want(r->x + layoutOf(near).bounds().width() + 48, y, 180, 60);
    for (bool moved = true; moved;) {
        moved = false;
        for (const Root &o : doc().roots) {
            const QRectF b = layoutOf(o.id).bounds().translated(o.x, o.y).adjusted(-32, -8, 12, 8);
            if (b.intersects(want)) { want.moveLeft(b.right() + 32); moved = true; }
        }
    }
    return want.topLeft();
}

QPointF Canvas::openSpot() const {
    QRectF want(toWorld(QPointF(width() / 2.0, height() / 2.0)), QSizeF(160, 80));
    for (int i = 0; i < 400; ++i) {
        bool hit = false;
        for (const Root &o : doc().roots) {
            const QRectF b = layoutOf(o.id).bounds().translated(o.x, o.y).adjusted(-32, -8, 12, 8);
            if (b.intersects(want)) { want.moveLeft(b.right() + 32); hit = true; break; }
        }
        if (!hit) break;
    }
    return want.topLeft();
}

void Canvas::zoomBy(double f, QPointF about) {
    const QPointF w = toWorld(about);
    view.zoom = std::clamp(view.zoom * f, 0.1, 4.0);
    view.panX = about.x() - w.x() * view.zoom;
    view.panY = about.y() - w.y() * view.zoom;
    closeEditor();
    update();
    Q_EMIT viewChanged();
}

void Canvas::frame(bool everything) {
    QRectF r;
    if (!everything && !selected_.isNull()) {
        const Root *o = doc().root(doc().rootOf(selected_));
        if (const Box *b = box(selected_); b && o) r = b->rect.translated(o->x, o->y);
    }
    if (r.isEmpty()) r = extent();
    if (r.isEmpty()) return;
    view.zoom = std::clamp(std::min((width() - 80) / r.width(), (height() - 116) / r.height()), 0.1, 1.25);
    view.panX = std::round((width() - r.width() * view.zoom) / 2 - r.x() * view.zoom);
    view.panY = std::round((height() - 68 - r.height() * view.zoom) / 2 - r.y() * view.zoom);
    update();
    Q_EMIT viewChanged();
}

QRectF Canvas::extent() const {
    QRectF r;
    for (const Root &o : doc().roots) r |= layoutOf(o.id).bounds().translated(o.x, o.y).adjusted(-30, -20, 0, relief_ ? 24 : 0);
    return r;
}

void Canvas::centreOn(QPointF w) {
    view.panX = width() / 2.0 - w.x() * view.zoom;
    view.panY = (height() - 32) / 2.0 - w.y() * view.zoom;
    closeEditor();
    update();
    Q_EMIT viewChanged();
}

// Bottom right, above the status line. The map is there only when something lies out of view.
void Canvas::placeNavigator() {
    nav_->setVisible(helpers_);
    nav_->refresh();
    nav_->move(width() - nav_->width() - 8, height() - 32 - nav_->height() - 8);
}
void Canvas::resizeEvent(QResizeEvent *e) { QWidget::resizeEvent(e); placeNavigator(); }

void Canvas::reveal(const NodeId &id) {     // only ever in response to the performer's own navigation
    const QRectF r = screenRect(id);
    if (r.isEmpty()) return;
    const QRectF v = QRectF(rect()).adjusted(30, 30, -30, -30);
    if (r.left() < v.left()) view.panX += v.left() - r.left(); else if (r.right() > v.right()) view.panX -= std::min(r.right() - v.right(), r.left() - v.left());
    if (r.top() < v.top()) view.panY += v.top() - r.top(); else if (r.bottom() > v.bottom()) view.panY -= r.bottom() - v.bottom();
}

// ---- Drawing --------------------------------------------------------------------------------------------------

int Canvas::edge() const { return relief_ && view.zoom >= 0.35 ? std::clamp(int(std::lround(2 * view.zoom)), 1, 5) : 0; }
int Canvas::slab(double stood) const { return relief_ ? std::max(1, int(std::lround((1 + 6 * stood) * view.zoom))) : 0; }

static void carve(QPainter &p, const QRect &r, int e, int foot, const QColor &fill);

// ---- The land -------------------------------------------------------------------------------------------------

double Canvas::stood(const NodeId &root) const {
    const Root *r = doc().root(root);
    const double rest = r && r->armed ? 1 : 0;
    return relief_ && !calm_ ? stood_.value(root, rest) : rest;
}

bool Canvas::rising() const {
    for (const Root &r : doc().roots) if (stood(r.id) != (r.armed ? 1.0 : 0.0)) return true;
    return false;
}

std::vector<Canvas::Ground> Canvas::ground() const {
    constexpr double far = 1e7;
    std::vector<Ground> feet;
    double lowest = 0;
    bool any = false;
    for (const Root &r : doc().roots) {
        const auto moved = handled(r.id);
        const QRectF b = (moved ? *moved : layoutOf(r.id)).bounds().translated(r.x, r.y);
        const QList<NodeId> pole = r.on.isNull() ? poleFrom(doc(), r.id) : QList<NodeId>();       // only a base meets the ground
        if (std::any_of(pole.begin(), pole.end(), [this](const NodeId &id) { return doc().root(id)->armed; })) feet.push_back({b.left() - 3 * kApron, b.right() + 3 * kApron, b.bottom() + kPlinth});
        lowest = any ? std::max(lowest, b.bottom()) : b.bottom();
        any = true;
    }
    if (feet.empty()) return {{-far, far, (any ? lowest : toWorld(QPointF(0, height())).y() - 160) + 60}};
    std::sort(feet.begin(), feet.end(), [](const Ground &a, const Ground &b) { return a.from < b.from; });
    std::vector<Ground> out;
    for (const Ground &f : feet) {
        if (!out.empty() && f.from < out.back().to) {      // shoulder to shoulder: the land steps halfway, or goes under both
            Ground &p = out.back();
            if (f.to <= p.to || f.from <= p.from) { p.y = std::max(p.y, f.y); p.to = std::max(p.to, f.to); continue; }
            const double mid = (p.to + f.from) / 2;
            p.to = mid;
            out.push_back({mid, f.to, f.y});
        } else {
            if (!out.empty()) out.push_back({out.back().to, f.from, std::max(out.back().y, f.y)});   // level with the lower
            out.push_back(f);
        }
    }
    out.insert(out.begin(), Ground{-far, out.front().from, out.front().y + 40});
    out.push_back({out.back().to, far, out.back().y + 40});
    return out;
}

// Flat colours only, and all of it darker than any block, so that the score stays the brightest thing on the canvas.
void Canvas::paintLand(QPainter &p, const Light *light) const {
    const QRect all = clip_.boundingRect();
    const auto tone = [this](int r, int g, int b) { const int grey = qGray(r, g, b); return mono_ ? QColor(grey, grey, grey) : QColor(r, g, b); };
    // Two ranges of mesas, flat on top with stepped shoulders. The further they are, the less they follow the view.
    const auto range = [&](double follow, double base, double apart, double tall, quint32 seed, const QColor &face, const QColor &rim) {
        const double x0 = view.panX * follow, foot = std::clamp(height() * base + view.panY * follow * 0.5, height() * (base - 0.2), height() * (base + 0.12));
        p.fillRect(QRect(all.left(), int(foot), all.width(), std::max(0, height() - int(foot))), face);
        p.fillRect(QRect(all.left(), int(foot), all.width(), 2), rim);
        for (int i = int(std::floor((all.left() - x0) / apart)) - 1; i <= int(std::ceil((all.right() - x0) / apart)) + 1; ++i) {
            quint32 h = quint32(i) * 2654435761u + seed;
            h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
            const double rise = tall * (0.45 + 0.55 * (h % 97) / 96.0), half = apart * (0.2 + 0.16 * ((h >> 8) % 89) / 88.0), x = x0 + apart * (i + 0.5 + 0.3 * (((h >> 16) % 83) / 82.0 - 0.5));
            for (int k = 0; k < 4; ++k) {                  // from the talus up to the cap
                const double out = half * (1 + (3 - k) * (3 - k) * 0.11), up = rise * (k == 3 ? 1 : 0.16 + 0.2 * k);
                const QRect step(int(x - out), int(foot - up), int(2 * out), int(up) + 1);
                if (!step.intersects(all)) continue;
                p.fillRect(step, face);
                p.fillRect(QRect(step.x(), step.y(), step.width(), 2), rim);
            }
        }
    };
    range(0.12, 0.66, 460, 250, 77, light ? light->far : tone(14, 17, 22), light ? mix(light->far, light->low, 90) : tone(24, 29, 37));
    range(0.3, 0.86, 620, 200, 4242, light ? light->near : tone(20, 20, 23), light ? mix(light->near, light->low, 80) : tone(34, 33, 36));
    // The ground, in beds that grow darker with depth.
    const QColor beds[] = {light ? light->bed : tone(46, 34, 25), light ? mix(light->bed, Qt::black, 50) : tone(37, 27, 20), light ? mix(light->bed, Qt::black, 95) : tone(29, 21, 16)};
    const double deep[] = {0, 46, 150};
    const QColor turf = light ? light->turf : tone(104, 78, 50), cliff = light ? mix(light->bed, Qt::black, 130) : tone(20, 15, 12);
    const int lip = std::max(2, int(std::lround(4 * view.zoom)));
    const std::vector<Ground> land = ground();
    for (size_t i = 0; i < land.size(); ++i) {
        const Ground &g = land[i];
        const int x = int(std::lround(std::clamp(g.from * view.zoom + view.panX, -10.0, width() + 10.0))), right = int(std::lround(std::clamp(g.to * view.zoom + view.panX, -10.0, width() + 10.0)));
        if (right <= x || x > all.right() || right < all.left()) continue;
        const auto at = [&](double down) { return int(std::lround(std::clamp((g.y + down) * view.zoom + view.panY, -10.0, height() + 10.0))); };
        for (int k = 0; k < 3; ++k) {
            const int top = at(deep[k]), end = k < 2 ? at(deep[k + 1]) : height();
            if (end > top) p.fillRect(QRect(x, top, right - x, end - top), beds[k]);
        }
        const int top = at(0);
        if (top > -10 && top < height()) p.fillRect(QRect(x, top, right - x, lip), turf);
        if (i + 1 < land.size() && land[i + 1].y > g.y) {  // the face of the step down to the right, away from the light
            const int foot = int(std::lround(std::clamp(land[i + 1].y * view.zoom + view.panY, -10.0, height() + 10.0)));
            p.fillRect(QRect(right - lip, top + lip, lip, std::max(0, foot - top - lip)), cliff);
        }
    }
    if (!light) paintRoots(p);
}

// ---- Between totems -------------------------------------------------------------------------------------------

// Down from the foot of one, along through the earth, and up to the other. Links that start together share the way.
std::vector<QPointF> Canvas::route(const Link &l, const std::vector<Ground> &land) const {
    NodeId ends[] = {l.from, l.to};
    for (NodeId &e : ends) for (int i = 0; i <= doc().roots.size() && doc().root(e) && !doc().root(e)->on.isNull(); ++i) e = doc().root(e)->on;
    if (ends[0] == ends[1] || !doc().root(ends[0]) || !doc().root(ends[1])) return {};      // within one pole there is no way to go
    QRectF at[2];
    double x[2], deep = -1e9;
    for (int i = 0; i < 2; ++i) {
        const Root *r = doc().root(ends[i]);
        at[i] = layoutOf(r->id).bounds().translated(r->x, r->y);
        x[i] = at[i].center().x() + (l.kind - 1) * 12;
    }
    for (const Ground &g : land) if (g.to > std::min(x[0], x[1]) && g.from < std::max(x[0], x[1])) deep = std::max(deep, g.y);
    deep += 22 + 11 * (l.lane % 12);
    const auto end = [&](int i) { return toScreen(QPointF(x[i], deep < at[i].center().y() ? at[i].top() : at[i].bottom() + kPlinth)); };
    const QPointF a = end(0), b = end(1);
    const double y = toScreen(QPointF(0, deep)).y();
    return {a, {a.x(), y}, {b.x(), y}, b};
}

static double lengthOf(const std::vector<QPointF> &way) {
    double n = 0;
    for (size_t i = 1; i < way.size(); ++i) n += (way[i] - way[i - 1]).manhattanLength();
    return n;
}

// The stretch of a way between two distances along it. Every part runs straight across or straight down.
static void trace(QPainter &p, const std::vector<QPointF> &way, double from, double to, int wide, const QColor &c) {
    double done = 0;
    for (size_t i = 1; i < way.size(); ++i) {
        const double n = (way[i] - way[i - 1]).manhattanLength(), a = std::max(0.0, from - done), b = std::min(n, to - done);
        if (n > 0 && b > a) {
            const QPointF u = (way[i] - way[i - 1]) / n;
            const QRectF r = QRectF(way[i - 1] + u * a, way[i - 1] + u * b).normalized();
            p.fillRect(QRect(int(std::floor(r.left() - wide / 2.0)), int(std::floor(r.top() - wide / 2.0)), int(r.width()) + wide, int(r.height()) + wide), c);
        }
        done += n;
    }
}

void Canvas::paintRoots(QPainter &p) const {
    if (links_.isEmpty()) return;
    const std::vector<Ground> land = ground();
    const QColor rest[] = {QColor(0x46, 0x2c, 0x74), QColor(0x7a, 0x45, 0x0c), QColor(0x5c, 0x55, 0x4e)}, bright[] = {QColor(0xb4, 0x8c, 0xff), QColor(0xff, 0xa8, 0x30), QColor(0xff, 0xff, 0xff)};
    const auto tone = [this](const QColor &c) { return mono_ ? QColor(qGray(c.rgb()), qGray(c.rgb()), qGray(c.rgb())) : c; };
    const int wide = std::max(2, int(std::lround(4 * view.zoom)));
    const qint64 now = litNow_;
    for (int pass = 0; pass < 2; ++pass)                   // light over earth, whichever is drawn first
        for (const Link &l : links_) {
            const auto it = lit_[l.kind].constFind(l.from);
            if (pass && it == lit_[l.kind].cend()) continue;
            const std::vector<QPointF> way = route(l, land);
            if (!pass) { trace(p, way, 0, 1e9, wide, tone(rest[l.kind])); continue; }
            const double n = lengthOf(way), head = double(now - *it) / double(kRunNs) * 1.4 * n;
            trace(p, way, std::max(0.0, head - 0.4 * n), std::min(head, n), wide, tone(bright[l.kind]));
        }
}

QRegion Canvas::litParts() const {
    QRegion out;
    if (std::all_of(std::begin(lit_), std::end(lit_), [](const auto &x) { return x.isEmpty(); })) return out;
    const std::vector<Ground> land = ground();
    const int wide = int(std::ceil(4 * view.zoom)) + 4;
    for (const Link &l : links_) {
        if (!lit(l)) continue;
        const std::vector<QPointF> way = route(l, land);
        for (size_t i = 1; i < way.size(); ++i) out += QRectF(way[i - 1], way[i]).normalized().toAlignedRect().adjusted(-wide, -wide, wide, wide) & rect();
    }
    return out;
}

// Over the heads of the others, and down into the place the other piece has left.
std::optional<QPointF> Canvas::homeOf(const NodeId &id) const {
    const Box *b = box(id);
    const Root *r = b ? doc().root(doc().rootOf(id)) : nullptr;
    if (!r) return {};
    return b->rect.topLeft() + QPointF(r->x, r->y);
}

double Canvas::now() const {
    return tickNs_ > 0 ? double(tick_) + std::clamp(double(realTime().steadyNs() - tickAt_) / tickNs_, 0.0, 1.0) : double(tick_);
}

// Traded lists cross in as many hops as there are beats, and each hop comes down on its beat, the last one where the other was.
// One keeps above the straight way and the other below it, so that they never cover each other.
void Canvas::paintFlights(QPainter &p) const {
    const double beat = std::max(1, doc().tpb);
    const auto lines = [&](const QPointF &from, const QPointF &to, const QRectF &a, const QRectF &b, int side) {
        const QPointF d = to - from;
        const bool upright = std::abs(d.y()) > 2 * std::abs(d.x());
        const double off = ((upright ? a.width() + b.width() : a.height() + b.height()) / 2 + 28) / 2 * side;
        return [=](double k) { return from + d * k + (upright ? QPointF(off, 0) : QPointF(0, off)) * std::min(1.0, 4 * std::min(k, 1 - k)); };
    };
    const int dot = std::clamp(int(std::lround(7 * view.zoom)), 4, 8);
    for (int pass = 0; pass < 2; ++pass)                   // the ways first, then what goes along them
        for (const Flight &f : flights_) {
            const auto own = homeOf(f.piece), others = homeOf(f.other);
            const Box *b = own && others ? box(f.piece) : nullptr, *o = b ? box(f.other) : nullptr;
            if (!o) continue;
            const RootLayout &l = layoutOf(doc().rootOf(f.piece));
            const QPointF from = f.swapped ? *others : *own, to = f.swapped ? *own : *others;
            const auto way = lines(from, to, b->rect, o->rect, f.side);
            const QPointF middle(b->rect.width() / 2, b->rect.height() / 2);
            const int hops = std::max(1, int(std::ceil((f.due - f.since) / beat - 1e-9)));
            const double left = std::max(0.0, (f.due - flown_) / beat);        // beats still to go
            const int done = std::clamp(int(std::floor(hops - left + 1e-9)), 0, hops - 1);
            const double u = std::clamp(hops - left - done, 0.0, 1.0), t = std::clamp((u - 0.4) / 0.6, 0.0, 1.0), step = t * t * (3 - 2 * t);
            if (pass == 0) {
                p.fillRect(px(QRectF(*own, b->rect.size())), QColor(30, 18, 8));
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(Qt::white, 2, Qt::DotLine));
                p.drawRect(px(QRectF(to, o->rect.size())));                    // where it will land
                for (int h = 1; h <= hops; ++h) {          // a stone for every beat, bright once it has been stepped on
                    const QPoint at = px(QRectF(way(double(h) / hops) + middle, QSizeF(0, 0))).topLeft();
                    p.fillRect(QRect(at.x() - dot - 2, at.y() - dot - 2, 2 * dot + 4, 2 * dot + 4), Qt::black);
                    p.fillRect(QRect(at.x() - dot, at.y() - dot, 2 * dot, 2 * dot), h <= done ? QColor(Qt::white) : QColor(0x8a, 0x8a, 0x8a));
                }
                continue;
            }
            const double high = std::max(26.0, 9 / view.zoom);
            const QPointF here = way((done + step) / hops) - QPointF(0, high * std::sin(M_PI * step));
            const int i = l.find(f.piece);
            paintBoxes(p, doc(), l, here - b->rect.topLeft(), 1, {}, false, i, int(std::lround(kHeld * view.zoom)));
            const QRect at = px(QRectF(here, b->rect.size())).adjusted(-2, -2, 1, 1);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(Qt::white, 3));                  // to be followed by eye when the whole score is in view
            p.drawRect(at);
            // How many beats are left, always large enough to read.
            QFont font = metrics_->font;
            font.setPixelSize(15);
            font.setBold(true);
            const QRect tag(at.center().x() - 11, f.side < 0 ? at.top() - 21 : at.bottom() + 1, 22, 20);
            p.fillRect(tag, Qt::white);
            p.setPen(Qt::black);
            p.setFont(font);
            p.drawText(tag, Qt::AlignCenter, QString::number(hops - done));
        }
    for (const Ring &r : rings_) {
        const auto at = homeOf(r.piece);
        if (!at) continue;
        const double t = std::clamp(double(flownNow_ - r.at) / double(kRingNs), 0.0, 1.0);
        const int out = int(std::lround(3 + 20 * (1 - (1 - t) * (1 - t))));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::white, std::max(1, int(std::lround(5 * (1 - t))))));
        p.drawRect(px(QRectF(*at, box(r.piece)->rect.size())).adjusted(-out, -out, out, out));
    }
}

void Canvas::land(const NodeId &a, const NodeId &b) {
    flownNow_ = realTime().steadyNs();
    for (const NodeId &id : {a, b}) {
        rings_.removeIf([&](const Ring &r) { return r.piece == id; });
        rings_ << Ring{id, flownNow_};
    }
}

// Stone, a step wider than what stands on it. It comes up with the totem.
static QColor lightened(const QColor &by, bool mono) { const QColor c = mono ? QColor(128, 128, 128) : QColor(136, 128, 118); return QColor(c.red() * by.red() / 255, c.green() * by.green() / 255, c.blue() * by.blue() / 255); }
void Canvas::paintPlinth(QPainter &p, const Root &r, const QRectF &totem) const {
    const bool rider = !r.on.isNull();
    double up = rider ? 1 : 0;
    if (!rider) for (const NodeId &id : poleFrom(doc(), r.id)) up = std::max(up, stood(id));     // it holds up whatever stands on it
    if (!relief_ || up <= 0) return;
    if (rider) {                                           // a collar, joining it to the one beneath
        const QRect at = px(QRectF(totem.left() - 5, totem.bottom(), totem.width() + 10, kCollar));
        const QColor stone = carved() ? faceOf(0, 5, false) : mono_ ? QColor(76, 76, 76) : QColor(80, 76, 71);
        p.fillRect(at, stone);
        if (const int e = std::min(edge(), at.height() / 3); e > 0) carve(p, at, e, e, stone);
        return;
    }
    const double out = kApron * up, tall = kPlinth * up;
    const QColor stone = carved() ? lightened(tint_, mono_) : mono_ ? QColor(92, 92, 92) : QColor(96, 92, 86);
    const QRect base = px(QRectF(totem.left() - out, totem.bottom() + kPlinth - tall, totem.width() + 2 * out, tall));
    if (base.height() < 1) return;
    p.fillRect(base, stone);
    if (const int e = std::min(edge(), base.height() / 2); e > 0) carve(p, base, e, e, stone);
}

// The side of the slab a totem is cut from, down and to the right. A true shadow would be lost on a canvas this dark.
static void paintSlab(QPainter &p, const QRect &r, int s, const QColor &fill) {
    const int x = r.x(), y = r.y(), right = x + r.width(), bottom = y + r.height();
    const QPoint side[] = {{right, y}, {right + s, y + s}, {right + s, bottom + s}, {right, bottom}};
    const QPoint foot[] = {{x, bottom}, {right, bottom}, {right + s, bottom + s}, {x + s, bottom + s}};
    p.setPen(Qt::NoPen);
    p.setBrush(mix(fill, kCanvas, 140)); p.drawPolygon(side, 4);
    p.setBrush(mix(fill, kCanvas, 185)); p.drawPolygon(foot, 4);
    p.setBrush(Qt::NoBrush);
}

// Lit from the top left. The corners are cut square: at this width a mitre would not show.
static void carve(QPainter &p, const QRect &r, int e, int foot, const QColor &fill) {
    const QColor lit = mix(fill, Qt::white, 85), shade = mix(fill, Qt::black, 105);
    p.fillRect(QRect(r.x(), r.y() + r.height() - foot, r.width(), foot), shade);
    p.fillRect(QRect(r.x() + r.width() - e, r.y(), e, r.height() - foot), shade);
    p.fillRect(QRect(r.x(), r.y(), r.width() - e, e), lit);
    p.fillRect(QRect(r.x(), r.y() + e, e, r.height() - e - foot), lit);
}

void Canvas::paintBoxes(QPainter &p, const Document &d, const RootLayout &l, QPointF o, double alpha, const NodeId &ghost, bool dim, int from, int depth, bool loose) const {
    if (carved()) return paintCarved(p, d, l, o, alpha, ghost, dim, from, depth);
    p.save();
    p.setOpacity(alpha);
    const QRect near = clip_.boundingRect();
    const auto drawn = [&](const QRect &r) { return r.intersects(near) && clip_.intersects(r); };
    const auto visible = [&](const QRectF &r) { return drawn(px(r.translated(o)).adjusted(-2, -2, 2, 2)); };
    const size_t to = l.boxes.empty() ? 0 : size_t(l.boxes[size_t(from)].end);
    const int e = edge();
    struct Cut { QRect r; int foot; QColor fill; };
    std::vector<Cut> cuts;                                 // after the fills, since children fill up to their parent's right edge
    if (depth && to) {
        const Box &b = l.boxes[size_t(from)];
        const Look k = lookOf(b, d.at(b.id), mono_);
        paintSlab(p, px(b.rect.translated(o)), depth, dim ? dimmed(k, relief_).fill : k.fill);
    }
    // Fills, outermost first.
    for (size_t i = size_t(from); i < to;) {
        const Box &b = l.boxes[i];
        if (b.style == Box::Group) { ++i; continue; }
        const QRect r = px(b.rect.translated(o));
        int up = b.parent;
        while (up >= from && l.boxes[size_t(up)].style == Box::Group) up = l.boxes[size_t(up)].parent;
        QRect row = r;                                     // with the space to its right, which it also fills
        if (up >= from) row.setRight(std::max(r.right(), px(l.boxes[size_t(up)].rect.translated(o)).right()));
        if (!drawn(row)) { i = size_t(b.end); continue; }
        ++i;
        const Node &n = d.at(b.id);
        const Look k = dim ? dimmed(lookOf(b, n, mono_), relief_) : lookOf(b, n, mono_);
        if (n.tag == Tag::Declaration && b.parent >= 0 && l.boxes[size_t(b.parent)].style == Box::Row) continue;
        // Each pixel is filled about once: a block fills its own top row, left edge and foot, and each child the space to its right.
        if (up >= from) {
            const Box &q = l.boxes[size_t(up)];
            const int right = r.x() + r.width(), edge = px(q.rect.translated(o)).x() + px(q.rect.translated(o)).width();
            if (edge > right) {
                const Look in = lookOf(q, d.at(q.id), mono_);
                p.fillRect(QRect(right, r.y(), edge - right, r.height()), dim ? dimmed(in, relief_).fill : in.fill);
            }
        }
        if (b.level >= 0) {
        } else if (loose) {                                // blocks on the move leave gaps, and the bed shows
            p.fillRect(r, k.fill);
        } else if (b.rect.height() > b.header.height()) {
            const QRect head = px(b.header.translated(o));
            const int body = head.y() + head.height(), end = r.y() + r.height();
            const int foot = px(QRectF(b.rect.x(), b.gap.isNull() ? b.rect.bottom() - metrics_->lip : b.gap.y(), 0, 0).translated(o)).y();
            const int side = px(QRectF(b.rect.x() + metrics_->indent, 0, 0, 0).translated(o)).x() - r.x();
            p.fillRect(head, k.fill);
            p.fillRect(QRect(r.x(), body, side, foot - body), k.fill);
            p.fillRect(QRect(r.x(), foot, r.width(), end - foot), k.fill);
        } else p.fillRect(r, k.fill);
        if (n.tag == Tag::Hole) {
            p.setPen(QPen(Qt::white, 1, Qt::DashLine));
            p.drawRect(r.adjusted(1, 1, -2, -2));
        } else if (b.level >= 0 && e) {                    // a bar standing in a recess: the longer and thicker, the bigger the number
            const QColor bar = mono_ ? mix(k.fill, Qt::white, 45) : k.fill;
            const int face = int(std::lround((1 + 4 * b.level) * view.zoom)), x = std::max(2 * e, int(std::lround(b.level * (r.width() - face))));
            p.fillRect(r, mix(k.fill, Qt::black, 125));
            p.fillRect(QRect(r.x(), r.y(), r.width(), e), mix(k.fill, Qt::black, 185));
            p.fillRect(QRect(r.x() + x, r.y() + e, face, r.height() - e), mix(k.fill, Qt::black, 200));
            p.fillRect(QRect(r.x(), r.y(), x, r.height()), bar);
            cuts.push_back({QRect(r.x(), r.y(), x, r.height()), e, bar});
        } else if (b.level >= 0) {                         // filled up to its value, and darker beyond it
            const int x = r.x() + int(std::lround(b.level * r.width()));
            p.fillRect(QRect(r.x(), r.y(), x - r.x(), r.height()), mono_ ? mix(k.fill, Qt::white, 45) : k.fill);
            p.fillRect(QRect(x, r.y(), r.x() + r.width() - x, r.height()), mono_ ? k.fill : mix(k.fill, Qt::black, 88));
            const int h = std::max(2, int(std::lround(3 * view.zoom)));
            p.fillRect(QRect(r.x(), r.y() + r.height() - h, std::max(h, x - r.x()), h), mix(k.fill, k.text, 215));
        }
        if (e && b.level >= 0) {
        } else if (e && n.tag != Tag::Hole) cuts.push_back({r, b.cells > 1 && !b.collapsed ? 1 : e, k.fill});   // room for the steps
        else if (n.tag != Tag::Hole && b.parent >= 0) p.fillRect(QRect(r.x(), r.y(), r.width(), 1), mix(k.fill, Qt::black, 45));   // a seam, so equal colours stay separate rows
        if (!b.gap.isNull()) {
            p.setPen(QPen(k.text, 1, Qt::DashLine));
            p.drawRect(px(b.gap.translated(o)).adjusted(1, 1, -2, -3));
        }
        if (b.cells > 1 && !b.collapsed) paintSteps(p, b, r, k);
    }
    for (const Cut &c : cuts) carve(p, c.r, e, c.foot, c.fill);
    // Text and disclosure marks.
    p.setTransform(QTransform(view.zoom, 0, 0, view.zoom, toScreen(o).x(), toScreen(o).y()));
    p.setFont(metrics_->font);
    p.setRenderHint(QPainter::Antialiasing);
    for (size_t i = size_t(from); i < to;) {
        const Box &b = l.boxes[i];
        if (b.style != Box::Group && !visible(b.rect)) { i = size_t(b.end); continue; }
        ++i;
        if (b.style == Box::Group || (b.text.isEmpty() && !b.foldable) || !visible(b.header.united(b.gap))) continue;
        const Node &n = d.at(b.id);
        const QColor c = dim ? dimmed(lookOf(b, n, mono_), relief_).text : lookOf(b, n, mono_).text;
        p.setPen(c);
        for (const QGlyphRun &g : metrics_->glyphs(b.text)) p.drawGlyphRun(QPointF(b.textX, b.header.y() + metrics_->ascent), g);
        if (!b.gap.isNull()) for (const QGlyphRun &g : metrics_->glyphs(QStringLiteral("+ add"))) p.drawGlyphRun(QPointF(b.gap.x() + metrics_->pad, b.gap.y() + metrics_->ascent), g);
        if (n.tag == Tag::Form && n.value == u"play") {
            const double w = metrics_->row * 1.1, x = b.header.right() - w - metrics_->pad;
            if (x > b.textX + metrics_->advance(b.text) + metrics_->pad)
                if (QPolygonF wave = waveOf(d.at(n.children.value(0)).value); !wave.isEmpty()) {
                    for (QPointF &q : wave) q = QPointF(x + q.x() * w, b.header.center().y() + q.y() * metrics_->row * 0.24);
                    p.setPen(QPen(c, 1.5));
                    p.drawPolyline(wave);
                }
        }
        if (b.foldable) {
            const double x = b.header.x() + 11, y = b.header.center().y();
            const QPointF down[] = {{x - 4, y - 2.5}, {x + 4, y - 2.5}, {x, y + 3}}, side[] = {{x - 2.5, y - 4}, {x - 2.5, y + 4}, {x + 3, y}};
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawPolygon(b.collapsed ? side : down, 3);
            p.setBrush(Qt::NoBrush);
        }
        if (const OpInfo *o = n.tag == Tag::Form && !doc().allowEdits ? findOperator(n.value) : nullptr; o && qstrcmp(o->category, "Edits") == 0) {   // inactive
            p.setPen(QPen(c, 2));
            p.drawLine(QPointF(b.textX - 3, b.header.bottom() - 4), QPointF(b.header.right() - 4, b.header.top() + 4));
        }
    }
    p.restore();
    if (const int g = ghost.isNull() ? -1 : l.find(ghost); g >= 0) {
        const QRect r = px(l.boxes[size_t(g)].rect.translated(o));
        QColor veil = kCanvas;
        veil.setAlpha(170);
        p.fillRect(r, veil);
        if (const int e = edge()) {                        // an empty socket, in shade along the top and left
            p.fillRect(QRect(r.x(), r.y(), r.width(), 2 * e), kCanvas);
            p.fillRect(QRect(r.x(), r.y() + 2 * e, 2 * e, r.height() - 2 * e), kCanvas);
        }
        p.setPen(QPen(Qt::white, 1, Qt::DotLine));
        p.drawRect(r.adjusted(0, 0, -1, -1));
    }
}

// The strip under a counting form: one cell for each step, and the step being heard stands out.
void Canvas::paintSteps(QPainter &p, const Box &b, const QRect &r, const Look &k) const {
    const double lip = metrics_->lip * view.zoom, left = r.x() + metrics_->indent * view.zoom, room = r.x() + r.width() - lip - left;
    const double each = room / b.cells;
    if (each < 3 || lip < 3) return;
    const QColor quiet = mix(k.fill, k.text, 135);
    const bool going = tick_ >= 0 && !calm_ && doc().root(doc().rootOf(b.id)) && doc().root(doc().rootOf(b.id))->armed;
    const int now = going ? int(tick_ / b.hold % b.cells) : -1;
    const int bottom = r.y() + r.height();
    for (int i = 0; i < b.cells; ++i) {
        const int x = qRound(left + i * each), w = std::max(1, qRound(left + (i + 1) * each) - x - 1);
        const int h = std::max(2, qRound(lip * (i == now || (b.beat && i == 0) ? 0.75 : 0.35)));   // tall cells: the step that counts, and this one
        p.fillRect(QRect(x, bottom - 1 - h, w, h), i == now ? k.text : quiet);
    }
}

// What stands above its place: a struck Play by its loudness, and the item each list is on. Outermost first.
std::vector<Canvas::Lift> Canvas::liftsOf(const Root &r, const RootLayout &l) const {
    std::vector<Lift> out;
    const bool held = (mode_ == Mode::Drag || mode_ == Mode::Pickup) && !copy_ && doc().rootOf(carried_) == r.id;   // nothing moves under a hand
    if (!relief_ || carved() || calm_ || !r.armed || tick_ < 0 || held || sliding(r.id)) return out;
    QHash<int, double> up;
    for (const Box &b : l.boxes) if (b.stepped && !b.collapsed) {
        const Node &n = doc().at(b.id);
        if (const int k = l.find(n.children.value(tick_ / b.hold % n.children.size())); k >= 0) up[k] = kStepLift;
    }
    for (auto it = strikes_.cbegin(); it != strikes_.cend(); ++it)
        if (const int k = l.find(it.key()); k >= 0) up[k] = std::max(up.value(k), it->lift);
    QList<int> at = up.keys();
    std::sort(at.begin(), at.end());
    for (const int k : std::as_const(at)) {
        const int own = int(std::lround(up[k] * view.zoom));
        if (own < 1) continue;
        int under = 0;
        for (const Lift &o : out) if (k >= o.from && k < o.to) under += o.own;
        out.push_back({k, l.boxes[size_t(k)].end, own, under});
    }
    return out;
}

void Canvas::paintRoot(QPainter &p, const Root &r, const RootLayout &l, bool loose) const {
    const QPointF o(r.x, r.y);
    const QRectF extent = QRectF(px(l.bounds().translated(o).adjusted(-60, -26, 160, 34)));
    if (!clip_.intersects(extent.toRect()) && !sliding(r.id)) return;
    const bool lifted = (mode_ == Mode::Drag || mode_ == Mode::Pickup) && !copy_;
    // What is not in play sits back, until it is the piece being worked on.
    const bool dim = !r.armed && doc().rootOf(selected_) != r.id && doc().rootOf(over_) != r.id;
    const int piece = sliding(r.id) && slid_ < kFall ? l.find(slide_.piece) : -1;
    const double up = stood(r.id);
    if (piece != 0) {
        paintPlinth(p, r, l.bounds().translated(o));
        paintBoxes(p, doc(), l, o, 1, lifted ? carried_ : NodeId(), dim, 0, slab(up), loose);
    }
    if (piece >= 0) {                                      // still falling, towards the socket it will fill
        const Box &b = l.boxes[size_t(piece)];
        if (carved()) { if (b.parent >= 0) p.fillRect(px(b.rect.translated(o)), QColor(24, 17, 12)); }
        else if (b.parent >= 0) p.fillRect(px(b.rect.translated(o)), mix(lookOf(l.boxes[size_t(b.parent)], doc().at(l.boxes[size_t(b.parent)].id), mono_).fill, Qt::black, 150));
        const double left = 1 - slid_ * slid_ / (kFall * kFall);
        paintBoxes(p, doc(), l, o + slide_.from * left, 1, {}, dim, piece, int(std::lround(2 * kHeld * left * view.zoom)) + (piece ? 0 : slab(up)));
    }
    const std::vector<Lift> lifts = liftsOf(r, l);
    for (const Lift &f : lifts) {                          // out of its socket, and nearer
        const Box &b = l.boxes[size_t(f.from)];
        const QColor bed = b.parent < 0 ? kCanvas : mix(lookOf(l.boxes[size_t(b.parent)], doc().at(l.boxes[size_t(b.parent)].id), mono_).fill, Qt::black, 150);
        p.fillRect(px(b.rect.translated(o)).translated(-f.under, -f.under), bed);
        const double out = (f.under + f.own) / view.zoom;
        paintBoxes(p, doc(), l, o - QPointF(out, out), 1, {}, dim, f.from, f.own);
    }
    if (carved()) return;                                  // its marks go over the kept picture
    paintMarks(p, r, l, lifts);
}

// What is said about a totem rather than carved in it.
void Canvas::paintMarks(QPainter &p, const Root &r, const RootLayout &l, const std::vector<Lift> &lifts) const {
    const QPointF o(r.x, r.y);
    if (!clip_.intersects(px(l.bounds().translated(o).adjusted(-60, -26, 160, 34)))) return;
    const auto riseOf = [&](int i) { int s = 0; for (const Lift &f : lifts) if (i >= f.from && i < f.to) s += f.own; return QPoint(-s, -s); };

    p.setRenderHint(QPainter::Antialiasing);
    // Arm mark
    const QRectF m = QRectF(px(l.mark(*metrics_).translated(o)));
    const double s = std::max(4.0, 6 * view.zoom);
    const QPointF c = m.center();
    const bool lit = flash_.contains(r.id);
    if (r.armed) {
        const QPointF t[] = {{c.x() - s, c.y() - s}, {c.x() - s, c.y() + s}, {c.x() + s, c.y()}};
        p.setPen(Qt::NoPen);
        p.setBrush(lit || mono_ ? QColor(Qt::white) : QColor(0xFF, 0x90, 0x00));
        p.drawPolygon(t, 3);
        p.setBrush(Qt::NoBrush);
    } else {
        p.setPen(QPen(QColor(0xcc, 0xcc, 0xcc), 1.5));
        p.drawRect(QRectF(c.x() - s * 0.8, c.y() - s * 0.8, s * 1.6, s * 1.6));
    }
    p.setRenderHint(QPainter::Antialiasing, false);

    // Badge above the root
    const Session &ses = perf_->session;
    QString badge;
    if (perf_->running() || perf_->starting()) {
        if (ses.held(r.id)) badge = QStringLiteral("Playing Previous Version");
        else if (ses.dirty(r.id) && ses.playing().root(r.id) && (r.armed || ses.playing().root(r.id)->armed)) badge = QStringLiteral("Pending");
        else if (const quint64 t = perf_->effectiveTick(r.id)) badge = QStringLiteral("From tick %1").arg(t);
    } else if (ses.held(r.id)) badge = QStringLiteral("Playing Previous Version");
    if (calm_ && counts_.value(r.id)) badge += (badge.isEmpty() ? QString() : QStringLiteral(" · ")) + QStringLiteral("%1 played").arg(counts_.value(r.id));
    if (!badge.isEmpty()) {
        QFont f = metrics_->font;
        f.setPixelSize(12);
        p.setFont(f);
        const QPointF at = toScreen(o) + QPointF(0, -7);
        const QRectF bg(at.x() - 4, at.y() - 13, QFontMetricsF(f).horizontalAdvance(badge) + 8, 17);
        p.fillRect(bg, Qt::white);
        p.setPen(Qt::black);
        p.drawText(at, badge);
    }

    // Errors at the responsible node, then activity.
    for (size_t i = 0; i < l.boxes.size(); ++i) {
        const Box &b = l.boxes[i];
        if (b.style == Box::Group) continue;
        const bool stat = problems_.contains(b.id), live = live_.contains(b.id);
        if (stat || live) {
            const bool err = (stat && problems_[b.id].error) || (live && live_[b.id].error);
            const QRect h = px(b.header.translated(o)).translated(riseOf(int(i)));
            p.fillRect(QRect(h.left() + 2, h.bottom() - 3, h.width() - 4, 3), Qt::black);
            p.setPen(QPen(Qt::white, 1.5, err ? Qt::SolidLine : Qt::DotLine));
            p.drawLine(h.left() + 3, h.bottom() - 1, h.right() - 3, h.bottom() - 1);
        }
        if (b.stepped && !b.collapsed && r.armed && !calm_ && tick_ >= 0) {      // the item being read
            const Node &n = doc().at(b.id);
            if (const int k = l.find(n.children.value(tick_ / b.hold % n.children.size())); k >= 0 && !(carved() && ridge(doc(), l, k))) {
                const QRect h = px(l.boxes[size_t(k)].header.translated(o)).translated(riseOf(k));
                p.fillRect(QRect(h.x() - 1, h.y(), std::max(4, int(5 * view.zoom)), h.height()), Qt::white);
            }
        }
        if (!calm_ && !carved() && flash_.contains(b.id) && b.tag == Tag::Form) {
            const QRect h = px(b.header.translated(o)).translated(riseOf(int(i)));
            p.fillRect(QRect(h.x(), h.y(), h.width(), std::max(3, int(3 * view.zoom))), Qt::white);
        }
    }
}

static void doubleOutline(QPainter &p, const QRect &r) {
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(Qt::white, 2)); p.drawRect(r.adjusted(-3, -3, 2, 2));
    p.setPen(QPen(Qt::black, 1)); p.drawRect(r.adjusted(-1, -1, 0, 0));
    p.setPen(QPen(Qt::white, 1)); p.drawRect(r.adjusted(0, 0, -1, -1));
}

void Canvas::paintFeedback(QPainter &p) const {
    const auto whole = [&](const NodeId &id) {
        const Box *b = box(id);
        return b ? screenRectOf(doc().rootOf(id), b->rect).toRect() : QRect();
    };
    if (mode_ == Mode::Idle) { paintHover(p); paintLinks(p); }
    if (!selected_.isNull() && !slide_.at && mode_ != Mode::Drag && mode_ != Mode::Pickup) {
        if (const QRect r = whole(selected_); !r.isEmpty()) {
            doubleOutline(p, r);
            const Node &n = doc().at(selected_);
            if (n.tag == Tag::Target)                          // show what the reference points at
                if (const QRect t = whole(NodeId::fromString(n.value)); !t.isEmpty()) { p.setPen(QPen(Qt::white, 2, Qt::DashLine)); p.drawRect(t); }
            if (const QRectF h = scrubHandle(selected_); !h.isEmpty()) {
                p.setPen(QPen(Qt::white, 1));
                for (double f : {0.35, 0.65}) p.drawLine(QPointF(h.x() + h.width() * f, h.y() + 5), QPointF(h.x() + h.width() * f, h.bottom() - 5));
            }
        }
    }
    if (mode_ != Mode::Idle && !hover_.isNull() && mode_ == Mode::PickTarget)
        if (const QRect r = whole(pickable(hover_)); !r.isEmpty()) { p.setPen(QPen(Qt::white, 2, Qt::DashLine)); p.drawRect(r); }
    if (mode_ != Mode::Drag && mode_ != Mode::Pickup) return;
    if (!keyboardPickup_) paintBoxes(p, carriedDoc_, carriedLayout_, toWorld(cursor_) - grab_ - QPointF(kHeld, kHeld) * rise_, 0.85, {}, false, 0, slab() + int(std::lround(kHeld * rise_ * view.zoom)));   // under the marks, so they stay readable
    for (const Welcome &w : welcome_) {
        const QRect r = px(w.at.translated(0, partedBy(w.at)));
        if (w.line) p.fillRect(QRect(r.x(), r.y() - 1, r.width(), 3), QColor(255, 255, 255, 170));
        else { p.fillRect(r, QColor(255, 255, 255, 50)); p.setPen(QPen(Qt::white, 1.5, Qt::DashLine)); p.drawRect(r.adjusted(1, 1, -2, -2)); }
    }
    if (keyboardPickup_) if (const QRect r = whole(dropTarget_); !r.isEmpty()) doubleOutline(p, r);
    if (drop_.valid) {
        if (!drop_.line.isNull()) {
            const double open = aimed_ && !parts_.isEmpty() ? parts_.last().open : 0;
            p.fillRect(px(drop_.line.translated(0, partedBy(drop_.line) - open / 2)).adjusted(0, -2, 0, 3), Qt::white);   // in the middle of the room made
        }
        if (!drop_.outline.isNull()) { p.setPen(QPen(Qt::white, 3)); p.drawRect(px(drop_.outline.translated(0, partedBy(drop_.outline))).adjusted(1, 1, -2, -2)); }
    } else if (!drop_.outline.isNull()) {
        const QRect r = px(drop_.outline);
        p.setPen(QPen(Qt::white, 1, Qt::DotLine));
        p.drawRect(r);
        p.drawLine(r.topLeft(), r.bottomRight());
    }
    if (!keyboardPickup_) paintCarryLabel(p);
}

static QFont smallFont(const Metrics &m, double scale) {
    QFont f = m.font;
    f.setPixelSize(int(std::lround(12 * std::max(1.0, scale))));
    return f;
}

void Canvas::paintCarryLabel(QPainter &p) const {
    const QString s = dropText();
    if (s.isEmpty()) return;
    const QFont f = smallFont(*metrics_, textScale_);
    const QFontMetricsF fm(f);
    QRectF r(QPointF(), QSizeF(fm.horizontalAdvance(s) + 14, fm.height() + 6));
    r.moveBottomLeft(toScreen(toWorld(cursor_) - grab_) - QPointF(0, 3));
    r.moveLeft(std::max(4.0, std::min(r.left(), width() - r.width() - 4)));
    if (r.top() < 4) r.moveTop(4);
    p.fillRect(r, drop_.valid ? Qt::white : Qt::black);
    p.setPen(QPen(drop_.valid ? Qt::black : Qt::white, 1, drop_.valid ? Qt::SolidLine : Qt::DotLine));
    p.setBrush(Qt::NoBrush);
    p.drawRect(r.adjusted(0, 0, -1, -1));
    p.setFont(f);
    p.drawText(r, Qt::AlignCenter, s);
}

void Canvas::paintHover(QPainter &p) const {
    if (!helpers_) return;
    if (const Root *r = doc().root(overMark_)) {
        const QRectF m = QRectF(px(layoutOf(overMark_).mark(*metrics_).translated(r->x, r->y)));
        p.setPen(QPen(Qt::white, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(m.adjusted(0, 0, -3, -1));
    }
    const Box *b = box(over_);
    if (!b) return;
    const NodeId root = doc().rootOf(over_);
    const QRect r = screenRectOf(root, b->rect).toRect();
    if (over_ != selected_) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::black, 1)); p.drawRect(r.adjusted(1, 1, -2, -2));
        p.setPen(QPen(Qt::white, 1)); p.drawRect(r.adjusted(0, 0, -1, -1));
    }
    if (overGap(over_, cursor_)) p.fillRect(screenRectOf(root, b->gap).toRect().adjusted(2, 2, -2, -3), QColor(255, 255, 255, 70));
    if (const QRectF h = scrubHandle(over_); !h.isEmpty()) {
        p.setPen(QPen(Qt::white, 1));
        for (double f : {0.35, 0.65}) p.drawLine(QPointF(h.x() + h.width() * f, h.y() + 5), QPointF(h.x() + h.width() * f, h.bottom() - 5));
    }
}

// A name and every place that uses it.
void Canvas::paintLinks(QPainter &p) const {
    const NodeId from = !over_.isNull() ? over_ : selected_;
    const Tag tag = doc().at(from).tag;
    const NodeId name = tag == Tag::Declaration ? from : tag == Tag::Binding ? doc().at(from).children.value(0) : tag == Tag::Reference ? bound_.value(from) : NodeId();
    if (name.isNull()) return;
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(Qt::white, 2, Qt::DashLine));
    const auto ring = [&](const NodeId &id) { if (const QRectF r = screenRect(id); !r.isEmpty()) p.drawRect(r.adjusted(1, 1, -1, -1)); };
    ring(name);
    for (auto it = bound_.cbegin(); it != bound_.cend(); ++it) if (it.value() == name) ring(it.key());
}

QList<Canvas::Quick> Canvas::quicks() {
    const Root *root = doc().root(doc().rootOf(selected_));
    const Box *b = root ? box(selected_) : nullptr;
    if (!helpers_ || !b || mode_ != Mode::Idle || editingText()) return {};
    const Node &n = doc().at(selected_);
    const bool form = n.tag == Tag::Form;
    QList<QPair<const char *, const char *>> want;
    if (n.tag == Tag::Hole) want = {{"edit", "Fill"}};
    else if (n.tag == Tag::Number) want = {{"edit", "Type"}, {"up", "More"}, {"down", "Less"}, {"wrap", "Wrap"}, {"duplicate", "Copy"}, {"delete", "Delete"}};
    else if (form) {
        if (n.value == u"run" && doc().parent(selected_).isNull()) want << qMakePair("arm", root->armed ? "Park" : "Arm");
        if (canInsertAt(n, int(n.children.size()))) want << qMakePair("new", "Add");
        want << qMakePair("wrap", "Wrap") << qMakePair("duplicate", "Copy") << qMakePair("collapse", view.collapsed.contains(selected_) ? "Unfold" : "Fold") << qMakePair("delete", "Delete");
    } else want = {{"edit", n.tag == Tag::Declaration || n.tag == Tag::Binding ? "Rename" : n.tag == Tag::Target ? "Pick" : "Change"}, {"duplicate", "Copy"}, {"delete", "Delete"}};
    static const QHash<QString, QString> keys = {{QStringLiteral("Enter"), QStringLiteral("⏎")}, {QStringLiteral("Backspace"), QStringLiteral("⌫")},
#ifdef Q_OS_MACOS
        {QStringLiteral("Alt+Up"), QStringLiteral("⌥↑")}, {QStringLiteral("Alt+Down"), QStringLiteral("⌥↓")}};
#else
        {QStringLiteral("Alt+Up"), QStringLiteral("Alt ↑")}, {QStringLiteral("Alt+Down"), QStringLiteral("Alt ↓")}};
#endif
    const QFontMetricsF fm(smallFont(*metrics_, textScale_));
    const double h = std::ceil(fm.height()) + 8, w = std::ceil(fm.horizontalAdvance(QStringLiteral("Unfold  Alt"))) + 18;
    QList<Quick> out;
    const QList<CanvasAction> all = actions();
    for (const auto &q : std::as_const(want))
        for (const CanvasAction &a : all)
            if (a.enabled && a.id == QLatin1String(q.first)) out << Quick{a.id, QString::fromLatin1(q.second), keys.value(a.key, a.key), {}};
    // Beside the whole totem, level with the selection. Never over another totem: then the Actions button has to do.
    const QRectF whole = screenRectOf(root->id, layoutOf(root->id).bounds()), row = screenRect(selected_);
    const QRectF room = QRectF(rect()).adjusted(4, 4, -4, -36);
    const double tall = h * double(out.size());
    for (const double x : {whole.right() + slab() + 10, whole.left() - 34 * view.zoom - w}) {
        QRectF at(x, std::max(room.top(), std::min(row.top(), room.bottom() - tall)), w, tall);
        bool clear = room.contains(at) && !row.isEmpty() && row.bottom() > room.top() && row.top() < room.bottom();
        clear &= !QRectF(nav_->geometry()).intersects(at);
        for (const Root &o : doc().roots) if (clear && o.id != root->id) clear = !screenRectOf(o.id, layoutOf(o.id).bounds().adjusted(-28, 0, 0, 0)).intersects(at);
        if (!clear) continue;
        for (int i = 0; i < out.size(); ++i) out[i].rect = QRectF(at.x(), at.y() + i * h, w, h);
        return out;
    }
    return {};
}

void Canvas::paintQuicks(QPainter &p) {
    const QList<Quick> all = quicks();
    if (all.isEmpty()) return;
    p.setFont(smallFont(*metrics_, textScale_));
    for (const Quick &q : all) {
        const bool on = q.action == overQuick_;
        p.fillRect(q.rect, on ? QColor(Qt::white) : QColor(0x2a, 0x2a, 0x2a));
        p.setPen(on ? Qt::black : Qt::white);
        p.drawText(q.rect.adjusted(9, 0, -9, 0), Qt::AlignVCenter | Qt::AlignLeft, q.text);
        p.setPen(on ? QColor(0x33, 0x33, 0x33) : QColor(0xaa, 0xaa, 0xaa));
        p.drawText(q.rect.adjusted(9, 0, -9, 0), Qt::AlignVCenter | Qt::AlignRight, q.key);
    }
}

bool Canvas::overGap(const NodeId &id, QPointF s) const {
    const Box *b = box(id);
    return b && !b->gap.isNull() && screenRectOf(doc().rootOf(id), b->gap).contains(s);
}

void Canvas::hoverAt(QPointF s) {
    if (!helpers_) { setCursor(scrubHandle(nodeAt(s)).contains(s) ? Qt::SizeHorCursor : Qt::ArrowCursor); return; }
    QString quick;
    for (const Quick &q : quicks()) if (q.rect.contains(s)) quick = q.action;
    NodeId mark, id;
    if (quick.isEmpty() && !hitMark(toWorld(s), &mark)) id = nodeAt(s);
    const bool fold = box(id) && screenRectOf(doc().rootOf(id), box(id)->disclosure()).contains(s);
    const bool press = !quick.isEmpty() || !mark.isNull() || fold || overGap(id, s) || doc().at(id).tag == Tag::Hole;
    setCursor(press ? Qt::PointingHandCursor : scrubHandle(id).contains(s) ? Qt::SizeHorCursor : id.isNull() ? Qt::ArrowCursor : Qt::OpenHandCursor);
    if (quick == overQuick_ && mark == overMark_ && id == over_ && !overGap(id, s) && doc().at(id).tag != Tag::Form && doc().at(id).tag != Tag::Number) return;
    const QString before = selected_.isNull() ? hintText() : QString();
    const bool moved = quick != overQuick_ || mark != overMark_ || id != over_;
    overQuick_ = quick;
    overMark_ = mark;
    over_ = id;
    if (moved || (box(id) && !box(id)->gap.isNull())) update();
    if (moved || (selected_.isNull() && hintText() != before)) Q_EMIT statusChanged();
}

void Canvas::leaveEvent(QEvent *e) {
    if (!over_.isNull() || !overMark_.isNull() || !overQuick_.isEmpty()) { over_ = overMark_ = {}; overQuick_.clear(); update(); Q_EMIT statusChanged(); }
    QWidget::leaveEvent(e);
}

// What the pointer is resting on and what can be done with it.
QString Canvas::hintText() const {
    if (!helpers_ || mode_ != Mode::Idle) return {};
    if (const Root *r = doc().root(overMark_))
        return r->armed ? QStringLiteral("Armed: it plays. Click to park it") : doc().at(overMark_).value == u"run" ? QStringLiteral("Parked: it is silent. Click to arm it") : QStringLiteral("A spare piece. Drag it into a totem to use it");
    if (over_.isNull()) return touched_ || tick_ >= 0 ? QString() : QStringLiteral("Space plays   ·   Drag a block to move it   ·   Drag empty canvas to look around");
    const Node &n = doc().at(over_);
    const QString what = nodeLabel(doc(), over_);
    if (overGap(over_, cursor_)) return QStringLiteral("Click to add to this %1, or drop a block here").arg(n.value);
    switch (n.tag) {
    case Tag::Form: { const OpInfo *o = findOperator(n.value); return n.value + QStringLiteral(": ") + (o ? QString::fromLatin1(o->help) : QString()) + QStringLiteral("   ·   Drag to move"); }
    case Tag::Number: return scrubHandle(over_).contains(cursor_) ? QStringLiteral("Drag left or right to change %1").arg(what) : what + QStringLiteral("   ·   Double-click to type   ·   Drag its right edge to change it");
    case Tag::Hole: return QStringLiteral("Empty %1: click to fill it, or drop a block here").arg(n.value);
    case Tag::Instrument: return what + QStringLiteral(": the sound   ·   Double-click to change it");
    case Tag::Target: return what + QStringLiteral("   ·   Double-click to pick another");
    case Tag::Declaration: case Tag::Binding: return what + QStringLiteral(": a name   ·   Its uses are outlined   ·   Double-click to rename");
    default: return what + QStringLiteral("   ·   Drag to move   ·   Double-click to change");
    }
}

QString Canvas::dropText() const {
    if (!drop_.valid) return drop_.why;
    if (!drop_.under.isNull()) return QStringLiteral("stand on ") + totemName(doc(), drop_.under);
    const Place &pl = drop_.place;
    if (pl.kind == Place::Canvas) return doc().parent(carried_).isNull() && !copy_ ? QString() : copy_ ? QStringLiteral("put a copy here") : QStringLiteral("take out, and leave here");
    if (pl.kind == Place::Replace) return doc().at(pl.target).tag == Tag::Hole ? QStringLiteral("fill this %1").arg(doc().at(pl.target).value) : QStringLiteral("replace ") + nodeLabel(doc(), pl.target);
    const Tag t = doc().at(pl.parent).tag;
    const QString in = nodeLabel(doc(), t == Tag::Bindings || t == Tag::Params ? doc().parent(pl.parent) : pl.parent);
    return pl.before.isNull() ? QStringLiteral("into ") + in : QStringLiteral("into %1, before %2").arg(in, nodeLabel(doc(), pl.before));
}

QRectF Canvas::spotOf(const Place &pl, bool *line) const {
    *line = false;
    const NodeId owner = pl.kind == Place::Replace ? pl.target : pl.parent;
    const Root *r = doc().root(doc().rootOf(owner));
    const Box *p = r ? box(owner) : nullptr;
    if (!p) return {};
    const QPointF o(r->x, r->y);
    if (pl.kind == Place::Replace) return p->rect.translated(o);
    double y = p->rect.bottom() - metrics_->lip, x = p->rect.x() + metrics_->indent;
    if (const Box *b = pl.before.isNull() ? nullptr : box(pl.before)) { y = b->rect.top(); x = b->rect.x(); }
    else if (!p->gap.isNull()) return p->gap.translated(o);
    else if (p->collapsed) y = p->rect.bottom();
    *line = true;
    return QRectF(x, y, std::max(60.0, p->rect.right() - x), 0).translated(o);
}

// Every form in view that would take the carried piece, and where it would go.
void Canvas::findWelcomes() {
    welcome_.clear();
    const Node item = carriedTree_.nodes.value(carriedTree_.root);
    if (item.tag == Tag::Form && item.value == u"run") return;
    const qint64 until = realTime().steadyNs() + 6000000;      // a help, so it may be incomplete but never late
    for (const Root &r : doc().roots) {
        const RootLayout &l = layoutOf(r.id);
        if (!screenRectOf(r.id, l.bounds()).intersects(rect())) continue;
        for (size_t i = 0; i < l.boxes.size();) {
            const Box &b = l.boxes[i];
            if (b.id == carried_) { i = size_t(b.end); continue; }
            ++i;
            if (b.style != Box::Form || !screenRectOf(r.id, b.header).intersects(rect())) continue;
            if (realTime().steadyNs() > until) return;
            const auto s = firstSlot(doc(), reg(), carriedTree_, b.id, carried_);
            if (!s || (s->kind == Place::Insert && !carried_.isNull() && s->parent == doc().parent(carried_))) continue;
            bool line = false;
            const QRectF at = spotOf(*s, &line);
            if (!at.isNull()) welcome_ << Welcome{line ? QRectF(at.x(), at.y(), std::min(28.0, at.width()), 0) : at, line};
        }
    }
}

void Canvas::paintEvent(QPaintEvent *e) {
    const qint64 t = realTime().steadyNs();
    QPainter p(this);
    clip_ = e->region();
    if (!carved()) p.fillRect(e->rect(), kCanvas);
    if (carved()) paintScene(p);
    else if (relief_) paintLand(p);
    if (!carved()) for (const NodeId &id : std::as_const(view.zOrder))
        if (const Root *r = doc().root(id)) {
            if (const auto moved = handled(id)) paintRoot(p, *r, *moved, true);
            else paintRoot(p, *r, layoutOf(id), false);
        }
    paintFlights(p);
    aim();
    paintFeedback(p);
    paintQuicks(p);
    if (doc().roots.isEmpty()) {
        p.setPen(QColor(0xaa, 0xaa, 0xaa));
        p.setFont(metrics_->font);
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("Double-click, or press N, to add a totem"));
    }
    p.end();
    paintNs_ = realTime().steadyNs() - t;
    if (frameNs.capacity()) frameNs.push_back(paintNs_);
}

// ---- Cues -----------------------------------------------------------------------------------------------------

// Only what a tick changes, so that counting costs little however large the score is.
// Clipping to dozens of small pieces costs more than drawing what lies between them, so they are gathered into a few.
static QRegion gathered(const QRegion &parts, const QRect &all) {
    if (parts.rectCount() <= 16) return parts;
    constexpr int tile = 96;
    QRegion out;
    for (const QRect &p : parts) {
        const int x = p.left() / tile * tile, y = p.top() / tile * tile;
        out += QRect(QPoint(x, y), QPoint(p.right() / tile * tile + tile - 1, p.bottom() / tile * tile + tile - 1));
    }
    return (out.rectCount() > 12 ? QRegion(out.boundingRect()) : out) & all;
}

QRegion Canvas::movingParts(qint64 tick) const {
    QRegion out;
    if (tick < 0) return out;
    const int room = int(std::ceil((kStepLift + kMostLift) * view.zoom)) + 2;
    for (const Root &r : doc().roots) {
        const RootLayout &l = layoutOf(r.id);
        if (!r.armed || !screenRectOf(r.id, l.bounds()).intersects(rect())) continue;
        const auto add = [&](const QRectF &part) {
            const QRect s = screenRectOf(r.id, part).toRect().adjusted(-room, -room, 2, 2);
            if (s.intersects(rect())) out += s & rect();
        };
        for (const Box &b : l.boxes) {
            if (b.collapsed) continue;
            if (b.cells > 1) add(QRectF(b.rect.x(), b.rect.bottom() - metrics_->lip - 2, b.rect.width(), metrics_->lip + 2));
            if (!b.stepped) continue;
            const Node &n = doc().at(b.id);
            if (const int k = l.find(n.children.value(tick / b.hold % n.children.size())); k >= 0) add(across(l, l.boxes[size_t(k)].rect));
        }
    }
    return out;
}

QRegion Canvas::struckParts() const {
    QRegion out;
    const int room = int(std::ceil((kStepLift + kMostLift) * view.zoom)) + 2;
    const auto add = [&](const NodeId &id) {
        const NodeId root = doc().rootOf(id);
        const Root *r = doc().root(root);
        const Box *b = r ? box(id) : nullptr;
        if (!b) return;
        out += screenRectOf(root, across(layoutOf(root), b->rect)).toRect().adjusted(-room, -room, 2 + room, 2 + room);
        if (id == root) out += px(layoutOf(root).mark(*metrics_).translated(r->x, r->y)).adjusted(-2, -2, 2, 2);
    };
    // A root shows a note only in its mark and its top edge.
    for (auto it = flash_.cbegin(); it != flash_.cend(); ++it) {
        const Root *r = doc().root(it.key());
        if (!r || strikes_.contains(it.key())) { add(it.key()); continue; }
        const RootLayout &l = layoutOf(r->id);
        if (l.boxes.empty()) continue;
        out += px((l.mark(*metrics_) | l.boxes[0].header).translated(r->x, r->y)).adjusted(-2, -2, 2, 2);
    }
    for (auto it = strikes_.cbegin(); it != strikes_.cend(); ++it) add(it.key());
    out += litParts();
    return out & QRegion(rect());
}

// ---- Weight ---------------------------------------------------------------------------------------------------

// Called as each frame is drawn, so that however the drop was chosen its neighbours part.
void Canvas::aim() {
    const bool carrying = (mode_ == Mode::Drag || mode_ == Mode::Pickup) && relief_ && !calm_;
    const Box *b = carrying && drop_.valid && !drop_.line.isNull() ? box(drop_.place.parent) : nullptr;
    const Root *r = b && !b->collapsed ? doc().root(drop_.root) : nullptr;
    aimed_ = r;
    if (r) {
        const double y = drop_.line.y() - r->y;
        const auto same = [&](const Part &x) { return x.root == r->id && x.owner == drop_.place.parent && qFuzzyCompare(1 + x.y, 1 + y); };
        const auto it = std::find_if(parts_.begin(), parts_.end(), same);
        if (it == parts_.end()) parts_ << Part{r->id, drop_.place.parent, y, 0};
        else if (it != parts_.end() - 1) std::rotate(it, it + 1, parts_.end());
    }
    const bool still = (!carrying || rise_ >= 1) && !slide_.at && flights_.isEmpty() && rings_.isEmpty() && !rising() && (parts_.isEmpty() || (aimed_ && parts_.size() == 1 && parts_[0].open >= kPart));
    if (!still && !hand_.isActive()) hand_.start(std::clamp(int(paintNs_ / 1000000), 8, 40));
}

void Canvas::handle() {
    if (mode_ == Mode::Drag || mode_ == Mode::Pickup) rise_ = std::min(1.0, rise_ + 0.2);
    for (qsizetype i = parts_.size(); i-- > 0;) {
        Part &x = parts_[i];
        const bool wanted = aimed_ && i == parts_.size() - 1;
        x.open += ((wanted ? kPart : 0) - x.open) * 0.4;
        if (std::abs((wanted ? kPart : 0) - x.open) < 0.5) x.open = wanted ? kPart : 0;
        if (!wanted && x.open == 0) parts_.removeAt(i);
    }
    for (const Root &r : doc().roots)
        if (auto it = stood_.find(r.id); it != stood_.end()) *it = r.armed ? std::min(1.0, *it + 0.14) : std::max(0.0, *it - 0.14);
    flownNow_ = realTime().steadyNs();
    flown_ = now();
    rings_.removeIf([now = flownNow_](const Ring &r) { return now - r.at >= kRingNs; });
    if (slide_.at) {
        slid_ = double(realTime().steadyNs() - slide_.at) / double(kSlideNs);
        if (slid_ >= 1) { slid_ = 1; slide_ = {}; }
    }
    update();
}

// How far down a mark at this place is drawn, because of room made above it.
double Canvas::partedBy(const QRectF &at) const {
    double by = 0;
    for (const Part &x : parts_)
        if (const Root *r = doc().root(x.root); r && at.y() - r->y >= x.y - 0.5 && layoutOf(x.root).bounds().translated(r->x, 0).contains(QPointF(at.x() + 1, 1))) by += x.open;
    return by;
}

std::optional<RootLayout> Canvas::handled(const NodeId &root) const {
    const bool parted = std::any_of(parts_.begin(), parts_.end(), [&](const Part &x) { return x.root == root; });
    if (!parted && !sliding(root)) return {};
    RootLayout l = layoutOf(root);
    for (const Part &x : parts_) {
        const int owner = x.root == root ? l.find(x.owner) : -1;
        if (owner < 0) continue;
        double before = 0;                                 // room already made above this line
        for (const Part &o : parts_) if (&o != &x && o.root == root && &o < &x && o.y < x.y) before += o.open;
        std::vector<bool> holds(l.boxes.size());
        for (int i = owner; i >= 0; i = l.boxes[size_t(i)].parent) holds[size_t(i)] = true;
        for (size_t i = 0; i < l.boxes.size(); ++i) {
            Box &b = l.boxes[i];
            if (holds[i]) b.rect.setHeight(b.rect.height() + x.open);
            else if (b.rect.y() >= x.y + before - 0.5) {
                b.rect.translate(0, x.open);
                b.header.translate(0, x.open);
                if (!b.gap.isNull()) b.gap.translate(0, x.open);
            }
        }
    }
    if (!sliding(root)) return l;
    const RootLayout &was = slide_.was[root];
    const int piece = l.find(slide_.piece), end = piece < 0 ? -1 : l.boxes[size_t(piece)].end;
    const double t = std::min(1.0, slid_ / 0.8), k = 1 - (1 - t) * (1 - t);   // quick to start, easing to rest
    const auto between = [k](const QRectF &a, const QRectF &b) { return QRectF(a.x() + (b.x() - a.x()) * k, a.y() + (b.y() - a.y()) * k, a.width() + (b.width() - a.width()) * k, a.height() + (b.height() - a.height()) * k); };
    for (int i = 0; i < int(l.boxes.size()); ++i) {
        Box &b = l.boxes[size_t(i)];
        const int o = i >= piece && i < end ? -1 : was.find(b.id);
        if (o < 0) continue;
        const Box &a = was.boxes[size_t(o)];
        b.rect = between(a.rect, b.rect);
        b.header = between(a.header, b.header);
        if (!b.gap.isNull() && !a.gap.isNull()) b.gap = between(a.gap, b.gap);
        b.textX = a.textX + (b.textX - a.textX) * k;
    }
    if (piece >= 0 && slid_ >= kFall) {                    // landed: it gives a little, against its own foot
        const QRectF whole = l.boxes[size_t(piece)].rect;
        const double give = std::min(5.0, whole.height() * 0.08) * std::sin(M_PI * std::min(1.0, (slid_ - kFall) / (1 - kFall))), s = 1 - give / whole.height();
        const auto press = [&](QRectF &q) { q = QRectF(q.x(), whole.bottom() - (whole.bottom() - q.y()) * s, q.width(), q.height() * s); };
        for (int i = piece; i < end; ++i) {
            Box &b = l.boxes[size_t(i)];
            press(b.rect);
            press(b.header);
            if (!b.gap.isNull()) press(b.gap);
        }
    }
    return l;
}

void Canvas::settle() {
    const qint64 now = realTime().steadyNs();
    const QRegion was = struckParts();
    flash_.removeIf([now](auto it) { return it.value() <= now; });
    for (auto it = strikes_.begin(); it != strikes_.end();) {
        const double left = 1 - double(now - it->at) / double(kStrikeNs);
        if (left <= 0) { it = strikes_.erase(it); continue; }
        it->lift = it->push * left * left;                 // quick at first, then easing into place
        ++it;
    }
    litNow_ = now;
    bool running = false;
    for (auto &l : lit_) { l.removeIf([now](auto it) { return now - it.value() > kRunNs; }); running |= !l.isEmpty(); }
    if (!flash_.isEmpty() || !strikes_.isEmpty() || running) fade_.start(strikes_.isEmpty() && !running ? 20 : std::clamp(int(paintNs_ / 500000), 16, 50));   // at most half the time goes on this
    update(gathered(was, rect()));
}

void Canvas::onCue(const Report &r) {
    const qint64 until = realTime().steadyNs() + kFlashNs;
    listen(r);
    bool dirty = false;
    if (tick_ != qint64(r.tick) && !calm_) update(gathered(movingParts(tick_) + movingParts(qint64(r.tick)), rect()));
    const bool first = tick_ < 0;
    tick_ = qint64(r.tick);
    tickAt_ = until - kFlashNs;
    tickNs_ = 60e9 / (double(std::max(1, r.bpm)) * std::max(1, doc().tpb));
    flown_ = double(tick_);
    if (first) Q_EMIT statusChanged();                     // the opening hint has done its work
    for (size_t i = 0; i < r.events.size(); ++i) {
        if (!r.admitted[i]) continue;
        const PlayEvent &e = r.events[i];
        const NodeId root = doc().root(e.rootId) ? e.rootId : NodeId();
        if (root.isNull()) continue;                       // gone: the transport's own beat mark is enough
        flash_[root] = until;
        ++counts_[root];
        if (doc().rootOf(e.playId) == root) {              // the Play, or the collapsed form hiding it
            NodeId id = e.playId;
            while (!id.isNull() && layoutOf(root).find(id) < 0) id = doc().parent(id);
            if (!id.isNull()) {
                flash_[id] = until;
                // Loudness is heard by ratio, so the root spreads quiet and loud notes over the distance.
                const double push = 2 + (kMostLift - 2) * std::sqrt(std::clamp(e.control("amp"), 0.0, 1.0));
                if (relief_ && !calm_) if (Strike &s = strikes_[id]; push >= s.lift || s.at < until - kFlashNs) s = {until - kFlashNs, push, push};
            }
        }
        dirty |= calm_;                                    // the count above the root
    }
    const qint64 now = until - kFlashNs;
    if (relief_ && !calm_ && !links_.isEmpty()) { update(gathered(litParts(), rect())); litNow_ = now; }      // what was lit moves on too
    if (relief_ && !calm_ && !links_.isEmpty()) {
        const auto light = [&](Link::Kind k, const NodeId &from) { if (std::any_of(links_.cbegin(), links_.cend(), [&](const Link &l) { return l.kind == k && l.from == from; })) lit_[k][from] = now; };
        for (const PlayEvent &e : r.events) light(Link::Heard, e.rootId);
        for (const NodeId &id : r.stirred) light(Link::Shared, id);
        for (const Delta &d : r.deltas) light(Link::Edits, doc().rootOf(d.source));
    }
    if (relief_ && !calm_) {
        const auto off = [&](const NodeId &a, const NodeId &b) { flights_.removeIf([&](const Flight &f) { return f.piece == a || f.piece == b || f.other == a || f.other == b; }); };
        dirty |= !flights_.isEmpty();
        // Called ahead: it goes over now, and lands when the sound changes.
        for (const Coming &c : r.coming) {
            if (std::any_of(flights_.cbegin(), flights_.cend(), [&](const Flight &f) { return !f.swapped && f.piece == c.a && f.other == c.b && f.due == double(c.due); })) continue;
            if (!homeOf(c.a) || !homeOf(c.b)) continue;
            off(c.a, c.b);
            flights_ << Flight{c.a, c.b, false, double(c.since), double(c.due), -1} << Flight{c.b, c.a, false, double(c.since), double(c.due), 1};
            if (c.since == r.tick && !links_.isEmpty()) lit_[Link::Edits][doc().rootOf(c.source)] = now;
            dirty = true;
        }
        flights_.removeIf([&](const Flight &f) {           // landed, or called off
            return !f.swapped && std::none_of(r.coming.cbegin(), r.coming.cend(), [&](const Coming &c) { return f.due == double(c.due) && (f.piece == c.a || f.piece == c.b); });
        });
        QList<NodeId> home;
        flights_.removeIf([&](const Flight &f) { if (!f.swapped || f.due > double(r.tick)) return false; home << f.piece; return true; });
        for (qsizetype i = 0; i + 1 < home.size(); i += 2) land(home[i], home[i + 1]);
        for (const Delta &d : r.deltas) {
            if (d.kind != EditRequest::Trade || !homeOf(d.a) || !homeOf(d.b)) continue;
            dirty = true;
            if (d.ahead) { land(d.a, d.b); continue; }
            if (d.otherRoot.isNull()) continue;
            off(d.a, d.b);
            const double due = double(r.tick) + kFlightBeats * std::max(1, doc().tpb);
            flights_ << Flight{d.a, d.b, true, double(r.tick), due, -1} << Flight{d.b, d.a, true, double(r.tick), due, 1};
        }
    }
    for (const Diagnostic &d : r.diagnostics) {
        if (!live_.contains(d.node) || !(live_[d.node] == d)) dirty = true;
        live_[d.node] = d;
        liveTick_[d.node] = r.tick;
    }
    for (auto it = liveTick_.begin(); it != liveTick_.end();)
        if (r.tick > it.value() + 16) { live_.remove(it.key()); it = liveTick_.erase(it); dirty = true; } else ++it;
    if (r.watched != watched_ && !r.watched.isEmpty()) { watched_ = r.watched; Q_EMIT statusChanged(); }
    else if (dirty && live_.contains(selected_)) Q_EMIT statusChanged();
    if (dirty || !r.acks.empty()) update();
    const bool running = std::any_of(std::begin(lit_), std::end(lit_), [](const auto &x) { return !x.isEmpty(); });
    if (!flash_.isEmpty() || running) { update(gathered(struckParts(), rect())); fade_.start(strikes_.isEmpty() && !running ? int(kFlashNs / 1000000) : 16); }
}

QString Canvas::problemAt(const NodeId &id) const { return problems_.contains(id) ? problems_[id].message : live_.value(id).message; }

bool Canvas::setValue(const NodeId &id, const QString &text) {
    return run(QStringLiteral("change value"), [id, text](Document &d) { return setAtom(d, id, text); });
}

QString Canvas::statusError() const {
    if (selected_.isNull()) return {};
    if (problems_.contains(selected_)) return problems_[selected_].message;
    if (live_.contains(selected_)) return live_[selected_].message;
    // A problem deeper inside is worth naming too.
    for (auto it = problems_.cbegin(); it != problems_.cend(); ++it)
        if (it->error && doc().isAncestorOrSelf(selected_, it.key())) return it->message;
    for (auto it = live_.cbegin(); it != live_.cend(); ++it)
        if (it->error && doc().isAncestorOrSelf(selected_, it.key())) return it->message;
    return {};
}

QString Canvas::statusText() const {
    if (mode_ == Mode::PickTarget && !stacking_.isNull()) return QStringLiteral("Choose the totem to stand on: click it, or use the arrows and Enter. Escape cancels.");
    if (mode_ == Mode::PickTarget) return QStringLiteral("Choose the target: click it, or use the arrows and Enter. Escape cancels.");
    if (mode_ == Mode::Drag || mode_ == Mode::Pickup) {
        const QString what = nodeLabel(carriedDoc_, carriedTree_.root);
        if (keyboardPickup_) return QStringLiteral("Moving %1  →  %2 %3    Tab: other places   Enter: place   Escape: cancel%4")
            .arg(what, optionName(dropOption_), nodeLabel(doc(), dropTarget_), drop_.valid ? QString() : QStringLiteral("   (") + drop_.why + u')');
        return drop_.valid || drop_.why.isEmpty() ? QStringLiteral("Moving ") + what : drop_.why;
    }
    if (selected_.isNull()) return hintText();
    QStringList path;
    for (NodeId id = doc().parent(selected_); !id.isNull(); id = doc().parent(id)) {
        const Tag t = doc().at(id).tag;
        if (t != Tag::Bindings && t != Tag::Params) path.prepend(nodeLabel(doc(), id));
    }
    path << nodeLabel(doc(), selected_);
    QString s = path.join(QStringLiteral(" / "));
    const Node &n = doc().at(selected_);
    if (n.tag == Tag::Control) {
        const InstrumentPtr def = reg().find(doc().at(doc().at(doc().parent(selected_)).children.value(0)).value);
        if (const int i = def ? def->controlIndex(n.value) : -1; i >= 0 && watched_.isEmpty())
            s += QStringLiteral("   (%1 to %2 %3)").arg(formatNumber(def->controls[i].min), formatNumber(def->controls[i].max), def->controls[i].unit);
    }
    if (!watched_.isEmpty()) s += QStringLiteral("   →   ") + watched_;
    return s;
}

// ---- Carrying -------------------------------------------------------------------------------------------------

void Canvas::beginCarry(const NodeId &id, bool copy, QPointF grab) {
    perf_->sync();                                         // start from what the engine has acknowledged
    ++gesture_;
    copy_ = copy;
    carried_ = copy ? NodeId() : id;
    const Subtree t = doc().extract(id);
    carriedTree_ = copy ? cloneFresh(t) : t;
    carriedDoc_ = Document();
    carriedDoc_.insertNodes(carriedTree_);
    carriedLayout_ = layoutRoot(carriedDoc_, carriedTree_.root, view.collapsed, *metrics_);
    annotate(carriedDoc_, reg(), carriedLayout_);
    over_ = overMark_ = {};
    overQuick_.clear();
    grab_ = grab;
    drop_ = {};
    rise_ = 0;
    slide_ = {};
    if (!copy) perf_->session.setPickup({doc().rootOf(id)});
    findWelcomes();
}

void Canvas::endCarry() {
    mode_ = Mode::Idle;
    edge_.stop();
    keyboardPickup_ = false;
    carried_ = {};
    drop_ = {};
    welcome_.clear();
    perf_->session.setPickup({});
    unsetCursor();
    update();
    Q_EMIT statusChanged();
}

void Canvas::cancel() {
    if (mode_ == Mode::Scrub) {
        run(QStringLiteral("change value"), [id = scrub_, v = scrubBase_](Document &d) { return setAtom(d, id, v); }, scrubKey_);
        perf_->session.breakMerge();
        scrub_ = {};
        perf_->session.setPickup({});
    }
    if (mode_ != Mode::Idle) endCarry();
    restack();
    pickHole_ = stacking_ = hover_ = pressed_ = {};
    closeEditor();
}

Canvas::Drop Canvas::describe(Place pl, const NodeId &owner) const {
    Drop d;
    d.owner = owner;
    d.root = doc().rootOf(owner);
    if (pl.kind != Place::Canvas) pl.displaced = freeSpot(d.root, doc().root(d.root) ? doc().root(d.root)->y : 0);
    if (const Box *b = pl.kind == Place::Replace ? box(pl.target) : nullptr; b && doc().root(d.root))
        pl.displaced = freeSpot(d.root, doc().root(d.root)->y + b->rect.y());
    d.place = pl;
    d.why = canPlace(doc(), reg(), carriedTree_, pl, carried_);
    d.valid = d.why.isEmpty();
    bool line = false;
    const QRectF at = pl.kind == Place::Canvas ? QRectF() : spotOf(pl, &line);
    (line ? d.line : d.outline) = at;
    return d;
}

Canvas::Drop Canvas::dropAt(QPointF w) const {
    const NodeId id = nodeAt(toScreen(w));
    const Node &item = carriedTree_.nodes.contains(carriedTree_.root) ? *carriedTree_.nodes.constFind(carriedTree_.root) : doc().at({});
    const Place onCanvas = Place::canvas(w - grab_);
    // A run cannot nest, so over anything else it is simply being repositioned.
    if (id.isNull() || (item.tag == Tag::Form && item.value == u"run")) {
        Drop d;
        d.place = onCanvas;
        d.valid = true;
        if (item.tag == Tag::Form && item.value == u"run") d.under = headAt(w);
        if (const Root *o = doc().root(d.under)) {
            const QRectF b = layoutOf(o->id).bounds().translated(o->x, o->y);
            d.line = QRectF(b.left() - 12, b.top() - kCollar / 2, b.width() + 24, 0);
        }
        return d;
    }
    if (!carried_.isNull() && doc().isAncestorOrSelf(carried_, id)) {
        Drop d;                                            // over itself: a loose piece slides, anything else stays put
        d.place = onCanvas;
        d.valid = doc().parent(carried_).isNull();
        return d;
    }
    const NodeId root = doc().rootOf(id), parent = doc().parent(id);
    const Box &b = *box(id);
    const QPointF l = w - QPointF(doc().root(root)->x, doc().root(root)->y);
    const double f = (l.y() - b.header.y()) / b.header.height();

    QList<Place> tries;
    const auto before = [&] { if (!parent.isNull()) tries << Place::into(parent, id); };
    const auto after = [&] { if (!parent.isNull()) tries << Place::into(parent, doc().at(parent).children.value(doc().indexInParent(id) + 1)); };
    const auto over = [&] { tries << Place::over(id); };
    const auto inside = [&] { if (const auto s = firstSlot(doc(), reg(), carriedTree_, id, carried_)) tries << *s; };
    if (b.style == Box::Row) {
        const NodeId value = doc().at(id).children.last();
        if (item.tag == Tag::Control || item.tag == Tag::Binding) { f < 0.5 ? before() : after(); over(); before(); after(); }
        else { tries << Place::over(value); before(); after(); }
    } else if (b.tag == Tag::Form && l.y() >= b.header.bottom()) {
        // Beside or below the children: the nearest gap between them.
        NodeId next;
        for (int i = int(&b - box(root)) + 1; i < b.end;) {
            const Box &c = layoutOf(root).boxes[size_t(i)];
            if (c.style == Box::Group) { ++i; continue; }
            if (l.y() < c.rect.center().y()) { next = doc().parent(c.id) == id ? c.id : NodeId(); break; }
            i = c.end;
        }
        tries << Place::into(id, next) << Place::into(id);
        inside();
    } else if (b.tag == Tag::Form) {
        if (f < 0.25) before();
        inside(); over(); after(); before();
    } else {
        if (f < 1.0 / 3) before(); else if (f > 2.0 / 3) after();
        over(); after(); before();
        if (const Box *pb = parent.isNull() ? nullptr : box(parent); pb && pb->style != Box::Row) tries << Place::into(parent);
    }
    Drop first;
    for (const Place &pl : std::as_const(tries)) {
        const Drop d = describe(pl, pl.kind == Place::Replace ? pl.target : pl.parent);
        if (d.valid) return d;
        if (first.why.isEmpty()) first = d;
    }
    if (first.outline.isNull()) first.outline = b.rect.translated(doc().root(root)->x, doc().root(root)->y);
    if (first.why.isEmpty()) first.why = QStringLiteral("This piece does not fit here");
    return first;
}

QString Canvas::optionName(int o) {
    static const char *const names[] = {"Wrap: into", "Replace", "After", "Before", "Empty canvas beside"};
    return QString::fromLatin1(names[o]);
}

Canvas::Drop Canvas::dropOn(const NodeId &t, int option) const {
    const NodeId parent = doc().parent(t);
    Place pl;
    switch (option) {
    case 0:
        if (const auto s = firstSlot(doc(), reg(), carriedTree_, t, carried_)) pl = *s;
        else { Drop d; d.why = QStringLiteral("no slot in it fits"); return d; }
        break;
    case 1: pl = Place::over(doc().at(t).tag == Tag::Control && carriedTree_.nodes.value(carriedTree_.root).tag != Tag::Control ? doc().at(t).children.value(0) : t); break;
    case 2: pl = Place::into(parent, doc().at(parent).children.value(doc().indexInParent(t) + 1)); break;
    case 3: pl = Place::into(parent, t); break;
    default: {
        const NodeId root = doc().rootOf(t);
        pl = Place::canvas(freeSpot(root, doc().root(root) ? doc().root(root)->y : 0));
    }
    }
    if ((option == 2 || option == 3) && parent.isNull()) { Drop d; d.why = QStringLiteral("it stands alone"); return d; }
    return describe(pl, option == 1 || option == 4 ? t : pl.kind == Place::Replace ? pl.target : pl.parent);
}

bool Canvas::place(const Drop &d) {
    if (!d.valid) { say(d.why.isEmpty() ? QStringLiteral("Nothing was moved") : d.why); return false; }
    const Registry r = reg();
    const Place pl = d.place;
    const NodeId src = carried_, landed = carriedTree_.root;
    const Subtree t = carriedTree_;
    const bool copy = copy_;
    Slide slide{0, landed, keyboardPickup_ ? QPointF(-kHeld, -kHeld) : toWorld(cursor_) - grab_ - QPointF(kHeld, kHeld) * rise_, {}};
    const bool byHand = !keyboardPickup_, moving = relief_ && !calm_;
    for (const NodeId &id : {doc().rootOf(src), d.root})
        if (moving && doc().root(id)) { const auto now = handled(id); slide.was.insert(id, now ? *now : layoutOf(id)); }
    for (NodeId id = d.owner; !id.isNull(); id = doc().parent(id))
        if (view.collapsed.remove(id)) layouts_.remove(d.root);
    parts_.clear();                                        // the slide starts from the parted blocks
    endCarry();
    const NodeId under = d.under;
    const bool ok = !under.isNull() ? run(QStringLiteral("stand on another"), [=](Document &x) {
                        if (copy) if (const EditError e = insertTree(x, r, t, pl); !e.isEmpty()) return e;
                        if (const Root *o = x.root(landed); o && o->on == under) return EditError();
                        return stackRoot(x, landed, under);
                    })
                  : copy ? run(QStringLiteral("duplicate"), [=](Document &x) { return insertTree(x, r, t, pl); })
                         : run(QStringLiteral("move"), [=](Document &x) { return moveNode(x, r, src, pl); });
    if (ok) {
        selected_ = {};
        select(landed);
        const NodeId root = doc().rootOf(landed);
        if (view.zOrder.removeOne(root)) view.zOrder << root;
        const Root *r = doc().root(root);
        if (const Box *b = r ? box(landed) : nullptr; b && moving) {
            if (byHand) slide.from -= QPointF(r->x, r->y) + b->rect.topLeft();
            if (!slide.was.contains(root)) slide.was.insert(root, {});
            slide.at = realTime().steadyNs();
            slide_ = slide;
            slid_ = 0;
            update();
        }
    }
    return ok;
}

// ---- Mouse ----------------------------------------------------------------------------------------------------

void Canvas::mousePressEvent(QMouseEvent *e) {
    setFocus();
    touched_ = true;
    if (editor_->isVisible()) commitEditor();
    cursor_ = pressScreen_ = e->position();
    pressWorld_ = toWorld(pressScreen_);
    pressPanX_ = view.panX;
    pressPanY_ = view.panY;
    pressMods_ = e->modifiers();
    if (e->button() == Qt::MiddleButton) { if (mode_ == Mode::Idle) mode_ = Mode::Pan; return; }
    if (e->button() != Qt::LeftButton) return;
    if (mode_ == Mode::Pickup) {
        keyboardPickup_ = false;
        const Drop d = dropAt(pressWorld_);
        if (d.valid) place(d); else say(d.why.isEmpty() ? QStringLiteral("Choose somewhere else, or press Escape") : d.why);
        return;
    }
    if (mode_ == Mode::PickTarget) { finishTargetPick(nodeAt(pressScreen_)); return; }
    quickPress_ = false;
    for (const Quick &q : quicks()) if (q.rect.contains(pressScreen_)) { quickPress_ = true; trigger(q.action); hoverAt(pressScreen_); return; }
    NodeId root;
    if (hitMark(pressWorld_, &root)) { toggleArm(root); return; }
    const NodeId id = nodeAt(pressScreen_);
    if (!id.isNull()) {
        const NodeId r = doc().rootOf(id);
        if (view.zOrder.removeOne(r)) view.zOrder << r;
        const Box *b = box(id);
        const Root *rr = doc().root(r);
        if (b->foldable && b->disclosure().contains(pressWorld_ - QPointF(rr->x, rr->y))) { select(id); toggleCollapse(id); return; }
        if (scrubHandle(id).contains(pressScreen_)) {
            perf_->sync();
            select(id);
            scrub_ = id;
            scrubBase_ = doc().at(id).value;
            scrubStep_ = 0;
            scrubKey_ = QStringLiteral("scrub:%1").arg(++gesture_);
            perf_->session.setPickup({r});
            mode_ = Mode::Scrub;
            setCursor(Qt::SizeHorCursor);
            return;
        }
    }
    select(id);
    pressed_ = id;
    mode_ = Mode::Press;
    update();
}

void Canvas::nudge(const NodeId &id, int steps, const QString &key, const QString &base) {
    QString text = base;
    if (steps) {
        if (isIntegerLexeme(base)) text = QString::number(qint64(base.toDouble()) + steps);
        else {
            const int places = std::clamp(int(base.section(u'.', 1).size()), 2, 8);
            text = base.contains(u'e', Qt::CaseInsensitive) ? QString::number(base.toDouble() * std::pow(1.01, steps), 'g', 8)
                                                             : QString::number(base.toDouble() + steps * 0.01, 'f', places);
            if (!text.contains(u'.') && !text.contains(u'e')) text += QStringLiteral(".0");
        }
    }
    if (text == doc().at(id).value) return;
    run(QStringLiteral("change value"), [id, text](Document &d) { return setAtom(d, id, text); }, key);
}

void Canvas::mouseMoveEvent(QMouseEvent *e) {
    cursor_ = e->position();
    const QPointF d = cursor_ - pressScreen_;
    switch (mode_) {
    case Mode::Press: {
        if (std::hypot(d.x(), d.y()) < 5) return;
        if (pressed_.isNull()) { mode_ = Mode::Pan; break; }
        NodeId id = pressed_;
        const Tag t = doc().at(id).tag;
        if (t == Tag::Hole) { mode_ = Mode::Idle; return; }
        if (t == Tag::Declaration && doc().at(doc().parent(id)).tag == Tag::Binding) id = doc().parent(id);
        const Root *r = doc().root(doc().rootOf(id));
        const Box *b = box(id);
        beginCarry(id, pressMods_ & Qt::AltModifier, pressWorld_ - QPointF(r->x, r->y) - b->rect.topLeft());
        mode_ = Mode::Drag;
        setCursor(Qt::ClosedHandCursor);
        [[fallthrough]];
    }
    case Mode::Drag: {
        drop_ = dropAt(toWorld(cursor_));
        const bool edge = cursor_.x() < 24 || cursor_.y() < 24 || cursor_.x() > width() - 24 || cursor_.y() > height() - 24;
        if (edge && !edge_.isActive()) edge_.start(); else if (!edge) edge_.stop();
        update();
        Q_EMIT statusChanged();
        return;
    }
    case Mode::Pickup:
        keyboardPickup_ = false;
        drop_ = dropAt(toWorld(cursor_));
        update();
        Q_EMIT statusChanged();
        return;
    case Mode::PickTarget: hover_ = nodeAt(cursor_); update(); return;
    case Mode::Scrub: {
        const int s = int(d.x() / 6);
        if (s != scrubStep_) { scrubStep_ = s; nudge(scrub_, s, scrubKey_, scrubBase_); }
        return;
    }
    case Mode::Idle: {
        hoverAt(cursor_);
        return;
    }
    case Mode::Pan: break;
    }
    setCursor(Qt::ClosedHandCursor);
    view.panX = pressPanX_ + d.x();
    view.panY = pressPanY_ + d.y();
    update();
    Q_EMIT viewChanged();
}

void Canvas::mouseReleaseEvent(QMouseEvent *e) {
    if (mode_ == Mode::Pan) { mode_ = Mode::Idle; unsetCursor(); Q_EMIT viewChanged(); return; }
    if (e->button() != Qt::LeftButton) return;
    if (mode_ == Mode::Press) {                            // a click; on an empty place it opens the chooser
        mode_ = Mode::Idle;
        update();
        if (doc().at(pressed_).tag == Tag::Hole) edit(pressed_);
        else if (overGap(pressed_, pressScreen_)) addInside(pressed_);
        return;
    }
    if (mode_ == Mode::Scrub) {
        mode_ = Mode::Idle;
        scrub_ = {};
        perf_->session.breakMerge();
        perf_->session.setPickup({});
        unsetCursor();
        return;
    }
    if (mode_ == Mode::Drag) {
        drop_ = dropAt(toWorld(e->position()));
        const Drop d = drop_;
        if (!place(d)) { if (mode_ != Mode::Idle) endCarry(); }
    }
}

void Canvas::mouseDoubleClickEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton || (mode_ != Mode::Idle && mode_ != Mode::Press)) return;
    mode_ = Mode::Idle;
    for (const Quick &q : quicks()) if (q.rect.contains(e->position())) { trigger(q.action); return; }
    if (quickPress_) return;                               // the button has gone, and this click was meant for it
    NodeId root;
    if (hitMark(toWorld(e->position()), &root)) { toggleArm(root); return; }
    const NodeId id = nodeAt(e->position());
    if (id.isNull()) { create(Place::canvas(toWorld(e->position())), e->position().toPoint(), {}); return; }
    const Box *b = box(id);
    const Root *r = doc().root(doc().rootOf(id));
    if (b->disclosure().contains(toWorld(e->position()) - QPointF(r->x, r->y))) { toggleCollapse(id); return; }
    select(id);
    edit(id);
}

void Canvas::wheelEvent(QWheelEvent *e) {
    // A trackpad pans with two fingers; a wheel, or a pinch with Ctrl, zooms.
    if (!e->pixelDelta().isNull() && !(e->modifiers() & Qt::ControlModifier) && e->phase() != Qt::NoScrollPhase) {
        view.panX += e->pixelDelta().x();
        view.panY += e->pixelDelta().y();
        update();
        Q_EMIT viewChanged();
    } else zoomBy(std::pow(1.0015, e->angleDelta().y()), e->position());
    e->accept();
}

bool Canvas::event(QEvent *e) {
    if (e->type() == QEvent::NativeGesture) {
        auto *g = static_cast<QNativeGestureEvent *>(e);
        if (g->gestureType() == Qt::ZoomNativeGesture) { zoomBy(1 + g->value(), g->position()); return true; }
    }
    if (e->type() == QEvent::ShortcutOverride) {           // plain keys belong to the canvas, not to menus
        auto *k = static_cast<QKeyEvent *>(e);
        if (!(k->modifiers() & (Qt::ControlModifier | Qt::MetaModifier | Qt::AltModifier))) { e->accept(); return true; }
    }
    return QWidget::event(e);
}

void Canvas::contextMenuEvent(QContextMenuEvent *e) {
    if (mode_ != Mode::Idle) return;
    if (e->reason() == QContextMenuEvent::Mouse) {
        cursor_ = e->pos();
        NodeId root;
        select(hitMark(toWorld(e->pos()), &root) ? root : nodeAt(e->pos()));
        openMenu(e->globalPos());
    } else trigger(QStringLiteral("menu"));
}

void Canvas::focusOutEvent(QFocusEvent *e) {
    if (e->reason() != Qt::PopupFocusReason && (mode_ == Mode::Drag || mode_ == Mode::Press || mode_ == Mode::Scrub)) {
        if (mode_ == Mode::Drag) say(QStringLiteral("Move cancelled"));
        cancel();
    }
    QWidget::focusOutEvent(e);
}

// ---- Keyboard -------------------------------------------------------------------------------------------------

void Canvas::step(int dx, int dy) {
    const bool carrying = mode_ == Mode::Pickup;
    NodeId &at = carrying ? dropTarget_ : mode_ == Mode::PickTarget ? hover_ : selected_;
    const Document &d = doc();
    NodeId to;
    if (dx < 0) {
        to = d.parent(at);
        while (!to.isNull() && (d.at(to).tag == Tag::Bindings || d.at(to).tag == Tag::Params)) to = d.parent(to);
        if (to.isNull()) return;
    } else {
        QList<NodeId> flat;
        for (const Root &r : d.roots) {
            const RootLayout &l = layoutOf(r.id);
            for (size_t i = 0; i < l.boxes.size();) {
                if (carrying && l.boxes[i].id == carried_) { i = size_t(l.boxes[i].end); continue; }
                if (l.boxes[i].style != Box::Group) flat << l.boxes[i].id;
                ++i;
            }
        }
        if (flat.isEmpty()) return;
        const qsizetype i = flat.indexOf(at);
        if (dx > 0) {
            if (view.collapsed.contains(at)) { toggleCollapse(at); return; }
            if (i < 0 || i + 1 >= flat.size() || !d.isAncestorOrSelf(at, flat[i + 1])) return;
            to = flat[i + 1];
        } else to = i < 0 ? flat.first() : flat[std::clamp<qsizetype>(i + dy, 0, flat.size() - 1)];
    }
    if (!carrying && mode_ != Mode::PickTarget) { select(to); reveal(to); return; }
    at = to;
    reveal(to);
    if (carrying) {
        keyboardPickup_ = true;
        for (int o = 0; o < 5; ++o) { dropOption_ = o; drop_ = dropOn(to, o); if (drop_.valid) break; }
    }
    update();
    Q_EMIT statusChanged();
}

void Canvas::cycleRoots(int d) {
    const auto &r = doc().roots;
    if (r.isEmpty()) return;
    const int i = doc().rootIndex(doc().rootOf(selected_)), n = int(r.size());
    const NodeId to = r[i < 0 ? (d > 0 ? 0 : n - 1) : (i + d + n) % n].id;
    select(to);
    reveal(to);
    update();
}

void Canvas::keyPressEvent(QKeyEvent *e) {
    if (e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) { QWidget::keyPressEvent(e); return; }
    const bool shift = e->modifiers() & Qt::ShiftModifier, alt = e->modifiers() & Qt::AltModifier;
    const double pan = 48;
    touched_ = true;
    const auto moveView = [&](double x, double y) { view.panX += x; view.panY += y; update(); Q_EMIT viewChanged(); };
    switch (e->key()) {                                    // these work in every mode
    case Qt::Key_I: moveView(0, pan); return;
    case Qt::Key_K: moveView(0, -pan); return;
    case Qt::Key_J: moveView(pan, 0); return;
    case Qt::Key_L: moveView(-pan, 0); return;
    case Qt::Key_Equal: case Qt::Key_Plus: zoomBy(1.2, QPointF(width() / 2.0, height() / 2.0)); return;
    case Qt::Key_Minus: zoomBy(1 / 1.2, QPointF(width() / 2.0, height() / 2.0)); return;
    case Qt::Key_0: frame(true); return;
    case Qt::Key_Space: if (!e->isAutoRepeat()) perf_->toggle(); return;
    case Qt::Key_Escape: if (mode_ != Mode::Idle) cancel(); else select({}); return;
    case Qt::Key_Up: if (alt && doc().at(selected_).tag == Tag::Number) { nudge(selected_, 1, {}, doc().at(selected_).value); return; } step(0, -1); return;
    case Qt::Key_Down: if (alt && doc().at(selected_).tag == Tag::Number) { nudge(selected_, -1, {}, doc().at(selected_).value); return; } step(0, 1); return;
    case Qt::Key_Left: step(-1, 0); return;
    case Qt::Key_Right: step(1, 0); return;
    default: break;
    }
    if (mode_ == Mode::Pickup) {
        if (e->key() == Qt::Key_Tab || e->key() == Qt::Key_Backtab) {
            const int dir = e->key() == Qt::Key_Tab ? 1 : 4;
            keyboardPickup_ = true;
            for (int i = 0; i < 5; ++i) { dropOption_ = (dropOption_ + dir) % 5; drop_ = dropOn(dropTarget_, dropOption_); if (drop_.valid) break; }
            update();
            Q_EMIT statusChanged();
        } else if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) place(drop_);
        return;
    }
    if (mode_ == Mode::PickTarget) {
        if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) finishTargetPick(hover_);
        return;
    }
    if (mode_ != Mode::Idle) return;
    static const QHash<int, QString> keys = {
        {Qt::Key_N, QStringLiteral("new")}, {Qt::Key_X, QStringLiteral("pickup")}, {Qt::Key_A, QStringLiteral("arm")}, {Qt::Key_C, QStringLiteral("collapse")}, {Qt::Key_G, QStringLiteral("stand")},
        {Qt::Key_Delete, QStringLiteral("delete")}, {Qt::Key_Backspace, QStringLiteral("delete")}, {Qt::Key_F, QStringLiteral("frame")}, {Qt::Key_H, QStringLiteral("chrome")},
        {Qt::Key_M, QStringLiteral("menu")}, {Qt::Key_Menu, QStringLiteral("menu")}, {Qt::Key_Return, QStringLiteral("edit")}, {Qt::Key_Enter, QStringLiteral("edit")}};
    if (e->key() == Qt::Key_Tab) { cycleRoots(1); return; }
    if (e->key() == Qt::Key_Backtab) { cycleRoots(-1); return; }
    if (e->key() == Qt::Key_D) { trigger(shift ? QStringLiteral("detach") : QStringLiteral("duplicate")); return; }
    if (keys.contains(e->key())) { trigger(keys.value(e->key())); return; }
    QWidget::keyPressEvent(e);
}

// ---- Editing --------------------------------------------------------------------------------------------------

void Canvas::openEditor(const NodeId &id) {
    const QRectF r = screenRect(id);
    if (r.isEmpty()) return;
    editing_ = id;
    QFont f = metrics_->font;
    f.setPixelSize(std::max(11, int(f.pixelSize() * view.zoom)));
    editor_->setFont(f);
    editor_->setText(doc().at(id).tag == Tag::Hole ? QString() : doc().at(id).value);
    editor_->setAccessibleName(QStringLiteral("Value of ") + nodeLabel(doc(), id));
    editor_->setGeometry(r.toRect().adjusted(-2, -2, std::max(2, int(90 - r.width())), 2));
    editor_->show();
    editor_->selectAll();
    editor_->setFocus();
}

void Canvas::closeEditor() {
    if (!editor_->isVisible()) return;
    editing_ = {};
    editor_->hide();
    setFocus();
}

void Canvas::commitEditor() {
    if (editing_.isNull()) return;
    const QString text = editor_->text();
    const NodeId id = editing_;
    if (text.trimmed() == doc().at(id).value || run(QStringLiteral("change value"), [id, text](Document &d) { return setAtom(d, id, text); })) closeEditor();
}

bool Canvas::eventFilter(QObject *o, QEvent *e) {
    if (o == editor_ && e->type() == QEvent::KeyPress) {
        const int k = static_cast<QKeyEvent *>(e)->key();
        if (k == Qt::Key_Return || k == Qt::Key_Enter || k == Qt::Key_Tab) { commitEditor(); return true; }
        if (k == Qt::Key_Escape) { closeEditor(); return true; }
    }
    if (o == editor_ && e->type() == QEvent::FocusOut && editor_->isVisible()) { commitEditor(); if (editor_->isVisible()) closeEditor(); }
    return QWidget::eventFilter(o, e);
}

// Next to the totem, so a chooser does not hide the block it is for.
QPoint Canvas::beside(const NodeId &id) const {
    const NodeId root = doc().rootOf(id);
    return QPointF(screenRectOf(root, layoutOf(root).bounds()).right() + 10, screenRect(id).top()).toPoint();
}

void Canvas::create(const Place &pl, const QPoint &at, const NodeId &near) {
    perf_->sync();
    const Registry r = reg();
    chooser_->open(pl.kind == Place::Canvas ? at : beside(pl.kind == Place::Replace ? pl.target : pl.parent), pl.kind == Place::Canvas ? QStringLiteral("New totem: type to search") : QStringLiteral("Add: type a name or a number"), choicesFor(doc(), r, pl, near),
        [this, pl, r](const Subtree &t) { return canPlace(doc(), r, t, pl).isEmpty(); },
        [this, pl, r](const Choice &c) {
            if (c.action == u"pick") { beginTargetPick(pl.target); return; }
            Place at2 = pl;
            if (pl.kind == Place::Replace && doc().at(pl.target).tag != Tag::Hole) { const NodeId root = doc().rootOf(pl.target); at2.displaced = freeSpot(root, doc().root(root)->y); }
            if (pl.kind == Place::Insert && view.collapsed.remove(pl.parent)) layouts_.remove(doc().rootOf(pl.parent));
            Subtree made = *c.tree;
            if (const Node &top = made.nodes[made.root]; top.value == u"share") {      // everyone will see this name, so it has to be a new one
                const NodeId decl = made.nodes[made.nodes[top.children.value(0)].children.value(0)].children.value(0);
                made.nodes[decl].value = uniqueName(doc(), doc().rootOf(pl.kind == Place::Replace ? pl.target : pl.parent), QStringLiteral("x"));
            }
            if (!run(QStringLiteral("add ") + c.label, [t = made, r, at2](Document &d) { return insertTree(d, r, t, at2); })) return;
            NodeId hole;                                    // carry on with the first empty slot
            doc().walk(c.tree->root, [&](const NodeId &id, const Node &n) { if (hole.isNull() && n.tag == Tag::Hole) hole = id; });
            select(hole.isNull() ? c.tree->root : hole);
        });
}

void Canvas::addInside(const NodeId &form) { create(Place::into(form), screenRect(form).bottomLeft().toPoint() + QPoint(12, 4), {}); }

void Canvas::edit(const NodeId &id) {
    const Node n = doc().at(id);
    const QPoint below = screenRect(id).bottomLeft().toPoint() + QPoint(0, 4);
    switch (n.tag) {
    case Tag::Number: case Tag::Boolean: case Tag::Reference: case Tag::Declaration: openEditor(id); return;
    case Tag::Control: edit(n.children.value(0)); return;
    case Tag::Binding: edit(n.children.value(0)); return;
    case Tag::Hole: create(Place::over(id), below, id); return;
    case Tag::Target: beginTargetPick(id); return;
    case Tag::Instrument: {
        const NodeId play = doc().parent(id);
        QList<Choice> all;
        for (const QString &k : reg().keys()) {
            QStringList lost;                               // say what the change would set aside
            for (const NodeId &c : doc().at(play).children) if (doc().at(c).tag == Tag::Control && reg().find(k)->controlIndex(doc().at(c).value) < 0) lost << u':' + doc().at(c).value;
            all << Choice{k, k == n.value ? QStringLiteral("current") : lost.isEmpty() ? QStringLiteral("keeps every control") : QStringLiteral("sets aside ") + lost.join(QStringLiteral(", ")), {}, {}, k};
        }
        chooser_->open(beside(id), QStringLiteral("Instrument"), all, {}, [this, id](const Choice &c) {
            const NodeId root = doc().rootOf(id);
            const QPointF spot = freeSpot(root, doc().root(root)->y);
            run(QStringLiteral("change instrument"), [id, k = c.action, r = reg(), spot](Document &d) { return setInstrument(d, r, id, k, spot); });
        });
        return;
    }
    case Tag::Form:
        for (const NodeId &c : n.children) if (doc().at(c).tag == Tag::Hole) { select(c); edit(c); return; }
        if (canInsertAt(n, int(n.children.size()))) addInside(id);
        else if (!n.children.isEmpty()) { select(n.children[0]); edit(n.children[0]); }
        return;
    default: return;
    }
}

void Canvas::beginTargetPick(const NodeId &hole) {
    pickHole_ = hole;
    hover_ = doc().rootOf(hole);
    mode_ = Mode::PickTarget;
    setFocus();
    setCursor(Qt::CrossCursor);
    update();
    Q_EMIT statusChanged();
}

void Canvas::finishTargetPick(const NodeId &at) {
    const NodeId id = pickable(at);
    if (!stacking_.isNull()) {
        if (id.isNull()) { say(QStringLiteral("Choose a totem to stand on")); return; }
        const NodeId up = stacking_;
        Document probe = doc();
        if (const EditError e = stackRoot(probe, up, id); !e.isEmpty()) { say(e); return; }
        endCarry();
        stacking_ = hover_ = {};
        run(QStringLiteral("stand on another"), [up, id](Document &d) { return stackRoot(d, up, id); });
        return;
    }
    const NodeId hole = pickHole_;
    const Role role = roleAt(doc().at(doc().parent(hole)), doc().indexInParent(hole));
    const Node &n = doc().at(id);
    QString why;
    if (id.isNull() || doc().at(doc().rootOf(id)).value != u"run") why = QStringLiteral("Choose something in a totem");
    else if (role == Role::RunTarget && id == doc().rootOf(hole) && doc().at(doc().parent(hole)).value == u"wake") why = QStringLiteral("A totem cannot wake itself");
    else if (role == Role::ListTarget && !(n.tag == Tag::Form && n.value == u"list" && !n.children.isEmpty())) why = QStringLiteral("Choose a list with items in it");
    else if (role == Role::NumberTarget && n.tag != Tag::Number) why = QStringLiteral("Choose a number");
    if (!why.isEmpty()) { say(why); return; }
    endCarry();
    pickHole_ = hover_ = {};
    if (run(QStringLiteral("pick target"), [hole, id](Document &d) { d.nodes[hole] = Node{Tag::Target, id.toString(QUuid::WithoutBraces), {}}; return EditError(); })) { selected_ = {}; select(hole); }
}

void Canvas::wrap(const NodeId &id) {
    QList<Choice> all;
    const Registry r = reg();
    for (const OpInfo &o : operators()) {
        const Subtree t = makeTemplate(o.make);
        Document probe = doc();
        if (wrapNode(probe, r, id, t).isEmpty()) all << Choice{QString::fromLatin1(o.name), QString::fromLatin1(o.help), QString::fromLatin1(o.category), t, {}};
    }
    chooser_->open(beside(id), QStringLiteral("Wrap in…"), all, {}, [this, id, r](const Choice &c) {
        if (run(QStringLiteral("wrap in ") + c.label, [id, r, t = *c.tree](Document &d) { return wrapNode(d, r, id, t); })) select(c.tree->root);
    });
}

void Canvas::toggleCollapse(const NodeId &id) {
    if (doc().at(id).tag != Tag::Form || doc().at(id).children.isEmpty()) return;
    if (!view.collapsed.remove(id)) view.collapsed.insert(id);
    layouts_.remove(doc().rootOf(id));
    restack();
    if (const NodeId s = selected_; !s.isNull() && !box(s)) select(id);
    update();
    Q_EMIT viewChanged();
}

void Canvas::duplicate(const NodeId &id) {
    const Subtree t = cloneFresh(doc().extract(id));
    const NodeId parent = doc().parent(id), root = doc().rootOf(id);
    Place pl = Place::canvas(freeSpot(root, doc().root(root)->y + (box(id) ? box(id)->rect.y() : 0)));
    const Tag tag = doc().at(id).tag;
    if (tag == Tag::Hole || tag == Tag::Bindings || tag == Tag::Params) return;
    if (!parent.isNull() && tag != Tag::Control) {
        const Place beside = Place::into(parent, doc().at(parent).children.value(doc().indexInParent(id) + 1));
        if (canPlace(doc(), reg(), t, beside).isEmpty()) pl = beside;
    }
    if (run(QStringLiteral("duplicate"), [t, pl, r = reg()](Document &d) { return insertTree(d, r, t, pl); })) select(t.root);
}

void Canvas::detach(const NodeId &picked) {
    NodeId id = picked;
    if (doc().at(id).tag == Tag::Declaration && doc().at(doc().parent(id)).tag == Tag::Binding) id = doc().parent(id);
    if (doc().parent(id).isNull()) { say(QStringLiteral("This piece is already on its own")); return; }
    const NodeId root = doc().rootOf(id);
    const Place pl = Place::canvas(freeSpot(root, doc().root(root)->y + (box(id) ? box(id)->rect.y() : 0)));
    run(QStringLiteral("detach"), [id, pl, r = reg()](Document &d) { return moveNode(d, r, id, pl); });
    update();
}

void Canvas::remove(const NodeId &id) {
    const NodeId parent = doc().parent(id);
    const int i = doc().indexInParent(id);
    if (!run(QStringLiteral("delete"), [id](Document &d) { return deleteNode(d, id); })) return;
    const QList<NodeId> kids = doc().at(parent).children;
    select(parent.isNull() ? NodeId() : i >= 0 && i < kids.size() ? kids[i] : doc().at(parent).tag == Tag::Bindings || doc().at(parent).tag == Tag::Params ? doc().parent(parent) : parent);
}

// Moves totems, so it is an edit like any other: one step to undo. Nothing is moved unless this is asked for.
void Canvas::levelGround() {
    struct Spot { NodeId id; QRectF at; bool armed; QPointF off = {}; };
    QList<Spot> all;
    double level = -1e9;
    for (const Root &r : doc().roots) {
        if (!r.on.isNull()) continue;                      // it goes where its pole goes
        all << Spot{r.id, {}, false};
        for (const NodeId &id : poleFrom(doc(), r.id)) {
            const Root *o = doc().root(id);
            all.last().at |= layoutOf(id).bounds().translated(o->x, o->y);
            all.last().armed |= o->armed;
        }
        all.last().off = QPointF(r.x, r.y) - all.last().at.topLeft();
        if (all.last().armed) level = std::max(level, all.last().at.bottom());
    }
    if (level < -1e8) { say(QStringLiteral("Arm a run first: only armed totems stand")); return; }
    std::stable_sort(all.begin(), all.end(), [](const Spot &a, const Spot &b) { return a.at.x() < b.at.x(); });
    // Standing in a row, with those lying down in another below. Each keeps its place across unless something is in the way.
    double next[2] = {-1e9, -1e9};
    for (Spot &s : all) {
        s.at.moveLeft(std::max(s.at.x(), next[s.armed]));
        if (s.armed) s.at.moveBottom(level); else s.at.moveTop(level + 90);
        next[s.armed] = s.at.right() + 60;
    }
    if (run(QStringLiteral("stand on level ground"), [all](Document &d) { for (const Spot &s : all) if (const EditError e = setRootPosition(d, s.id, s.at.topLeft() + s.off); !e.isEmpty()) return e; return EditError(); })) frame(true);
}

void Canvas::restack() {
    if (mode_ == Mode::Drag || mode_ == Mode::Pickup) return;      // nothing moves under the hand
    QHash<NodeId, QPointF> to;
    for (const Root &r : doc().roots) {
        if (!r.on.isNull()) continue;
        QRectF under = layoutOf(r.id).bounds().translated(r.x, r.y);
        for (const NodeId &id : poleFrom(doc(), r.id).mid(1)) {
            const QRectF b = layoutOf(id).bounds();
            const QPointF at(std::round(under.center().x() - b.width() / 2), std::round(under.top() - kCollar - b.height()));
            if (const Root *o = doc().root(id); o->x != at.x() || o->y != at.y()) to.insert(id, at);
            under = b.translated(at);
        }
    }
    if (!to.isEmpty()) perf_->session.place(to);
}

// A run let go over the head of another, by its own foot or by the pointer, stands on it.
NodeId Canvas::headAt(QPointF w) const {
    const QRectF mine = carriedLayout_.bounds().translated(w - grab_);
    const QPointF foot(mine.center().x(), mine.bottom());
    const QList<NodeId> along = carried_.isNull() ? QList<NodeId>() : poleFrom(doc(), carried_);
    NodeId best;
    double near = 1e9;
    for (const Root &r : doc().roots) {
        const NodeId rider = riderOf(doc(), r.id);
        if (doc().at(r.id).tag != Tag::Form || doc().at(r.id).value != u"run" || along.contains(r.id) || (!rider.isNull() && rider != carried_)) continue;
        const QRectF b = layoutOf(r.id).bounds().translated(r.x, r.y);
        const auto over = [&](QPointF at, double up, double down) { return at.x() > b.left() - 24 && at.x() < b.right() + 24 && at.y() > b.top() - up && at.y() < b.top() + down; };
        if (!over(foot, 36, 24) && !over(w, 36, metrics_->row)) continue;
        if (const double d = std::hypot(foot.x() - b.center().x(), foot.y() - b.top()); d < near) { near = d; best = r.id; }
    }
    return best;
}

void Canvas::beginStacking(const NodeId &root) {
    beginTargetPick({});
    stacking_ = root;
    hover_ = root;
    Q_EMIT statusChanged();
}

NodeId Canvas::pickable(const NodeId &id) const {
    const bool whole = !stacking_.isNull() || roleAt(doc().at(doc().parent(pickHole_)), doc().indexInParent(pickHole_)) == Role::RunTarget;
    return whole && doc().has(id) ? doc().rootOf(id) : id;
}

void Canvas::toggleArm(const NodeId &root) {
    const Root *r = doc().root(root);
    if (!r) return;
    const bool on = !r->armed;
    if (on && !(doc().at(root).tag == Tag::Form && doc().at(root).value == u"run")) { say(QStringLiteral("Only a complete run can be armed")); return; }
    run(on ? QStringLiteral("arm") : QStringLiteral("park"), [root, on, g = reg()](Document &d) { return setArmed(d, g, root, on); });
}

// ---- Actions --------------------------------------------------------------------------------------------------

QList<CanvasAction> Canvas::actions() {
    QList<CanvasAction> out;
    const NodeId s = selected_;
    const Node n = doc().at(s);
    const NodeId root = doc().rootOf(s);
    const bool has = !s.isNull() && doc().has(s), isRoot = has && doc().parent(s).isNull(), hole = n.tag == Tag::Hole;
    const bool form = has && n.tag == Tag::Form;
    const auto add = [&](const char *id, const QString &text, const char *key, bool on, std::function<void()> f) { out << CanvasAction{QString::fromLatin1(id), text, QString::fromLatin1(key), std::move(f), on}; };
    const auto centre = [this] { return QPoint(width() / 2 - 190, height() / 3); };

    add("new", has ? QStringLiteral("Add…") : QStringLiteral("New Totem…"), "N", true, [=, this] {
        if (!has) { create(Place::canvas(openSpot()), centre(), {}); return; }
        if (hole) { edit(s); return; }
        if (form && canInsertAt(n, int(n.children.size()))) { addInside(s); return; }
        const NodeId p = doc().parent(s);
        if (!p.isNull() && canInsertAt(doc().at(p), doc().indexInParent(s) + 1))
            create(Place::into(p, doc().at(p).children.value(doc().indexInParent(s) + 1)), screenRect(s).bottomLeft().toPoint(), s);
        else create(Place::canvas(openSpot()), centre(), {});
    });
    add("newloose", QStringLiteral("New Totem on Canvas…"), "", true, [=, this] { create(Place::canvas(openSpot()), centre(), {}); });
    if (has) {
        add("edit", form ? QStringLiteral("Fill or Add…") : n.tag == Tag::Declaration || n.tag == Tag::Binding ? QStringLiteral("Rename…") : n.tag == Tag::Instrument ? QStringLiteral("Change Instrument…") : n.tag == Tag::Target ? QStringLiteral("Pick Target…") : QStringLiteral("Edit Value…"), "Enter", true, [=, this] { edit(s); });
        if (n.tag == Tag::Number) {
            add("up", QStringLiteral("Step Up"), "Alt+Up", true, [=, this] { nudge(s, 1, {}, n.value); });
            add("down", QStringLiteral("Step Down"), "Alt+Down", true, [=, this] { nudge(s, -1, {}, n.value); });
        }
        if (form && n.value == u"play") add("control", QStringLiteral("Add Control…"), "", true, [=, this] { addInside(s); });
        if (form && n.value == u"let") add("binding", QStringLiteral("Add Binding…"), "", true, [=, this] { create(Place::into(n.children.value(0)), screenRect(s).bottomLeft().toPoint(), {}); });
        if (form && n.value == u"lambda") add("param", QStringLiteral("Add Parameter…"), "", true, [=, this] { create(Place::into(n.children.value(0)), screenRect(s).bottomLeft().toPoint(), {}); });
        if (form && (n.value == u"let" || n.value == u"lambda")) add("body", QStringLiteral("Add Body…"), "", true, [=, this] { addInside(s); });
        add("pickup", QStringLiteral("Pick Up"), "X", !hole, [=, this] {
            NodeId id = s;
            if (doc().at(id).tag == Tag::Declaration && doc().at(doc().parent(id)).tag == Tag::Binding) id = doc().parent(id);
            beginCarry(id, false, QPointF(10, 10));
            mode_ = Mode::Pickup;
            keyboardPickup_ = true;
            dropTarget_ = doc().parent(id);
            while (!dropTarget_.isNull() && (doc().at(dropTarget_).tag == Tag::Bindings || doc().at(dropTarget_).tag == Tag::Params)) dropTarget_ = doc().parent(dropTarget_);
            if (dropTarget_.isNull()) { dropTarget_ = id; dropOption_ = 4; } else dropOption_ = 0;
            drop_ = dropOn(dropTarget_, dropOption_);
            update();
            Q_EMIT statusChanged();
        });
        add("duplicate", QStringLiteral("Duplicate"), "D", !hole, [=, this] { duplicate(s); });
        add("detach", QStringLiteral("Detach"), "Shift+D", !isRoot && !hole, [=, this] { detach(s); });
        add("wrap", QStringLiteral("Wrap in…"), "", !hole, [=, this] { wrap(s); });
        add("delete", QStringLiteral("Delete"), "Backspace", true, [=, this] { remove(s); });
        if (form) add("collapse", view.collapsed.contains(s) ? QStringLiteral("Expand") : QStringLiteral("Collapse"), "C", !n.children.isEmpty(), [=, this] { toggleCollapse(s); });
        if (isRoot) {
            const bool on = doc().root(s)->armed;
            add("arm", on ? QStringLiteral("Park") : QStringLiteral("Arm"), "A", form && n.value == u"run", [=, this] { toggleArm(s); });
            const bool whole = form && n.value == u"run";
            const auto others = std::count_if(doc().roots.begin(), doc().roots.end(), [this](const Root &o) { return doc().at(o.id).value == u"run"; });
            add("stack", QStringLiteral("Stand on Another Totem…"), "", whole && others > 1, [=, this] { beginStacking(s); });
            add("unstack", QStringLiteral("Step Down"), "", !doc().root(s)->on.isNull(), [=, this] {
                NodeId base = s;
                while (doc().root(base) && !doc().root(base)->on.isNull()) base = doc().root(base)->on;
                const double foot = doc().root(base)->y + layoutOf(base).bounds().height();
                run(QStringLiteral("step down"), [s, at = freeSpot(base, foot - layoutOf(s).bounds().height())](Document &d) { return setRootPosition(d, s, at); });
            });
            add("earlier", QStringLiteral("Move Earlier"), "", doc().rootIndex(s) > 0, [=, this] { run(QStringLiteral("move earlier"), [s](Document &d) { return shiftRoot(d, s, -1); }); });
            add("later", QStringLiteral("Move Later"), "", doc().rootIndex(s) + 1 < doc().roots.size(), [=, this] { run(QStringLiteral("move later"), [s](Document &d) { return shiftRoot(d, s, 1); }); });
        }
        if (perf_->session.dirty(root)) add("restore", QStringLiteral("Restore Playing Version"), "", perf_->session.held(root), [=, this] { perf_->sync(); perf_->session.restorePlaying(root); });
    }
    add("frame", has ? QStringLiteral("Frame Selected") : QStringLiteral("Frame All"), "F", true, [this] { frame(false); });
    add("fit", QStringLiteral("Fit to Screen"), "0", true, [this] { frame(true); });
    add("stand", QStringLiteral("Stand on Level Ground"), "G", std::any_of(doc().roots.begin(), doc().roots.end(), [](const Root &r) { return r.armed; }), [this] { levelGround(); });
    add("zoomin", QStringLiteral("Zoom In"), "=", true, [this] { zoomBy(1.2, QPointF(width() / 2.0, height() / 2.0)); });
    add("zoomout", QStringLiteral("Zoom Out"), "-", true, [this] { zoomBy(1 / 1.2, QPointF(width() / 2.0, height() / 2.0)); });
    add("undo", QStringLiteral("Undo ") + perf_->session.undoLabel(), "", perf_->session.canUndo(), [this] { perf_->sync(); perf_->session.undo(); });
    add("redo", QStringLiteral("Redo"), "", perf_->session.canRedo(), [this] { perf_->sync(); perf_->session.redo(); });
    add("freeze", perf_->session.frozen() ? QStringLiteral("Release Freeze") : QStringLiteral("Freeze Automatic Edits"), "", doc().allowEdits, [this] { perf_->session.setFrozen(!perf_->session.frozen()); });
    add("allow", doc().allowEdits ? QStringLiteral("Disallow Edits") : QStringLiteral("Allow Edits"), "", true, [this] { perf_->session.setAllowEdits(!doc().allowEdits); });
    add("chrome", QStringLiteral("Show or Hide Controls"), "H", true, [this] { Q_EMIT hideControls(); });
    add("play", perf_->running() ? QStringLiteral("Stop") : QStringLiteral("Run"), "Space", true, [this] { perf_->toggle(); });
    add("panic", QStringLiteral("Panic"), "Escape Escape", true, [this] { perf_->panic(); });
    add("menu", QStringLiteral("Show Menu"), "M", true, [this] {
        const QRectF r = selected_.isNull() ? QRectF(width() / 2.0, height() / 3.0, 0, 0) : screenRect(selected_);
        openMenu(mapToGlobal(r.bottomLeft().toPoint()));
    });
    return out;
}

bool Canvas::trigger(const QString &id) {
    for (const CanvasAction &a : actions())
        if (a.id == id) { if (a.enabled) { const auto f = a.run; f(); } return a.enabled; }
    return false;
}

void Canvas::openMenu(const QPoint &at) {
    auto *m = new QMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    for (const CanvasAction &a : actions()) {
        if (a.id == u"menu") continue;
        if (a.id == u"frame" || a.id == u"undo" || a.id == u"freeze" || a.id == u"chrome") m->addSeparator();
        QAction *q = m->addAction(a.key.isEmpty() ? a.text : a.text + u'\t' + a.key);
        q->setObjectName(a.id);
        q->setEnabled(a.enabled);
        const bool here = a.id == u"new" && selected_.isNull();   // create where the pointer was
        connect(q, &QAction::triggered, this, [this, id = a.id, here, p = cursor_] {
            if (here && rect().contains(p.toPoint())) create(Place::canvas(toWorld(p)), p.toPoint(), {}); else trigger(id);
        }, Qt::QueuedConnection);
    }
    m->popup(at);
}

}
