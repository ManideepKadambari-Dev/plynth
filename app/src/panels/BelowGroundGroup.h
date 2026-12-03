#pragma once

#include <plynth/core/Plan.h>

#include <QObject>

#include <functional>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class ToolController;

// The Light wells group of Properties: pick a light well of the plan, add one beside the shown floor or remove it,
// and set its place, depth, wall thickness and grating. A light well is a rectangle here; one with another outline
// (made with plynth lightwell) shows its values and can change everything but the rectangle. Every edit runs a
// light well command.
class BelowGroundGroup : public QObject {
    Q_OBJECT
public:
    BelowGroundGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid, QObject* parent = nullptr);

    // Fills the rows from the plan.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }
    // The light well the group shows, or empty.
    plynth::Id currentWellId() const { return selected() ? current_ : plynth::Id(); }

signals:
    // The user picked another light well in the list.
    void picked();

private:
    const plynth::LightWell* selected() const;
    const plynth::Floor* floorOfSelected() const;
    void edit(const std::function<void(plynth::LightWell&)>& change);
    void add();
    void remove();
    void setRectangle(double x, double y, double width, double depth);

    plynth::Document& document_;
    ToolController& controller_;
    bool refreshing_ = false;
    plynth::Id current_;
    std::vector<QWidget*> editors_;

    QComboBox* well_ = nullptr;
    QPushButton* add_ = nullptr;
    QPushButton* remove_ = nullptr;
    QDoubleSpinBox* x_ = nullptr;
    QDoubleSpinBox* y_ = nullptr;
    QDoubleSpinBox* width_ = nullptr;
    QDoubleSpinBox* depth_ = nullptr;
    QDoubleSpinBox* pitDepth_ = nullptr;
    QDoubleSpinBox* thickness_ = nullptr;
    QCheckBox* grating_ = nullptr;
    QLabel* problems_ = nullptr;
    std::vector<QWidget*> valueRows_;
};

}
