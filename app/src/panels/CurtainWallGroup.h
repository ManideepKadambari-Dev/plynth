#pragma once

#include <plynth/core/Plan.h>

#include <QObject>

#include <functional>
#include <vector>

class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class Selection;
class ToolController;

// The Curtain wall group of the wall page of Properties, shown when the selected wall is a curtain wall: the spacing
// of its mullions and transoms, their width and depth, and its frame and glass materials. Every edit runs
// SetWallKindCommand with the changed grid. The mullion and panel assets are swapped in the shared asset group.
class CurtainWallGroup : public QObject {
    Q_OBJECT
public:
    CurtainWallGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                     QObject* parent = nullptr);

    // Shows the selected wall's grid, or hides the rows when it is not a curtain wall.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

private:
    const plynth::Wall* selected() const;
    void edit(const std::function<void(plynth::CurtainGrid&)>& change);

    plynth::Document& document_;
    ToolController& controller_;
    Selection& selection_;
    bool refreshing_ = false;
    std::vector<QWidget*> editors_;
    std::vector<QWidget*> rows_;

    QDoubleSpinBox* mullionSpacing_ = nullptr;
    QDoubleSpinBox* transomSpacing_ = nullptr;
    QDoubleSpinBox* mullionWidth_ = nullptr;
    QDoubleSpinBox* mullionDepth_ = nullptr;
    QLabel* frameMaterial_ = nullptr;
    QLabel* glassMaterial_ = nullptr;
};

}
