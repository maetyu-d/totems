// The free canvas of totems: drawing and every direct manipulation (spec §2, §3).
#pragma once
#include <optional>
#include "ui/layout.h"
#include "ui/performance.h"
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
    bool unsettled() const { return slide_.at || !parts_.isEmpty() || rising(); }      // drawn out of its resting place
    double liftOf(const NodeId &id) const { return strikes_.value(id).lift; }   // how far a note has it standing out, in world pixels
    void setRelief(bool on) { relief_ = on; stood_.clear(); slide_ = {}; parts_.clear(); update(); }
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
    struct Drop { Place place; QString why; QRectF line, outline; NodeId root, owner; bool valid = false; };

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
    void paintLand(QPainter &) const;
    void paintPlinth(QPainter &, const QRectF &totem, double stood) const;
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
    NodeId pickHole_;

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
