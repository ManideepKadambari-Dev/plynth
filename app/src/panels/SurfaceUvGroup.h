#pragma once

#include <plynth/core/Plan.h>

#include <QObject>

#include <string>
#include <vector>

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

class Selection;
class ToolController;

// The Texture placement group of Properties for a selected wall or room: which surface (a wall side, or a room's
// floor or ceiling), then the offset, rotation and tile size of the texture on it. Every edit runs
// SetSurfaceUvCommand on that surface's part slot. The material's own placement is set in the Materials window.
class SurfaceUvGroup : public QObject {
    Q_OBJECT
public:
    enum class Part { Wall, Room };

    SurfaceUvGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid, Part part,
                   QObject* parent = nullptr);

    // Shows the placement of the chosen surface of the selected wall or room.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

private:
    std::string slot() const;
    void edit();
    void reset();

    plynth::Document& document_;
    ToolController& controller_;
    Selection& selection_;
    Part part_;
    bool refreshing_ = false;
    std::vector<QWidget*> editors_;

    QComboBox* surface_ = nullptr;
    QLabel* slotName_ = nullptr;
    QDoubleSpinBox* offsetU_ = nullptr;
    QDoubleSpinBox* offsetV_ = nullptr;
    QDoubleSpinBox* rotation_ = nullptr;
    QDoubleSpinBox* tileSize_ = nullptr;
    QPushButton* reset_ = nullptr;
};

}
