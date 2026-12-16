#pragma once

#include <plynth/core/Plan.h>
#include <plynth/core/Selection.h>

#include <QString>
#include <QWidget>

#include <optional>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QPushButton;

namespace plynth::app {

class Selection;
class ToolController;

// The inspector page for several selected plan objects (issue 304): how many of each kind, and, when they are all
// walls, openings, rooms or items, the values they share. A value that differs shows as Mixed. Changing a field changes
// every selected object through BulkChangeCommand, one undo step. For items the fields are their length, breadth and
// height (SetItemSizeCommand for each, one undo step), with a lock that scales the three sides of each item together
// and a button that puts the library sizes back. The other kinds show the count and Delete only.
class MultiSelectionGroup : public QWidget {
    Q_OBJECT
public:
    MultiSelectionGroup(ToolController& controller, Selection& selection, QWidget* parent = nullptr);

    // Shows the current selection and its shared values.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

signals:
    void deleteRequested();

private:
    struct Row {
        QLabel* label = nullptr;
        QWidget* field = nullptr;
    };

    QDoubleSpinBox* addSpin(const QString& name, double min, double max, double step, const QString& tip, Row* row);
    QComboBox* addCombo(const QString& name, const QString& tip, Row* row);
    void fillMaterials(QComboBox* combo);
    void showRows(std::optional<plynth::SelectKind> kind, bool items = false);
    void connectItemSize(QDoubleSpinBox* spin, int axis);
    void applyItemSizes(std::optional<int> axis, double value, bool reset);
    void connectSpin(QDoubleSpinBox* spin, plynth::SelectKind kind, void (*set)(plynth::PartChange&, double));
    void connectCombo(QComboBox* combo, plynth::SelectKind kind, void (*set)(plynth::PartChange&, const QString&));
    std::vector<plynth::PartRef> parts() const;
    void apply(plynth::SelectKind kind, const plynth::PartChange& change);
    static void showMixed(QDoubleSpinBox* spin, std::optional<double> value);
    static void showMixed(QComboBox* combo, const std::optional<QString>& value);

    ToolController& controller_;
    Selection& selection_;
    bool refreshing_ = false;
    std::vector<QWidget*> editors_;
    QLabel* count_ = nullptr;
    QGridLayout* grid_ = nullptr;
    QPushButton* delete_ = nullptr;
    std::optional<plynth::SelectKind> shown_;

    Row wallThickness_;
    Row wallHeight_;
    Row wallInside_;
    Row wallOutside_;
    Row openingType_;
    Row openingWidth_;
    Row openingHeight_;
    Row openingSill_;
    Row roomType_;
    Row roomFloor_;
    Row roomWalls_;
    Row roomCeiling_;
    Row itemLength_;
    Row itemBreadth_;
    Row itemHeight_;
    QWidget* itemButtons_ = nullptr;
    QPushButton* itemLock_ = nullptr;
    QPushButton* itemReset_ = nullptr;
    std::vector<Row*> rows_;
};

}
