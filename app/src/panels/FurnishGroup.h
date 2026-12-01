#pragma once

#include <QObject>

#include <string>
#include <vector>

class QComboBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QSpinBox;
class QWidget;

namespace plynth::app {

class Selection;
class ToolController;

// The Furnish group of Properties for a selected room: the preset to use (or the one that suits the room's type),
// a seed, Furnish this room and Try another. It only asks the tool controller to furnish, which runs the command.
class FurnishGroup : public QObject {
    Q_OBJECT
public:
    FurnishGroup(ToolController& controller, Selection& selection, QGridLayout* grid, QObject* parent = nullptr);

    // Shows the selected room: which presets are offered, and whether Try another is possible.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

private:
    std::string chosenPreset() const;

    ToolController& controller_;
    Selection& selection_;
    bool refreshing_ = false;
    std::vector<QWidget*> editors_;

    QComboBox* preset_ = nullptr;
    QSpinBox* seed_ = nullptr;
    QPushButton* furnish_ = nullptr;
    QPushButton* another_ = nullptr;
    QLabel* note_ = nullptr;
};

}
