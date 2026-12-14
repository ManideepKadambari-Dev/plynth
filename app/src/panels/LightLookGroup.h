#pragma once

#include <QObject>

#include <array>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QPushButton;
class QWidget;

namespace plynth::app {

class Selection;
class ToolController;

// The Fixture and beam group of a selected light's page (issues 297 and 299): its fixture type, role, facing,
// output, colour temperature, IES profile, whether the profile gives the brightness, and its level in each light
// scene. Every edit runs SetLightLookCommand, the same command as plynth light look.
class LightLookGroup : public QObject {
    Q_OBJECT
public:
    LightLookGroup(ToolController& controller, Selection& selection, QGridLayout* grid, QObject* parent = nullptr);

    // Shows the selected light's values.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

private:
    void edit();
    void importProfile();

    ToolController& controller_;
    Selection& selection_;
    bool refreshing_ = false;
    std::vector<QWidget*> editors_;

    QComboBox* fixture_ = nullptr;
    QComboBox* role_ = nullptr;
    QDoubleSpinBox* rotation_ = nullptr;
    QDoubleSpinBox* lumens_ = nullptr;
    QDoubleSpinBox* kelvin_ = nullptr;
    QComboBox* ies_ = nullptr;
    QCheckBox* iesBrightness_ = nullptr;
    QPushButton* importIes_ = nullptr;
    std::array<QDoubleSpinBox*, 3> scenes_{};
};

}
