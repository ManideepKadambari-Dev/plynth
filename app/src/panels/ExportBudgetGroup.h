#pragma once

#include <plynth/core/ExportBudget.h>
#include <plynth/core/ExportBudgetReport.h>

#include <QString>
#include <QWidget>

class QComboBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QSpinBox;

namespace plynth::app {

// The "Game budget" group of the Export window: the five numbers of the project's budget. A change that core
// accepts is announced with budgetEdited; the window runs it as a command and shows the project's budget again.
class ExportBudgetGroup : public QWidget {
    Q_OBJECT
public:
    explicit ExportBudgetGroup(QWidget* parent = nullptr);

    // Shows the project's budget. editable is false when the project is read only.
    void setBudget(const plynth::ExportBudget& budget, bool editable);

signals:
    void budgetEdited(const plynth::ExportBudget& budget);

private:
    void readControls();
    void fillControls(const plynth::ExportBudget& budget);
    void resetToDefaults();

    plynth::ExportBudget shown_;
    bool filling_ = false;
    QSpinBox* materials_ = nullptr;
    QComboBox* textureSize_ = nullptr;
    QComboBox* smallTextureSize_ = nullptr;
    QSpinBox* buildingTriangles_ = nullptr;
    QSpinBox* itemTriangles_ = nullptr;
    QPushButton* reset_ = nullptr;
    QLabel* problem_ = nullptr;
};

// What the last export held against the budget: materials, slots, textures with their sizes, triangles, the items
// over their limit and the instanced meshes. It stays across redraws of the Export window so its "Show all"
// choice is kept.
class ExportBudgetList : public QWidget {
    Q_OBJECT
public:
    explicit ExportBudgetList(QWidget* parent = nullptr);

    // Shows one export's measure, or nothing when it has none.
    void setReport(const plynth::ExportBudgetReport& report);
    // True when there is something to show.
    bool hasContent() const { return hasContent_; }
    // True when the report holds a measure worth listing (a report from before the budget holds none).
    static bool worthShowing(const plynth::ExportBudgetReport& report);

private:
    void rebuild();
    void addRow(const QString& name, const QString& value, const QString& tip, bool warn);
    void addWideRow(const QString& left, const QString& right, const QString& tip, bool warn);
    void addHeading(const QString& title, const QString& tip);

    plynth::ExportBudgetReport report_;
    bool hasContent_ = false;
    bool showAllTextures_ = false;
    QWidget* content_ = nullptr;
    QGridLayout* grid_ = nullptr;
};

}
