#pragma once

#include "ModelView.h"

#include <plynth/core/Plan.h>
#include <plynth/core/Render.h>
#include <plynth/core/native/BuildEngine.h>
#include <plynth/core/native/ViewScene.h>

#include <QWidget>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class QFrame;
class QLabel;
class QPushButton;
class QToolButton;

namespace plynth::app {

class BackgroundTask;
class EmptyState;
class ProgressLine;

// The 3D page: the built building in a ModelView on the viewport colour, with floating groups of buttons over
// it: the Top and Three quarter views at the top right, the selection views at the top left. While the build's
// files are read and its parts load, a progress line floats at the bottom with the step, the part, the percent
// and the time. When the graphics check failed it shows the reason and a link to the help page instead. View only.
class PreviewView : public QWidget {
    Q_OBJECT
public:
    explicit PreviewView(QWidget* parent = nullptr);

    // Loads project/build/building.fbx when it exists, else shows the empty state. The plan gives the bounds.
    void setProject(const std::filesystem::path& folder, const plynth::Plan& plan);
    // Which engine the build was made with. Native shows build/building.glb with instancing when it is there; Blender,
    // or a native build without that file, shows the FBX as before. Set before setProject.
    void setEngine(plynth::BuildEngine engine) { engine_ = engine; }
    // Loads the file again after a new build, with the bounds of the plan.
    void reload(const plynth::Plan& plan);
    // Frames the building.
    void fit();
    // Hides the roofs when showRoofs is false. A non empty cutFloorId shows that floor and the ones below it
    // only, with no roofs. Kept across builds and project loads, and ignored for a build without parts.
    void setRoofOptions(bool showRoofs, const QString& cutFloorId, const QStringList& hiddenFloorIds = {});
    bool showRoofs() const { return showRoofs_; }
    QString cutFloorId() const { return cutFloorId_; }
    // The parts of the build in fbx's folder as scene parts, floors named by their place in floorIds. Empty
    // when there is no parts.json or none of its files is there.
    static QList<ModelView::Part> readParts(const std::filesystem::path& fbx, const std::vector<std::string>& floorIds);
    // Lights the scene with the project's sun and sky.
    void setLighting(const plynth::Lighting& lighting);
    void setPreset(ModelView::Preset preset);
    ModelView::Preset preset() const;

    // Shows what core planned for a selection: the camera of plan and, for an isolated item, only the objects in
    // plan.showOnly. options are kept so Save 3D picture can repeat the view. A named view button, a new build
    // or clearSelectionView goes back to the whole building.
    void showSelectionView(const plynth::RenderOptions& options, const plynth::RenderPlan& plan);
    void clearSelectionView();
    // The camera options of the selection view in use, empty when the camera is a named view.
    const std::optional<plynth::RenderOptions>& selectionViewOptions() const { return selectionOptions_; }
    // Enables the three selection buttons for what the plan selection allows.
    void setSelectionChoices(bool canFrame, bool canLookInside, bool canShowOnly);

    bool hasModel() const;
    // True when the scene shows nothing or has drawn its loaded model.
    bool pictureReady() const;
    ModelView* scene() const { return scene_; }
    // The path of the FBX of the open project, empty when there is no project folder.
    std::filesystem::path fbxPath() const { return fbx_; }

    // The box of a building in scene metres (X right, Y up, Z toward the front of the plan).
    // lastFloor limits it to the floors up to that index (-1 for all) and withRoofs adds the roofs.
    static void buildingBounds(const plynth::Plan& plan, QVector3D* low, QVector3D* high, int lastFloor = -1,
                               bool withRoofs = true);

signals:
    void presetChanged();
    // The Build button of the empty page was pressed.
    void buildRequested();
    void frameSelectedRequested();
    void lookInsideRequested();
    // on is true to show only the selected item, false to show everything again.
    void showOnlyRequested(bool on);
    // The loaded model has none of the object names core asked to show, so nothing was hidden.
    void showOnlyUnavailable();

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void placeButtons();
    void showUnavailable(const QString& problem);
    QFrame* floatingGroup();
    void showLoadStep(const QString& step, int index, int percent);
    void endLoadSteps();
    void loadFile(const plynth::Plan& plan);
    void loadFbx();
    void loadNative();
    void nativeRead(const std::shared_ptr<plynth::ViewSceneLoad>& view);
    void updateWarning();
    void partsRead(const QList<ModelView::Part>& parts);
    void applyFilter();

    ModelView* scene_ = nullptr;
    EmptyState* unavailable_ = nullptr;
    QFrame* views_ = nullptr;
    QFrame* choices_ = nullptr;
    QLabel* choicesHint_ = nullptr;
    QFrame* loading_ = nullptr;
    QFrame* warning_ = nullptr;
    QLabel* warningText_ = nullptr;
    ProgressLine* progress_ = nullptr;
    QPushButton* buildButton_ = nullptr;
    QToolButton* topButton_ = nullptr;
    QToolButton* angleButton_ = nullptr;
    QToolButton* frameButton_ = nullptr;
    QToolButton* insideButton_ = nullptr;
    QToolButton* onlyButton_ = nullptr;
    std::optional<plynth::RenderOptions> selectionOptions_;
    std::filesystem::path fbx_;
    std::filesystem::path glb_;
    plynth::BuildEngine engine_ = plynth::kDefaultBuildEngine;
    bool showRoofs_ = true;
    QStringList hiddenFloorIds_;
    QString cutFloorId_;
    std::vector<std::string> floorIds_;
    QVector3D low_;
    QVector3D high_;
    std::vector<QVector3D> cutHigh_;
    // Reads the files of the build on a worker before the scene loads them (issue 176).
    BackgroundTask* reader_ = nullptr;
};

}
