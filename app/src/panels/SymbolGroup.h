#pragma once

#include "detection/SymbolSession.h"

#include <QObject>
#include <QString>

#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QListWidget;
class QPushButton;
class QWidget;

namespace plynth::app {

class InspectorSection;
class ToolController;

// The furniture, railings and stairs group of the Detect page: a switch, the lowest match to list, a list for
// each kind with a tick for each proposal, a small editor for the selected proposal (kind, size, direction and
// asset for furniture) and one button that adds the ticked ones as a single undo step. It adds its rows to the
// page's grid and reads and edits only the symbol session.
class SymbolGroup : public QObject {
    Q_OBJECT
public:
    SymbolGroup(ToolController& controller, SymbolSession& session, QGridLayout* grid, QObject* parent = nullptr);

    // Shows what the session has now. readOnly turns the editors off.
    void refresh(bool readOnly);
private:
    using Kind = SymbolSession::Kind;

    QListWidget* addList(QGridLayout* grid, const QString& title, Kind kind);
    void fillList(QListWidget* list, Kind kind);
    void listTicked(QListWidget* list, Kind kind);
    void listSelected(QListWidget* list, Kind kind);
    void refreshEditor(bool readOnly);
    void refillAssets(const QString& key);
    void addEditorRow(QGridLayout* grid, const QString& label, QWidget* field, std::vector<QWidget*>& rowWidgets);
    QDoubleSpinBox* makeSpin(QGridLayout* grid, const QString& label, double min, double max, double step,
                             const QString& suffix, const QString& tip, std::vector<QWidget*>& rowWidgets);
    void sizeEdited();
    void rotationEdited();

    ToolController& controller_;
    SymbolSession& session_;
    bool refreshing_ = false;

    QCheckBox* enable_ = nullptr;
    QDoubleSpinBox* minScore_ = nullptr;
    QLabel* status_ = nullptr;
    QListWidget* furnitureList_ = nullptr;
    QListWidget* railingList_ = nullptr;
    QListWidget* stairList_ = nullptr;
    InspectorSection* editTitle_ = nullptr;
    QComboBox* kindCombo_ = nullptr;
    QDoubleSpinBox* widthSpin_ = nullptr;
    QDoubleSpinBox* depthSpin_ = nullptr;
    QDoubleSpinBox* rotationSpin_ = nullptr;
    QDoubleSpinBox* heightSpin_ = nullptr;
    QComboBox* assetCombo_ = nullptr;
    QLabel* assetNote_ = nullptr;
    QPushButton* addButton_ = nullptr;
    std::vector<QWidget*> kindRow_, widthRow_, depthRow_, rotationRow_, heightRow_, assetRow_;
    QString assetKey_;
};

}
