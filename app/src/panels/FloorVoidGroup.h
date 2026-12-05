#pragma once

#include "panels/SiteGroup.h"

#include <plynth/core/Plan.h>

#include <QObject>

#include <functional>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class MaterialRow;
class Selection;
class ToolController;

// The Floor void group of Properties for a selected void: the floor it runs up to, and its guard rail's style, height
// and materials. The rail's post and panel assets are the shared asset group below it. Every edit, the materials
// included, runs SetFloorVoidCommand.
class FloorVoidGroup : public QObject {
    Q_OBJECT
public:
    FloorVoidGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                   MaterialHooks materials, QObject* parent = nullptr);

    // Shows the selected void.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    const plynth::FloorVoid* selected() const;
    void edit(const std::function<void(plynth::FloorVoid&)>& change, bool merge);
    void pickMaterial(bool glass);
    void fillFloors(const plynth::Plan& plan, const plynth::Floor& floor, const plynth::FloorVoid& floorVoid);

    plynth::Document& document_;
    ToolController& controller_;
    Selection& selection_;
    MaterialHooks materials_;
    bool refreshing_ = false;
    int key_ = 0;
    std::vector<QWidget*> editors_;

    QLabel* id_ = nullptr;
    QLabel* area_ = nullptr;
    QComboBox* toFloor_ = nullptr;
    QComboBox* railing_ = nullptr;
    QComboBox* style_ = nullptr;
    QDoubleSpinBox* height_ = nullptr;
    MaterialRow* railingMaterial_ = nullptr;
    MaterialRow* glassMaterial_ = nullptr;
    QLabel* problems_ = nullptr;
};

}
