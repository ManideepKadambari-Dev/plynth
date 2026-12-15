#pragma once

#include <plynth/core/BuildCheck.h>
#include <plynth/core/FinishSettings.h>
#include <plynth/core/Project.h>

#include <QObject>

#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QSpinBox;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class BackgroundTask;
class ToolController;

// The Trim group of the project page: for each kind of trim a switch, a profile, a height and a depth, then the
// railing height. It adds its rows to the page's grid, and every edit runs SetTrimCommand.
class TrimGroup : public QObject {
    Q_OBJECT
public:
    TrimGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid, QObject* parent = nullptr);

    // Shows the project's trim settings and the registered profiles.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }
    // The title of the group, to scroll to.
    QWidget* title() const { return title_; }

private:
    struct KindRow {
        plynth::TrimKind kind = plynth::TrimKind::Skirting;
        QCheckBox* on = nullptr;
        QComboBox* profile = nullptr;
        QDoubleSpinBox* height = nullptr;
        QDoubleSpinBox* depth = nullptr;
    };
    void addKind(QGridLayout* grid, plynth::TrimKind kind, const QString& name, const QString& tip);
    void edit(const KindRow& row);

    plynth::Document& document_;
    ToolController& controller_;
    std::vector<KindRow> rows_;
    QDoubleSpinBox* railingHeight_ = nullptr;
    QWidget* title_ = nullptr;
    std::vector<QWidget*> editors_;
    bool refreshing_ = false;
};

// The Details group of the project page (issue 298): parapet copings with their thickness and overhang, slab edge
// bands with their profile and size, and for one room type at a time whether its rooms get skirting and cornices.
// Edits run SetPlanDetailsCommand and SetRoomTypeTrimCommand. grid() is the group's own rows, where the page adds the
// asset rows of the part "details".
class DetailsGroup : public QObject {
    Q_OBJECT
public:
    DetailsGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid, QObject* parent = nullptr);

    // Shows the plan's details.
    void refresh();
    // The rows of the group.
    QGridLayout* grid() const { return grid_; }

private:
    void editDetails();
    void editRoomType();

    plynth::Document& document_;
    ToolController& controller_;
    QGridLayout* grid_ = nullptr;
    QCheckBox* coping_ = nullptr;
    QDoubleSpinBox* copingThickness_ = nullptr;
    QDoubleSpinBox* copingOverhang_ = nullptr;
    QCheckBox* slabEdge_ = nullptr;
    QComboBox* slabEdgeProfile_ = nullptr;
    QDoubleSpinBox* slabEdgeHeight_ = nullptr;
    QDoubleSpinBox* slabEdgeDepth_ = nullptr;
    QComboBox* roomType_ = nullptr;
    QComboBox* roomSkirting_ = nullptr;
    QComboBox* roomCornice_ = nullptr;
    bool refreshing_ = false;
};

// The Variation group of the project page: the seed, the furniture and material switches and Randomize. Every
// edit runs SetVariationCommand. Preview lists what the seed picks without building, from core's
// previewVariation, the same list "plynth variation preview" gives.
class VariationGroup : public QObject {
    Q_OBJECT
public:
    VariationGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid,
                   QObject* parent = nullptr);

    // Shows the project's variation settings.
    void refresh();
    // Lists what the project's seed picks now.
    void preview();
    // True while a preview is being worked out.
    bool previewBusy() const;
    const std::vector<QWidget*>& editors() const { return editors_; }
    // The title of the group, to scroll to.
    QWidget* title() const { return title_; }

private:
    void edit(plynth::VariationSettings settings);
    void showPreview(const plynth::VariationPreview& result, const plynth::Project& project);

    plynth::Document& document_;
    ToolController& controller_;
    BackgroundTask* task_ = nullptr;
    QSpinBox* seed_ = nullptr;
    QCheckBox* furniture_ = nullptr;
    QCheckBox* materials_ = nullptr;
    QPushButton* randomize_ = nullptr;
    QLabel* note_ = nullptr;
    QPushButton* previewButton_ = nullptr;
    QLabel* previewText_ = nullptr;
    QWidget* title_ = nullptr;
    std::optional<plynth::Project> previewed_;
    std::vector<QWidget*> editors_;
    bool refreshing_ = false;
};

}
