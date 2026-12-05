#pragma once

#include "panels/SiteGroup.h"

#include <plynth/core/Plan.h>
#include <plynth/core/Roofs.h>

#include <QObject>

#include <functional>
#include <optional>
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
class ToolController;

// The roof shape rows of Properties: the covering, eave lift and exposed rafters of a roof. One group shows the roof
// default on the project page (section is empty) and one the selected roof section (section gives it, or nothing
// when no section is selected). A section that follows the default gets an entry of its own on its first edit.
class RoofShapeGroup : public QObject {
    Q_OBJECT
public:
    using SectionSource = std::function<std::optional<plynth::RoofArea>()>;

    RoofShapeGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid, MaterialHooks materials,
                   SectionSource section = {}, QObject* parent = nullptr);

    // Fills the rows from the roof settings shown.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

private:
    // The settings the rows show now: the default's, or the selected section's. Empty when no section is selected.
    std::optional<plynth::RoofSettings> shownSettings() const;

    // Covering (issue 143): the type (none or a registered covering), its thickness, rounding and material.
    void buildCoveringRows(QGridLayout* grid);
    void refreshCovering(const plynth::RoofSettings& settings);
    void editCovering(const std::function<void(std::optional<plynth::RoofCovering>&)>& change);
    void chooseCoveringType(int index);
    void pickCoveringMaterial();

    plynth::Document& document_;
    ToolController& controller_;
    MaterialHooks materials_;
    SectionSource section_;
    bool refreshing_ = false;
    std::vector<QWidget*> editors_;

    plynth::RoofCovering lastCovering_;
    QComboBox* coveringType_ = nullptr;
    QDoubleSpinBox* coveringThickness_ = nullptr;
    QDoubleSpinBox* coveringRounding_ = nullptr;
    MaterialRow* coveringMaterial_ = nullptr;
    QLabel* coveringNote_ = nullptr;
    std::vector<QWidget*> coveringRows_;
};

}
