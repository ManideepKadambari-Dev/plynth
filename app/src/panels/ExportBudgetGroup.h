#pragma once

#include <plynth/core/ExportBudget.h>
#include <plynth/core/ExportBudgetReport.h>

#include <QString>
#include <QWidget>

#include <string>

class QComboBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QSpinBox;

namespace plynth::app {

// The "Game budget" section of the Export options block on the Export page: the project's quality target and the numbers of its budget, five that always apply and four limits that are off until set.
// A change that core accepts is announced with budgetEdited, a target picked with qualityTargetPicked; the window
// runs it as a command and shows the project's budget again.
class ExportBudgetGroup : public QWidget {
    Q_OBJECT
public:
    explicit ExportBudgetGroup(QWidget* parent = nullptr);

    // Shows the project's quality target and budget. editable is false when the project is read only.
    void setBudget(const plynth::ExportBudget& budget, const std::string& qualityTarget, bool editable);

signals:
    void budgetEdited(const plynth::ExportBudget& budget);
    void qualityTargetPicked(const QString& id);

private:
    void readControls();
    void fillControls(const plynth::ExportBudget& budget);
    void resetToDefaults();
    void pickTarget();

    plynth::ExportBudget shown_;
    std::string shownTarget_ = "full";
    bool filling_ = false;
    QComboBox* target_ = nullptr;
    QLabel* targetHint_ = nullptr;
    QSpinBox* materials_ = nullptr;
    QComboBox* textureSize_ = nullptr;
    QComboBox* smallTextureSize_ = nullptr;
    QSpinBox* buildingTriangles_ = nullptr;
    QSpinBox* itemTriangles_ = nullptr;
    QSpinBox* drawCalls_ = nullptr;
    QSpinBox* textureMemory_ = nullptr;
    QSpinBox* lights_ = nullptr;
    QSpinBox* shadowLights_ = nullptr;
    QPushButton* reset_ = nullptr;
    QLabel* problem_ = nullptr;
};

// What the last export held against the budget: materials, slots, textures with their sizes, triangles, the items
// over their limit and the instanced meshes. It stays across redraws of the Export page so its "Show all"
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
