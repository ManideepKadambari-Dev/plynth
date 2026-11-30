#pragma once

#include "panels/SiteGroup.h"

#include <plynth/core/Plan.h>

#include <QObject>

#include <string>
#include <utility>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class MaterialRow;
class Selection;
class ToolController;

// The group of Properties for a selected stair that says how it is built: Plynth's own steps or one catalog asset.
// With an asset it shows the asset's name and a picker (category "stair" first, with "Show all assets"), the height
// of the asset's top step, how far the asset is stretched to meet the floor above, and the Look rows: each material
// slot with a library material and a reset, each part with a show and hide switch, and Reset look. Every edit runs
// a command of StairAssetCommands.h. The group turns its own controls off while the project is read only.
class StairAssetGroup : public QObject {
    Q_OBJECT
public:
    StairAssetGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                    MaterialHooks materials, QObject* parent = nullptr);

    // Shows the selected stair.
    void refresh();
    // True when the selected stair is built from an asset, so the page can hide the rows that only steps use.
    bool selectedIsAssetStair() const;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct SlotRow {
        std::string slotName;
        MaterialRow* material = nullptr;
        QPushButton* reset = nullptr;
    };
    struct PartRow {
        std::string part;
        QCheckBox* shown = nullptr;
    };
    using PartList = std::vector<std::pair<std::string, std::vector<std::string>>>;

    const plynth::Stair* selected() const;
    void choose();
    void pick(const std::string& assetId);
    void rebuild(const std::string& key, const std::vector<std::string>& slotNames, const PartList& parts);
    void pickSlot(const std::string& slotName);
    void refreshLook(const plynth::Stair& stair);

    plynth::Document& document_;
    ToolController& controller_;
    Selection& selection_;
    MaterialHooks materials_;
    bool refreshing_ = false;
    int topKey_ = 0;
    std::string key_;
    std::vector<SlotRow> slotRows_;
    std::vector<PartRow> partRows_;

    QComboBox* builtBy_ = nullptr;
    QWidget* assetBox_ = nullptr;
    QPushButton* assetButton_ = nullptr;
    QLabel* typeNote_ = nullptr;
    QDoubleSpinBox* top_ = nullptr;
    QLabel* stretch_ = nullptr;
    QWidget* lookBox_ = nullptr;
    QWidget* dynamic_ = nullptr;
    QLabel* lookNote_ = nullptr;
    QPushButton* resetAll_ = nullptr;
};

}
