#pragma once

#include "panels/SiteGroup.h"

#include <plynth/core/Plan.h>

#include <QObject>

#include <functional>
#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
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

class MaterialRow;
class Selection;
class ToolController;

// The interior rows of Properties. On the room page (Part::Room): the room's false ceiling (on or off, style, drop,
// border, step, cove light, coffer size, material) and its ceiling fixture sets, with a button that adds a set and a
// list that opens one. On the fixture set page (Part::FixtureSet): the kind, layout, spacing, count, edge offset,
// rotation, power and material of the selected set. Every edit runs SetFalseCeilingCommand, AddFixtureSetCommand or SetFixtureSetCommand.
class InteriorGroup : public QObject {
    Q_OBJECT
public:
    enum class Part { Room, FixtureSet };

    InteriorGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                  Part part, MaterialHooks materials, QObject* parent = nullptr);

    // Shows the selected room or fixture set.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void buildRoomRows(QGridLayout* grid);
    void buildFixtureRows(QGridLayout* grid);
    void watch(QDoubleSpinBox* spin);
    const plynth::Room* selectedRoom() const;
    const plynth::FixtureSet* selectedSet() const;
    void editCeiling(const std::function<void(plynth::FalseCeiling&)>& change, bool merge);
    void editSet(const std::function<void(plynth::FixtureSet&)>& change, bool merge);
    void pickCeilingMaterial();
    void pickSetMaterial();
    void refreshRoom();
    void refreshSet();

    plynth::Document& document_;
    ToolController& controller_;
    Selection& selection_;
    Part part_;
    MaterialHooks materials_;
    bool refreshing_ = false;
    int key_ = 0;
    std::vector<QWidget*> editors_;

    QCheckBox* ceilingOn_ = nullptr;
    QComboBox* style_ = nullptr;
    QDoubleSpinBox* drop_ = nullptr;
    QDoubleSpinBox* border_ = nullptr;
    QDoubleSpinBox* step_ = nullptr;
    QCheckBox* coveLight_ = nullptr;
    QDoubleSpinBox* cofferSize_ = nullptr;
    QLabel* underside_ = nullptr;
    MaterialRow* ceilingMaterial_ = nullptr;
    QComboBox* sets_ = nullptr;
    QPushButton* openSet_ = nullptr;
    QComboBox* newKind_ = nullptr;
    QPushButton* addSet_ = nullptr;

    QLabel* setId_ = nullptr;
    QLabel* setRoom_ = nullptr;
    QComboBox* kind_ = nullptr;
    QComboBox* layout_ = nullptr;
    QDoubleSpinBox* spacing_ = nullptr;
    QSpinBox* count_ = nullptr;
    QDoubleSpinBox* edgeOffset_ = nullptr;
    QDoubleSpinBox* rotation_ = nullptr;
    QCheckBox* ownPower_ = nullptr;
    QDoubleSpinBox* power_ = nullptr;
    MaterialRow* setMaterial_ = nullptr;
    QLabel* placed_ = nullptr;
    QLabel* problems_ = nullptr;
};

}
