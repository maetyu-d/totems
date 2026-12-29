// One set of cached rectangles for drawing, hit testing, drop previews and accessibility (spec §2).
#pragma once
#include "core/validate.h"
#include <QGlyphRun>
#include <QHash>
#include <QFont>
#include <QFontMetricsF>
#include <QRectF>
#include <vector>

namespace totems {

struct Metrics {
    explicit Metrics(double textScale = 1);
    QFont font;
    double row, pad = 8, indent = 12, lip = 6, disclosure = 14, minAtom = 56;
    double advance(const QString &) const;
    const QList<QGlyphRun> &glyphs(const QString &) const;   // shaped once, then reused at every zoom
    double ascent;
private:
    QFontMetricsF fm_;
    mutable QHash<QString, QList<QGlyphRun>> glyphs_;
};

struct Box {
    enum Style : quint8 { Form, Row, Atom, Group };   // Row: a control or binding with its value; Group: never drawn
    NodeId id;
    QRectF rect;              // everything the node encloses
    QRectF header;            // the row carrying its label
    QRectF gap;               // where an empty body accepts its first child
    QString text;
    double textX = 0;
    int parent = -1;
    int end = 0;              // one past the last descendant
    int depth = 0;
    Style style = Atom;
    Tag tag = Tag::Hole;
    bool collapsed = false, foldable = false;
    // What the block says about itself, filled in by annotate(). None of it changes the geometry.
    double level = -1;        // a number's place in its control's range, or among its neighbours in a list: 0 to 1
    int cells = 0;            // a counting form: how many steps before it comes round again
    int hold = 1;             // ticks spent on each step
    bool beat = false;        // its first step is the one that counts (zmod)
    bool stepped = false;     // a list read one item per tick
    QRectF disclosure() const { return foldable ? QRectF(header.x(), header.y(), 22, header.height()) : QRectF(); }
};

struct RootLayout {
    NodeId root;
    std::vector<Box> boxes;   // visible preorder, relative to the root's position
    QHash<NodeId, int> index;
    QRectF bounds() const { return boxes.empty() ? QRectF() : boxes[0].rect; }
    QRectF mark(const Metrics &m) const { return QRectF(-28, 0, 26, m.row); }
    int hit(QPointF local) const;   // deepest visible box, or -1
    int find(const NodeId &id) const { return index.value(id, -1); }
};

// The strip under a counting form is divided into its steps.
void annotate(const Document &, const Registry &, RootLayout &);
RootLayout layoutRoot(const Document &, const NodeId &root, const QSet<NodeId> &collapsed, const Metrics &);
QString nodeLabel(const Document &, const NodeId &);     // short description for people
QString totemName(const Document &, const NodeId &root);   // by what it plays, or what it shares
QString targetLabel(const Document &, const NodeId &target);

}
