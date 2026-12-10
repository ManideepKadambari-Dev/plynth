#pragma once

#include "panels/SiteGroup.h"

#include <plynth/core/Plan.h>

#include <QObject>

#include <functional>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QEvent;
class QGridLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class MaterialRow;
class Selection;
class ToolController;

// The Shell group of Properties for a selected shell building: its type, rise, thickness, foot radius (for a round
// foot) and material, a list of its openings (type, angle, width, height, sill) with Add door and Add window, and what
// the build finds wrong with it. Every edit runs SetShellCommand with the whole shell.
class ShellGroup : public QObject {
    Q_OBJECT
public:
    ShellGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
               MaterialHooks materials, QObject* parent = nullptr);

    // Shows the selected shell.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // The controls of one opening.
    struct OpeningRow {
        plynth::Id id;
        QWidget* box = nullptr;
        QLabel* title = nullptr;
        QComboBox* type = nullptr;
        QDoubleSpinBox* angle = nullptr;
        QDoubleSpinBox* width = nullptr;
        QDoubleSpinBox* height = nullptr;
        QDoubleSpinBox* sill = nullptr;
        QPushButton* remove = nullptr;
    };

    const plynth::Shell* selected() const;
    void edit(const std::function<void(plynth::Shell&)>& change);
    void editOpening(std::size_t index, const plynth::Id& id, const std::function<void(plynth::ShellOpening&)>& change);
    void addOpening(plynth::OpeningType type);
    void removeOpening(std::size_t index, const plynth::Id& id);
    void pickMaterial();
    void buildRows(const plynth::Shell& shell);
    void fillRow(OpeningRow& row, const plynth::ShellOpening& opening, std::size_t index);

    plynth::Document& document_;
    ToolController& controller_;
    Selection& selection_;
    MaterialHooks materials_;
    bool refreshing_ = false;
    std::vector<QWidget*> editors_;
    std::vector<OpeningRow> rows_;

    QLabel* id_ = nullptr;
    QComboBox* type_ = nullptr;
    QLabel* about_ = nullptr;
    QDoubleSpinBox* rise_ = nullptr;
    QDoubleSpinBox* thickness_ = nullptr;
    QLabel* footName_ = nullptr;
    QDoubleSpinBox* foot_ = nullptr;
    MaterialRow* material_ = nullptr;
    QWidget* openingsHost_ = nullptr;
    QVBoxLayout* openingsLayout_ = nullptr;
    QLabel* noOpenings_ = nullptr;
    QPushButton* addDoor_ = nullptr;
    QPushButton* addWindow_ = nullptr;
    QLabel* problems_ = nullptr;
};

}
