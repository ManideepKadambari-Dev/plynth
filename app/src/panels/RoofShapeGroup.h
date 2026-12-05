#pragma once

#include <plynth/core/Plan.h>

#include <QObject>

#include <functional>
#include <optional>
#include <vector>

class QCheckBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QWidget;

namespace plynth::app {

// The roof shape rows of Properties: the covering, eave lift and exposed rafters of a roof. The panel says which
// settings are shown (the roof default, or a selected roof section) and how a change to them runs as one command.
class RoofShapeGroup : public QObject {
    Q_OBJECT
public:
    // The settings shown now; empty while there are none to show.
    using CurrentSettings = std::function<std::optional<plynth::RoofSettings>()>;
    // Runs a change to the settings shown as one command. False when it was refused.
    using EditSettings = std::function<bool(const std::function<void(plynth::RoofSettings&)>&)>;

    // eaves is false for a roof that never lifts its eaves, such as a canopy's.
    RoofShapeGroup(QGridLayout* grid, CurrentSettings current, EditSettings edit, QObject* parent = nullptr,
                   bool eaves = true);

    // Fills the rows from the settings shown now.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

private:
    // Eave lift (issue 142) and exposed rafters (issue 137).
    void buildEaveRows(QGridLayout* grid);
    void buildRafterRows(QGridLayout* grid);
    void refreshEaves(const plynth::RoofSettings& settings);
    void refreshRafters(const plynth::RoofSettings& settings);
    void editEaves();
    void editRafters();
    void showNote(const QString& text);

    CurrentSettings current_;
    EditSettings edit_;
    bool refreshing_ = false;
    std::vector<QWidget*> editors_;

    std::vector<QWidget*> eaveRows_;
    QDoubleSpinBox* eaveLift_ = nullptr;
    QDoubleSpinBox* eaveCurve_ = nullptr;
    std::vector<QWidget*> rafterRows_;
    QCheckBox* rafters_ = nullptr;
    QDoubleSpinBox* rafterSpacing_ = nullptr;
    QDoubleSpinBox* rafterWidth_ = nullptr;
    QDoubleSpinBox* rafterDepth_ = nullptr;
    QDoubleSpinBox* rafterTail_ = nullptr;
    QLabel* shapeNote_ = nullptr;
};

}
