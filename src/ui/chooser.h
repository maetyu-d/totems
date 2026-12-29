// The searchable chooser. Its contents come from the language table, the registry and the names in scope.
#pragma once
#include "core/edit.h"
#include <QFrame>
#include <functional>
class QLineEdit;
class QListWidget;

namespace totems {

struct Choice {
    QString label, detail, category;
    std::optional<Subtree> tree;      // what to insert; none for actions
    QString action;                   // "pick" asks for a target on the canvas
};

// Everything that may go at this place. Scope is taken from the document at `near`.
QList<Choice> choicesFor(const Document &, const Registry &, const Place &, const NodeId &near);
// A typed number, true, false.
std::optional<Choice> typedChoice(const QString &text);

class Chooser final : public QFrame {
    Q_OBJECT
public:
    explicit Chooser(QWidget *parent);
    void open(const QPoint &at, const QString &title, QList<Choice> choices, std::function<bool(const Subtree &)> accepts,
              std::function<void(const Choice &)> done);
    void setQuery(const QString &);
    void accept();
    QStringList visibleLabels() const;
    bool mono = false;
Q_SIGNALS:
    void closed();
protected:
    bool eventFilter(QObject *, QEvent *) override;
private:
    void refill();
    void dismiss();
    QLineEdit *edit_;
    QListWidget *list_;
    QList<Choice> all_, shown_;
    std::function<bool(const Subtree &)> accepts_;
    std::function<void(const Choice &)> done_;
};

}
