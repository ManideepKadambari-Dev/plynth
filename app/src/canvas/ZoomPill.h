#pragma once

#include <QFrame>

#include <string_view>

class QLabel;
class QPushButton;

namespace plynth::app {

// A small pill floating over the plan with minus, the zoom in percent, plus and fit. It only asks: the canvas
// that owns it does the zooming and reports the zoom back with setZoom.
class ZoomPill : public QFrame {
    Q_OBJECT
public:
    explicit ZoomPill(QWidget* parent = nullptr);

    // Shows the zoom as a percent, where 1.0 is 100 percent.
    void setZoom(double zoom);

signals:
    void zoomOutRequested();
    void zoomInRequested();
    void fitRequested();

private:
    QPushButton* makeButton(std::string_view iconName, const QString& tip);

    QLabel* percent_ = nullptr;
};

}
