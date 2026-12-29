// Finding your way round the canvas: an overview to drag in, zoom buttons and fit to screen.
#pragma once
#include <QWidget>
class QToolButton;

namespace totems {
class Canvas;

class Overview final : public QWidget {
public:
    Overview(Canvas *, QWidget *parent);
    QTransform map() const;                        // world to this widget
protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
private:
    void go(QPointF at);
    Canvas *canvas_;
    QTransform held_;                              // kept still while dragging
    QPointF grip_;
    bool dragging_ = false;
};

class Navigator final : public QWidget {
public:
    explicit Navigator(Canvas *);
    void refresh();
    Overview *overview() const { return map_; }
private:
    Canvas *canvas_;
    Overview *map_;
    QToolButton *scale_;
};

}
