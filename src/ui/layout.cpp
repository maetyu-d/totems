#include "ui/layout.h"
#include <QFontDatabase>
#include <QTextLayout>
#include <cmath>

namespace totems {

static QFont makeFont(double scale) {
    static const QStringList families = [] {
        QStringList have;
        for (const char *n : {"Menlo", "Cascadia Mono", "Consolas", "DejaVu Sans Mono", "Liberation Mono"})
            if (QFontDatabase::hasFamily(QString::fromLatin1(n))) have << QString::fromLatin1(n);
        return have.isEmpty() ? QStringList{QFontDatabase::systemFont(QFontDatabase::FixedFont).family()} : have;
    }();
    QFont f(families);
    f.setStyleHint(QFont::Monospace);
    f.setFixedPitch(true);
    f.setPixelSize(int(std::lround(16 * scale)));
    f.setWeight(QFont::Medium);
    f.setHintingPreference(QFont::PreferNoHinting);      // widths then scale exactly with zoom
    return f;
}

Metrics::Metrics(double s) : font(makeFont(s)), fm_(font) {
    row = std::max(24.0, std::ceil(fm_.height() + 4));
    ascent = std::round((row - fm_.height()) / 2 + fm_.ascent());
}
double Metrics::advance(const QString &t) const { return std::ceil(fm_.horizontalAdvance(t)); }

const QList<QGlyphRun> &Metrics::glyphs(const QString &t) const {
    auto it = glyphs_.constFind(t);
    if (it != glyphs_.cend()) return *it;
    if (glyphs_.size() > 8192) glyphs_.clear();           // a long scrub passes through many numbers
    QTextLayout l(t, font);
    l.beginLayout();
    QTextLine line = l.createLine();
    line.setLineWidth(1e6);
    l.endLayout();
    QList<QGlyphRun> runs = l.glyphRuns();
    for (QGlyphRun &r : runs) {                            // positions relative to the baseline
        QList<QPointF> at = r.positions();
        for (QPointF &p : at) p.ry() -= line.ascent();
        r.setPositions(at);
    }
    return *glyphs_.insert(t, runs);
}

QString totemName(const Document &d, const NodeId &root) {
    QStringList sounds, names;
    d.walk(root, [&](const NodeId &, const Node &n) { if (n.tag == Tag::Instrument && !sounds.contains(n.value)) sounds << n.value; });
    for (const NodeId &c : d.at(root).children)
        if (d.at(c).value == u"share") for (const NodeId &b : d.at(d.at(c).children.value(0)).children) names << d.at(d.at(b).children.value(0)).value;
    const QStringList &by = sounds.isEmpty() ? names : sounds;
    return by.isEmpty() ? QStringLiteral("run") : by.mid(0, 2).join(QStringLiteral(" + ")) + (by.size() > 2 ? QStringLiteral(" …") : QString());
}

QString targetLabel(const Document &d, const NodeId &t) {
    if (!d.has(t)) return QStringLiteral("missing");
    const Node &n = d.at(t);
    if (n.tag == Tag::Form && n.value == u"run") return totemName(d, t);
    if (n.tag != Tag::Form) return n.value;
    QStringList s{n.value};
    for (int i = 0; i < std::min<int>(3, int(n.children.size())); ++i) s << (d.at(n.children[i]).tag == Tag::Form ? QStringLiteral("(…)") : d.at(n.children[i]).value);
    if (n.children.size() > 3) s << QStringLiteral("…");
    return s.join(u' ');
}

QString nodeLabel(const Document &d, const NodeId &id) {
    const Node &n = d.at(id);
    switch (n.tag) {
    case Tag::Control: return u':' + n.value;
    case Tag::Binding: return d.at(n.children.value(0)).value;
    case Tag::Hole: return QStringLiteral("empty %1").arg(n.value);
    case Tag::Target: return QStringLiteral("target ") + targetLabel(d, NodeId::fromString(n.value));
    case Tag::Form:
        if (n.value == u"play" && !n.children.isEmpty()) return QStringLiteral("play ") + d.at(n.children[0]).value;
        return n.value;
    default: return n.value;
    }
}

int RootLayout::hit(QPointF p) const {
    if (boxes.empty() || !boxes[0].rect.contains(p)) return -1;
    int at = 0;
    for (int i = 1; i < boxes[size_t(at)].end;) {
        const Box &b = boxes[size_t(i)];
        // Half-open, so a shared edge belongs to exactly one sibling.
        const bool in = p.x() >= b.rect.left() && p.x() < b.rect.right() && p.y() >= b.rect.top() && p.y() < b.rect.bottom();
        if (in) { at = i; ++i; } else i = b.end;
    }
    while (at > 0 && boxes[size_t(at)].style == Box::Group) at = boxes[size_t(at)].parent;
    return at;
}

namespace {

struct Builder {
    const Document &d;
    const QSet<NodeId> &collapsed;
    const Metrics &m;
    RootLayout &out;

    int open(const NodeId &id, Box::Style style, int parent, int depth) {
        Box b;
        b.id = id;
        b.style = style;
        b.tag = d.at(id).tag;
        b.parent = parent;
        b.depth = depth;
        out.index.insert(id, int(out.boxes.size()));
        out.boxes.push_back(b);
        return int(out.boxes.size()) - 1;
    }
    static bool leaf(Tag t) { return t != Tag::Form && t != Tag::Bindings && t != Tag::Params && t != Tag::Binding && t != Tag::Control; }

    QSizeF atom(const NodeId &id, double x, double y, int parent, int depth, double minWidth) {
        const Node &n = d.at(id);
        const int i = open(id, Box::Atom, parent, depth);
        Box &b = out.boxes[size_t(i)];
        b.text = n.tag == Tag::Target ? QStringLiteral("→ ") + targetLabel(d, NodeId::fromString(n.value)) : n.value;
        b.header = b.rect = QRectF(x, y, std::max(minWidth, m.advance(b.text) + 2 * m.pad), m.row);
        b.textX = x + m.pad;
        b.end = i + 1;
        return b.rect.size();
    }

    QSizeF node(const NodeId &id, double x, double y, int parent, int depth) {
        const Node &n = d.at(id);
        if (leaf(n.tag)) return atom(id, x, y, parent, depth, m.minAtom);
        if (n.tag == Tag::Bindings || n.tag == Tag::Params) return group(id, n, x, y, parent, depth);
        if (n.tag == Tag::Form) return form(id, n, x, y, parent, depth);
        return row(id, n, x, y, parent, depth);
    }

    QSizeF group(const NodeId &id, const Node &n, double x, double y, int parent, int depth) {
        const int i = open(id, Box::Group, parent, depth);
        double w = 0, h = 0;
        for (const NodeId &c : n.children) { const QSizeF s = node(c, x, y + h, i, depth); w = std::max(w, s.width()); h += s.height(); }
        Box &b = out.boxes[size_t(i)];
        b.rect = QRectF(x, y, w, h);
        b.header = QRectF(x, y, w, 0);
        b.end = int(out.boxes.size());
        return b.rect.size();
    }

    // A label with its value: beside it when the value is one word, below it when the value is a form.
    QSizeF row(const NodeId &id, const Node &n, double x, double y, int parent, int depth) {
        const int i = open(id, Box::Row, parent, depth);
        const bool binding = n.tag == Tag::Binding;
        const NodeId value = n.children.value(binding ? 1 : 0);
        double label;
        if (binding) label = atom(n.children.value(0), x, y, i, depth, 0).width();
        else {
            out.boxes[size_t(i)].text = u':' + n.value;
            label = m.advance(u':' + n.value) + 2 * m.pad;
        }
        double w, h;
        if (leaf(d.at(value).tag)) {
            w = label + node(value, x + label, y, i, depth + 1).width();
            h = m.row;
        } else {
            const QSizeF s = node(value, x + m.indent, y + m.row, i, depth + 1);
            w = std::max(label, m.indent + s.width() + m.lip);
            h = m.row + s.height() + m.lip;
        }
        Box &b = out.boxes[size_t(i)];
        b.rect = QRectF(x, y, w, h);
        b.header = QRectF(x, y, h > m.row ? w : label, m.row);
        b.textX = x + m.pad;
        b.end = int(out.boxes.size());
        return b.rect.size();
    }

    QSizeF form(const NodeId &id, const Node &n, double x, double y, int parent, int depth) {
        const int i = open(id, Box::Form, parent, depth);
        const bool fold = !n.children.isEmpty(), shut = fold && collapsed.contains(id);
        const QString text = shut ? QStringLiteral("%1  +%2").arg(n.value).arg(n.children.size()) : n.value;
        const double head = std::max(m.minAtom, m.advance(text) + 2 * m.pad + (fold ? m.disclosure : 0));
        double w = 0, h = 0;
        QRectF gap;
        if (!shut) {
            for (const NodeId &c : n.children) { const QSizeF s = node(c, x + m.indent, y + m.row + h, i, depth + 1); w = std::max(w, s.width()); h += s.height(); }
            const OpInfo *o = findOperator(n.value);
            if (o && o->rest != Role::None && n.children.size() <= o->fixed.size()) {
                gap = QRectF(x + m.indent, y + m.row + h, std::max(w, std::max(head - m.indent - m.lip, m.advance(QStringLiteral("+ add")) + 2 * m.pad)), m.row);
                h += m.row;
            }
        }
        Box &b = out.boxes[size_t(i)];
        b.text = text;
        b.foldable = fold;
        b.collapsed = shut;
        b.textX = x + m.pad + (fold ? m.disclosure : 0);
        b.gap = gap;
        const double width = shut || (!fold && gap.isNull()) ? head : std::max(head, m.indent + std::max(w, gap.width()) + m.lip);
        b.rect = QRectF(x, y, width, m.row + (shut || (!fold && gap.isNull()) ? 0 : h + m.lip));
        b.header = QRectF(x, y, width, m.row);
        b.end = int(out.boxes.size());
        return b.rect.size();
    }
};

}

void annotate(const Document &d, const Registry &reg, RootLayout &l) {
    const auto clock = [&](const NodeId &id) { return d.at(id).tag == Tag::Reference && d.at(id).value == u"clock"; };
    const auto named = [&](const NodeId &id) {             // a name stands for the value it was given
        if (d.at(id).tag != Tag::Reference) return id;
        for (const NodeId &n : scopeAt(d, id))
            if (d.at(n).value == d.at(id).value) return d.at(d.parent(n)).tag == Tag::Binding ? d.at(d.parent(n)).children.value(1) : id;
        return id;
    };
    const auto list = [&](const NodeId &id) { return d.at(id).tag == Tag::Form && d.at(id).value == u"list" ? int(d.at(id).children.size()) : 0; };
    // How many ticks an index stays the same: clock is 1, and (/ (- clock (mod clock n)) n) is n. Otherwise 0.
    const auto held = [&](const NodeId &id) {
        if (clock(id)) return 1;
        const auto form = [&](const NodeId &x, QStringView op) { return d.at(x).tag == Tag::Form && d.at(x).value == op && d.at(x).children.size() == 2; };
        if (!form(id, u"/")) return 0;
        const NodeId diff = d.at(id).children[0], by = d.at(id).children[1];
        if (!form(diff, u"-") || !clock(d.at(diff).children[0]) || !form(d.at(diff).children[1], u"mod")) return 0;
        const Node &m = d.at(d.at(diff).children[1]);
        if (!clock(m.children[0]) || d.at(by).tag != Tag::Number || d.at(m.children[1]).value != d.at(by).value || !isIntegerLexeme(d.at(by).value)) return 0;
        const double v = d.at(by).value.toDouble();
        return v >= 1 && v <= 1e6 ? int(v) : 0;
    };
    for (Box &b : l.boxes) {
        const Node &n = d.at(b.id);
        const NodeId a = n.tag == Tag::Form && (n.value == u"at" || n.value == u"cycle") ? named(n.children.value(0)) : n.children.value(0), c = n.children.value(1);
        if (n.tag == Tag::Form) {
            if ((n.value == u"zmod" || n.value == u"mod") && clock(a) && d.at(c).tag == Tag::Number && isIntegerLexeme(d.at(c).value)) {
                const double m = d.at(c).value.toDouble();
                if (m >= 1 && m <= 64) b.cells = int(m);
                b.beat = n.value == u"zmod";
            } else if (n.value == u"cycle" || (n.value == u"at" && held(named(c)))) {
                b.cells = list(a);
                b.hold = n.value == u"at" ? held(named(c)) : 1;
                if (const int i = l.find(a); i >= 0 && b.cells) { l.boxes[size_t(i)].stepped = true; l.boxes[size_t(i)].hold = b.hold; }
            }
        } else if (n.tag == Tag::Number) {
            const NodeId up = d.parent(b.id);
            const Node &p = d.at(up);
            const double v = n.value.toDouble();
            if (p.tag == Tag::Control) {
                const InstrumentPtr def = reg.find(d.at(d.at(d.parent(up)).children.value(0)).value);
                const int i = def ? def->controlIndex(p.value) : -1;
                if (i < 0) continue;
                const ControlSpec &s = def->controls[i];
                if (!(s.max > s.min)) continue;
                // Pitch and brightness are heard as ratios.
                b.level = s.min > 0 && s.max / s.min >= 50 ? (v <= 0 ? 0 : std::log(v / s.min) / std::log(s.max / s.min)) : (v - s.min) / (s.max - s.min);
                b.level = std::clamp(b.level, 0.0, 1.0);
            } else if (p.tag == Tag::Form && p.value == u"list" && p.children.size() > 1) {
                double lo = v, hi = v;
                bool all = true;
                for (const NodeId &k : p.children) { all &= d.at(k).tag == Tag::Number; const double x = d.at(k).value.toDouble(); lo = std::min(lo, x); hi = std::max(hi, x); }
                if (all && hi > lo) b.level = 0.12 + 0.88 * (v - lo) / (hi - lo);
            }
        }
    }
}

RootLayout layoutRoot(const Document &d, const NodeId &root, const QSet<NodeId> &collapsed, const Metrics &m) {
    RootLayout r;
    r.root = root;
    Builder{d, collapsed, m, r}.node(root, 0, 0, -1, 0);
    return r;
}

}
