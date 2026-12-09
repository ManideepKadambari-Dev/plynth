#pragma once

#include <plynth/core/MaterialDefaults.h>
#include <plynth/core/Plan.h>

#include <QObject>
#include <QString>

#include <functional>
#include <optional>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QWidget;

namespace plynth {
class Document;
}

namespace plynth::app {

class InspectorSection;
class MaterialRow;
class Selection;
class ToolController;

// How a group shows and picks a material of its own through the Properties panel's material picker. show fills a
// row with the material, or with the project default of a surface when there is none. pick opens the picker beside
// a row and calls done with the choice, or with nothing when the default is chosen.
struct MaterialHooks {
    std::function<void(MaterialRow* row, const std::optional<std::string>& own, plynth::Surface fallback)> show;
    std::function<void(QWidget* row, const std::optional<std::string>& current,
                       std::function<void(const std::optional<std::string>&)> done)>
        pick;
};

// The Site page of Properties for a selected site element: a fence or boundary wall with its style, height,
// thickness, line and gates; a gate with its width, place and how it opens; a path, driveway, paving or lawn with its
// thickness; or the ground plane with its margin. Each shows its material and its problems. Rows that do not apply
// are hidden. Every edit runs a site command.
class SiteGroup : public QObject {
    Q_OBJECT
public:
    SiteGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
              MaterialHooks materials, QObject* parent = nullptr);

    // Shows the selected site element.
    void refresh();
    // The controls that are turned off while the project is read only.
    const std::vector<QWidget*>& editors() const { return editors_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // A name in the left column and its editor in the right one, shown and hidden together.
    struct Row {
        QLabel* name = nullptr;
        QWidget* editor = nullptr;
        void setVisible(bool visible) const;
    };
    Row addRow(QGridLayout* grid, const QString& text, QWidget* editor, const QString& tip);
    QDoubleSpinBox* makeSpin(QGridLayout* grid, double min, double max, double step);
    int mergeKey(bool merge);
    void editBoundary(const std::function<void(plynth::SiteBoundary&)>& change, bool merge);
    void editGate(const std::function<void(plynth::Gate&)>& change, bool merge);
    void editSurface(const std::function<void(plynth::SiteSurface&)>& change, bool merge);
    void editGround(const std::function<void(plynth::SiteGround&)>& change);
    void pickMaterial();

    plynth::Document& document_;
    ToolController& controller_;
    Selection& selection_;
    MaterialHooks materials_;
    bool refreshing_ = false;
    int key_ = 0;
    std::vector<QWidget*> editors_;

    InspectorSection* title_ = nullptr;
    QLabel* id_ = nullptr;
    QComboBox* kind_ = nullptr;
    Row kindRow_;
    QComboBox* style_ = nullptr;
    Row styleRow_;
    QDoubleSpinBox* height_ = nullptr;
    Row heightRow_;
    QDoubleSpinBox* thickness_ = nullptr;
    Row thicknessRow_;
    QCheckBox* closed_ = nullptr;
    QLabel* line_ = nullptr;
    Row lineRow_;
    QLabel* gates_ = nullptr;
    Row gatesRow_;
    QLabel* owner_ = nullptr;
    Row ownerRow_;
    QDoubleSpinBox* width_ = nullptr;
    Row widthRow_;
    QDoubleSpinBox* offset_ = nullptr;
    Row offsetRow_;
    QComboBox* opens_ = nullptr;
    Row opensRow_;
    QCheckBox* groundOn_ = nullptr;
    QDoubleSpinBox* margin_ = nullptr;
    Row marginRow_;
    MaterialRow* material_ = nullptr;
    QLabel* problems_ = nullptr;
};

// The Foundation band group of the project page: whether a plinth runs round the outer walls of the ground floor,
// its height, how far it steps out from the wall faces and its material. Every edit runs SetFoundationCommand.
class FoundationGroup : public QObject {
    Q_OBJECT
public:
    FoundationGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid, MaterialHooks materials,
                    QObject* parent = nullptr);

    // Shows the plan's foundation band.
    void refresh();
    const std::vector<QWidget*>& editors() const { return editors_; }
    // The title of the group, to scroll to.
    QWidget* title() const { return title_; }

private:
    void edit(const std::function<void(plynth::Foundation&)>& change);

    plynth::Document& document_;
    ToolController& controller_;
    MaterialHooks materials_;
    bool refreshing_ = false;
    std::vector<QWidget*> editors_;
    QWidget* title_ = nullptr;
    QCheckBox* on_ = nullptr;
    QDoubleSpinBox* height_ = nullptr;
    QDoubleSpinBox* stepOut_ = nullptr;
    MaterialRow* material_ = nullptr;
    QLabel* note_ = nullptr;
};

}
