#pragma once

#include <QWidget>

namespace plynth::app {

// A small compass in the corner of the plan. Its arrow points to north as the project's lighting sets it: north
// degrees clockwise from the top of the plan image. It only shows and lets the mouse through.
class Compass : public QWidget {
    Q_OBJECT
public:
    explicit Compass(QWidget* parent = nullptr);

    // Turns the arrow to this many degrees clockwise from up.
    void setNorth(double degrees);
    double north() const { return north_; }

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    double north_ = 0.0;
};

}
