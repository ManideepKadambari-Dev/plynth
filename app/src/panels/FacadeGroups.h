#pragma once

#include <functional>

#include <plynth/core/Plan.h>

#include <QObject>
#include <QString>

#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QVBoxLayout;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class MaterialPicker;
class MaterialRow;
class Selection;
class ToolController;

// The Cladding group of the wall page: one button for each cladding zone of the wall, which selects it, and the
// buttons that add a zone to the right or the left face. Adding runs AddCladdingCommand.
class CladdingList : public QObject {
    Q_OBJECT
public:
    CladdingList(plynth::Document& document, Selection& selection, ToolController& controller, QGridLayout* grid,
                 QObject* parent = nullptr);

    // Lists the zones of a wall of the shown floor.
    void refresh(const plynth::Wall& wall);
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

private:
    void add(plynth::WallSide side);

    plynth::Document& document_;
    Selection& selection_;
    ToolController& controller_;
    QWidget* box_ = nullptr;
    QVBoxLayout* list_ = nullptr;
    QLabel* empty_ = nullptr;
    plynth::Id wall_;
    std::vector<QWidget*> editors_;
};

// The page for a selected cladding zone: its wall, face, place and size on the face, depth and material. Every
// edit runs SetCladdingCommand; the boxes of one visit share one undo step.
class CladdingPage : public QObject {
    Q_OBJECT
public:
    CladdingPage(plynth::Document& document, Selection& selection, ToolController& controller, QGridLayout* grid,
                 QObject* parent = nullptr);

    // Shows the selected zone. False when the selection is no zone of the shown floor.
    bool refresh();
    const std::vector<QWidget*>& editors() const { return editors_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& label, double min, double max, const QString& tip);
    const plynth::CladdingZone* zone() const;
    void edit(int field);
    void openPicker();

    plynth::Document& document_;
    Selection& selection_;
    ToolController& controller_;
    QLabel* id_ = nullptr;
    QLabel* wall_ = nullptr;
    QComboBox* side_ = nullptr;
    QDoubleSpinBox* start_ = nullptr;
    QDoubleSpinBox* end_ = nullptr;
    QDoubleSpinBox* bottom_ = nullptr;
    QDoubleSpinBox* top_ = nullptr;
    QDoubleSpinBox* depth_ = nullptr;
    MaterialRow* material_ = nullptr;
    MaterialPicker* picker_ = nullptr;
    QLabel* problem_ = nullptr;
    std::vector<QWidget*> editors_;
    std::vector<QDoubleSpinBox*> spins_;
    int focusKey_ = 0;
    bool refreshing_ = false;
};

// The Fill row of the opening page and the Corner glass switch under it. Fill lists the catalog asset choice (the
// opening's own fill or a catalog door or window, as the Asset row sets) and every registered fill that fits the
// opening's type; a choice runs SetOpeningFillCommand. Corner glass shows, for a fill that can make it, whether
// this opening meets another at a corner with no post. Core decides that from the plan, so it cannot be ticked.
// Corner window (a plain rectangular window) turns the opening into one half of a corner window with
// SetOpeningCornerCommand, and Corner post sets the width of the post at the corner, glass to glass at zero.
class OpeningFillGroup : public QObject {
    Q_OBJECT
public:
    OpeningFillGroup(ToolController& controller, Selection& selection, QGridLayout* grid, QObject* parent = nullptr);

    // Shows the fill and the corner glass of an opening.
    void refresh(const plynth::Floor& floor, const plynth::Opening& opening);
    const std::vector<QWidget*>& editors() const { return editors_; }

private:
    ToolController& controller_;
    Selection& selection_;
    QLabel* fillLabel_ = nullptr;
    QComboBox* fill_ = nullptr;
    QCheckBox* corner_ = nullptr;
    QCheckBox* cornerWindow_ = nullptr;
    QLabel* cornerPostLabel_ = nullptr;
    QDoubleSpinBox* cornerPost_ = nullptr;
    // The jali rows, shown while the fill is Jali screen: the pattern, a picture for the pattern Image, the panel's
    // thickness and how deep the pattern is cut.
    QLabel* jaliPatternLabel_ = nullptr;
    QComboBox* jaliPattern_ = nullptr;
    QPushButton* jaliImage_ = nullptr;
    QLabel* jaliThicknessLabel_ = nullptr;
    QDoubleSpinBox* jaliThickness_ = nullptr;
    QLabel* jaliDepthLabel_ = nullptr;
    QDoubleSpinBox* jaliDepth_ = nullptr;
    std::vector<QWidget*> editors_;
    bool refreshing_ = false;

    const plynth::Opening* selectedOpening() const;
    void addJaliRows(QGridLayout* grid);
    void runJali(const std::function<void(plynth::JaliFill&)>& change);
};

}
