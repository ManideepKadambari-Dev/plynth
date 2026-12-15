#pragma once

#include <QObject>

#include <vector>

class QComboBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QWidget;

namespace plynth::app {

class Selection;
class ToolController;

// The Light plan group of Properties (issue 297). On the building page it shows the light scene the build and the
// exports use and plans or clears the lights of the whole building; on a room's page it plans or clears that room's
// lights. Planning places main, task and accent lights by the room's type as one undo step (PlanLightingCommand);
// every light stays editable, and Clear takes only the planned ones away.
class LightPlanGroup : public QObject {
    Q_OBJECT
public:
    enum class Target { Room, Building };

    LightPlanGroup(ToolController& controller, Selection& selection, QGridLayout* grid, Target target,
                   QObject* parent = nullptr);

    // Shows the scene and how many planned lights there are, and turns the buttons on or off.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

private:
    void plan();
    void clear();

    ToolController& controller_;
    Selection& selection_;
    Target target_;
    bool refreshing_ = false;
    std::vector<QWidget*> editors_;

    QComboBox* scene_ = nullptr;
    QPushButton* plan_ = nullptr;
    QPushButton* clear_ = nullptr;
    QLabel* note_ = nullptr;
};

}
