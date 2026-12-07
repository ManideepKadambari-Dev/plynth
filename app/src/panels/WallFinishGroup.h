#pragma once

#include "panels/SiteGroup.h"

#include <plynth/core/Plan.h>

#include <QObject>

#include <functional>
#include <optional>
#include <string>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class MaterialRow;
class PartAssetGroup;
class Selection;
class ToolController;

// The wall finish rows of the wall page of Properties: half-timber framing on a solid wall (pattern, side, spacing,
// member width, depth and material) and the logs of a log wall (profile, notch, size, overhang and material), with
// the shared asset group for the timber bays and the log corners. Framing edits, its material included, run
// SetWallHalfTimberCommand and log edits SetWallKindCommand with the changed logs.
class WallFinishGroup : public QObject {
    Q_OBJECT
public:
    WallFinishGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                    MaterialHooks materials, QObject* parent = nullptr);

    // Shows the selected wall's framing and logs, hiding the rows that do not apply.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

private:
    const plynth::Wall* selected() const;
    plynth::Id assetPart() const;
    void editTimber(const std::function<void(plynth::HalfTimber&)>& change);
    void editLog(const std::function<void(plynth::LogWall&)>& change);
    void showMaterial(MaterialRow* row, const std::optional<std::string>& material, const QString& neutral);
    void pickTimberMaterial();
    void pickLogMaterial();

    plynth::Document& document_;
    ToolController& controller_;
    Selection& selection_;
    MaterialHooks materials_;
    bool refreshing_ = false;
    std::vector<QWidget*> editors_;
    std::vector<QWidget*> timberTitleRows_;
    std::vector<QWidget*> timberRows_;
    std::vector<QWidget*> logRows_;

    QComboBox* pattern_ = nullptr;
    QComboBox* side_ = nullptr;
    QDoubleSpinBox* spacing_ = nullptr;
    QDoubleSpinBox* memberWidth_ = nullptr;
    QDoubleSpinBox* depth_ = nullptr;
    MaterialRow* timberMaterial_ = nullptr;
    QComboBox* profile_ = nullptr;
    QComboBox* notch_ = nullptr;
    QDoubleSpinBox* logSize_ = nullptr;
    QDoubleSpinBox* overhang_ = nullptr;
    MaterialRow* logMaterial_ = nullptr;
    PartAssetGroup* assets_ = nullptr;
};

}
