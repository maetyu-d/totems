#include "ui/window.h"
#include "core/scheme.h"
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QToolButton>

namespace totems {

// Four beats of the bar. The present one fills tick by tick.
class BeatLights final : public QWidget {
public:
    explicit BeatLights(QWidget *p) : QWidget(p) { setFixedSize(4 * kBeat, 14); setAccessibleName(QStringLiteral("Beat in the bar")); }
    void set(int beat, int part = 0, int parts = 1) {
        if (beat == at_ && part == part_ && parts == parts_) return;
        at_ = beat; part_ = part; parts_ = parts;
        update();
    }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        for (int i = 0; i < 4; ++i) {
            const QRect r(i * kBeat, 1, kBeat - 4, 12);
            p.fillRect(r, QColor(0x44, 0x44, 0x44));
            if (at_ < 0 || i > at_) continue;
            if (i < at_) p.fillRect(r, QColor(0x8a, 0x52, 0x0c));
            else p.fillRect(r.x(), r.y(), r.width() * (part_ + 1) / parts_, r.height(), QColor(0xFF, 0x90, 0));
        }
    }
private:
    static constexpr int kBeat = 19;
    int at_ = -1, part_ = 0, parts_ = 1;
};

static QIcon turnIcon(bool redo) {
    QIcon icon;
    for (const bool on : {true, false}) {
        QPixmap m(36, 36);
        m.setDevicePixelRatio(2);
        m.fill(Qt::transparent);
        QPainter p(&m);
        p.setRenderHint(QPainter::Antialiasing);
        if (redo) { p.translate(18, 0); p.scale(-1, 1); }
        const QColor c(on ? 0xee : 0x66, on ? 0xee : 0x66, on ? 0xee : 0x66);
        p.setPen(QPen(c, 2));
        QPainterPath a(QPointF(5, 6));
        a.lineTo(11, 6);
        a.arcTo(QRectF(7, 6, 8, 8), 90, -180);
        a.lineTo(6, 14);
        p.drawPath(a);
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        const QPointF head[] = {{1.5, 6}, {7, 2}, {7, 10}};
        p.drawPolygon(head, 3);
        p.end();
        icon.addPixmap(m, on ? QIcon::Normal : QIcon::Disabled);
    }
    return icon;
}

AppPaths standardPaths() {
    const QDir app(QCoreApplication::applicationDirPath());
#ifdef Q_OS_MACOS
    const QString res = QDir::cleanPath(app.filePath(QStringLiteral("../Resources")));
#else
    const QString res = app.path();
#endif
    return {res, QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)};
}

Registry installedInstruments(const AppPaths &p, QStringList *problems) {
    Registry r = Registry::builtin();
    r.loadDirectory(p.resources + QStringLiteral("/synthdefs"), problems, true);
    r.loadDirectory(p.data + QStringLiteral("/instruments"), problems, false);
    return r;
}

Window::Window(const AppPaths &paths, QWidget *parent) : QMainWindow(parent), perf(installedInstruments(paths, nullptr)), paths_(paths) {
    setWindowTitle(QStringLiteral("Totems"));
    resize(1280, 800);
    setMinimumSize(960, 600);
    perf.masterFile = paths_.resources + QStringLiteral("/synthdefs/totems_master_v1.scsyndef");
    auto *w = new QWidget(this);
    auto *l = new QVBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    buildBar();
    canvas = new Canvas(&perf, w);
    l->addWidget(bar_);
    l->addWidget(canvas, 1);
    setCentralWidget(w);

    status_ = new QWidget(canvas);
    status_->setObjectName(QStringLiteral("status"));
    status_->setAttribute(Qt::WA_StyledBackground);
    status_->setStyleSheet(QStringLiteral("#status{background:#1a1a1a}QLabel{color:#eee;font-size:13px}QToolButton{color:#eee;background:#333;border:none;padding:3px 10px}QToolButton:hover{background:#555}"));
    auto *sl = new QHBoxLayout(status_);
    sl->setContentsMargins(12, 0, 6, 0);
    line_ = new QLabel(status_);
    line_->setTextFormat(Qt::PlainText);
    line_->setFont(canvas->metrics().font);
    line_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    more_ = new QToolButton(status_);
    more_->setText(QStringLiteral("Actions"));
    more_->setFocusPolicy(Qt::NoFocus);
    more_->setAccessibleName(QStringLiteral("Actions for the selection"));
    sl->addWidget(line_, 1);
    sl->addWidget(more_);
    status_->hide();
    connect(more_, &QToolButton::clicked, this, [this] { canvas->openMenu(more_->mapToGlobal(QPoint(0, -8))); });

    buildMenus();
    ask = [this](const QString &title, const QString &text, const QStringList &buttons) {
        QMessageBox b(QMessageBox::Question, title, text, QMessageBox::NoButton, this);
        QList<QAbstractButton *> made;
        for (int i = 0; i < buttons.size(); ++i) made << b.addButton(buttons[i], i == 0 ? QMessageBox::AcceptRole : i == buttons.size() - 1 ? QMessageBox::RejectRole : QMessageBox::DestructiveRole);
        b.exec();
        return int(made.indexOf(b.clickedButton()));
    };
    connect(canvas, &Canvas::statusChanged, this, &Window::refreshStatus);
    connect(canvas, &Canvas::message, this, &Window::showMessage);
    connect(canvas, &Canvas::hideControls, this, [this] { setChromeVisible(!chrome_); });
    connect(&perf, &Performance::notice, this, &Window::showMessage);
    connect(&perf, &Performance::transport, this, &Window::refreshBar);
    connect(&perf.session, &Session::changed, this, &Window::refreshBar);
    connect(&perf, &Performance::cue, this, &Window::onCue);
    messageTimer_.setSingleShot(true);
    connect(&messageTimer_, &QTimer::timeout, this, [this] { message_.clear(); refreshStatus(); });
    autosaveTimer_.setInterval(15000);
    connect(&autosaveTimer_, &QTimer::timeout, this, &Window::autosave);
    qApp->installEventFilter(this);
    applySettings();
    newProject();
}

Window::~Window() {
    qApp->removeEventFilter(this);
    // The canvas looks at the session while it closes, so it goes first.
    disconnect(&perf, nullptr, nullptr, nullptr);
    disconnect(&perf.session, nullptr, nullptr, nullptr);
    delete canvas;
    canvas = nullptr;
}

// ---- Bar ------------------------------------------------------------------------------------------------------

void Window::buildBar() {
    bar_ = new QWidget(this);
    bar_->setObjectName(QStringLiteral("bar"));
    bar_->setAttribute(Qt::WA_StyledBackground);
    bar_->setFixedHeight(36);
    bar_->setStyleSheet(QStringLiteral(
        "#bar{background:#1a1a1a}QLabel{color:#aaa;font-size:12px}QLabel#beat{color:#fff;font-size:14px;font-weight:600}"
        "QPushButton{color:#eee;background:transparent;border:none;padding:0 12px;font-size:13px}QPushButton:hover{background:#333}QPushButton:focus{border:2px solid #fff}"
        "QPushButton#play{background:#FF9000;color:#000;font-weight:600;min-width:64px}QPushButton#play:focus{border:2px solid #000}QPushButton#add{background:#333;font-weight:600}QPushButton#add:hover{background:#555}QPushButton#undo,QPushButton#redo{padding:0 8px}QPushButton:disabled{color:#555}QPushButton#panic{color:#ff6a5e;font-weight:600}"
        "QSpinBox{color:#fff;background:#000;border:1px solid #444;padding:1px 2px;font-size:14px;font-weight:600}QSpinBox:focus{border:1px solid #fff}QSpinBox:disabled{color:#888;border-color:#222}"));
    auto *l = new QHBoxLayout(bar_);
    l->setContentsMargins(0, 0, 6, 0);
    l->setSpacing(8);
    const auto button = [&](const char *name, const QString &text, const QString &tip) {
        auto *b = new QPushButton(text, bar_);
        b->setObjectName(QString::fromLatin1(name));
        b->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::TabFocus);
        return b;
    };
    play_ = button("play", QStringLiteral("Run"), QStringLiteral("Start or stop (Space)"));
    const auto spin = [&](int lo, int hi, const QString &name) {
        auto *s = new QSpinBox(bar_);
        s->setRange(lo, hi);
        s->setKeyboardTracking(false);
        s->setButtonSymbols(QAbstractSpinBox::NoButtons);
        s->setFixedWidth(46);
        s->setAccessibleName(name);
        s->setFocusPolicy(Qt::StrongFocus);
        return s;
    };
    bpm_ = spin(20, 300, QStringLiteral("Tempo in beats per minute"));
    tpb_ = spin(1, 24, QStringLiteral("Ticks per beat"));
    tpb_->setToolTip(QStringLiteral("Change this while stopped"));
    beat_ = new QLabel(QStringLiteral("0.00"), bar_);
    beat_->setObjectName(QStringLiteral("beat"));
    beat_->setMinimumWidth(48);
    beat_->setToolTip(QStringLiteral("Beats since the start"));
    beat_->setAccessibleDescription(QStringLiteral("Beats since the start"));
    add_ = button("add", QStringLiteral("+ Add"), QStringLiteral("Add a new totem to the canvas (N with nothing selected)"));
    undo_ = button("undo", QString(), QString());
    undo_->setIcon(turnIcon(false));
    undo_->setAccessibleName(QStringLiteral("Undo"));
    redo_ = button("redo", QString(), QStringLiteral("Redo"));
    redo_->setIcon(turnIcon(true));
    redo_->setAccessibleName(QStringLiteral("Redo"));
    lights_ = new BeatLights(bar_);
    edits_ = button("edits", QString(), QStringLiteral("Whether rotate and swap may change the score"));
    server_ = button("server", QString(), QStringLiteral("Sound server"));
    panic_ = button("panic", QStringLiteral("Panic"), QStringLiteral("Silence everything now (Escape twice)"));
    l->addWidget(play_);
    l->addSpacing(6);
    l->addWidget(new QLabel(QStringLiteral("BPM"), bar_));
    l->addWidget(bpm_);
    l->addSpacing(6);
    l->addWidget(new QLabel(QStringLiteral("Ticks / beat"), bar_));
    l->addWidget(tpb_);
    l->addSpacing(6);
    l->addWidget(beat_);
    l->addWidget(lights_);
    l->addStretch(1);
    l->addWidget(add_);
    l->addWidget(undo_);
    l->addWidget(redo_);
    l->addStretch(1);
    l->addWidget(edits_);
    l->addWidget(server_);
    l->addWidget(panic_);
    connect(play_, &QPushButton::clicked, this, [this] { perf.toggle(); canvas->setFocus(); });
    connect(panic_, &QPushButton::clicked, this, [this] { perf.panic(); showMessage(QStringLiteral("Panic: everything is silent. Press Run to start again")); canvas->setFocus(); });
    connect(server_, &QPushButton::clicked, this, &Window::serverMenu);
    connect(add_, &QPushButton::clicked, this, [this] { canvas->trigger(QStringLiteral("newloose")); });
    connect(undo_, &QPushButton::clicked, this, [this] { canvas->trigger(QStringLiteral("undo")); canvas->setFocus(); });
    connect(redo_, &QPushButton::clicked, this, [this] { canvas->trigger(QStringLiteral("redo")); canvas->setFocus(); });
    connect(edits_, &QPushButton::clicked, this, [this] {
        // Off -> live -> frozen -> live. Switching off is in the Edit menu.
        if (!perf.session.draft().allowEdits) { perf.session.setAllowEdits(true); perf.session.setFrozen(false); }
        else perf.session.setFrozen(!perf.session.frozen());
        canvas->setFocus();
    });
    connect(bpm_, &QSpinBox::valueChanged, this, [this](int v) { if (v != perf.session.draft().bpm) perf.session.setBpm(v); });
    connect(tpb_, &QSpinBox::valueChanged, this, [this](int v) { if (v != perf.session.draft().tpb) perf.session.setTpb(v); });
    for (QSpinBox *s : {bpm_, tpb_}) connect(s->findChild<QLineEdit *>(), &QLineEdit::returnPressed, this, [this] { QTimer::singleShot(0, canvas, [this] { canvas->setFocus(); }); });
}

void Window::refreshBar() {
    const bool on = perf.running() || perf.starting();
    play_->setText(perf.running() ? QStringLiteral("■  Stop") : perf.starting() ? QStringLiteral("Starting") : QStringLiteral("▶  Run"));
    play_->setAccessibleName(on ? QStringLiteral("Stop") : QStringLiteral("Run"));
    const Document &d = perf.session.draft();
    if (!bpm_->hasFocus() || bpm_->value() != d.bpm) { const QSignalBlocker b(bpm_); bpm_->setValue(d.bpm); }
    { const QSignalBlocker b(tpb_); tpb_->setValue(d.tpb); }
    undo_->setEnabled(perf.session.canUndo());
    undo_->setToolTip(QStringLiteral("Undo ") + perf.session.undoLabel());
    redo_->setEnabled(perf.session.canRedo());
    tpb_->setEnabled(perf.stopped() && !on);
    for (QAction *a : std::as_const(stoppedOnly_)) a->setEnabled(perf.stopped() && !on);
    edits_->setText(!d.allowEdits ? QStringLiteral("Edits off") : perf.session.frozen() ? QStringLiteral("Edits frozen") : QStringLiteral("Edits live"));
    edits_->setStyleSheet(d.allowEdits && !perf.session.frozen() ? QStringLiteral("color:#FFCF00") : QStringLiteral("color:#999"));
    const ServerInfo &s = perf.server();
    QString text, colour = QStringLiteral("#ddd");
    if (perf.simulating()) text = QStringLiteral("Simulation, silent");
    else if (s.state == ServerState::Ready) { text = QStringLiteral("● scsynth %1 kHz").arg(s.sampleRate / 1000, 0, 'g', 4); colour = QStringLiteral("#5fe39a"); }
    else if (s.state == ServerState::Fault) { text = QStringLiteral("▲ Sound fault"); colour = QStringLiteral("#ff6a5e"); }
    else text = s.state == ServerState::Offline ? QStringLiteral("Sound off") : QStringLiteral("%1…").arg(serverStateName(s.state));
    server_->setText(text);
    server_->setToolTip(s.state == ServerState::Fault ? s.detail : perf.serverVersion());
    server_->setStyleSheet(QStringLiteral("color:") + colour);
    if (!on) { lights_->set(-1); beat_->setText(QStringLiteral("0.00")); }
    refreshStatus();
}

void Window::onCue(const Report &r) {
    const int tpb = perf.session.draft().tpb;
    beat_->setText(QString::number(double(r.tick) / tpb, 'f', 2));
    lights_->set(int(r.tick / quint64(tpb) % 4), int(r.tick % quint64(tpb)), tpb);
    if (r.omitted) showMessage(QStringLiteral("%1 tick(s) were too late and were skipped").arg(r.omitted));
}

void Window::serverMenu() {
    QMenu m(this);
    const ServerInfo &s = perf.server();
    if (s.state == ServerState::Fault) { m.addAction(s.detail)->setEnabled(false); m.addSeparator(); }
    const bool still = perf.stopped() && !perf.starting();
    if (!perf.simulating()) {
        const bool up = s.state != ServerState::Offline && s.state != ServerState::Fault;
        QAction *a = m.addAction(s.state == ServerState::Fault ? QStringLiteral("Retry") : up ? QStringLiteral("Restart Sound Server") : QStringLiteral("Start Sound Server"), this, [this] { perf.bootServer(); });
        a->setEnabled(still);
    }
    QAction *sim = m.addAction(perf.simulating() ? QStringLiteral("Use Sound") : QStringLiteral("Simulate, Silent"), this, [this] {
        const bool to = !perf.simulating();
        perf.setSimulate(to);
        QSettings().setValue(QStringLiteral("simulate"), to);
        if (!to) perf.bootServer();
    });
    sim->setEnabled(still);
    m.addSeparator();
    m.addAction(QStringLiteral("Sound Settings…"), this, &Window::settingsDialog);
    m.addAction(QStringLiteral("Server Log…"), this, &Window::logDialog);
    m.exec(server_->mapToGlobal(QPoint(0, server_->height())));
}

// ---- Bottom line ----------------------------------------------------------------------------------------------

void Window::showMessage(const QString &s) {
    if (s.isEmpty()) return;
    message_ = s;
    messageTimer_.start(5000);
    refreshStatus();
}

QString Window::shownMessage() const { return status_->isHidden() ? QString() : line_->text(); }

void Window::refreshStatus() {
    if (!canvas) return;
    const QString err = canvas->statusError(), text = canvas->statusText();
    const QString s = !message_.isEmpty() ? message_ : !err.isEmpty() ? QStringLiteral("⚠ ") + err + (text.isEmpty() ? QString() : QStringLiteral("     ") + text) : text;
    line_->setText(s);
    more_->setVisible(!canvas->selection().isNull() && !canvas->busy());
    status_->setVisible(!s.isEmpty() && (chrome_ || !message_.isEmpty()));
    placeStatus();
}

void Window::placeStatus() {
    status_->setGeometry(0, canvas->height() - 32, canvas->width(), 32);
    status_->raise();
}

void Window::resizeEvent(QResizeEvent *e) { QMainWindow::resizeEvent(e); centralWidget()->layout()->activate(); placeStatus(); }

void Window::setChromeVisible(bool on) {
    chrome_ = on;
    bar_->setVisible(on);
    canvas->setHelpers(on);
    if (!on) showMessage(QStringLiteral("Controls hidden. Press H to show them"));
    canvas->setFocus();
    refreshStatus();
}

bool Window::eventFilter(QObject *o, QEvent *e) {
    if (e->type() == QEvent::KeyPress && o->isWidgetType() && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape && !static_cast<QKeyEvent *>(e)->isAutoRepeat()) {
        // The same press visits several objects; anything under 5 ms is an echo.
        const qint64 since = escape_.isValid() ? escape_.elapsed() : 100000;
        if (since >= 5) {
            if (since <= 500) { panic_->click(); escape_.invalidate(); }
            else escape_.start();
        }
    }
    if (o == canvas && e->type() == QEvent::Resize) placeStatus();
    return QMainWindow::eventFilter(o, e);
}

// ---- Menus and dialogs ----------------------------------------------------------------------------------------

void Window::buildMenus() {
    QMenu *f = menuBar()->addMenu(QStringLiteral("&File"));
    const auto still = [this](QAction *a) { stoppedOnly_ << a; return a; };
    still(f->addAction(QStringLiteral("&New"), QKeySequence::New, this, [this] { if (maySwitch()) newProject(); }));
    still(f->addAction(QStringLiteral("&Open…"), QKeySequence::Open, this, &Window::openDialog));
    QMenu *ex = f->addMenu(QStringLiteral("Open &Example"));
    const QDir dir(paths_.resources + QStringLiteral("/examples"));
    for (const QString &n : dir.entryList({QStringLiteral("*.totems")}, QDir::Files, QDir::Name)) {
        QString title = QFileInfo(n).completeBaseName().section(u'-', 1).replace(u'-', u' ');
        if (!title.isEmpty()) title[0] = title[0].toUpper();
        still(ex->addAction(title, this, [this, p = dir.filePath(n)] { if (maySwitch()) openFile(p, true); }));
    }
    f->addSeparator();
    f->addAction(QStringLiteral("&Save"), QKeySequence::Save, this, [this] { save(false); });
    f->addAction(QStringLiteral("Save &As…"), QKeySequence::SaveAs, this, [this] { save(true); });
    f->addSeparator();
    f->addAction(QStringLiteral("&Quit"), QKeySequence::Quit, this, [this] { close(); });

    QMenu *e = menuBar()->addMenu(QStringLiteral("&Edit"));
    const auto act = [this](const char *id) { return [this, id] { canvas->trigger(QString::fromLatin1(id)); }; };
    e->addAction(QStringLiteral("&Undo"), QKeySequence::Undo, this, act("undo"));
    e->addAction(QStringLiteral("&Redo"), QKeySequence::Redo, this, act("redo"));
    e->addSeparator();
    QAction *allow = e->addAction(QStringLiteral("Allow Edits by rotate and swap"));
    allow->setCheckable(true);
    connect(allow, &QAction::triggered, this, [this](bool on) { perf.session.setAllowEdits(on); });
    QAction *freeze = e->addAction(QStringLiteral("Freeze Automatic Edits"));
    freeze->setCheckable(true);
    connect(freeze, &QAction::triggered, this, [this](bool on) { perf.session.setFrozen(on); });
    connect(e, &QMenu::aboutToShow, this, [=, this] { allow->setChecked(perf.session.draft().allowEdits); freeze->setChecked(perf.session.frozen()); });
    e->addAction(QStringLiteral("Restore Playing Version"), this, [this] { perf.sync(); perf.session.restorePlaying(); });
    e->addSeparator();
    e->addAction(QStringLiteral("Stand on Level Ground"), this, act("stand"));
    e->addAction(QStringLiteral("Stand on Another Totem…"), this, act("stack"));
    e->addAction(QStringLiteral("Step Down"), this, act("unstack"));
    e->addAction(QStringLiteral("Set Tempo"), QKeySequence(QStringLiteral("Ctrl+T")), this, [this] { setChromeVisible(true); bpm_->setFocus(); bpm_->selectAll(); });

    QMenu *v = menuBar()->addMenu(QStringLiteral("&View"));
    v->addAction(QStringLiteral("Show or Hide Controls"), this, [this] { setChromeVisible(!chrome_); });
    v->addAction(QStringLiteral("Fit to Screen"), QKeySequence(QStringLiteral("Ctrl+0")), this, act("fit"));
    v->addAction(QStringLiteral("Zoom In"), QKeySequence::ZoomIn, this, act("zoomin"));
    v->addAction(QStringLiteral("Zoom Out"), QKeySequence::ZoomOut, this, act("zoomout"));
    v->addSeparator();
    QSettings s;
    const auto toggle = [&](const QString &text, const QString &key, auto apply) {
        QAction *a = v->addAction(text);
        a->setCheckable(true);
        a->setChecked(s.value(key, key == u"carved").toBool());
        connect(a, &QAction::toggled, this, [key, apply](bool on) { QSettings().setValue(key, on); apply(on); });
    };
    toggle(QStringLiteral("Monochrome"), QStringLiteral("monochrome"), [this](bool on) { canvas->setMonochrome(on); });
    toggle(QStringLiteral("Carved Totems"), QStringLiteral("carved"), [this](bool on) { canvas->setCarved(on); });
    toggle(QStringLiteral("Words Only Up Close"), QStringLiteral("quiet"), [this](bool on) { canvas->setQuiet(on); });
    toggle(QStringLiteral("Flat Blocks"), QStringLiteral("flat"), [this](bool on) { canvas->setRelief(!on); });
    toggle(QStringLiteral("Reduced Motion"), QStringLiteral("reducedMotion"), [this](bool on) { canvas->setReducedMotion(on); });
    QMenu *t = v->addMenu(QStringLiteral("Text Size"));
    for (int pc : {75, 100, 125, 150, 200}) t->addAction(QStringLiteral("%1%").arg(pc), this, [this, pc] { QSettings().setValue(QStringLiteral("textScale"), pc / 100.0); canvas->setTextScale(pc / 100.0); });

    QMenu *a = menuBar()->addMenu(QStringLiteral("&Sound"));
    a->addAction(QStringLiteral("Run or Stop"), this, [this] { perf.toggle(); });
    a->addAction(QStringLiteral("Panic"), QKeySequence(QStringLiteral("Ctrl+.")), this, [this] { panic_->click(); });
    a->addSeparator();
    a->addAction(QStringLiteral("Sound Server…"), this, &Window::serverMenu);
    a->addAction(QStringLiteral("Sound Settings…"), this, &Window::settingsDialog);
    a->addAction(QStringLiteral("Instruments…"), this, &Window::instrumentsDialog);
    a->addAction(QStringLiteral("Server Log…"), this, &Window::logDialog);
}

void Window::applySettings() {
    QSettings s;
    perf.config.program = s.value(QStringLiteral("scsynth")).toString();
    perf.config.device = s.value(QStringLiteral("device")).toString();
    perf.setLookaheadMs(s.value(QStringLiteral("lookahead"), 60).toInt());
    perf.visualOffsetMs = std::clamp(s.value(QStringLiteral("visualOffset"), 0).toInt(), -50, 500);
    canvas->setMonochrome(s.value(QStringLiteral("monochrome")).toBool());
    canvas->setCarved(s.value(QStringLiteral("carved"), true).toBool());
    canvas->setQuiet(s.value(QStringLiteral("quiet")).toBool());
    canvas->setRelief(!s.value(QStringLiteral("flat")).toBool());
    canvas->setReducedMotion(s.value(QStringLiteral("reducedMotion")).toBool());
    canvas->setTextScale(s.value(QStringLiteral("textScale"), 1.0).toDouble());
}

void Window::settingsDialog() {
    QDialog d(this);
    d.setWindowTitle(QStringLiteral("Sound Settings"));
    auto *l = new QFormLayout(&d);
    QSettings s;
    auto *path = new QLineEdit(perf.config.program, &d);
    path->setPlaceholderText(findScsynth().isEmpty() ? QStringLiteral("not found: choose scsynth") : findScsynth());
    path->setMinimumWidth(380);
    auto *pick = new QPushButton(QStringLiteral("Choose…"), &d);
    connect(pick, &QPushButton::clicked, &d, [&] { const QString p = QFileDialog::getOpenFileName(&d, QStringLiteral("Choose scsynth")); if (!p.isEmpty()) path->setText(p); });
    auto *row = new QHBoxLayout;
    row->addWidget(path);
    row->addWidget(pick);
    l->addRow(QStringLiteral("scsynth"), row);
    auto *dev = new QLineEdit(perf.config.device, &d);
    dev->setPlaceholderText(QStringLiteral("system default output"));
    l->addRow(QStringLiteral("Output device"), dev);
    const auto spin = [&](int lo, int hi, int v) { auto *b = new QSpinBox(&d); b->setRange(lo, hi); b->setValue(v); b->setSuffix(QStringLiteral(" ms")); return b; };
    auto *look = spin(20, 200, perf.lookaheadMs());
    look->setEnabled(perf.stopped());
    l->addRow(QStringLiteral("Lookahead"), look);
    auto *vis = spin(-50, 500, perf.visualOffsetMs);
    l->addRow(QStringLiteral("Delay the flash by"), vis);
    auto *note = new QLabel(QStringLiteral("Raise the flash delay until it meets the sound. Changes to scsynth or its device apply when the server next starts."), &d);
    note->setWordWrap(true);
    l->addRow(note);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    connect(b, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(b, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    l->addRow(b);
    if (d.exec() != QDialog::Accepted) return;
    s.setValue(QStringLiteral("scsynth"), path->text().trimmed());
    s.setValue(QStringLiteral("device"), dev->text().trimmed());
    s.setValue(QStringLiteral("lookahead"), look->value());
    s.setValue(QStringLiteral("visualOffset"), vis->value());
    applySettings();
}

void Window::logDialog() {
    QDialog d(this);
    d.setWindowTitle(QStringLiteral("Server Log"));
    d.resize(720, 420);
    auto *l = new QVBoxLayout(&d);
    const ServerInfo &s = perf.server();
    auto *head = new QLabel(QStringLiteral("%1   %2 Hz   voices %3   notes dropped %4   ticks skipped %5   voices freed late %6 %7")
        .arg(perf.serverVersion().isEmpty() ? serverStateName(s.state) : perf.serverVersion()).arg(s.sampleRate, 0, 'f', 0).arg(perf.voices()).arg(perf.dropped()).arg(perf.omitted()).arg(s.leaked).arg(s.overran.join(u' ')), &d);
    head->setWordWrap(true);
    l->addWidget(head);
    auto *t = new QPlainTextEdit(perf.serverLog(), &d);
    t->setReadOnly(true);
    l->addWidget(t);
    d.exec();
}

void Window::reloadInstruments() {
    QStringList problems;
    perf.session.setRegistry(installedInstruments(paths_, &problems));
    if (!problems.isEmpty()) showMessage(problems.join(QStringLiteral("; ")));
    if (!perf.simulating() && perf.server().state != ServerState::Offline) perf.bootServer();   // the server needs the new definitions
}

void Window::instrumentsDialog() {
    QDialog d(this);
    d.setWindowTitle(QStringLiteral("Instruments"));
    d.resize(520, 340);
    auto *l = new QVBoxLayout(&d);
    auto *list = new QListWidget(&d);
    const QString dir = paths_.data + QStringLiteral("/instruments");
    const auto fill = [&] {
        list->clear();
        for (const QString &k : perf.session.registry().keys()) {
            const InstrumentPtr i = perf.session.registry().find(k);
            QStringList c;
            for (const ControlSpec &x : i->controls) c << u':' + x.key;
            auto *it = new QListWidgetItem(QStringLiteral("%1   %2").arg(k, c.join(u' ')), list);
            it->setData(Qt::UserRole, QFileInfo(i->file).path() == QFileInfo(dir).absoluteFilePath() ? i->def : QString());
        }
    };
    fill();
    l->addWidget(list);
    auto *note = new QLabel(QStringLiteral("Import a manifest (.json) with its compiled .scsyndef beside it. Import only instruments you trust."), &d);
    note->setWordWrap(true);
    l->addWidget(note);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Close, &d);
    QPushButton *add = b->addButton(QStringLiteral("Import…"), QDialogButtonBox::ActionRole), *del = b->addButton(QStringLiteral("Remove"), QDialogButtonBox::ActionRole);
    add->setEnabled(perf.stopped());
    del->setEnabled(false);
    connect(list, &QListWidget::currentItemChanged, &d, [&](QListWidgetItem *i) { del->setEnabled(perf.stopped() && i && !i->data(Qt::UserRole).toString().isEmpty()); });
    connect(b, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    connect(add, &QPushButton::clicked, &d, [&] {
        const QString p = QFileDialog::getOpenFileName(&d, QStringLiteral("Import instrument"), {}, QStringLiteral("Instrument manifest (*.json)"));
        if (p.isEmpty()) return;
        QString why;
        const InstrumentPtr i = Registry::loadPair(p, &why);
        Registry probe = perf.session.registry();
        if (!i || !probe.add(i, &why)) { QMessageBox::warning(&d, QStringLiteral("Cannot import"), why); return; }
        QDir().mkpath(dir);
        if (!QFile::copy(i->file, dir + u'/' + i->def + QStringLiteral(".scsyndef")) || !QFile::copy(p, dir + u'/' + i->def + QStringLiteral(".json"))) {
            QFile::remove(dir + u'/' + i->def + QStringLiteral(".scsyndef"));
            QMessageBox::warning(&d, QStringLiteral("Cannot import"), QStringLiteral("The files could not be copied"));
            return;
        }
        reloadInstruments();
        fill();
    });
    connect(del, &QPushButton::clicked, &d, [&] {
        const QString def = list->currentItem()->data(Qt::UserRole).toString();
        if (def.isEmpty() || QMessageBox::question(&d, QStringLiteral("Remove"), QStringLiteral("Remove this instrument from Totems? Runs that use it will be parked.")) != QMessageBox::Yes) return;
        QFile::remove(dir + u'/' + def + QStringLiteral(".json"));
        QFile::remove(dir + u'/' + def + QStringLiteral(".scsyndef"));
        reloadInstruments();
        fill();
    });
    l->addWidget(b);
    d.exec();
}

// ---- Files ----------------------------------------------------------------------------------------------------

QByteArray Window::fingerprint() const { return QCryptographicHash::hash(saveProject(perf.session.project({})), QCryptographicHash::Sha256); }

void Window::adopt(const Project &p, const QString &path, bool fit) {
    const QStringList problems = perf.session.load(p);
    canvas->projectLoaded(p.view, fit);
    file_ = path;
    saved_ = autosaved_ = fingerprint();
    setWindowTitle((path.isEmpty() ? QStringLiteral("Untitled") : QFileInfo(path).completeBaseName()) + QStringLiteral(" · Totems"));
    refreshBar();
    if (!problems.isEmpty()) showMessage(QStringLiteral("Parked until repaired: ") + problems.join(QStringLiteral("; ")));
    if (perf.session.hasRecovery()) {
        const int c = ask(QStringLiteral("Unfinished edits"), QStringLiteral("This project was saved in the middle of an edit. Go back to the version that was last playing, or repair the unfinished one? Either way it opens parked."),
                          {QStringLiteral("Restore"), QStringLiteral("Repair")});
        if (c == 0) perf.session.restoreRecovery(); else perf.session.discardRecovery();
    }
}

void Window::newProject() {
    Project p;
    const Subtree run = makeTemplate("(run (when (zmod clock 4)))");
    p.doc.insertNodes(run);
    p.doc.roots << Root{run.root, 0, 0, false};
    p.doc.seed = QUuid::createUuid().data1;
    p.view.panX = 80;
    p.view.panY = 70;
    adopt(p, {}, false);
}

bool Window::openFile(const QString &path, bool asCopy) {
    asCopy |= QFileInfo(path).absoluteFilePath().startsWith(QFileInfo(paths_.resources).absoluteFilePath() + u'/');   // never save over a supplied example
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) { showMessage(QStringLiteral("Cannot open: ") + f.errorString()); return false; }
    if (f.size() > kMaxProjectBytes) { showMessage(QStringLiteral("The file is larger than 16 MiB")); return false; }
    QString why;
    const auto p = loadProject(f.readAll(), &why);        // the current project stays until the new one is known to be good
    if (!p) { showMessage(QStringLiteral("Cannot open %1: %2").arg(QFileInfo(path).fileName(), why)); return false; }
    if (!perf.stopped()) perf.stop();
    const bool placed = p->view.zoom != 1 || p->view.panX != 0 || p->view.panY != 0;      // a long score opens where it was left, at a readable size
    adopt(*p, asCopy ? QString() : path, asCopy && !placed);
    return true;
}

bool Window::saveFile(const QString &path) {
    perf.sync();
    QSaveFile f(path);
    const QByteArray b = saveProject(perf.session.project(canvas->view));
    if (!f.open(QIODevice::WriteOnly) || f.write(b) != b.size() || !f.commit()) { showMessage(QStringLiteral("Could not save: ") + f.errorString()); return false; }
    file_ = path;
    saved_ = fingerprint();
    setWindowTitle(QFileInfo(path).completeBaseName() + QStringLiteral(" · Totems"));
    showMessage(QStringLiteral("Saved"));
    return true;
}

bool Window::save(bool as) {
    QString path = file_;
    if (as || path.isEmpty()) {
        path = QFileDialog::getSaveFileName(this, QStringLiteral("Save"), path.isEmpty() ? QStringLiteral("Untitled.totems") : path, QStringLiteral("Totems project (*.totems)"));
        if (path.isEmpty()) return false;
        if (!path.endsWith(QStringLiteral(".totems"))) path += QStringLiteral(".totems");
    }
    return saveFile(path);
}

bool Window::maySwitch() {
    if (fingerprint() == saved_) return true;
    const int c = ask(QStringLiteral("Save changes?"), QStringLiteral("This project has unsaved changes."), {QStringLiteral("Save"), QStringLiteral("Discard"), QStringLiteral("Cancel")});
    return c == 0 ? save(false) : c == 1;
}

void Window::openDialog() {
    if (!maySwitch()) return;
    const QString p = QFileDialog::getOpenFileName(this, QStringLiteral("Open"), {}, QStringLiteral("Totems project (*.totems)"));
    if (!p.isEmpty()) openFile(p);
}

QStringList Window::autosaves() const {
    QStringList s;
    for (int i = 1; i <= 3; ++i) if (const QString p = QStringLiteral("%1/autosave/autosave-%2.totems").arg(paths_.data).arg(i); QFile::exists(p)) s << p;
    return s;
}

void Window::autosave() {
    if (!lock_ || !lock_->isLocked()) return;             // another copy of Totems owns the autosave folder
    const QByteArray now = fingerprint();
    if (now == autosaved_) return;
    const QString base = paths_.data + QStringLiteral("/autosave/autosave-%1.totems");
    const QByteArray b = saveProject(perf.session.project(canvas->view));
    QSaveFile f(paths_.data + QStringLiteral("/autosave/next.totems"));
    if (!f.open(QIODevice::WriteOnly) || f.write(b) != b.size() || !f.commit()) { showMessage(QStringLiteral("Autosave failed: ") + f.errorString()); return; }
    QFile::remove(base.arg(3));
    QFile::rename(base.arg(2), base.arg(3));
    QFile::rename(base.arg(1), base.arg(2));
    QFile::rename(f.fileName(), base.arg(1));
    autosaved_ = now;
}

bool Window::openRecovered(const QString &path) {
    if (!openFile(path, true)) return false;
    saved_.clear();                                       // it has never been saved by the performer
    return true;
}

void Window::begin() {
    const QString dir = paths_.data + QStringLiteral("/autosave");
    QDir().mkpath(dir);
    const QString marker = dir + QStringLiteral("/open");
    lock_ = std::make_unique<QLockFile>(dir + QStringLiteral("/lock"));
    lock_->setStaleLockTime(0);
    bool opened = false;
    if (lock_->tryLock(100)) {
        const QStringList kept = autosaves();
        if (QFile::exists(marker) && !kept.isEmpty() &&
            ask(QStringLiteral("Recover?"), QStringLiteral("Totems did not close properly last time. Open the automatically saved project?"), {QStringLiteral("Recover"), QStringLiteral("Not now")}) == 0)
            for (const QString &p : kept) if (openRecovered(p)) { opened = true; break; }
        QFile m(marker);
        if (!m.open(QIODevice::WriteOnly)) showMessage(QStringLiteral("Crash recovery is unavailable: ") + m.errorString());
        autosaveTimer_.start();
    }
    if (!opened) openFile(paths_.resources + QStringLiteral("/examples/1-first-gesture.totems"), true);
    if (QSettings().value(QStringLiteral("simulate")).toBool()) perf.setSimulate(true);
    else if (findScsynth(perf.config.program).isEmpty() || !QFile::exists(perf.masterFile)) {
        perf.setSimulate(true);
        showMessage(findScsynth(perf.config.program).isEmpty() ? QStringLiteral("scsynth was not found, so this is a silent simulation. Choose it in Sound Settings")
                                                              : QStringLiteral("The instruments are not built, so this is a silent simulation"));
    } else { perf.setSimulate(false); perf.bootServer(); }
    canvas->setFocus();
}

void Window::closeEvent(QCloseEvent *e) {
    if (lock_ && !maySwitch()) { e->ignore(); return; }
    perf.stop();
    if (lock_ && lock_->isLocked()) QFile::remove(paths_.data + QStringLiteral("/autosave/open"));
    e->accept();
}

}
