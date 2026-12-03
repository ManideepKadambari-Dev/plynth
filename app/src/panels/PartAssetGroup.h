#pragma once

#include "panels/SiteGroup.h"

#include <plynth/core/PartAssets.h>
#include <plynth/core/Plan.h>

#include <QObject>

#include <functional>
#include <string>
#include <utility>
#include <vector>

class QCheckBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class MaterialRow;
class ToolController;

// The shared asset group of Properties for any part that can be swapped for a catalog asset (PartAssets.h): a
// column, a pergola and its posts, an awning, a band, an opening's surround, a frame, a light well's grating and
// every kind added later. For each role the part offers it shows the asset or "Built by Plynth", a picker (the
// role's category first, with "Show all assets"), a button back to Plynth's own part, why Plynth's part is built
// when the asset cannot be used, and the Look rows: each material slot with a library material and a reset, each
// part with a show and hide switch, and Reset look. partId says which part is shown; the group hides itself when
// the part offers no role. Every edit runs a command of PartAssetCommands.h. The group turns its own controls off
// while the project is read only.
class PartAssetGroup : public QObject {
    Q_OBJECT
public:
    PartAssetGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid, MaterialHooks materials,
                   std::function<plynth::Id()> partId, QObject* parent = nullptr);

    // Shows the part partId names now.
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
    struct RoleRows {
        std::string role;
        std::string category;
        QPushButton* asset = nullptr;
        QPushButton* plynth = nullptr;
        QLabel* status = nullptr;
        QWidget* look = nullptr;
        QLabel* lookNote = nullptr;
        QPushButton* resetLook = nullptr;
        std::vector<SlotRow> slotRows;
        std::vector<PartRow> parts;
    };

    const std::optional<plynth::PartAsset>* field(const std::string& role) const;
    void rebuild(const std::string& key);
    void choose(const std::string& role, const std::string& category, const QString& label);
    void pick(const std::string& role, const std::string& assetId);
    void setLook(const std::string& role, std::vector<plynth::ItemMaterial> materials, std::vector<std::string> hidden);
    void pickSlot(const std::string& role, const std::string& slotName, MaterialRow* row);
    void refreshRole(RoleRows& rows);

    plynth::Document& document_;
    ToolController& controller_;
    MaterialHooks materials_;
    std::function<plynth::Id()> partId_;
    std::string key_;
    std::vector<RoleRows> roles_;

    QWidget* box_ = nullptr;
    QWidget* dynamic_ = nullptr;
};

}
