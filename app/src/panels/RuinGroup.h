#pragma once

#include <plynth/core/Plan.h>

#include <QObject>

#include <functional>
#include <optional>
#include <string>
#include <vector>

class QCheckBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QSpinBox;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class ToolController;

// The Ruin group of the project page of Properties: whether the building is built as a ruin, its seed and amount,
// whether roofs and slabs break, whether glass and doors are left out, whether rubble lies at the breaks, and the
// library asset placed at every rubble heap instead of Plynth's heaps. The rows under the switch show only while the
// ruin is on. Every edit runs SetRuinCommand. Turning the ruin off and on again in one session brings its last values
// back.
class RuinGroup : public QObject {
    Q_OBJECT
public:
    RuinGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid, QObject* parent = nullptr);

    // Fills the rows from the plan's ruin.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

private:
    void edit(const std::function<void(plynth::Ruin&)>& change);
    void setOn(bool on);
    void chooseAsset();

    plynth::Document& document_;
    ToolController& controller_;
    bool refreshing_ = false;
    plynth::Ruin last_;
    std::vector<QWidget*> editors_;
    std::vector<QWidget*> valueRows_;

    QCheckBox* on_ = nullptr;
    QSpinBox* seed_ = nullptr;
    QDoubleSpinBox* amount_ = nullptr;
    QCheckBox* roofs_ = nullptr;
    QCheckBox* glass_ = nullptr;
    QCheckBox* rubble_ = nullptr;
    QPushButton* asset_ = nullptr;
    QLabel* note_ = nullptr;
};

}
