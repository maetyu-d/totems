#include "ui/navigator.h"
#include "ui/canvas.h"
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>
#include <QVBoxLayout>

namespace totems {

static QRectF inView(const Canvas *c) { return QRectF(c->toWorld({0, 0}), c->toWorld(QPointF(c->width(), c->height() - 32))); }

Overview::Overview(Canvas *c, QWidget *parent) : QWidget(parent), canvas_(c) {
    setFixedSize(190, 120);
    setCursor(Qt::OpenHandCursor);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setToolTip(QStringLiteral("Drag to move around"));
    setAccessibleName(QStringLiteral("Overview of the canvas"));
}

QTransform Overview::map() const {
    if (dragging_) return held_;
    const QRectF all = canvas_->extent() | inView(canvas_);
    const double k = std::min((width() - 8) / all.width(), (height() - 8) / all.height());
    return QTransform(k, 0, 0, k, width() / 2.0 - all.center().x() * k, height() / 2.0 - all.center().y() * k);
}

void Overview::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), QColor(0x1a, 0x1a, 0x1a));
    const QTransform t = map();
    const bool land = canvas_->relief();
    if (land) for (const Canvas::Ground &g : canvas_->ground()) {      // a skyline, on the same ground
        const double x = std::max(0.0, t.m11() * g.from + t.dx()), right = std::min(double(width()), t.m11() * g.to + t.dx()), y = std::max(0.0, t.m22() * g.y + t.dy());
        if (right > x && y < height()) p.fillRect(QRectF(x, y, right - x, height() - y), canvas_->monochrome() ? QColor(48, 48, 48) : canvas_->carved() ? QColor(92, 68, 50) : QColor(62, 46, 33));
    }
    for (const Root &r : canvas_->document().roots) {
        QRectF b = t.mapRect(canvas_->layoutOf(r.id).bounds().translated(r.x, r.y));
        b.setWidth(std::max(2.0, b.width()));
        b.setHeight(std::max(2.0, b.height()));
        p.fillRect(b, canvas_->carved() ? (r.armed ? canvas_->toneOf(r.id) : canvas_->toneOf(r.id).darker(220)) : r.armed ? lookFor(Tag::Form, {}, false, canvas_->monochrome()).fill : land ? QColor(0x5a, 0x55, 0x50) : QColor(0x77, 0x77, 0x77));
    }
    p.setPen(QColor(0x66, 0x66, 0x66));
    p.drawRect(rect().adjusted(0, 0, -1, -1));
    p.setPen(QPen(Qt::white, 1.5));
    p.drawRect(t.mapRect(inView(canvas_)).intersected(QRectF(rect()).adjusted(1, 1, -2, -2)));
}

void Overview::go(QPointF at) { canvas_->centreOn(held_.inverted().map(at - grip_)); }

void Overview::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) return;
    held_ = map();
    dragging_ = true;
    const QRectF v = held_.mapRect(inView(canvas_));
    grip_ = v.contains(e->position()) ? e->position() - v.center() : QPointF();   // take hold of the frame, or bring it here
    setCursor(Qt::ClosedHandCursor);
    go(e->position());
}
void Overview::mouseMoveEvent(QMouseEvent *e) { if (dragging_) go(e->position()); }
void Overview::mouseReleaseEvent(QMouseEvent *) { dragging_ = false; setCursor(Qt::OpenHandCursor); canvas_->placeNavigator(); update(); }

Navigator::Navigator(Canvas *c) : QWidget(c), canvas_(c), map_(new Overview(c, this)) {
    setCursor(Qt::ArrowCursor);
    setStyleSheet(QStringLiteral("QToolButton{color:#fff;background:#2a2a2a;border:none;font-size:13px;font-weight:600;padding:0 9px;min-height:28px}QToolButton:hover{background:#fff;color:#000}"));
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(4);
    l->addWidget(map_, 0, Qt::AlignRight);
    auto *row = new QHBoxLayout;
    row->setSpacing(2);
    row->addStretch(1);
    const auto button = [&](const char *name, const QString &text, const QString &tip, auto act) {
        auto *b = new QToolButton(this);
        b->setObjectName(QString::fromLatin1(name));
        b->setText(text);
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        b->setFocusPolicy(Qt::NoFocus);
        QObject::connect(b, &QToolButton::clicked, c, act);
        row->addWidget(b);
        return b;
    };
    button("zoomout", QStringLiteral("−"), QStringLiteral("Zoom out (-)"), [c] { c->trigger(QStringLiteral("zoomout")); });
    scale_ = button("scale", QStringLiteral("100%"), QStringLiteral("Zoom to 100%"), [c] { c->zoomBy(1 / c->view.zoom, QPointF(c->width() / 2.0, c->height() / 2.0)); });
    scale_->setMinimumWidth(56);
    button("zoomin", QStringLiteral("+"), QStringLiteral("Zoom in (=)"), [c] { c->trigger(QStringLiteral("zoomin")); });
    button("fit", QStringLiteral("Fit"), QStringLiteral("Fit everything on screen (0)"), [c] { c->trigger(QStringLiteral("fit")); });
    l->addLayout(row);
}

void Navigator::refresh() {
    // Runs on every pan, zoom and edit, so it touches only what has changed.
    map_->update();
    if (const QString s = QStringLiteral("%1%").arg(qRound(canvas_->view.zoom * 100)); s != scale_->text()) scale_->setText(s);
    const QRectF all = canvas_->extent();
    const bool want = map_->cursor().shape() == Qt::ClosedHandCursor || (!all.isEmpty() && !inView(canvas_).adjusted(-1, -1, 1, 1).contains(all));
    if (want == map_->isVisibleTo(this) && height() == sizeHint().height()) return;
    map_->setVisible(want);
    adjustSize();
}

}
