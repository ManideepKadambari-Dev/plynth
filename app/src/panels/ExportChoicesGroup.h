#pragma once

#include <plynth/core/ExportBudget.h>
#include <plynth/core/ExportBudgetReport.h>

#include <QString>
#include <QWidget>

#include <map>
#include <string>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace plynth::app {

// The "Lighter exports" section of the Export options block on the Export page: four choices that are all off until the user turns them
// on (BudgetChoices.h). Smaller textures for the textures of one kind of part, a light budget, a cull distance for
// small props and a far version of the building. Nothing is lowered unless a choice here is on. A change that core
// accepts is announced with budgetEdited; the window runs it as a command and shows the project's budget again.
class ExportChoicesGroup : public QWidget {
    Q_OBJECT
public:
    explicit ExportChoicesGroup(QWidget* parent = nullptr);

    // Shows the project's choices. editable is false when the project is read only.
    void setBudget(const plynth::ExportBudget& budget, bool editable);
    // Shows what the last export did with the choices, or nothing for a report that has none.
    void setReport(const plynth::ExportBudgetReport& report);

signals:
    void budgetEdited(const plynth::ExportBudget& budget);

private:
    void readControls();
    void fillControls(const plynth::ExportBudget& budget);
    void commit(const plynth::ExportBudget& budget);
    void addHero();
    void removeHero();
    void setLightChoice();
    void removeLightChoice();
    void updateLists();

    plynth::ExportBudget shown_;
    bool filling_ = false;
    std::map<std::string, QComboBox*> partSizes_;
    QCheckBox* streaming_ = nullptr;
    QLineEdit* heroId_ = nullptr;
    QPushButton* heroAdd_ = nullptr;
    QPushButton* heroRemove_ = nullptr;
    QLabel* heroList_ = nullptr;
    QCheckBox* lightsOn_ = nullptr;
    QCheckBox* lightShadows_ = nullptr;
    QCheckBox* lightFit_ = nullptr;
    QSpinBox* roomShadowLimit_ = nullptr;
    QLineEdit* lightId_ = nullptr;
    QComboBox* lightShadow_ = nullptr;
    QDoubleSpinBox* lightRange_ = nullptr;
    QComboBox* lightRole_ = nullptr;
    QComboBox* lightReal_ = nullptr;
    QPushButton* lightSet_ = nullptr;
    QPushButton* lightRemove_ = nullptr;
    QLabel* lightList_ = nullptr;
    QCheckBox* cullOn_ = nullptr;
    std::map<std::string, QDoubleSpinBox*> cullDistances_;
    QComboBox* farMode_ = nullptr;
    QComboBox* farTextureSize_ = nullptr;
    QSpinBox* farTriangles_ = nullptr;
    QDoubleSpinBox* farDistance_ = nullptr;
    QPushButton* reset_ = nullptr;
    QLabel* problem_ = nullptr;
    QLabel* result_ = nullptr;
};

}
