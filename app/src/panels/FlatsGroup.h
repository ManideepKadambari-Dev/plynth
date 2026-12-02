#pragma once

#include <plynth/core/Plan.h>

#include <QObject>
#include <QString>

#include <vector>

class QComboBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class ToolController;

// Flats in Properties. The floor page gets a Flats group: pick a flat, rename it, make a new one, remove it, and
// read its rooms, front door and the plan check. The room page gets a Flat row to put the room in a flat, and the
// page of a door gets a Front door of row. Every edit runs a flat command, and a change that touches two flats is
// one undo step.
class FlatsGroup : public QObject {
    Q_OBJECT
public:
    FlatsGroup(plynth::Document& document, ToolController& controller, QObject* parent = nullptr);

    // Adds the Flats group to the floor page grid.
    void buildFloorSection(QGridLayout* grid);
    // Adds the Flat row to the room page grid.
    void buildRoomRow(QGridLayout* grid);
    // Adds the Front door of row to the opening page grid.
    void buildDoorRow(QGridLayout* grid);

    // Shows the flats of the current floor.
    void refresh();
    void refreshRoom(const plynth::Floor& floor, const plynth::Room& room);
    // Shows the row for a door and hides it for any other opening.
    void refreshDoor(const plynth::Floor& floor, const plynth::Opening& opening);

    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

private:
    void newFlat();
    void renameFlat();
    void removeFlat();
    void chooseRoomFlat(int index);
    void chooseDoorFlat(int index);
    const plynth::Flat* currentFlat() const;

    plynth::Document& document_;
    ToolController& controller_;
    bool refreshing_ = false;
    plynth::Id currentFlat_;
    plynth::Id roomId_;
    plynth::Id doorId_;
    std::vector<QWidget*> editors_;

    QComboBox* flatCombo_ = nullptr;
    QLineEdit* name_ = nullptr;
    QPushButton* newButton_ = nullptr;
    QPushButton* removeButton_ = nullptr;
    QLabel* rooms_ = nullptr;
    QLabel* frontDoor_ = nullptr;
    QLabel* problems_ = nullptr;
    QWidget* flatRows_ = nullptr;
    QComboBox* roomFlat_ = nullptr;
    QComboBox* doorFlat_ = nullptr;
    QWidget* doorName_ = nullptr;
};

}
