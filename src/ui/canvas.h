// The free canvas of totems: drawing and every direct manipulation (spec §2, §3).
#pragma once
#include <optional>
#include "ui/layout.h"
#include "ui/performance.h"
#include <QImage>
#include <QElapsedTimer>
#include <QWidget>
#include <memory>
class QLineEdit;

namespace totems {
class Chooser;
class Navigator;

struct Look { QColor fill, text; };
Look lookFor(Tag, const QString &value, bool odd, bool mono);

struct CanvasAction {
    QString id, text;
    QString key;                     // shown in menus
    std::function<void()> run;
    bool enabled = true;
};

class Canvas final : public QWidget {
    Q_OBJECT
public:
    explicit Canvas(Performance *, QWidget *parent = nullptr);
    ~Canvas() override;

    ViewState view;
    void projectLoaded(const ViewState &, bool fit);
    void frame(bool everything);
    void setTextScale(double);
    double textScale() const { return textScale_; }
    void setMonochrome(bool);
    // The land the totems stand on, left to right in world coordinates: flat stretches that meet each armed totem's plinth.
    struct Ground { double from, to, y; };
    std::vector<Ground> ground() const;
    bool relief() const { return relief_; }
    double stood(const NodeId &root) const;        // 0 lying, 1 standing
    void levelGround();                            // stand everything on one line
    bool unsettled() const { return slide_.at || !parts_.isEmpty() || !flights_.isEmpty() || rising(); }      // drawn out of its resting place
    double liftOf(const NodeId &id) const { return strikes_.value(id).lift; }   // how far a note has it standing out, in world pixels
    // What runs through the ground from one totem to another.
    int flying() const { return int(flights_.size()); }
    int landed() const { return int(rings_.size()); }
    struct Link {
        enum Kind { Shared, Heard, Edits } kind;
        NodeId from, to;
        int lane = 0;
        bool operator==(const Link &o) const { return kind == o.kind && from == o.from && to == o.to; }
    };
    const QList<Link> &links() const { return links_; }
    bool lit(const Link &l) const { return lit_[l.kind].contains(l.from); }
    // The carved look, unless it is turned off or the blocks are flat.
    bool carved() const { return relief_ && carved_; }
    void setCarved(bool on) { carved_ = on; stale_ = true; strikes_.clear(); update(); placeNavigator(); }
    void setQuiet(bool on) { quiet_ = on; update(); }    // words only up close
    bool hushed() const;                           // no words are drawn at this distance
    QColor toneOf(const NodeId &root) const;
    int materialOf(const NodeId &id, const NodeId &root) const;
    static int materialFor(const Document &, const NodeId &root);
    static QString materialName(int);
    static QColor inkOn(const QColor &);
    QColor paintOf(Tag, const QString &value, bool dim) const;
    static int kindOf(const QString &operation);   // which paint its panel has
    QColor panelOf(int kind, bool inner, bool dim) const;
    double seenHour() const { return seen_; }
    double skyHour() const { return skyHour_; }
    QRectF shadowBounds() const { return shadow_; }
    static void sail(double &hour, double &pace, double goal, double beats);
    QPointF sunAt(double hour) const;
    QPointF moonAt(double hour) const;
    QColor faceOf(int material, int depth, bool dim) const;
    double hour() const { return hour_; }          // 0 dawn, 1 night
    double sounding(const NodeId &play) const;     // 0 shut, 1 wide open
    struct Band { QRectF rect; int box; };         // box: the number whose ridge this is, or -1
    std::vector<Band> outline(const Document &, const RootLayout &, int from) const;
    void setRelief(bool on) { stale_ = true; relief_ = on; stood_.clear(); slide_ = {}; parts_.clear(); flights_.clear(); rings_.clear(); for (auto &l : lit_) l.clear(); update(); }
    bool monochrome() const { return mono_; }
    void setReducedMotion(bool);
    QRectF extent() const;                         // everything on the canvas, in world coordinates
    void centreOn(QPointF world);
    Navigator *navigator() const { return nav_; }
    void placeNavigator();
    void setHelpers(bool);                         // hover hints and the buttons beside the selection

    // Asks before a reference changes meaning. Replaceable for tests.
    std::function<bool(const QString &)> confirm;

    const Document &document() const { return perf_->session.draft(); }
    QString problemAt(const NodeId &) const;
    bool setValue(const NodeId &, const QString &text);
    NodeId selection() const { return selected_; }
    void select(const NodeId &);
    QList<CanvasAction> actions();   // for the selection and the canvas; menus, keys and accessibility share it
    bool trigger(const QString &id);
    void openMenu(const QPoint &at);

    bool busy() const { return mode_ != Mode::Idle; }
    void cancel();
    bool editingText() const;
    Chooser *chooser() const { return chooser_; }
    QLineEdit *editor() const { return editor_; }

    const RootLayout &layoutOf(const NodeId &root) const;
    const Metrics &metrics() const { return *metrics_; }
    QRectF screenRect(const NodeId &) const;       // header, in widget coordinates; empty when hidden
    QRectF screenRectOf(const NodeId &root, const QRectF &local) const;
    NodeId nodeAt(QPointF screen) const;
    QPointF toWorld(QPointF s) const { return QPointF((s.x() - view.panX) / view.zoom, (s.y() - view.panY) / view.zoom); }
    QPointF toScreen(QPointF w) const { return QPointF(w.x() * view.zoom + view.panX, w.y() * view.zoom + view.panY); }
    QString statusText() const;                    // breadcrumb, value or error for the bottom line
    QString statusError() const;
    void zoomBy(double factor, QPointF about);
    struct Quick { QString action, text, key; QRectF rect; };
    QList<Quick> quicks();                         // the buttons beside the selection, in widget coordinates
    int welcomes() const { return int(welcome_.size()); }   // places lit up for the piece being carried
    qint64 tick() const { return tick_; }          // the tick being heard, or -1
    std::vector<qint64> frameNs;                   // paint times, for the soak harness

Q_SIGNALS:
    void statusChanged();
    void message(const QString &);
    void hideControls();
    void viewChanged();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void focusOutEvent(QFocusEvent *) override;
    bool focusNextPrevChild(bool) override { return false; }   // Tab walks the roots
    bool eventFilter(QObject *, QEvent *) override;
    bool event(QEvent *) override;
    void leaveEvent(QEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    enum class Mode { Idle, Press, Pan, Drag, Scrub, Pickup, PickTarget };
    struct Drop { NodeId under; Place place; QString why; QRectF line, outline; NodeId root, owner; bool valid = false; };

    void refresh();                                // after any session change
    bool run(const QString &label, std::function<EditError(Document &)>, const QString &mergeKey = {});
    void say(const QString &);
    const Document &doc() const { return perf_->session.draft(); }
    const Registry &reg() const { return perf_->session.registry(); }
    const Box *box(const NodeId &) const;
    bool hitMark(QPointF world, NodeId *root) const;
    QRectF scrubHandle(const NodeId &) const;      // screen
    QPointF freeSpot(const NodeId &nearRoot, double worldY) const;
    QPointF openSpot() const;
    QPoint beside(const NodeId &) const;

    void beginCarry(const NodeId &, bool copy, QPointF grab);
    void endCarry();
    Drop dropAt(QPointF world) const;
    Drop dropOn(const NodeId &target, int option) const;   // named destinations for the keyboard
    static QString optionName(int option);
    Drop describe(Place, const NodeId &owner) const;
    bool place(const Drop &);
    void updateEdgePan();

    void create(const Place &, const QPoint &at, const NodeId &near);
    void edit(const NodeId &);
    void openEditor(const NodeId &);
    void commitEditor();
    void closeEditor();
    void beginTargetPick(const NodeId &hole);
    void beginStacking(const NodeId &root);
    NodeId pickable(const NodeId &) const;         // what would be picked here: the piece, or its whole totem
    void restack();                                // put everything that stands on something on top of it
    NodeId headAt(QPointF world) const;            // the totem that a carried run would stand on
    std::vector<QPointF> route(const Link &, const std::vector<Ground> &) const;    // on screen
    void paintRoots(QPainter &) const;
    QRegion litParts() const;
    void paintFlights(QPainter &) const;
    void finishTargetPick(const NodeId &);
    void addInside(const NodeId &form);
    void wrap(const NodeId &);
    void toggleCollapse(const NodeId &);
    void duplicate(const NodeId &);
    void detach(const NodeId &);
    void remove(const NodeId &);
    void toggleArm(const NodeId &root);
    void step(int dx, int dy);
    void cycleRoots(int d);
    void reveal(const NodeId &);
    void nudge(const NodeId &, int steps, const QString &key, const QString &base);

    void onCue(const Report &);
    QRegion movingParts(qint64 tick) const;
    QRegion struckParts() const;                   // whatever a note is lighting or lifting
    struct Lift { int from, to, own, under; };     // boxes [from, to) stand own pixels above under
    std::vector<Lift> liftsOf(const Root &, const RootLayout &) const;
    // Weight in the hand. Only the drawing changes: aiming always goes by layoutOf().
    struct Part { NodeId root, owner; double y, open; };   // neighbours making room at an insertion line, in world pixels
    struct Slide { qint64 at = 0; NodeId piece; QPointF from; QHash<NodeId, RootLayout> was; };   // a piece landing
    void aim();                                    // part the neighbours at the present drop
    void handle();                                 // the next moment of any of these
    bool sliding(const NodeId &root) const { return slide_.at && slide_.was.contains(root); }
    std::optional<RootLayout> handled(const NodeId &root) const;   // the layout as it is drawn meanwhile, if it differs
    double partedBy(const QRectF &world) const;
    void settle();                                 // the next moment of a struck block falling back
    void paintRoot(QPainter &, const Root &, const RootLayout &, bool loose) const;
    void paintBoxes(QPainter &, const Document &, const RootLayout &, QPointF origin, double alpha, const NodeId &ghost, bool dim, int from, int depth, bool loose = false) const;
    void paintFeedback(QPainter &) const;
    QRect px(const QRectF &world) const;
    void paintSteps(QPainter &, const Box &, const QRect &, const Look &) const;
    void paintHover(QPainter &) const;
    void paintLinks(QPainter &) const;
    void paintQuicks(QPainter &);
    void paintCarryLabel(QPainter &) const;
    void hoverAt(QPointF screen);
    bool overGap(const NodeId &, QPointF screen) const;
    void findWelcomes();
    QRectF spotOf(const Place &, bool *line) const;   // where a place is drawn, in world coordinates
    QString dropText() const;
    QString hintText() const;

    Performance *perf_;
    std::unique_ptr<Metrics> metrics_;
    double textScale_ = 1;
    bool mono_ = false, calm_ = false, relief_ = true;
    int edge() const;                              // pixels of light and shade round a block, 0 when flat or tiny
    int slab(double stood = 1) const;              // pixels of side showing under a whole totem
    bool rising() const;                           // some totem is on its way up or down
    struct Light { QColor top, low, far, near, turf, bed, tint; double lean, dark, night; };
    Light light(double hour) const;
    void listen(const Report &);                   // the hour follows how loud it is
    void rest();
    void dawn();                                   // bring the picture round to the hour, a strip at a time
    void dawnStep();
    void paintResting(QPainter &);                 // every totem, with nothing sounding
    void remember(const Document &was, const Document &now);
    QBrush grainOf(int material, const QColor &face) const;
    static bool ridge(const Document &, const RootLayout &, int box);
    void paintCarved(QPainter &, const Document &, const RootLayout &, QPointF origin, double alpha, const NodeId &ghost, bool dim, int from, int depth) const;
    void paintSky(QPainter &, const Light &) const;
    void shapeShadows();
    void castShadows();
    static QPointF slant(double hour);
    QRegion earth() const;                         // the ground, which nothing behind it shows through
    QRegion shaded() const;                        // where they lie
    void paintEarth(QPainter &, const Light &) const;
    void paintHeavens(QPainter &) const;           // the sun and the moon
    QRegion heavens() const;                       // where they are
    void paintScene(QPainter &);
    void paintMarks(QPainter &, const Root &, const RootLayout &, const std::vector<Lift> &) const;
    bool sounded_ = false;                            // drawing only what sounds, over that picture
    bool resting_ = false;                         // drawing the picture that is kept, with nothing sounding
    QRectF across(const RootLayout &, const QRectF &part) const;
    static constexpr double kNight = 4.5;          // loudness of a beat at which it is night
    bool carved_ = true, quiet_ = false;
    double hour_ = 0, loud_ = 0, beatLoud_ = 0;
    QColor tint_ = Qt::white;
    double lean_ = 1;
    QHash<NodeId, int> made_;                      // root -> material
    QHash<NodeId, qint64> wornAt_;
    mutable QHash<quint64, QBrush> grains_;
    struct Scene { QSize size; double dpr = 0, zoom = 0, x = 0, y = 0; bool calm = false, mono = false, hushed = false; NodeId chosen, over, lifted; bool operator==(const Scene &) const = default; };
    Scene scene_;
    QPixmap totems_, next_;                        // every totem at rest, and the same in the coming light
    struct Shape { double foot, up; std::vector<QRectF> bands; };
    std::vector<Shape> shapes_;                    // what casts a shadow
    QRectF shadow_;                                // where the shadows reach at hour_, on the canvas or off it
    QImage shade_;                                 // and as much of them as is on it
    QPoint shadeAt_;
    QPointF cast_;                                 // the slant they were cast at
    double tall_ = 0;                              // the tallest of shapes_
    double goal_ = 0, pace_ = 0;                   // the hour the music asks for, and how fast hour_ is going there, a beat
    qint64 sailedAt_ = 0, anewAt_ = 0;
    bool layered_ = false;                         // totems_ is up to date
    mutable QPixmap halo_;
    mutable bool haloMono_ = false;
    double seen_ = 0, coming_ = 0;                 // the hours of totems_ and next_
    double skyHour_ = 0;                           // of the colours of the sky and the land
    int strip_ = -1;                               // of next_, to be drawn next
    QTimer dawn_;
    bool stale_ = true;
    void paintLand(QPainter &, const Light *light = nullptr) const;
    void paintPlinth(QPainter &, const Root &, const QRectF &totem) const;
    QHash<NodeId, double> stood_;
    mutable QHash<NodeId, RootLayout> layouts_;
    Document shown_;                               // the draft the layouts were built from
    QHash<NodeId, Diagnostic> problems_;           // static, by node
    QHash<NodeId, Diagnostic> live_;               // from evaluation, by node
    QHash<NodeId, quint64> liveTick_;

    NodeId selected_;
    Mode mode_ = Mode::Idle;
    QPointF pressScreen_, pressWorld_, cursor_;
    Qt::KeyboardModifiers pressMods_;
    double pressPanX_ = 0, pressPanY_ = 0;
    NodeId pressed_, hover_;
    // A lifted subtree
    NodeId carried_;                               // source node, or null for a copy
    Subtree carriedTree_;
    Document carriedDoc_;
    RootLayout carriedLayout_;
    QPointF grab_;
    bool copy_ = false, keyboardPickup_ = false;
    Drop drop_;
    NodeId dropTarget_;
    int dropOption_ = 0;
    QTimer edge_;
    // Scrub
    NodeId scrub_;
    QString scrubBase_, scrubKey_;
    int scrubStep_ = 0;
    NodeId pickHole_, stacking_;

    Chooser *chooser_;
    Navigator *nav_;
    QLineEdit *editor_;
    NodeId editing_;

    struct Welcome { QRectF at; bool line; };
    QList<Welcome> welcome_;
    BindingMap bound_;                             // reference -> the name it means
    NodeId over_;                                  // under the resting pointer
    NodeId overMark_;
    QString overQuick_;
    bool helpers_ = true, touched_ = false, quickPress_ = false;
    qint64 tick_ = -1;

    struct Strike { qint64 at = 0; double push = 0, lift = 0; };   // world pixels: how far it was pushed out, and how far it is out now
    QHash<NodeId, Strike> strikes_;
    QTimer hand_;
    QList<Part> parts_;                            // the last is the one aimed at, if aimed_
    bool aimed_ = false;
    double rise_ = 0;                              // 0 to 1: how far the carried piece has left the surface
    Slide slide_;
    // A piece crossing to where another is. Its way is measured in ticks, so it keeps time with the music.
    struct Flight { NodeId piece, other; bool swapped; double since, due; int side; };   // swapped: they changed places before setting off
    struct Ring { NodeId piece; qint64 at; };                    // where one has just landed
    QList<Flight> flights_;
    QList<Ring> rings_;
    std::optional<QPointF> homeOf(const NodeId &) const;
    double now() const;                            // in ticks, with the fraction, as heard
    void land(const NodeId &a, const NodeId &b);
    qint64 tickAt_ = 0;                            // steady time at which tick_ was heard
    double tickNs_ = 0, flown_ = 0;                // flown_: the moment in ticks at which the flights are drawn
    qint64 litNow_ = 0, flownNow_ = 0;             // the moments that are drawn, so that a repaint in part agrees with the rest
    QList<Link> links_;
    QHash<NodeId, qint64> lit_[3];                 // by kind, then by the totem it starts from: when it was lit
    QSet<NodeId> crossing_;                        // totems drawn partly from what is in others
    double slid_ = 1;                              // 0 to 1 through the slide
    qint64 paintNs_ = 0;                           // how long the last paint took
    QRegion clip_;                                 // what this paint has to draw
    QHash<NodeId, qint64> flash_;                  // node -> steady time at which it fades
    QHash<NodeId, int> counts_;                    // recent notes, for reduced motion
    QTimer fade_;
    QString watched_;
    quint64 gesture_ = 0;
};

}
