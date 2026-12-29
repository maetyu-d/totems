#pragma once
#include "ui/canvas.h"
#include <QLockFile>
#include <QMainWindow>
class QLabel;
class QPushButton;
class QSpinBox;
class QToolButton;

namespace totems {

class BeatLights;

struct AppPaths {
    QString resources;               // synthdefs/ and examples/
    QString data;                    // autosave/ and instruments/
};
AppPaths standardPaths();
Registry installedInstruments(const AppPaths &, QStringList *problems);

class Window final : public QMainWindow {
    Q_OBJECT
public:
    explicit Window(const AppPaths &, QWidget *parent = nullptr);
    ~Window() override;

    void begin();                    // first project, crash recovery, server
    bool openFile(const QString &path, bool asCopy = false);
    bool saveFile(const QString &path);
    bool openRecovered(const QString &path);
    void newProject();
    void autosave();
    QStringList autosaves() const;

    Performance perf;
    Canvas *canvas;
    // Answers questions; replaceable for tests. Returns the index of the chosen button, or -1.
    std::function<int(const QString &title, const QString &text, const QStringList &buttons)> ask;
    void setChromeVisible(bool);
    bool chromeVisible() const { return chrome_; }
    QString shownMessage() const;

protected:
    void closeEvent(QCloseEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

private:
    void buildBar();
    void buildMenus();
    void refreshBar();
    void refreshStatus();
    void showMessage(const QString &);
    void placeStatus();
    void adopt(const Project &, const QString &path, bool fit);
    bool maySwitch();                // offers to save; false to stay
    bool save(bool as);
    void openDialog();
    void settingsDialog();
    void instrumentsDialog();
    void logDialog();
    void serverMenu();
    void reloadInstruments();
    QByteArray fingerprint() const;
    void applySettings();
    void onCue(const Report &);

    AppPaths paths_;
    QString file_;
    QByteArray saved_, autosaved_;
    QWidget *bar_;
    QPushButton *play_, *server_, *edits_, *panic_, *add_, *undo_, *redo_;
    QSpinBox *bpm_, *tpb_;
    QLabel *beat_;
    BeatLights *lights_;
    QWidget *status_;
    QLabel *line_;
    QToolButton *more_;
    QString message_;
    QTimer messageTimer_, autosaveTimer_;
    QElapsedTimer escape_;
    std::unique_ptr<QLockFile> lock_;
    bool chrome_ = true;
    QList<QAction *> stoppedOnly_;
};

}
