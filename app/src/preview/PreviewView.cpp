#include "PreviewView.h"

#include "GraphicsProbe.h"
#include "theme/Icons.h"
#include "theme/Theme.h"
#include "widgets/EmptyState.h"
#include "widgets/ProgressLine.h"
#include "window/BackgroundTask.h"

#include <plynth/core/Build.h>
#include <plynth/core/BuildGeometry.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/native/NativeBuild.h>

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QVariant>
#include <QResizeEvent>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>

namespace plynth::app {

namespace {

constexpr float kBoundsPad = 0.15f;
constexpr qint64 kReadChunk = 4 * 1024 * 1024;

// The folder docs/ of the install or the source tree, found by walking up from the program. Empty if none.
QString helpFolder()
{
    QDir dir(QCoreApplication::applicationDirPath());
    for (int i = 0; i < 8; ++i) {
        if (QFileInfo::exists(dir.filePath(QStringLiteral("docs/USER_GUIDE.md"))))
            return dir.filePath(QStringLiteral("docs"));
        if (!dir.cdUp())
            break;
    }
    return QString();
}

}

// Builds the scene and the floating groups of view and selection buttons and the load progress, or the message
// when the graphics cannot run the scene.
PreviewView::PreviewView(QWidget* parent) : QWidget(parent)
{
    const Theme& t = Theme::instance();
    setToolTip(tr("The building in 3D. Drag to orbit, middle drag to pan, wheel to zoom. Hold the right button to fly: "
                  "move the mouse to look, W A S D to move, Q and E to go down and up, Shift for speed, wheel for fly "
                  "speed. F frames the building"));
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);

    const plynth::GraphicsProbe& graphics = appGraphics();
    if (!graphics.ok) {
        showUnavailable(QString::fromStdString(graphics.problem));
        return;
    }

    scene_ = new ModelView(true, true, this);
    scene_->useBuiltMaterials(true);
    if (scene_->status() == QQuickWidget::Error) {
        const QString problem = scene_->errorText();
        delete scene_;
        scene_ = nullptr;
        showUnavailable(problem);
        return;
    }
    column->addWidget(scene_);
    scene_->clearModel(tr("Build the plan to see it in 3D. (Ctrl+B)"));
    // The load's steps show in the progress line below, not in the scene's own note.
    scene_->setLoadingNote(false);

    const int side = t.previewButton();
    views_ = floatingGroup();
    const auto makeViewButton = [&](std::string_view iconName, const QString& label, const QString& tip) {
        auto* button = new QToolButton(views_);
        button->setCheckable(true);
        button->setFocusPolicy(Qt::TabFocus);
        button->setText(label);
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setFixedHeight(t.controlHeight());
        button->setMinimumWidth(t.controlHeight());
        button->setIcon(icon(iconName));
        button->setIconSize(QSize(t.iconSize(), t.iconSize()));
        button->setToolTip(tip);
        t.setText(button, TextRole::Label);
        Theme::setRole(button, Role::Ghost);
        views_->layout()->addWidget(button);
        return button;
    };
    topButton_ = makeViewButton("plan", tr("Top"), tr("Look straight down at the building"));
    angleButton_ = makeViewButton("view-3d", tr("3D"), tr("Look at the building from the front right, as in the thumbnails"));
    angleButton_->setChecked(true);
    connect(topButton_, &QToolButton::clicked, this, [this]() { setPreset(ModelView::Preset::Top); });
    connect(angleButton_, &QToolButton::clicked, this, [this]() { setPreset(ModelView::Preset::ThreeQuarter); });

    choices_ = floatingGroup();
    choicesHint_ = new QLabel(tr("Select an item, a door, a window or a room on the plan to look at it here"), choices_);
    t.setText(choicesHint_, TextRole::Small);
    Theme::setRole(choicesHint_, Role::Hint);
    choicesHint_->setContentsMargins(t.gapTight(), 0, t.gapTight(), 0);
    choicesHint_->setFixedHeight(side);
    choices_->layout()->addWidget(choicesHint_);
    const auto makeTextButton = [&](const QString& label, const QString& tip, bool checkable) {
        auto* button = new QToolButton(choices_);
        button->setText(label);
        button->setCheckable(checkable);
        button->setFocusPolicy(Qt::TabFocus);
        button->setFixedHeight(side);
        button->setToolTip(tip);
        t.setText(button, TextRole::Label);
        Theme::setRole(button, Role::Ghost);
        button->setEnabled(false);
        choices_->layout()->addWidget(button);
        return button;
    };
    frameButton_ = makeTextButton(tr("Frame selected"),
                                  tr("Move the camera close to the item or opening selected on the plan, as plynth render --frame does. Select one on the plan first"),
                                  false);
    insideButton_ = makeTextButton(tr("Look inside"),
                                   tr("Stand in the room selected on the plan at eye height and look around, as plynth render --inside does. Select a room on the plan first"),
                                   false);
    onlyButton_ = makeTextButton(tr("Show only"),
                                 tr("Hide the rest of the building and show the item selected on the plan with the walls and floors of its floor. Press again to show everything. Select an item on the plan first"),
                                 true);
    for (QToolButton* button : {frameButton_, insideButton_, onlyButton_})
        button->hide();
    // The selection buttons belong to a building on screen; without one the scene's own note says what to do.
    choices_->setVisible(scene_->state() == ModelView::State::Ready);
    connect(scene_, &ModelView::stateChanged, this, [this]() {
        choices_->setVisible(scene_->state() == ModelView::State::Ready);
        placeButtons();
    });
    connect(scene_, &ModelView::showOnlyApplied, this, [this](int matched) {
        if (matched != 0)
            return;
        onlyButton_->setChecked(false);
        emit showOnlyUnavailable();
    });
    connect(frameButton_, &QToolButton::clicked, this, &PreviewView::frameSelectedRequested);
    connect(insideButton_, &QToolButton::clicked, this, &PreviewView::lookInsideRequested);
    connect(onlyButton_, &QToolButton::clicked, this, &PreviewView::showOnlyRequested);

    buildButton_ = new QPushButton(tr("Build"), this);
    Theme::setRole(buildButton_, Role::Primary);
    buildButton_->setToolTip(tr("Build the building so it shows here (Ctrl+B)"));
    connect(buildButton_, &QPushButton::clicked, this, &PreviewView::buildRequested);
    buildButton_->hide();

    loading_ = floatingGroup();
    loading_->layout()->setContentsMargins(t.gap(), t.unit(), t.gap(), t.unit());
    progress_ = new ProgressLine(loading_);
    progress_->setToolTip(tr("The 3D preview loads the last build: first its files, then its parts one by one"));
    loading_->layout()->addWidget(progress_);
    loading_->hide();
    warning_ = floatingGroup();
    warningText_ = new QLabel(warning_);
    warningText_->setWordWrap(true);
    warningText_->setTextFormat(Qt::PlainText);
    t.setText(warningText_, TextRole::Small);
    Theme::setRole(warningText_, Role::Hint);
    warningText_->setToolTip(tr("The building is larger than the memory the 3D view may use. The view keeps the rooms "
                                "inside unloaded until you cut to a floor or go in. The exported files are not changed"));
    warning_->layout()->addWidget(warningText_);
    warning_->hide();
    connect(scene_, &ModelView::nativeWarningChanged, this, &PreviewView::updateWarning);
    connect(scene_, &ModelView::loadProgress, this, [this](int loaded, int total) {
        if (total > 1)
            showLoadStep(tr("Loading part %1 of %2").arg(std::min(loaded + 1, total)).arg(total), 2,
                         loaded * 100 / total);
        else
            showLoadStep(tr("Loading the model"), 2, -1);
    });
    connect(scene_, &ModelView::stateChanged, this, [this]() {
        if (scene_->state() != ModelView::State::Loading && (reader_ == nullptr || !reader_->running()))
            endLoadSteps();
    });
    placeButtons();
}

// A group floating over the scene: the Overlay surface with its shadow and a row for its contents.
QFrame* PreviewView::floatingGroup()
{
    const Theme& t = Theme::instance();
    auto* group = new QFrame(this);
    Theme::setRole(group, Role::Floating);
    auto* row = new QHBoxLayout(group);
    row->setContentsMargins(t.unit(), t.unit(), t.unit(), t.unit());
    row->setSpacing(t.unit());
    t.applyShadow(group, Elevation::Overlay);
    return group;
}

// Shows one step of the load in the progress line: 1 reads the files, 2 loads the parts. The line starts its
// clock when the first step shows.
void PreviewView::showLoadStep(const QString& step, int index, int percent)
{
    if (progress_ == nullptr)
        return;
    if (loading_->isHidden()) {
        progress_->start(tr("3D preview"));
        loading_->show();
        placeButtons();
    }
    progress_->setStep(step, index, 2, percent);
}

// Takes the progress line away once the model is in, failed or was cleared.
void PreviewView::endLoadSteps()
{
    if (loading_ == nullptr || loading_->isHidden())
        return;
    progress_->finish();
    loading_->hide();
}

// Enables each selection button for what the plan selection allows. The isolate button stays on while it is on.
void PreviewView::setSelectionChoices(bool canFrame, bool canLookInside, bool canShowOnly)
{
    if (frameButton_ == nullptr)
        return;
    frameButton_->setEnabled(canFrame);
    insideButton_->setEnabled(canLookInside);
    onlyButton_->setEnabled(canShowOnly || onlyButton_->isChecked());
    // Only the buttons the selection can use show. With none, a short line says what to select on the plan.
    frameButton_->setVisible(frameButton_->isEnabled());
    insideButton_->setVisible(insideButton_->isEnabled());
    onlyButton_->setVisible(onlyButton_->isEnabled());
    choicesHint_->setVisible(!frameButton_->isEnabled() && !insideButton_->isEnabled() && !onlyButton_->isEnabled());
    placeButtons();
}

// Applies the camera and the hidden objects core planned for the selection.
void PreviewView::showSelectionView(const plynth::RenderOptions& options, const plynth::RenderPlan& plan)
{
    if (scene_ == nullptr)
        return;
    selectionOptions_ = options;
    QStringList names;
    for (const std::string& name : plan.showOnly)
        names.append(QString::fromStdString(name));
    scene_->setShowOnly(names);
    if (plan.camera) {
        const plynth::RenderCamera& camera = *plan.camera;
        scene_->setCamera(ModelView::fromBuildWorld(camera.position.x, camera.position.y, camera.position.z),
                          ModelView::fromBuildWorld(camera.target.x, camera.target.y, camera.target.z), camera.fieldOfView);
    } else {
        scene_->clearCamera();
    }
    onlyButton_->setChecked(options.isolate.has_value() && scene_->showOnlyMatched() != 0);
    topButton_->setChecked(false);
    angleButton_->setChecked(false);
}

// Goes back to the whole building from the present named view.
void PreviewView::clearSelectionView()
{
    if (scene_ == nullptr)
        return;
    const bool wasSet = selectionOptions_.has_value();
    selectionOptions_.reset();
    scene_->setShowOnly({});
    scene_->clearCamera();
    onlyButton_->setChecked(false);
    if (wasSet) {
        const bool top = scene_->preset() == ModelView::Preset::Top;
        topButton_->setChecked(top);
        angleButton_->setChecked(!top);
    }
}

// Replaces the scene with the reason the 3D view cannot run and a link to the help page.
void PreviewView::showUnavailable(const QString& problem)
{
    unavailable_ = new EmptyState("view-3d", tr("The 3D view cannot start. %1").arg(problem), this);
    QPushButton* help = unavailable_->setAction(tr("Open help"), Role::Link);
    help->setToolTip(tr("Read the help on a 3D view that stays empty"));
    connect(help, &QPushButton::clicked, this, []() {
        const QString folder = helpFolder();
        if (!folder.isEmpty())
            QDesktopServices::openUrl(QUrl::fromLocalFile(folder + QStringLiteral("/USER_GUIDE.md")));
    });
    layout()->addWidget(unavailable_);
}

// Puts the view buttons in the top right corner, the selection buttons in the top left and the load progress
// at the bottom middle, each a gap in from the edges, above the scene.
void PreviewView::placeButtons()
{
    if (views_ == nullptr)
        return;
    const Theme& t = Theme::instance();
    const int margin = t.gap();
    views_->adjustSize();
    choices_->adjustSize();
    views_->move(width() - margin - views_->width(), margin);
    choices_->move(margin, margin);
    loading_->setFixedWidth(std::max(0, std::min(t.dialogWidth(), width() - 2 * margin)));
    loading_->adjustSize();
    loading_->move((width() - loading_->width()) / 2, height() - margin - loading_->height());
    buildButton_->adjustSize();
    buildButton_->move((width() - buildButton_->width()) / 2, height() / 2 + t.sectionGap() * 3);
    warning_->setFixedWidth(std::max(0, std::min(t.dialogWidth(), width() - 2 * margin)));
    warning_->adjustSize();
    const int below = loading_->isHidden() ? 0 : loading_->height() + margin;
    warning_->move((width() - warning_->width()) / 2, height() - margin - below - warning_->height());
    for (QFrame* group : {choices_, views_, loading_, warning_})
        group->raise();
    buildButton_->raise();
}

// Keeps the buttons in the corner.
void PreviewView::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    placeButtons();
}

// Computes the box of the whole building from the walls, with a margin.
void PreviewView::buildingBounds(const plynth::Plan& plan, QVector3D* low, QVector3D* high, int lastFloor,
                                 bool withRoofs)
{
    const std::vector<double> levels = plynth::floorElevations(plan);
    bool any = false;
    float minX = 0, minZ = 0, maxX = 0, maxZ = 0, top = 0;
    const size_t count = lastFloor < 0 ? plan.floors.size() : std::min(plan.floors.size(), static_cast<size_t>(lastFloor) + 1);
    for (size_t f = 0; f < count; ++f) {
        const plynth::Floor& floor = plan.floors[f];
        const double level = f < levels.size() ? levels[f] : 0.0;
        for (const plynth::Wall& wall : floor.walls) {
            const plynth::Point* a = plynth::findPoint(floor, wall.from);
            const plynth::Point* b = plynth::findPoint(floor, wall.to);
            if (a == nullptr || b == nullptr)
                continue;
            const double reach = wall.thickness / 2 + std::abs(wall.bulge);
            for (const plynth::Point* p : {a, b}) {
                const float x0 = static_cast<float>(p->x - reach);
                const float x1 = static_cast<float>(p->x + reach);
                const float z0 = static_cast<float>(p->y - reach);
                const float z1 = static_cast<float>(p->y + reach);
                minX = any ? std::min(minX, x0) : x0;
                maxX = any ? std::max(maxX, x1) : x1;
                minZ = any ? std::min(minZ, z0) : z0;
                maxZ = any ? std::max(maxZ, z1) : z1;
                any = true;
            }
            top = std::max(top, static_cast<float>(level + wall.height.value_or(floor.ceilingHeight)));
        }
        for (const plynth::Item& item : floor.items) {
            const float reach = static_cast<float>(std::hypot(item.size.width, item.size.depth) / 2);
            const float x0 = static_cast<float>(item.x) - reach;
            const float x1 = static_cast<float>(item.x) + reach;
            const float z0 = static_cast<float>(item.y) - reach;
            const float z1 = static_cast<float>(item.y) + reach;
            minX = any ? std::min(minX, x0) : x0;
            maxX = any ? std::max(maxX, x1) : x1;
            minZ = any ? std::min(minZ, z0) : z0;
            maxZ = any ? std::max(maxZ, z1) : z1;
            any = true;
            top = std::max(top, static_cast<float>(level + item.z + item.size.height));
        }
        if (!withRoofs)
            continue;
        for (const plynth::RoofBuild& roof : plynth::floorRoofs(plan, f, levels).roofs) {
            for (const plynth::RoofFace& face : roof.faces) {
                for (const plynth::Vec3& v : face.outline) {
                    const float x = static_cast<float>(v.x);
                    const float z = static_cast<float>(-v.y);
                    minX = any ? std::min(minX, x) : x;
                    maxX = any ? std::max(maxX, x) : x;
                    minZ = any ? std::min(minZ, z) : z;
                    maxZ = any ? std::max(maxZ, z) : z;
                    any = true;
                    top = std::max(top, static_cast<float>(v.z));
                }
            }
        }
    }
    if (!any) {
        *low = QVector3D(-1, 0, -1);
        *high = QVector3D(1, 1, 1);
        return;
    }
    *low = QVector3D(minX - kBoundsPad, 0.0f, minZ - kBoundsPad);
    *high = QVector3D(maxX + kBoundsPad, top, maxZ + kBoundsPad);
}

// Loads building.glb of the project, or shows the empty state.
void PreviewView::setProject(const std::filesystem::path& folder, const plynth::Plan& plan)
{
    glb_.clear();
    if (!folder.empty()) {
        glb_ = folder / std::string(plynth::kBuildFolderName) / std::string(plynth::kBuildGlbFileName);
    }
    loadFile(plan);
}

// Loads the file again, because a build wrote a new one.
void PreviewView::reload(const plynth::Plan& plan)
{
    loadFile(plan);
}

// Lets go of a read that is for an older build or another project. The read of another project winds down by itself, so
// the window does not wait for it. One of the same files is waited for, because both write the same texture folder.
void PreviewView::dropReader()
{
    BackgroundTask* old = reader_;
    reader_ = nullptr;
    if (old == nullptr)
        return;
    if (!old->running() || readerGlb_ == glb_) {
        delete old;
        return;
    }
    disconnect(old, nullptr, this, nullptr);
    connect(old, &BackgroundTask::finished, old, &QObject::deleteLater);
    old->cancel();
}

// Gives the scene the building and the bounds of the plan, or the empty state
// when the file is missing.
void PreviewView::loadFile(const plynth::Plan& plan)
{
    if (scene_ == nullptr)
        return;
    clearSelectionView();
    dropReader();
    std::error_code ignored;
    if (glb_.empty() || !std::filesystem::exists(glb_, ignored)) {
        scene_->clearModel(tr("Build the plan to see it in 3D. (Ctrl+B)"));
        buildButton_->show();
        placeButtons();
        return;
    }
    buildButton_->hide();
    floorIds_.clear();
    for (const plynth::Floor& floor : plan.floors)
        floorIds_.push_back(floor.id);
    if (scene_->modelFile().isEmpty())
        scene_->clearModel(QString());
    loadNative(plan);
}

// Reads the native building on a worker (the bounds of the plan, the GLB, the instance batches, the view levels and the
// display textures), then gives the finished view scene to the scene on the window's thread. The bounds go through the
// roofs of every floor, which takes long on a tall building.
void PreviewView::loadNative(const plynth::Plan& plan)
{
    scene_->setLoadingText(tr("Reading the 3D preview"));
    showLoadStep(tr("Reading the building"), 1, -1);
    const std::filesystem::path glb = glb_;
    const std::filesystem::path cache = glb.parent_path() / "view_textures";
    const long long graphicsMemory = graphicsMemoryBytes();
    auto view = std::make_shared<plynth::ViewSceneLoad>();
    auto bounds = std::make_shared<Bounds>();
    readerGlb_ = glb;
    reader_ = new BackgroundTask(nullptr, tr("Read the 3D preview"), this);
    connect(reader_, &BackgroundTask::progress, this, [this](const QString& text, int percent) {
        if (scene_ != nullptr)
            scene_->setLoadingText(text);
        showLoadStep(text, 1, percent);
    });
    connect(reader_, &BackgroundTask::finished, this, [this, view, bounds](const QVariant&, bool cancelled) {
        if (cancelled)
            return;
        low_ = bounds->low;
        high_ = bounds->high;
        cutHigh_ = bounds->cutHigh;
        nativeRead(view);
    });
    reader_->start([glb, cache, view, bounds, plan, graphicsMemory](std::stop_token stop,
                                                    const std::function<void(const QString&, int)>& progress) {
        progress(tr("Reading the building"), -1);
        buildingBounds(plan, &bounds->low, &bounds->high);
        for (size_t f = 0; f < plan.floors.size() && !stop.stop_requested(); ++f) {
            QVector3D lo;
            QVector3D hi;
            buildingBounds(plan, &lo, &hi, static_cast<int>(f), false);
            bounds->cutHigh.push_back(hi);
        }
        plynth::ViewSceneOptions options;
        options.textureSize = 1024;
        options.textureCache = cache;
        options.graphicsMemory = graphicsMemory;
        *view = plynth::loadViewScene(glb, options, stop);
        return QVariant(view->status.ok());
    });
}

// Gives the scene the finished view scene.
void PreviewView::nativeRead(const std::shared_ptr<plynth::ViewSceneLoad>& view)
{
    if (scene_ == nullptr)
        return;
    if (!view->status.ok()) {
        scene_->clearModel(tr("The 3D preview could not be read. %1").arg(QString::fromStdString(view->status.message)));
        endLoadSteps();
        return;
    }
    scene_->setLoadingText(tr("Loading 3D preview"));
    scene_->setNativeModel(std::shared_ptr<const plynth::ViewScene>(view, &view->view), QUrl::fromLocalFile(QString::fromStdWString(glb_.wstring())),
                           low_, high_);
    applyFilter();
    if (scene_->state() != ModelView::State::Loading)
        endLoadSteps();
}

// Shows the memory warning of the native view, or hides it.
void PreviewView::updateWarning()
{
    if (warning_ == nullptr || scene_ == nullptr)
        return;
    const QString text = scene_->nativeWarning();
    warningText_->setText(text);
    warning_->setVisible(!text.isEmpty());
    placeButtons();
}

// Passes the roof and cut choices to the scene with the bounds that frame what stays.
void PreviewView::applyFilter()
{
    if (scene_ == nullptr || (scene_->partCount() == 0 && !scene_->nativeActive()))
        return;
    int cut = -1;
    if (!cutFloorId_.isEmpty()) {
        const auto it = std::find(floorIds_.begin(), floorIds_.end(), cutFloorId_.toStdString());
        if (it != floorIds_.end())
            cut = static_cast<int>(it - floorIds_.begin());
    }
    QVector3D high = high_;
    if (cut >= 0 && static_cast<size_t>(cut) < cutHigh_.size())
        high = QVector3D(high_.x(), cutHigh_[static_cast<size_t>(cut)].y(), high_.z());
    QSet<int> hidden;
    for (const QString& id : std::as_const(hiddenFloorIds_)) {
        const auto it = std::find(floorIds_.begin(), floorIds_.end(), id.toStdString());
        if (it != floorIds_.end())
            hidden.insert(static_cast<int>(it - floorIds_.begin()));
    }
    scene_->setPartFilter(showRoofs_, cut, low_, high, hidden);
}

// Remembers the roof, cut and hidden floor choices and applies them.
void PreviewView::setRoofOptions(bool showRoofs, const QString& cutFloorId, const QStringList& hiddenFloorIds)
{
    showRoofs_ = showRoofs;
    cutFloorId_ = cutFloorId;
    hiddenFloorIds_ = hiddenFloorIds;
    applyFilter();
}

// Frames the building.
void PreviewView::fit()
{
    if (scene_ != nullptr)
        scene_->fit();
}

// Hands the project's sun and sky to the scene.
void PreviewView::setLighting(const plynth::Lighting& lighting)
{
    if (scene_ == nullptr)
        return;
    scene_->setLighting(lighting);
}

// Switches the camera angle and the checked button.
void PreviewView::setPreset(ModelView::Preset preset)
{
    if (scene_ == nullptr)
        return;
    selectionOptions_.reset();
    scene_->setShowOnly({});
    onlyButton_->setChecked(false);
    topButton_->setChecked(preset == ModelView::Preset::Top);
    angleButton_->setChecked(preset == ModelView::Preset::ThreeQuarter);
    scene_->setPreset(preset);
    emit presetChanged();
}

// The angle the camera was last set to.
ModelView::Preset PreviewView::preset() const
{
    return scene_ != nullptr ? scene_->preset() : ModelView::Preset::ThreeQuarter;
}

// True when a model is loaded or loading.
bool PreviewView::hasModel() const
{
    return scene_ != nullptr && ((reader_ != nullptr && reader_->running()) || !scene_->modelFile().isEmpty());
}

// True when there is nothing to wait for or the model has been drawn.
bool PreviewView::pictureReady() const
{
    return scene_ == nullptr || ((reader_ == nullptr || !reader_->running()) && scene_->pictureReady());
}

}
