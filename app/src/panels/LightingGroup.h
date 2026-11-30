#pragma once

#include <plynth/core/Lighting.h>

#include <QObject>

#include <functional>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QSlider;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class ToolController;

// The Sun and sky group of Properties: sun on or off, how the sun's place is given (time of day or direction),
// the time slider, latitude, north, azimuth and elevation, and the strength of the sun and the sky. Every edit runs
// SetLightingCommand. A drag of the time slider is one undo step.
class LightingGroup : public QObject {
    Q_OBJECT
public:
    LightingGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid,
                  QObject* parent = nullptr);

    // Shows the project's lighting.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }
    // The title of the group, to scroll to.
    QWidget* title() const { return title_; }

private:
    QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& text, double min, double max, double step,
                            const QString& suffix, const QString& tip, QWidget** nameOut);
    void edit(const std::function<void(plynth::Lighting&)>& change, bool merge);
    void showTime(double hours);

    plynth::Document& document_;
    ToolController& controller_;
    bool refreshing_ = false;
    int key_ = 0;
    std::vector<QWidget*> editors_;

    QWidget* title_ = nullptr;
    QCheckBox* sun_ = nullptr;
    QComboBox* mode_ = nullptr;
    QSlider* time_ = nullptr;
    QLabel* timeText_ = nullptr;
    QWidget* timeName_ = nullptr;
    QWidget* timeRow_ = nullptr;
    QDoubleSpinBox* latitude_ = nullptr;
    QWidget* latitudeName_ = nullptr;
    QDoubleSpinBox* north_ = nullptr;
    QDoubleSpinBox* azimuth_ = nullptr;
    QWidget* azimuthName_ = nullptr;
    QDoubleSpinBox* elevation_ = nullptr;
    QWidget* elevationName_ = nullptr;
    QDoubleSpinBox* sunStrength_ = nullptr;
    QCheckBox* sky_ = nullptr;
    QDoubleSpinBox* skyStrength_ = nullptr;
    QLabel* problems_ = nullptr;
};

}
