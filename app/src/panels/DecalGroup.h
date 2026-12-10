#pragma once

#include <plynth/core/Plan.h>

#include <QObject>

#include <functional>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QPushButton;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class Selection;
class ToolController;

// The Decals group of the wall page and the room page of Properties (issue 125). On a wall it adds a stain, crack, leak or
// dirt decal from the decal library on either face of the wall, lists the decals of the wall to move, size, turn or remove,
// and places decals on the whole floor by a rule (under sills, near the ground). On a room it adds floor and ceiling
// decals at the middle of the room and lists those of the floor. Every change runs a command, so it undoes.
class DecalGroup : public QObject {
    Q_OBJECT
public:
    enum class Mode { Wall, Room };

    DecalGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid, Mode mode,
               QObject* parent = nullptr);

    // Shows the decals of the selected wall or room, or hides the group when nothing fits.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

private:
    const plynth::Floor* floor() const;
    const plynth::Id selectedPart() const;
    std::vector<const plynth::Decal*> listed(const plynth::Floor& floor) const;
    const plynth::Decal* current() const;
    void add(plynth::DecalSurface surface, plynth::WallSide side);
    void change(const std::function<void(plynth::Decal&)>& edit);
    void placeByRule();

    plynth::Document& document_;
    ToolController& controller_;
    Selection& selection_;
    Mode mode_;
    bool refreshing_ = false;
    std::vector<QWidget*> editors_;
    std::vector<QWidget*> rows_;

    QComboBox* kind_ = nullptr;
    QPushButton* addRight_ = nullptr;
    QPushButton* addLeft_ = nullptr;
    QPushButton* addFloor_ = nullptr;
    QPushButton* addCeiling_ = nullptr;
    QComboBox* rule_ = nullptr;
    QPushButton* place_ = nullptr;
    QComboBox* decals_ = nullptr;
    QDoubleSpinBox* along_ = nullptr;
    QDoubleSpinBox* z_ = nullptr;
    QDoubleSpinBox* width_ = nullptr;
    QDoubleSpinBox* height_ = nullptr;
    QDoubleSpinBox* rotation_ = nullptr;
    QPushButton* remove_ = nullptr;
};

}
