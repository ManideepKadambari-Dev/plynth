#pragma once

#include "panels/SiteGroup.h"

#include <plynth/core/Plan.h>

#include <QObject>

#include <string>
#include <utility>
#include <vector>

class QCheckBox;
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

// The Look group of Properties for a selected asset item: each material slot of the asset with a library material
// and a reset, each part with a show and hide switch, and Reset look. The slots and parts come from the asset's
// info.json. Every edit runs a command of ItemOverrideCommands.h. The group turns its own controls off while the
// project is read only.
class ItemLookGroup : public QObject {
    Q_OBJECT
public:
    ItemLookGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                  MaterialHooks materials, QObject* parent = nullptr);

    // Shows the selected item, or hides the group when it is not an asset item.
    void refresh();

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

    const plynth::Item* selected() const;
    void rebuild(const std::string& key, const std::vector<std::string>& slotNames, const PartList& parts);
    void pickSlot(const std::string& slotName);

    plynth::Document& document_;
    ToolController& controller_;
    Selection& selection_;
    MaterialHooks materials_;
    std::string key_;
    std::vector<SlotRow> slotRows_;
    std::vector<PartRow> partRows_;

    QWidget* box_ = nullptr;
    QWidget* dynamic_ = nullptr;
    QLabel* note_ = nullptr;
    QPushButton* resetAll_ = nullptr;
};

}
