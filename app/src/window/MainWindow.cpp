#include "MainWindow.h"

#include "TopBar.h"
#include "CrashNotice.h"
#include "bottom/BottomPanel.h"
#include "export/ExportPage.h"
#include "inspector/Inspector.h"
#include "rail/ToolRail.h"
#include "widgets/GalleryPage.h"
#include "widgets/InspectorSection.h"
#include "building/BuildController.h"
#include "building/BuildPanel.h"
#include "building/ExportController.h"
#include "building/OutsideJobWatch.h"
#include "TitleBar.h"
#include "StatusBar.h"
#include "canvas/OverlayBuilder.h"
#include "canvas/PlanCanvas.h"
#include "ReadOnlyBanner.h"
#include "document/DocumentBridge.h"
#include "document/FloorFocus.h"
#include "FloorTabs.h"
#include "detection/DetectionSession.h"
#include "document/Selection.h"
#include "catalog/ImportOptionsDialog.h"
#include "catalog/ImportQueue.h"
#include "catalog/LibraryHost.h"
#include "catalog/FabImportDialog.h"
#include "catalog/LibraryWatcher.h"
#include "catalog/StoreImports.h"
#include "catalog/TurnUpright.h"
#include "panels/ImportQueueView.h"
#include "setup/SetupCheckDialog.h"
#include "update/UpdateBar.h"
#include "update/UpdateController.h"
#include "update/UpdateDialog.h"
#include "dialogs/NewProjectDialog.h"
#include "dialogs/RoomTypesDialog.h"
#include "dialogs/ScaleDialog.h"
#include "dialogs/SettingsDialog.h"
#include "dialogs/ChangeManyDialog.h"
#include "dialogs/Prompts.h"
#include "dialogs/StyleDialog.h"
#include "dialogs/VariationsDialog.h"
#include "home/HomeScreen.h"
#include "home/ProjectThumbnail.h"
#include "materials/MaterialImportQueue.h"
#include "materials/MaterialImportScreen.h"
#include "materials/MaterialRefresher.h"
#include "optimize/LighterCompare.h"
#include "panels/AssetsPanel.h"
#include "panels/ExportPanel.h"
#include "panels/IntegrationsPanel.h"
#include "panels/MaterialsPanel.h"
#include "panels/PropertiesPanel.h"
#include "window/ToolWindow.h"
#include "window/RunningWork.h"
#include "window/WindowWork.h"
#include "window/TaskStrip.h"
#include "window/OpenGuard.h"
#include "document/FileStamp.h"
#include "preview/PerfProbe.h"
#include "preview/GraphicsProbe.h"
#include "preview/OverlayRenderer.h"
#include "preview/PreviewView.h"
#include "tools/ToolController.h"
#include "document/ProjectWatcher.h"
#include "terminal/TerminalDock.h"
#include "wallview/WallView.h"
#include "theme/NumberDrag.h"
#include "theme/Theme.h"
#include "guide/GuideHost.h"
#include "canvas/SitePaint.h"
#include "tools/SiteTool.h"

#include <plynth/core/Build.h>
#include <plynth/core/LicenseReport.h>
#include <plynth/core/DisplayNames.h>
#include <plynth/core/PlanView.h>
#include <plynth/core/BuildGeometry.h>
#include <plynth/core/Items.h>
#include <plynth/core/NewProject.h>
#include <plynth/core/PlanImage.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/catalog/AssetJobs.h>
#include <plynth/core/catalog/MaterialInfo.h>
#include <plynth/core/Resources.h>
#include <plynth/core/Samples.h>
#include <plynth/core/Version.h>
#include <plynth/core/RoomTypes.h>
#include <plynth/core/Rooms.h>
#include <plynth/core/Stairs.h>
#include <plynth/core/commands/DeckCommands.h>
#include <plynth/core/commands/ClipboardCommands.h>
#include <plynth/core/commands/DeleteCommands.h>
#include <plynth/core/PlanClip.h>
#include <plynth/core/commands/DormerCommands.h>
#include <plynth/core/commands/LightingCommands.h>
#include <plynth/core/commands/ExportBudgetCommands.h>
#include <plynth/core/commands/SettingsCommands.h>
#include <plynth/core/QualityTargets.h>
#include <plynth/core/commands/FacadeCommands.h>
#include <plynth/core/SetupCheck.h>
#include <plynth/core/catalog/AssetImport.h>
#include <plynth/core/catalog/AssetMaterials.h>
#include <plynth/core/catalog/FabZip.h>
#include <plynth/core/catalog/Integrations.h>
#include <plynth/core/catalog/SampleItems.h>
#include <plynth/core/commands/FloorCommands.h>
#include <plynth/core/commands/GroundCommands.h>
#include <plynth/core/commands/SiteCommands.h>

#include <QEventLoop>
#include <QSignalBlocker>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QCloseEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QCoreApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEvent>
#include <QDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QIcon>
#include <QImageReader>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QGuiApplication>
#include <QMoveEvent>
#include <QResizeEvent>
#include <QScreen>
#include <QMimeData>
#include <QClipboard>
#include <QPainter>
#include <QPixmap>
#include <QPainterPath>
#include <QPolygonF>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QTimer>
#include <QUrl>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdint>
#include <array>
#include <chrono>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <system_error>
#include <utility>

#ifdef Q_OS_WIN
#include "FramelessWindow_win.h"
#endif

namespace plynth::app {

namespace {

// The inspector tab a settings name stands for; an unknown name is the Selection tab.
Inspector::Tab inspectorTabFromName(const std::string& name)
{
    if (name == "project")
        return Inspector::Tab::Project;
    if (name == "floor")
        return Inspector::Tab::Floor;
    if (name == "terminal")
        return Inspector::Tab::Terminal;
    return Inspector::Tab::Selection;
}

// The settings name of an inspector tab.
std::string inspectorTabName(Inspector::Tab tab)
{
    switch (tab) {
    case Inspector::Tab::Project: return "project";
    case Inspector::Tab::Floor: return "floor";
    case Inspector::Tab::Terminal: return "terminal";
    case Inspector::Tab::Selection: break;
    }
    return "selection";
}

// True when the floor, or the plan for site objects and ground, has an object of this kind with this id. The one
// lookup both the selection check and the selection of a problem's object use, so they never differ.
bool selectionExists(const plynth::Plan& plan, const plynth::Floor& floor, SelectionKind kind, const std::string& id)
{
    bool found = false;
    switch (kind) {
    case SelectionKind::Point:
        found = plynth::findPoint(floor, id) != nullptr;
        break;
    case SelectionKind::Wall:
        for (const plynth::Wall& wall : floor.walls)
            found = found || wall.id == id;
        break;
    case SelectionKind::Room:
        for (const plynth::Room& room : floor.rooms)
            found = found || room.id == id;
        break;
    case SelectionKind::Opening:
        found = plynth::findOpening(floor, id) != nullptr;
        break;
    case SelectionKind::Item:
        found = plynth::findItem(floor, id) != nullptr;
        break;
    case SelectionKind::Stair:
        for (const plynth::Stair& stair : floor.stairs)
            found = found || stair.id == id;
        break;
    case SelectionKind::RoofSection:
        found = id.compare(0, floor.id.size() + 1, floor.id + ":") == 0;
        break;
    case SelectionKind::Light:
        found = plynth::findLight(floor, id) != nullptr;
        break;
    case SelectionKind::Canopy:
        found = plynth::findCanopy(floor, id) != nullptr;
        break;
    case SelectionKind::LightStrip:
        found = plynth::findLightStrip(floor, id) != nullptr;
        break;
    case SelectionKind::Deck:
        found = plynth::findDeck(floor, id) != nullptr;
        break;
    case SelectionKind::Railing:
        found = plynth::findRailing(floor, id) != nullptr;
        break;
    case SelectionKind::Dormer:
        found = plynth::findDormer(floor, id) != nullptr;
        break;
    case SelectionKind::SlatScreen:
        found = plynth::findSlatScreen(floor, id) != nullptr;
        break;
    case SelectionKind::Column:
        found = plynth::findColumn(floor, id) != nullptr;
        break;
    case SelectionKind::Pergola:
        found = plynth::findPergola(floor, id) != nullptr;
        break;
    case SelectionKind::Awning:
        found = plynth::findAwning(floor, id) != nullptr;
        break;
    case SelectionKind::Band:
        found = plynth::findBand(floor, id) != nullptr;
        break;
    case SelectionKind::LightWell:
        found = plynth::findLightWell(floor, id) != nullptr;
        break;
    case SelectionKind::BayWindow:
        found = plynth::findBayWindow(floor, id) != nullptr;
        break;
    case SelectionKind::FloorVoid:
        found = plynth::findFloorVoid(floor, id) != nullptr;
        break;
    case SelectionKind::FixtureSet:
        found = plynth::findFixtureSet(floor, id) != nullptr;
        break;
    case SelectionKind::Shell:
        found = plynth::findShell(floor, id) != nullptr;
        break;
    case SelectionKind::Site: {
        const bool shown = plynth::groundLevelFloor(plan).id == floor.id;
        found = shown && (id == kGroundSelection || plynth::findBoundary(plan, id) != nullptr ||
                          plynth::findGate(plan, id) != nullptr || plynth::findSiteSurface(plan, id) != nullptr);
        break;
    }
    case SelectionKind::Cladding:
        found = plynth::findCladding(floor, id) != nullptr;
        break;
    case SelectionKind::None:
        break;
    }
    return found;
}

// Every kind of object a plan id can name, in the order a later match wins (ids differ by kind, so none repeat).
constexpr SelectionKind kSelectableKinds[] = {
    SelectionKind::Point,     SelectionKind::Wall,      SelectionKind::Room,      SelectionKind::Opening,
    SelectionKind::Item,      SelectionKind::Stair,     SelectionKind::Light,     SelectionKind::Canopy,
    SelectionKind::LightStrip, SelectionKind::Deck,     SelectionKind::Railing,   SelectionKind::Dormer,
    SelectionKind::SlatScreen, SelectionKind::Column,   SelectionKind::Pergola,   SelectionKind::Awning,
    SelectionKind::Band,      SelectionKind::LightWell, SelectionKind::BayWindow, SelectionKind::Site,
    SelectionKind::Cladding,  SelectionKind::FloorVoid, SelectionKind::FixtureSet, SelectionKind::Shell};

// The bottom panel tab a settings name stands for; an unknown name, such as the old "terminal", is the Problems tab.
BottomPanel::Tab bottomTabFromName(const std::string& name)
{
    if (name == "build_log")
        return BottomPanel::Tab::BuildLog;
    return BottomPanel::Tab::Problems;
}

// The settings name of a bottom panel tab.
std::string bottomTabName(BottomPanel::Tab tab)
{
    switch (tab) {
    case BottomPanel::Tab::BuildLog: return "build_log";
    case BottomPanel::Tab::Problems: break;
    }
    return "problems";
}

// The most memory the kept plan images may use. The image on screen is kept even when it is larger.
constexpr qint64 kImageCacheBytes = 512LL * 1024 * 1024;

// How often a project that is read waits again for the answer to an open question.
constexpr int kOpenWaitMs = 100;

// The time between two steps of the speed check.
constexpr int kTourStepMs = 2000;

// The largest plan image in megabytes the app decodes.
constexpr int kImageLimitMb = 512;

// Turns a Qt path into a standard path without losing non English letters.
std::filesystem::path toPath(const QString& text)
{
    return std::filesystem::path(text.toStdWString());
}

// Turns a core sentence into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// A text that changes whenever the image file at this path changes.
QString imageKey(const QString& path)
{
    const QFileInfo info(path);
    return info.absoluteFilePath() + QLatin1Char('|') + QString::number(info.size()) + QLatin1Char('|') +
           QString::number(info.lastModified().toMSecsSinceEpoch());
}

}

// Builds the window, the title bar, the canvas, the menus and the autosave timer.
MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent, Qt::Window | Qt::FramelessWindowHint), self_(plynth::currentProcess())
{
    setWindowIcon(QIcon(QStringLiteral(":/logo.png")));
    // Set once at the start, because plan images are decoded on workers too.
    QImageReader::setAllocationLimit(kImageLimitMb);

    titleBar_ = new TitleBar(this);
    setMenuWidget(titleBar_);

    auto* central = new QWidget(this);
    auto* column = new QVBoxLayout(central);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    focus_ = new FloorFocus(doc_, this);
    canvas_ = new PlanCanvas(central);
    canvas_->setAcceptDrops(true);
    canvas_->viewport()->setAcceptDrops(true);
    statusBar_ = new StatusBar(central);
    banner_ = new ReadOnlyBanner(central);
    banner_->hide();
    selection_ = new Selection(this);
    tools_ = new ToolController(doc_, canvas_, selection_, this, this);
    rail_ = new ToolRail(tools_, central);
    host_ = new LibraryHost(this);
    keepSectionFolds();
    tools_->setLibrary(host_);
    rail_->watchLibrary(host_);
    tools_->setFocus(focus_);
    panel_ = new PropertiesPanel(doc_, *selection_, *tools_, central);
    // The catalog and tool panels get their own windows at the end of the constructor.
    assets_ = new AssetsPanel(*host_);
    materials_ = new MaterialsPanel(*host_);
    auto* work = new QWidget(central);
    auto* row = new QHBoxLayout(work);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    row->addWidget(rail_);
    splitter_ = new QSplitter(Qt::Vertical, work);
    splitter_->setChildrenCollapsible(false);
    splitter_->setHandleWidth(Theme::instance().unit());
    canvas_->setParent(splitter_);
    splitter_->addWidget(canvas_);
    wallView_ = new WallView(doc_, *selection_, *tools_, splitter_);
    wallView_->hide();
    splitter_->addWidget(wallView_);
    splitter_->setStretchFactor(0, 3);
    splitter_->setStretchFactor(1, 2);
    auto* centre = new QWidget(work);
    auto* centreColumn = new QVBoxLayout(centre);
    centreColumn->setContentsMargins(0, 0, 0, 0);
    centreColumn->setSpacing(0);
    topBar_ = new TopBar(centre);
    centreColumn->addWidget(topBar_);
    rail_->setFlyoutBelow(topBar_);
    floorTabs_ = new FloorTabs(*focus_, centre);
    centreStack_ = new QStackedWidget(centre);
    centreStack_->addWidget(splitter_);
    preview_ = new PreviewView(centreStack_);
    connect(preview_, &PreviewView::buildRequested, this, &MainWindow::startBuild);
    connect(preview_, &PreviewView::frameSelectedRequested, this, [this]() { showSelectionIn3d(0); });
    connect(preview_, &PreviewView::showOnlyUnavailable, this, [this]() {
        statusBar_->showMessage(tr("The 3D view could not tell the items of this build apart, so it shows the whole building. Build again to refresh it"));
    });
    connect(preview_, &PreviewView::lookInsideRequested, this, [this]() { showSelectionIn3d(1); });
    connect(preview_, &PreviewView::showOnlyRequested, this, [this](bool on) {
        if (on)
            showSelectionIn3d(2);
        else
            preview_->clearSelectionView();
    });
    centreStack_->addWidget(preview_);
    // The page stack with the floor tabs under it, over the bottom panel: the panel takes its height from the plan,
    // never from the window.
    bottomSplitter_ = new QSplitter(Qt::Vertical, centre);
    bottomSplitter_->setChildrenCollapsible(false);
    bottomSplitter_->setHandleWidth(Theme::instance().unit());
    auto* pageHost = new QWidget(bottomSplitter_);
    auto* pageColumn = new QVBoxLayout(pageHost);
    pageColumn->setContentsMargins(0, 0, 0, 0);
    pageColumn->setSpacing(0);
    centreStack_->setParent(pageHost);
    pageColumn->addWidget(centreStack_, 1);
    floorTabs_->setParent(pageHost);
    pageColumn->addWidget(floorTabs_);
    bottomSplitter_->addWidget(pageHost);
    centreColumn->addWidget(bottomSplitter_, 1);
    buildPanel_ = new BuildPanel();
    exportPanel_ = new ExportPanel();
    exportPage_ = new ExportPage(exportPanel_, centreStack_);
    centreStack_->addWidget(exportPage_);
    integrations_ = new IntegrationsPanel(*host_);
    sideSplitter_ = new QSplitter(Qt::Horizontal, work);
    sideSplitter_->setChildrenCollapsible(false);
    sideSplitter_->setHandleWidth(Theme::instance().unit());
    centre->setParent(sideSplitter_);
    sideSplitter_->addWidget(centre);
    inspector_ = new Inspector(panel_, sideSplitter_);
    sideSplitter_->addWidget(inspector_);
    sideSplitter_->setStretchFactor(0, 1);
    sideSplitter_->setStretchFactor(1, 0);
    row->addWidget(sideSplitter_, 1);
    work_ = work;
    pages_ = new QStackedWidget(central);
    pages_->addWidget(work);
    home_ = new HomeScreen(*host_, pages_);
    pages_->addWidget(home_);
    pages_->setCurrentWidget(work);
    updates_ = new UpdateController(*host_, this);
    updateBar_ = new UpdateBar(*updates_, central);
    connect(updateBar_, &UpdateBar::updateRequested, this, [this]() {
        updates_->update();
        openUpdateDialog();
    });
    column->addWidget(updateBar_);
    column->addWidget(banner_);
    column->addWidget(pages_, 1);
    runningWork_ = windowWork();
    taskStrip_ = new TaskStrip(central);
    openGuard_ = new OpenGuard(this);
    connect(openGuard_, &OpenGuard::held, this, &MainWindow::refuseWhileOpening);
    connect(openGuard_, &OpenGuard::cancelRequested, this, &MainWindow::cancelOpening);
    openStepTimer_ = new QTimer(this);
    openStepTimer_->setSingleShot(true);
    openStepTimer_->setInterval(0);
    connect(openStepTimer_, &QTimer::timeout, this, &MainWindow::runOpenSteps);
    column->addWidget(taskStrip_);
    column->addWidget(statusBar_);
    setCentralWidget(central);
    // One fixed smallest size on the window and on its central widget: a widget with its own minimum is not grown by
    // its layout, so no label, panel or tool row can make the window larger by itself (issue 196).
    limitMinimumSize();
    // The window's place is saved a moment after the last move or resize, so a drag is saved once.
    placeTimer_ = new QTimer(this);
    placeTimer_->setSingleShot(true);
    placeTimer_->setInterval(500);
    connect(placeTimer_, &QTimer::timeout, this, &MainWindow::saveMainPlace);
    setAcceptDrops(true);
    terminal_ = new TerminalDock(work, centreStack_, this);
    terminal_->setWorkingFolder(host_->projectsFolder());
    inspector_->setTerminalPage(terminal_->page());
    connect(terminal_, &TerminalDock::showRequested, this, [this]() { inspector_->openTab(Inspector::Tab::Terminal); });
    connect(terminal_, &TerminalDock::hideRequested, this, [this]() {
        if (inspector_->tab() == Inspector::Tab::Terminal)
            inspector_->setOpen(false);
    });
    bottomPanel_ = new BottomPanel(buildPanel_, bottomSplitter_);
    bottomSplitter_->addWidget(bottomPanel_);
    bottomSplitter_->setStretchFactor(0, 1);
    bottomSplitter_->setStretchFactor(1, 0);
    bottomPanel_->setReturnFocus(canvas_);
    connect(bottomPanel_, &BottomPanel::buildRequested, this, &MainWindow::startBuild);
    lastFolder_ = host_->projectsFolder();

    overlayRenderer_ = new OverlayRenderer(this);
    connect(overlayRenderer_, &OverlayRenderer::ready, this, [this](const QImage& image, const QRectF& rect) {
        if (!overlayPending_.isEmpty())
            overlayCache_.insert(overlayPending_, qMakePair(image, rect));
        overlayPending_.clear();
        canvas_->setBuilding3d(image, rect);
        canvas_->setBuilding3dShown(overlay3dAction_->isChecked());
    });
    connect(overlayRenderer_, &OverlayRenderer::failed, this, [this]() { overlayPending_.clear(); });
    // A floor switch waits a moment before the overlay is drawn, so stepping through floors draws only the last.
    overlayTimer_ = new QTimer(this);
    overlayTimer_->setSingleShot(true);
    overlayTimer_->setInterval(200);
    connect(overlayTimer_, &QTimer::timeout, this, &MainWindow::refreshBuilding3d);
    builder_ = new BuildController(this);
    buildUiTimer_ = new QTimer(this);
    buildUiTimer_->setSingleShot(true);
    buildUiTimer_->setInterval(250);
    connect(buildUiTimer_, &QTimer::timeout, this, &MainWindow::updateBuildUi);
    connect(builder_, &BuildController::progress, this, &MainWindow::showWorkProgress);
    connect(builder_, &BuildController::stepChanged, this, &MainWindow::showBuildStep);
    connect(builder_, &BuildController::finished, this, &MainWindow::buildFinished);
    connect(focus_, &FloorFocus::changed, this, &MainWindow::floorShown);
    connect(floorTabs_, &FloorTabs::addAboveRequested, this, [this]() { addFloor(true, QString()); });
    connect(floorTabs_, &FloorTabs::addBelowRequested, this, [this](const QString& id) { addFloor(false, id); });
    connect(floorTabs_, &FloorTabs::renameRequested, this, &MainWindow::renameFloor);
    connect(floorTabs_, &FloorTabs::removeRequested, this, &MainWindow::removeFloor);
    connect(floorTabs_, &FloorTabs::copyRequested, this, [this](const QString& id) { copyFloor(id); });
    connect(floorTabs_, &FloorTabs::groundFloorRequested, this, &MainWindow::setGroundFloor);
    connect(floorTabs_, &FloorTabs::planImageRequested, this, &MainWindow::setFloorImageDialog);
    connect(floorTabs_, &FloorTabs::hiddenFloorsChanged, this, &MainWindow::applyPreviewRoofOptions);
    connect(tools_, &ToolController::alignImageChanged, this, [this]() { updateAlignAction(); });
    connect(panel_, &PropertiesPanel::planImageRequested, this, &MainWindow::setImageDialog);
    exporter_ = new ExportController(this);
    connect(exporter_, &ExportController::progress, this, &MainWindow::showWorkProgress);
    connect(exporter_, &ExportController::finished, this, &MainWindow::exportFinished);
    connect(topBar_, &TopBar::stepRequested, this, &MainWindow::showPage);
    connect(topBar_, &TopBar::buildRequested, this, &MainWindow::startBuild);
    connect(topBar_, &TopBar::buildAndExportRequested, this, &MainWindow::startBuildAndExport);
    connect(topBar_, &TopBar::cancelRequested, this, &MainWindow::cancelWork);
    connect(topBar_, &TopBar::problemsRequested, this, [this]() { bottomPanel_->open(BottomPanel::Tab::Problems); });
    connect(topBar_, &TopBar::buildLogRequested, this, &MainWindow::showBuildLog);
    connect(buildPanel_, &BuildPanel::problemActivated, this, &MainWindow::showProblem);
    connect(buildPanel_, &BuildPanel::openFolderRequested, this, &MainWindow::openBuildFolder);
    connect(buildPanel_, &BuildPanel::checkRequested, this, &MainWindow::checkBuild);
    connect(exportPanel_, &ExportPanel::linkBusyChanged, this, [this]() {
        updateBuildUi();
        if (exportAfterLink_ && !workRunning()) {
            exportAfterLink_ = false;
            startExport(true, false);
        }
    });
    connect(exportPanel_, &ExportPanel::exportRequested, this, [this]() { startExport(true, false); });
    connect(exportPanel_, &ExportPanel::checkRequested, this, [this]() { startExport(false, false); });
    connect(exportPanel_, &ExportPanel::exportAnywayRequested, this, &MainWindow::exportAnyway);
    connect(exportPanel_, &ExportPanel::buildRequested, this, &MainWindow::startBuild);
    connect(exportPanel_, &ExportPanel::openFolderRequested, this, &MainWindow::openExportFolder);
    connect(exportPanel_, &ExportPanel::budgetEdited, this, [this](const plynth::ExportBudget& budget) {
        const plynth::Status status = doc_.execute(NumberDrag::joinDrag(std::make_unique<plynth::SetExportBudgetCommand>(budget)));
        if (!status.ok()) {
            statusBar_->showMessage(fromCore(status.message));
            updateExportUi();
        }
    });
    connect(exportPanel_, &ExportPanel::exportModeEdited, this, [this](plynth::ExportMode mode) {
        if (mode == doc_.project().settings.exportMode)
            return;
        const plynth::Status status = doc_.execute(std::make_unique<plynth::SetExportModeCommand>(mode));
        if (!status.ok()) {
            statusBar_->showMessage(fromCore(status.message));
            updateExportUi();
        }
    });
    connect(exportPanel_, &ExportPanel::qualityTargetPicked, this, [this](const QString& id) {
        const plynth::Status status = doc_.execute(std::make_unique<plynth::SetQualityTargetCommand>(id.toStdString()));
        if (!status.ok()) {
            statusBar_->showMessage(fromCore(status.message));
            updateExportUi();
        }
    });
    connect(exportPanel_, &ExportPanel::findingActivated, this, &MainWindow::showProblem);
    connect(home_, &HomeScreen::newProjectRequested, this, &MainWindow::newProject);
    connect(home_, &HomeScreen::openProjectRequested, this, &MainWindow::openProjectDialog);
    connect(home_, &HomeScreen::openRecentRequested, this, &MainWindow::openRecent);
    connect(home_, &HomeScreen::openSampleProjectRequested, this, [this](const QString& id) {
        if (!refuseWhileOpening() && confirmDiscardChanges(true))
            openSampleProject(id);
    });
    connect(home_, &HomeScreen::openSampleRequested, this, [this](const QString& file) { startNewProject(file); });
    connect(home_, &HomeScreen::setupRequested, this, &MainWindow::openSetupCheck);
    connect(home_, &HomeScreen::settingsRequested, this, &MainWindow::showSettingsFolders);
    connect(home_, &HomeScreen::helpPageRequested, this, [this](const QString& page) { guide_->openHelp(page); });
    connect(home_, &HomeScreen::backRequested, this, &MainWindow::showWork);
    connect(canvas_, &PlanCanvas::zoomChanged, this, [this](double zoom) {
        if (canvas_->hasSheet())
            statusBar_->setZoom(zoom);
        else
            statusBar_->clearZoom();
    });

    connect(statusBar_, &StatusBar::terminalToggled, this, [this]() { toggleTerminal(); });
    connect(statusBar_, &StatusBar::problemsToggled, this, [this]() { bottomPanel_->toggle(BottomPanel::Tab::Problems); });
    connect(canvas_, &PlanCanvas::cursorMoved, this, [this](const QPointF& scene) { updateCursorText(&scene); });
    connect(canvas_, &PlanCanvas::cursorLeft, this, [this]() { updateCursorText(nullptr); });
    connect(selection_, &Selection::changed, this, &MainWindow::refreshSelection);
    connect(panel_, &PropertiesPanel::deleteRequested, this, &MainWindow::deleteSelection);
    connect(tools_, &ToolController::message, statusBar_, [this](const QString& text) { statusBar_->showMessage(text); });
    connect(tools_, &ToolController::notice, statusBar_, [this](const QString& text) { statusBar_->showMessage(text, false); });
    connect(&tools_->detection(), &DetectionSession::changed, this, &MainWindow::updateToolActions);
    connect(tools_, &ToolController::hintTextChanged, statusBar_, &StatusBar::setHint);
    connect(tools_, &ToolController::gridChanged, this, [this]() { canvas_->setGridStep(tools_->gridStepPixels()); });
    connect(tools_, &ToolController::activeChanged, this, &MainWindow::updateToolActions);
    connect(tools_, &ToolController::availabilityChanged, this, &MainWindow::updateToolActions);
    statusBar_->setHint(tools_->hint());

    buildMenus();
    buildCatalogMenu();
    updateBuildUi();
    connect(host_, &LibraryHost::roomTypesChanged, this, &MainWindow::roomTypesChanged);
    connect(host_, &LibraryHost::libraryChanged, this, &MainWindow::forgetSetupCheck);
    connect(assets_, &AssetsPanel::message, statusBar_, [this](const QString& text) { statusBar_->showMessage(text); });
    if (!host_->shapeNotice().isEmpty())
        statusBar_->showMessage(host_->shapeNotice());

    queue_ = new ImportQueue(*host_, this);
    queueView_ = new ImportQueueView(*queue_, assets_);
    assets_->setQueueView(queueView_);
    libraryWatcher_ = new LibraryWatcher(*host_, *queue_, this);
    materialRefresher_ = new MaterialRefresher(*host_, this);
    libraryWatcher_->setMaterialRefresher(materialRefresher_);
    materialQueue_ = new MaterialImportQueue(*host_, this);
    libraryWatcher_->setMaterialQueue(materialQueue_);
    materials_->setQueueView(new ImportQueueView(*materialQueue_, materials_));
    storeImports_ = new StoreImports(*host_, *queue_, *materialQueue_, this, this);
    storeImports_->setOwnFiles([this](bool material, const QString& origin) {
        if (material)
            showMaterialImport();
        else
            importDialogFor(origin);
    });
    storeImports_->setOwnPaths([this](const QStringList& paths, bool material, const QString& origin) {
        if (!material) {
            importPathsFrom(paths, origin);
            return;
        }
        materialImport_->addSources(paths);
        showMaterialImport();
    });
    integrations_->setActions(storeImports_);
    storeImports_->setDialogParent([this]() { return dialogParent(); });
    connect(queueView_, &ImportQueueView::pickModelRequested, storeImports_, &StoreImports::pickModel);
    // Imports started on a card of the Sources window show their progress, failures and results on that card.
    for (const QString& id : integrations_->importCardIds()) {
        auto* assetRows = new ImportQueueView(*queue_, integrations_, id);
        connect(assetRows, &ImportQueueView::pickModelRequested, storeImports_, &StoreImports::pickModel);
        integrations_->addActivity(id, assetRows);
        integrations_->addActivity(id, new ImportQueueView(*materialQueue_, integrations_, id));
    }
    connect(storeImports_, &StoreImports::notice, statusBar_, [this](const QString& text, const QString& origin) {
        statusBar_->showMessage(text);
        integrations_->showNotice(origin, text);
    });
    connect(host_, &LibraryHost::libraryChanged, integrations_, &IntegrationsPanel::refresh);
    materialImport_ = new MaterialImportScreen(*host_, *materialQueue_);
    connect(host_, &LibraryHost::materialsChanged, materialImport_, &MaterialImportScreen::refreshLists);
    connect(host_, &LibraryHost::libraryChanged, materialImport_, &MaterialImportScreen::refreshLists);
    connect(materialQueue_, &MaterialImportQueue::finished, this, &MainWindow::materialImportFinished);
    connect(materials_, &MaterialsPanel::importRequested, this, &MainWindow::showMaterialImport);
    connect(materials_, &MaterialsPanel::samplesRequested, this, &MainWindow::addSampleMaterials);
    connect(importMaterialsAction_, &QAction::triggered, this, &MainWindow::showMaterialImport);
    connect(addSamplesAction_, &QAction::triggered, this, &MainWindow::addSampleMaterials);
    connect(addSampleItemsAction_, &QAction::triggered, this, &MainWindow::addSampleItems);
    connect(assets_, &AssetsPanel::addMaterialRequested, this, &MainWindow::addMaterialFromAsset);
    connect(materialRefresher_, &MaterialRefresher::busyChanged, this,
            [this]() { materials_->setBusyMaterials(materialRefresher_->busyIds()); });
    connect(materialRefresher_, &MaterialRefresher::finished, this,
            [this](const QString&, bool ok, const QString& message) {
                host_->materialsEdited();
                if (!ok)
                    statusBar_->showMessage(tr("The material render failed. %1").arg(message));
            });
    connect(materialRefresher_, &MaterialRefresher::stoppedForImages, this,
            [this](const QString& id, const QStringList& images) {
                if (parts::confirmAction(dialogParent(), tr("Missing images"), missingImagesQuestion(images),
                                         tr("Import anyway"), tr("Go on with a neutral value for the missing images")))
                    materialRefresher_->enqueueAnyway(id);
            });
    connect(materials_, &MaterialsPanel::retryRequested, materialRefresher_, &MaterialRefresher::enqueue);
    connect(materials_, &MaterialsPanel::rescanRequested, libraryWatcher_, &LibraryWatcher::rescanMaterialsNow);
    connect(materials_, &MaterialsPanel::setupRequested, this, &MainWindow::openSetupCheck);
    connect(materials_, &MaterialsPanel::message, statusBar_, [this](const QString& text) { statusBar_->showMessage(text); });
    connect(rescanMaterialsAction_, &QAction::triggered, libraryWatcher_, &LibraryWatcher::rescanMaterialsNow);
    connect(queue_, &ImportQueue::finished, this, &MainWindow::queueFinished);
    connect(queue_, &ImportQueue::itemsChanged, this, [this]() { assets_->setBusyAssets(queue_->refreshingAssets()); });
    connect(libraryWatcher_, &LibraryWatcher::message, statusBar_,
            [this](const QString& text) { statusBar_->showMessage(text, false); });
    connect(assets_, &AssetsPanel::importRequested, this, &MainWindow::importDialog);
    connect(assets_, &AssetsPanel::rescanRequested, libraryWatcher_, &LibraryWatcher::rescanNow);
    connect(assets_, &AssetsPanel::setupRequested, this, &MainWindow::openSetupCheck);
    connect(assets_, &AssetsPanel::filesDropped, this, [this](const QStringList& paths) {
        if (host_->hasLibrary() && ImportOptionsDialog::ask(tr("the dropped files"), dialogParent()))
            importPaths(paths);
    });
    connect(assets_, &AssetsPanel::retryRequested, this, [this](const QString& id) {
        const std::optional<plynth::AssetRecord> record =
            host_->catalog() ? host_->catalog()->asset(id.toStdString()) : std::nullopt;
        queue_->enqueueRefresh(id, record ? fromCore(record->name) : id);
    });
    auto* turnUpright = new TurnUpright(
        *host_, *queue_, [this]() { return &doc_.project(); },
        [this](std::unique_ptr<plynth::Command> command) { return tools_->run(std::move(command)); }, this);
    connect(assets_, &AssetsPanel::turnUprightRequested, turnUpright, &TurnUpright::turn);
    connect(turnUpright, &TurnUpright::message, statusBar_, [this](const QString& text) { statusBar_->showMessage(text, false); });
    connect(assets_, &AssetsPanel::assetModelChanged, this, &MainWindow::assetModelChanged);
    connect(importAction_, &QAction::triggered, this, &MainWindow::importDialog);
    connect(rescanAction_, &QAction::triggered, libraryWatcher_, &LibraryWatcher::rescanNow);
    const auto syncImportState = [this]() {
        const bool open = host_->hasLibrary();
        assets_->setImportEnabled(open, open ? tr("Import model files into the library (Ctrl+I)")
                                             : tr("Set a library folder first"));
        importAction_->setEnabled(open);
        rescanAction_->setEnabled(open);
        rescanMaterialsAction_->setEnabled(open);
        materials_->setRenderEnabled(open);
        const bool materialsOpen = open && host_->materialCatalog() != nullptr;
        materials_->setImportEnabled(materialsOpen, materialsOpen ? tr("Open the Import materials window")
                                                                  : tr("Set a library folder first"));
        importMaterialsAction_->setEnabled(materialsOpen);
        importFabAction_->setEnabled(open);
        addSamplesAction_->setEnabled(materialsOpen);
        addSampleItemsAction_->setEnabled(materialsOpen);
        openGeneratorsAction_->setEnabled(open);
        reloadGeneratorsAction_->setEnabled(open);
        addSampleGeneratorsAction_->setEnabled(open);
        addShapesAction_->setEnabled(open);
        materialImport_->setLibraryOpen(materialsOpen);
        assets_->setMaterialImportEnabled(materialsOpen);
    };
    connect(host_, &LibraryHost::libraryChanged, this, syncImportState);
    syncImportState();
    connect(host_, &LibraryHost::libraryChanged, this, &MainWindow::refreshOverlay);
    connect(host_, &LibraryHost::libraryChanged, this, [this]() {
        tools_->refreshAvailability();
        updateToolActions();
    });
    connect(canvas_, &PlanCanvas::assetDropped, this, [this](const QString& id, const QPointF& scene, bool free) {
        const std::optional<double> ppm = plynth::viewPixelsPerMetre(doc_.plan());
        if (!ppm.has_value()) {
            statusBar_->showMessage(tr("Set the scale first."));
            return;
        }
        tools_->placeAsset(id, plynth::Vec2{scene.x() / *ppm, scene.y() / *ppm}, free);
    });
    qApp->installEventFilter(this);
    connect(host_, &LibraryHost::assetsChanged, this, &MainWindow::refreshOverlay);
    connect(host_, &LibraryHost::generatorsChanged, this, &MainWindow::refreshOverlay);
    connect(host_, &LibraryHost::libraryChanged, wallView_, &WallView::refresh);
    connect(host_, &LibraryHost::assetsChanged, wallView_, &WallView::refresh);

    connect(titleBar_, &TitleBar::minimizeRequested, this, &QWidget::showMinimized);
    connect(titleBar_, &TitleBar::maximizeToggleRequested, this, &MainWindow::toggleMaximized);
    connect(titleBar_, &TitleBar::closeRequested, this, &QWidget::close);

    bridge_ = std::make_unique<DocumentBridge>(doc_);
    connect(bridge_.get(), &DocumentBridge::changed, this,
            [this](unsigned changes, const QString&) { onDocumentChanged(changes); });

    watcher_ = new ProjectWatcher(this);
    connect(watcher_, &ProjectWatcher::checkRequested, this, &MainWindow::handleCheck);
    outsideJob_ = new OutsideJobWatch(this);
    outsideJob_->setOwnJobCheck([this]() { return builder_->running() || exporter_->running(); });
    connect(watcher_, &ProjectWatcher::jobLockChanged, outsideJob_, &OutsideJobWatch::recheck);
    connect(outsideJob_, &OutsideJobWatch::changed, this, &MainWindow::updateBuildUi);
    connect(outsideJob_, &OutsideJobWatch::ended, this, &MainWindow::outsideJobEnded);
    connect(banner_, &ReadOnlyBanner::unlockRequested, this, &MainWindow::unlockNow);
    connect(host_, &LibraryHost::chooseLibraryRequested, this, &MainWindow::showSettingsFolders);

    autosaveTimer_ = new QTimer(this);
    autosaveTimer_->setInterval(host_->settings().autosaveSeconds * 1000);
    connect(autosaveTimer_, &QTimer::timeout, this, &MainWindow::runAutosave);
    autosaveTimer_->start();

    makeToolWindows();
    makeSidePanelToggle();
    makeBottomPanel();
    rail_->setPinned(host_->settings().railPinned);
    connect(rail_, &ToolRail::pinnedChanged, this, [this](bool pinned) {
        if (screenshotMode_)
            return;
        host_->applyLayout([pinned](plynth::MachineSettings& settings) { settings.railPinned = pinned; });
    });
    connect(rail_, &ToolRail::windowRequested, this, [this](const QString& name) { openToolWindow(name); });
    connect(rail_, &ToolRail::terminalRequested, this, [this]() { toggleTerminal(); });
    connect(rail_, &ToolRail::helpRequested, this, [this]() { guide_->openHelp(); });
    connect(rail_, &ToolRail::settingsRequested, this, [this]() { showSettingsDialog(true); });

    refreshFloorTabs();
    refreshImage();
    refreshOverlay();
    applyLighting();
    updateTitle();
    updateActions();
}

// Removes the app state file so the CLI knows the project is no longer open, and closes the app's other windows
// with their panels while everything they use is still there. The export goes back to its page first, without
// changing the saved choice, so its panel is freed with the page as on every other quit.
MainWindow::~MainWindow()
{
    removeAppState();
    windowClosing_ = true;
    if (exportPage_ != nullptr && exportPage_->inOwnWindow()) {
        restoringExportChoice_ = true;
        exportPage_->setInOwnWindow(false);
        restoringExportChoice_ = false;
    }
    for (ToolWindow* window : std::as_const(toolWindows_))
        delete window;
    toolWindows_.clear();
}

// Puts each catalog and tool panel in a window of its own and lets the main window's shortcuts with Ctrl, Alt or a
// function key work in them too. The rail and the Catalog menu open them.
void MainWindow::makeToolWindows()
{
    struct Kind {
        const char* name;
        QString title;
        QWidget* content;
        bool wide; // a catalog with a grid and details, or a two column form, takes the wide default size
    };
    const Kind kinds[] = {
        {"assets", tr("Assets"), assets_, true},
        {"materials", tr("Materials"), materials_, true},
        {"sources", tr("Sources"), integrations_, false},
        {"material-import", tr("Import materials"), materialImport_, true},
        {"export", tr("Export"), exportPage_->windowContent(), false},
        {"gallery", tr("Gallery"), new GalleryPage(), true},
    };
    const Theme& t = Theme::instance();
    const plynth::MachineSettings& settings = host_->settings();
    int step = 0;
    for (const Kind& kind : kinds) {
        const QString name = QString::fromLatin1(kind.name);
        // Pages of cards, checks and buttons stay in a centred column; catalogs and the import form use the width.
        const QSize size(kind.wide ? t.toolWindowWidth() : t.toolWindowNarrowWidth(), t.toolWindowHeight());
        auto* window = new ToolWindow(name, kind.title, kind.content, size, kind.wide ? 0 : t.toolWindowColumnWidth());
        std::optional<plynth::WindowPlace> start;
        if (const auto saved = settings.windows.find(name.toStdString()); saved != settings.windows.end())
            start = saved->second;
        window->setStartPlace(start, this, step++);
        connect(window, &ToolWindow::placeChanged, this, [this, window]() { saveWindowPlace(window); });
        toolWindows_.append(window);
    }
    connect(materialImport_, &MaterialImportScreen::backRequested, this,
            [this]() { toolWindow(QStringLiteral("material-import"))->close(); });

    QList<QAction*> shared;
    const std::function<void(QMenu*)> gather = [&](QMenu* menu) {
        for (QAction* action : menu->actions()) {
            if (action->menu()) {
                gather(action->menu());
                continue;
            }
            if (action->shortcuts().isEmpty() || action == exitAction_ || action == closeAction_)
                continue;
            bool global = true;
            for (const QKeySequence& key : action->shortcuts()) {
                const QKeyCombination first = key[0];
                const bool functionKey = first.key() >= Qt::Key_F1 && first.key() <= Qt::Key_F35;
                global = global && (functionKey || first.keyboardModifiers().testAnyFlags(Qt::ControlModifier | Qt::AltModifier));
            }
            if (global)
                shared.append(action);
        }
    };
    for (QMenu* menu : {titleBar_->fileMenu(), titleBar_->editMenu(), titleBar_->viewMenu(), titleBar_->buildMenu(),
                        titleBar_->catalogMenu(), titleBar_->helpMenu()})
        gather(menu);
    for (ToolWindow* window : std::as_const(toolWindows_))
        window->addActions(shared);
}

// The window a question or a dialog opens over: the app's own window the user is working in, else the main window.
QWidget* MainWindow::dialogParent() const
{
    const QWidget* active = QApplication::activeWindow();
    for (ToolWindow* window : toolWindows_)
        if (window == active && window->isVisible())
            return window;
    return const_cast<MainWindow*>(this);
}

// The window of this name, or null.
ToolWindow* MainWindow::toolWindow(const QString& name) const
{
    for (ToolWindow* window : toolWindows_)
        if (window->name() == name)
            return window;
    return nullptr;
}

// The names of the app's other windows, in the order they were made.
QStringList MainWindow::toolWindowNames() const
{
    QStringList names;
    for (const ToolWindow* window : toolWindows_)
        names.append(window->name());
    return names;
}

// Opens one of the app's windows, or brings it to the front when it is open. The Export window shows the Export page
// in its own window, so it is opened through View > Export in own window. In screenshot mode it takes the
// size of the picture. False for an unknown name.
bool MainWindow::openToolWindow(const QString& name)
{
    // The Export window holds the Export page's panel only while the export is in its own window; moving it there
    // opens the window through ownWindowChanged.
    if (name == QStringLiteral("export") && !exportPage_->inOwnWindow()) {
        exportPage_->setInOwnWindow(true);
        return true;
    }
    ToolWindow* window = toolWindow(name);
    if (window == nullptr)
        return false;
    window->open();
    // A picture shows the window as a user first sees it: its default size, or the size the check asks for.
    if (screenshotMode_) {
        window->resize(screenshotSize_.isValid() ? screenshotSize_ : window->defaultSize());
        window->move(pos());
    }
    return true;
}

// Remembers the main window's place under "main", except in screenshot mode or while it is hidden or minimized.
void MainWindow::saveMainPlace()
{
    if (screenshotMode_ || !isVisible() || isMinimized())
        return;
    const QRect frame = isMaximized() ? normalGeometry() : geometry();
    plynth::WindowPlace place;
    place.x = frame.x();
    place.y = frame.y();
    place.width = std::max(1, frame.width());
    place.height = std::max(1, frame.height());
    if (const QScreen* on = screen())
        place.screen = on->name().toStdString();
    place.maximized = isMaximized();
    host_->applyLayout([&place](plynth::MachineSettings& settings) {
        if (settings.windows.size() < plynth::kMaxWindowPlaces || settings.windows.count("main"))
            settings.windows["main"] = place;
    });
}

// Uses the saved place when enough of it is on a screen that is there now, never smaller than the window's
// smallest size.
bool MainWindow::restorePlace()
{
    const auto saved = host_->settings().windows.find("main");
    if (saved == host_->settings().windows.end())
        return false;
    const plynth::WindowPlace& place = saved->second;
    const QRect frame(place.x, place.y, std::max(place.width, minimumWidth()), std::max(place.height, minimumHeight()));
    const Theme& t = Theme::instance();
    bool onScreen = false;
    for (const QScreen* screen : QGuiApplication::screens()) {
        const QRect shown = screen->availableGeometry().intersected(frame);
        onScreen = onScreen || (shown.width() >= t.unit() * 16 && shown.height() >= t.titleBarHeight());
    }
    if (!onScreen)
        return false;
    setGeometry(frame);
    if (place.maximized)
        setWindowState(windowState() | Qt::WindowMaximized);
    return true;
}

// Sets the smallest size the theme asks for, but never more than the screen the window is on can show, so the
// window can always be fully on screen.
void MainWindow::limitMinimumSize()
{
    const QScreen* shown = screen() != nullptr ? screen() : QGuiApplication::primaryScreen();
    QSize smallest(Theme::instance().windowMinWidth(), Theme::instance().windowMinHeight());
    if (shown != nullptr) {
        const QSize room = shown->availableSize();
        smallest = QSize((std::min)(smallest.width(), room.width()), (std::min)(smallest.height(), room.height()));
    }
    if (smallest == minimumSize() && centralWidget() != nullptr && smallest == centralWidget()->minimumSize())
        return;
    if (centralWidget() != nullptr)
        centralWidget()->setMinimumSize(smallest);
    setMinimumSize(smallest);
}

// Saves the place a moment after the window moved.
void MainWindow::moveEvent(QMoveEvent* event)
{
    QMainWindow::moveEvent(event);
    limitMinimumSize();
    if (placeTimer_ != nullptr)
        placeTimer_->start();
}

// Saves the place a moment after the window was resized.
void MainWindow::resizeEvent(QResizeEvent* event)
{
    QMainWindow::resizeEvent(event);
    if (placeTimer_ != nullptr)
        placeTimer_->start();
}

// Remembers where a window was left, except in screenshot mode.
void MainWindow::saveWindowPlace(const ToolWindow* window)
{
    if (screenshotMode_)
        return;
    const std::string name = window->name().toStdString();
    const plynth::WindowPlace place = window->place();
    host_->applyLayout([&name, &place](plynth::MachineSettings& settings) {
        if (settings.windows.size() < plynth::kMaxWindowPlaces || settings.windows.count(name))
            settings.windows[name] = place;
    });
}

// Builds View > Inspector and the inspector's grip, and opens the inspector as the settings left it.
void MainWindow::makeSidePanelToggle()
{
    panelAction_ = addMenuAction(titleBar_->viewMenu(), tr("&Inspector"),
                                 tr("Open or close the inspector with the selection, the project and the floor (Ctrl+Shift+P)"),
                                 {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P)});
    panelAction_->setCheckable(true);
    connect(panelAction_, &QAction::triggered, this, [this](bool open) { showSidePanel(open, true); });
    connect(inspector_, &Inspector::openChanged, this, [this](bool open) {
        if (panelAction_->isChecked() != open)
            showSidePanel(open, true);
    });
    inspector_->setTab(inspectorTabFromName(host_->settings().sidePanelTab));
    inspector_->setOpenWidth(host_->settings().sidePanelWidth);
    connect(inspector_, &Inspector::tabChanged, this, [this]() {
        inspector_->setFitting(true);
        applySidePanelWidth();
        inspector_->setFitting(false);
        saveSidePanel();
    });
    panelWidthTimer_ = new QTimer(this);
    panelWidthTimer_->setSingleShot(true);
    panelWidthTimer_->setInterval(400);
    connect(panelWidthTimer_, &QTimer::timeout, this, &MainWindow::saveSidePanel);
    connect(inspector_, &Inspector::widthChanged, this, [this]() { panelWidthTimer_->start(); });
    connect(sideSplitter_, &QSplitter::splitterMoved, this, [this]() {
        if (!inspector_->isOpen())
            return;
        inspector_->markWidthChosen();
        panelWidthTimer_->start();
    });
    // The status bar's Terminal toggle shows whether the inspector is open on its Terminal tab.
    const auto syncTerminalToggle = [this]() {
        statusBar_->setTerminalOpen(inspector_->isOpen() && inspector_->tab() == Inspector::Tab::Terminal);
    };
    connect(inspector_, &Inspector::openChanged, this, syncTerminalToggle);
    connect(inspector_, &Inspector::tabChanged, this, syncTerminalToggle);
    syncTerminalToggle();
    for (ToolWindow* window : std::as_const(toolWindows_))
        window->addAction(panelAction_);
    showSidePanel(host_->settings().sidePanelOpen, false);
}

// Opens or closes the inspector; the plan takes the space. With remember, the settings keep the new state.
void MainWindow::showSidePanel(bool open, bool remember)
{
    inspector_->setOpen(open);
    panelAction_->setChecked(open);
    if (open)
        QTimer::singleShot(0, this, &MainWindow::applySidePanelWidth);
    if (remember)
        saveSidePanel();
}

// True while the inspector is open.
bool MainWindow::sidePanelOpen() const
{
    return inspector_->isOpen();
}

// Shows the terminal on the right side, or folds the inspector when the terminal is what it shows.
void MainWindow::toggleTerminal()
{
    if (inspector_->isOpen() && inspector_->tab() == Inspector::Tab::Terminal) {
        inspector_->setOpen(false);
        canvas_->setFocus();
        return;
    }
    terminal_->open();
}

// Gives the inspector the width it opens at, within its limits.
void MainWindow::applySidePanelWidth()
{
    const int total = sideSplitter_->width();
    if (!inspector_->isOpen() || total <= 0)
        return;
    const int width = std::clamp(inspector_->openWidth(), inspector_->minimumOpenWidth(), inspector_->maximumOpenWidth());
    sideSplitter_->setSizes({std::max(0, total - width - sideSplitter_->handleWidth()), width});
}

// Writes whether the inspector is open, its width and its tab, except in screenshot mode.
void MainWindow::saveSidePanel()
{
    if (screenshotMode_)
        return;
    const bool open = sidePanelOpen();
    const int width = inspector_->chosenWidth();
    const std::string tab = inspectorTabName(inspector_->tab());
    host_->applyLayout([open, width, tab](plynth::MachineSettings& settings) {
        settings.sidePanelOpen = open;
        settings.sidePanelWidth = width;
        settings.sidePanelTab = tab;
    });
}

// Opens the bottom panel as the settings left it and keeps its state in the settings when the user changes it.
void MainWindow::makeBottomPanel()
{
    const plynth::MachineSettings& settings = host_->settings();
    const auto applyHeight = [this]() {
        QTimer::singleShot(0, this, [this]() {
            const Theme& t = Theme::instance();
            const int saved = host_->settings().bottomPanelHeight;
            const int height = std::max(t.bottomPanelMinHeight(), saved > 0 ? saved : t.bottomPanelHeight());
            const int total = bottomSplitter_->height();
            if (bottomPanel_->isOpen() && total > 0)
                bottomSplitter_->setSizes({std::max(0, total - height - bottomSplitter_->handleWidth()), height});
        });
    };
    if (settings.bottomPanelOpen) {
        bottomPanel_->open(bottomTabFromName(settings.bottomPanelTab));
        applyHeight();
    }
    bottomPanelTimer_ = new QTimer(this);
    bottomPanelTimer_->setSingleShot(true);
    bottomPanelTimer_->setInterval(400);
    connect(bottomPanelTimer_, &QTimer::timeout, this, &MainWindow::saveBottomPanel);
    connect(bottomPanel_, &BottomPanel::openChanged, this, [this, applyHeight](bool open) {
        if (open)
            applyHeight();
        saveBottomPanel();
    });
    connect(bottomPanel_, &BottomPanel::tabChanged, this, &MainWindow::saveBottomPanel);
    // The status bar's toggles show which tab of the panel is open.
    const auto syncToggles = [this]() {
        const bool open = bottomPanel_->isOpen();
        statusBar_->setProblemsOpen(open && bottomPanel_->tab() == BottomPanel::Tab::Problems);
    };
    connect(bottomPanel_, &BottomPanel::openChanged, this, syncToggles);
    connect(bottomPanel_, &BottomPanel::tabChanged, this, syncToggles);
    syncToggles();
    connect(bottomSplitter_, &QSplitter::splitterMoved, this, [this]() {
        if (bottomPanel_->isOpen())
            bottomPanelTimer_->start();
    });
}

// Writes the bottom panel's state, except in screenshot mode.
void MainWindow::saveBottomPanel()
{
    if (screenshotMode_)
        return;
    const bool open = bottomPanel_->isOpen();
    const int height = open ? bottomPanel_->height() : host_->settings().bottomPanelHeight;
    const std::string tab = bottomTabName(bottomPanel_->tab());
    host_->applyLayout([open, height, tab](plynth::MachineSettings& settings) {
        settings.bottomPanelOpen = open;
        settings.bottomPanelHeight = height;
        settings.bottomPanelTab = tab;
    });
}

// For checks only: the picture is of this window instead of the main window.
void MainWindow::setPictureWindow(const QString& name)
{
    pictureWindow_ = name;
    // The Sources window starts its check when it is shown, so the picture waits for the check to end.
    if (name == QStringLiteral("sources"))
        integrationsAsked_ = true;
}

// For checks only: the size the app's other windows take when they open. Unset, they keep their default size.
void MainWindow::setScreenshotSize(const QSize& size)
{
    screenshotSize_ = size;
}

// Gives the inspector sections the folds saved in the settings and saves each fold the user changes, except in
// screenshot runs. Only as many sections as the settings file holds are written.
void MainWindow::keepSectionFolds()
{
    QHash<QString, bool> folds;
    for (const auto& [title, folded] : host_->settings().sectionFolds)
        folds.insert(QString::fromStdString(title), folded);
    QPointer<MainWindow> self(this);
    InspectorSection::setKeptFolds(folds, [self](const QHash<QString, bool>& kept) {
        if (self.isNull() || self->screenshotMode_)
            return;
        std::map<std::string, bool> saved;
        for (auto it = kept.cbegin(); it != kept.cend() && saved.size() < plynth::kMaxSectionFolds; ++it) {
            const std::string title = it.key().toStdString();
            if (!title.empty() && title.size() <= plynth::kMaxSectionTitleLength)
                saved[title] = it.value();
        }
        self->host_->applyLayout([&saved](plynth::MachineSettings& settings) { settings.sectionFolds = saved; });
    });
}

// The name shown in the title bar.
QString MainWindow::projectName() const
{
    return fromCore(doc_.project().settings.name);
}

// Screenshot mode never writes into a project folder, so the timer stops.
void MainWindow::setScreenshotMode(bool on)
{
    screenshotMode_ = on;
    if (guide_)
        guide_->setScreenshotMode(on);
    for (ToolWindow* window : std::as_const(toolWindows_))
        window->setReportsPlace(!on);
    if (on) {
        autosaveTimer_->stop();
        watcher_->setActive(false);
        libraryWatcher_->setActive(false);
    }
}

// Builds the File, Edit and View menu actions with their tooltips.
void MainWindow::buildMenus()
{
    QMenu* file = titleBar_->fileMenu();
    newAction_ = addMenuAction(file, tr("&New project..."), tr("Name a new project, choose where it goes and create it (Ctrl+N)"),
                               {QKeySequence(Qt::CTRL | Qt::Key_N)});
    connect(newAction_, &QAction::triggered, this, &MainWindow::newProject);
    homeAction_ = addMenuAction(file, tr("&Home"), tr("Show the home screen with the recent projects"),
                                {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_H)});
    connect(homeAction_, &QAction::triggered, this, &MainWindow::showHome);
    openAction_ = addMenuAction(file, tr("&Open project..."), tr("Open a project folder (Ctrl+O)"),
                                {QKeySequence(Qt::CTRL | Qt::Key_O)});
    connect(openAction_, &QAction::triggered, this, &MainWindow::openProjectDialog);
    closeAction_ = addMenuAction(file, tr("&Close project"), tr("Close the project and go to the home screen (Ctrl+W)"),
                                 {QKeySequence(Qt::CTRL | Qt::Key_W)});
    connect(closeAction_, &QAction::triggered, this, &MainWindow::closeProject);
    // Not in a menu: the floor tab's menu sets the plan image. The shortcut stays for the shown floor.
    setImageAction_ = new QAction(tr("Set plan image..."), this);
    setImageAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    setImageAction_->setToolTip(tr("Set the plan image of the shown floor (Ctrl+Shift+O)"));
    addAction(setImageAction_);
    connect(setImageAction_, &QAction::triggered, this, &MainWindow::setImageDialog);
    file->addSeparator();
    saveAction_ = addMenuAction(file, tr("&Save"), tr("Save the project (Ctrl+S)"),
                                {QKeySequence(Qt::CTRL | Qt::Key_S)});
    connect(saveAction_, &QAction::triggered, this, [this]() { saveDocument(); });
    saveAsAction_ = addMenuAction(file, tr("Save &as..."), tr("Save the project in another folder (Ctrl+Shift+S)"),
                                  {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S)});
    connect(saveAsAction_, &QAction::triggered, this, [this]() { saveDocumentAs(); });
    file->addSeparator();
    packAction_ = addMenuAction(file, tr("&Pack project..."),
                                        tr("Copy the library items the project uses into its pack folder, to move it to another machine"),
                                        {});
    connect(packAction_, &QAction::triggered, this, &MainWindow::packProjectDialog);
    unpackAction_ = addMenuAction(file, tr("&Unpack into library..."),
                                          tr("Copy the items of the project's pack into this machine's library"),
                                          {});
    connect(unpackAction_, &QAction::triggered, this, &MainWindow::unpackProjectDialog);
    QAction* cleanCacheAction = addMenuAction(file, tr("Clean library &cache..."),
                                              tr("Remove the cached exports of library items that are gone or changed"), {});
    connect(cleanCacheAction, &QAction::triggered, this, &MainWindow::cleanLibraryCacheDialog);
    file->addSeparator();
    QAction* settingsAction = addMenuAction(file, tr("Se&ttings..."),
                                            tr("Open the settings, such as setting up your coding assistant"), {});
    connect(settingsAction, &QAction::triggered, this, [this]() { showSettingsDialog(true); });
    file->addSeparator();
    exitAction_ = addMenuAction(file, tr("E&xit"), tr("Exit Plynth (Alt+F4)"),
                                        {QKeySequence(Qt::ALT | Qt::Key_F4)});
    connect(exitAction_, &QAction::triggered, this, &QWidget::close);

    QMenu* edit = titleBar_->editMenu();
    undoAction_ = addMenuAction(edit, tr("&Undo"), tr("Undo the last change (Ctrl+Z)"),
                                {QKeySequence(Qt::CTRL | Qt::Key_Z)});
    connect(undoAction_, &QAction::triggered, this, [this]() { doc_.undo(); });
    redoAction_ = addMenuAction(edit, tr("&Redo"), tr("Redo the change that was undone (Ctrl+Y)"),
                                {QKeySequence(Qt::CTRL | Qt::Key_Y), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z)});
    connect(redoAction_, &QAction::triggered, this, [this]() {
        const plynth::Status status = doc_.redo();
        if (!status.ok())
            showError(tr("Cannot redo"), fromCore(status.message));
    });

    edit->addSeparator();
    const std::array<ToolId, kToolCount>& toolIds = kToolMenuOrder;
    const std::array<Qt::Key, kToolCount> toolKeys{Qt::Key_V, Qt::Key_S, Qt::Key_W, Qt::Key_O,
                                                   Qt::Key_R, Qt::Key_T, Qt::Key_L, Qt::Key_K, Qt::Key_C, Qt::Key_B,
                                                   Qt::Key_H, Qt::Key_J, Qt::Key_M, Qt::Key_Y, Qt::Key_P, Qt::Key_D, Qt::Key_U, Qt::Key_A,
                                                   Qt::Key_N, Qt::Key_I, Qt::Key_X, Qt::Key_Q, Qt::Key_Z};
    for (size_t i = 0; i < toolIds.size(); ++i) {
        const ToolId id = toolIds[i];
        QAction* action = addMenuAction(edit, tr("%1 tool").arg(ToolRail::toolName(id)),
                                        tr("%1 tool (%2)").arg(ToolRail::toolName(id), ToolRail::toolKey(id)),
                                        {QKeySequence(toolKeys[i])});
        action->setCheckable(true);
        connect(action, &QAction::triggered, this, [this, id]() {
            tools_->setActive(id);
            updateToolActions();
        });
        toolActions_[static_cast<size_t>(id)] = action;
    }
    turnLeftAction_ = addMenuAction(edit, tr("Turn item left"),
                                    tr("Turn the selected item 90 degrees counterclockwise ([)"),
                                    {QKeySequence(Qt::Key_BracketLeft)});
    connect(turnLeftAction_, &QAction::triggered, this, [this]() { tools_->turnSelectedItem(-plynth::kItemQuarterTurn); });
    turnRightAction_ = addMenuAction(edit, tr("Turn item right"),
                                     tr("Turn the selected item 90 degrees clockwise (])"),
                                     {QKeySequence(Qt::Key_BracketRight)});
    connect(turnRightAction_, &QAction::triggered, this, [this]() { tools_->turnSelectedItem(plynth::kItemQuarterTurn); });
    mountAction_ = addMenuAction(edit, tr("Mount item on wall"), tr("Hang the selected item flat on the nearest wall"),
                                 {});
    connect(mountAction_, &QAction::triggered, this, [this]() { panel_->mountItem(); });
    takeOffAction_ = addMenuAction(edit, tr("Take item off wall"), tr("Take the selected item off its wall"),
                                   {});
    connect(takeOffAction_, &QAction::triggered, this, [this]() { panel_->takeOffItem(); });
    mountCeilingAction_ = addMenuAction(edit, tr("Mount item on ceiling"),
                                        tr("Hang the selected item from the ceiling of its room"), {});
    connect(mountCeilingAction_, &QAction::triggered, this, [this]() { panel_->mountItemOnCeiling(); });
    takeOffCeilingAction_ = addMenuAction(edit, tr("Take item off ceiling"), tr("Take the selected item off the ceiling"), {});
    connect(takeOffCeilingAction_, &QAction::triggered, this, [this]() { panel_->takeOffCeiling(); });
    swapAction_ = addMenuAction(edit, tr("Swap item asset..."), tr("Pick another asset for the selected item"),
                                {});
    connect(swapAction_, &QAction::triggered, this, [this]() { panel_->swapItemAsset(); });
    updateSizeAction_ = addMenuAction(edit, tr("Update item size"), tr("Use the size the library has now for the selected item"),
                                      {});
    connect(updateSizeAction_, &QAction::triggered, this, [this]() { panel_->updateItemSize(); });
    acceptDetectionAction_ = addMenuAction(edit, tr("Accept detection"),
                                           tr("Add the detected walls, openings and rooms to the plan (Enter)"),
                                           {QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)});
    connect(acceptDetectionAction_, &QAction::triggered, this, [this]() { tools_->detection().accept(); });
    updateToolActions();
    edit->addSeparator();
    deleteAction_ = addMenuAction(edit, tr("&Delete"),
                                  tr("Delete the selected item and what depends on it (Delete)"),
                                  {QKeySequence(Qt::Key_Delete), QKeySequence(Qt::Key_Backspace)});
    connect(deleteAction_, &QAction::triggered, this, &MainWindow::deleteSelection);
    edit->addSeparator();
    // The four clipboard shortcuts work only while the plan area has the keyboard, so a text field or the terminal keeps
    // its own Ctrl+C, Ctrl+V and Ctrl+A.
    copyAction_ = addMenuAction(edit, tr("&Copy"), tr("Copy the selected plan objects (Ctrl+C)"),
                                {QKeySequence(Qt::CTRL | Qt::Key_C)});
    connect(copyAction_, &QAction::triggered, this, &MainWindow::copySelection);
    pasteAction_ = addMenuAction(edit, tr("&Paste"), tr("Paste the copied plan objects onto the shown floor (Ctrl+V)"),
                                 {QKeySequence(Qt::CTRL | Qt::Key_V)});
    connect(pasteAction_, &QAction::triggered, this, &MainWindow::pasteClipboard);
    duplicateAction_ = addMenuAction(edit, tr("D&uplicate"), tr("Copy and paste the selected plan objects in one step (Ctrl+D)"),
                                     {QKeySequence(Qt::CTRL | Qt::Key_D)});
    connect(duplicateAction_, &QAction::triggered, this, &MainWindow::duplicateSelection);
    selectAllAction_ = addMenuAction(edit, tr("Select &all"), tr("Select every object on the shown floor (Ctrl+A)"),
                                     {QKeySequence(Qt::CTRL | Qt::Key_A)});
    connect(selectAllAction_, &QAction::triggered, this, &MainWindow::selectAllOnFloor);
    for (QAction* action : {copyAction_, pasteAction_, duplicateAction_, selectAllAction_}) {
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        splitter_->addAction(action);
    }
    connect(QApplication::clipboard(), &QClipboard::dataChanged, this, &MainWindow::updateClipboardActions);
    updateDeleteAction();
    edit->addSeparator();
    styleAction_ = addMenuAction(edit, tr("St&yle..."),
                                 tr("Change the look of the whole house with one choice: the default materials, trim, roof, "
                                    "railings and window frames. Save the current look as a style of your own"),
                                 {});
    connect(styleAction_, &QAction::triggered, this, [this]() { showStyleDialog(true); });
    changeManyAction_ = addMenuAction(edit, tr("Change &many..."),
                                      tr("Pick walls, openings, furniture or rooms by floor, room, side of the house, type or "
                                         "asset and change them all at once, as one undo step"),
                                      {});
    connect(changeManyAction_, &QAction::triggered, this, [this]() { showChangeManyDialog(true); });

    QList<QKeySequence> zoomOutKeys{QKeySequence(Qt::CTRL | Qt::Key_Minus)};
    for (const QKeySequence& key : QKeySequence::keyBindings(QKeySequence::ZoomOut))
        if (!zoomOutKeys.contains(key))
            zoomOutKeys.append(key);
    addViewAction(tr("Zoom &in"), tr("Zoom in (Ctrl+=)"), {QKeySequence(Qt::CTRL | Qt::Key_Equal), QKeySequence(Qt::CTRL | Qt::Key_Plus)},
                  &PlanCanvas::zoomIn);
    addViewAction(tr("Zoom &out"), tr("Zoom out (Ctrl+-)"), zoomOutKeys, &PlanCanvas::zoomOut);
    fitAction_ = addViewAction(tr("&Fit to window"), tr("Fit the whole plan, or the building in 3D, in the window (Ctrl+0)"),
                               {QKeySequence(Qt::CTRL | Qt::Key_0)},
                               &PlanCanvas::fitToWindow);
    disconnect(fitAction_, &QAction::triggered, canvas_, nullptr);
    connect(fitAction_, &QAction::triggered, this, [this]() {
        if (centreStack_->currentWidget() == preview_)
            preview_->fit();
        else
            canvas_->fitToWindow();
    });
    addViewAction(tr("&Actual size (100%)"), tr("Show the plan at 100 percent (Ctrl+1)"),
                  {QKeySequence(Qt::CTRL | Qt::Key_1)},
                  &PlanCanvas::actualSize);
    updateViewActions();
    titleBar_->viewMenu()->addSeparator();
    QAction* planAction = addMenuAction(titleBar_->viewMenu(), tr("&Plan"), tr("Show the plan (1)"), {QKeySequence(Qt::Key_1)});
    connect(planAction, &QAction::triggered, this, [this]() { showPage(Step::Plan); });
    view3dAction_ = addMenuAction(titleBar_->viewMenu(), tr("&3D view"),
                                  tr("Show the building in 3D instead of the plan (2)"),
                                  {QKeySequence(Qt::Key_2)});
    view3dAction_->setCheckable(true);
    connect(view3dAction_, &QAction::triggered, this, [this](bool on) { showCentreView(on); });
    QAction* exportPageAction = addMenuAction(titleBar_->viewMenu(), tr("E&xport page"),
                                              tr("Show the Export page, or the Export window when the export is in its own window (3 or Ctrl+Shift+X)"),
                                              {QKeySequence(Qt::Key_3), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_X)});
    connect(exportPageAction, &QAction::triggered, this, &MainWindow::showExportTab);
    ownExportWindowAction_ = addMenuAction(titleBar_->viewMenu(), tr("Export in own &window"),
                                           tr("Show the export in a window of its own instead of on the Export page"), {});
    ownExportWindowAction_->setCheckable(true);
    connect(ownExportWindowAction_, &QAction::triggered, this, [this](bool own) { exportPage_->setInOwnWindow(own); });
    connect(exportPage_, &ExportPage::ownWindowChanged, this, &MainWindow::exportWindowChosen);
    if (host_->settings().exportInOwnWindow) {
        restoringExportChoice_ = true;
        exportPage_->setInOwnWindow(true);
        restoringExportChoice_ = false;
    }
    overlay3dAction_ = addMenuAction(titleBar_->viewMenu(), tr("3D &overlay on plan"),
                                     tr("Show the top view of the built building over the plan (Alt+3)"),
                                     {QKeySequence(Qt::ALT | Qt::Key_3)});
    overlay3dAction_->setCheckable(true);
    connect(overlay3dAction_, &QAction::toggled, this, [this](bool on) {
        canvas_->setBuilding3dShown(on);
        if (on)
            refreshBuilding3d();
    });
    problemsOnPlanAction_ = addMenuAction(titleBar_->viewMenu(), tr("Build &problems on plan"),
                                          tr("Show the problems of the last build as amber triangles on the plan"),
                                          {});
    problemsOnPlanAction_->setCheckable(true);
    problemsOnPlanAction_->setChecked(true);
    connect(problemsOnPlanAction_, &QAction::toggled, canvas_, &PlanCanvas::setProblemsShown);
    roofSectionsAction_ = addMenuAction(titleBar_->viewMenu(), tr("&Roof sections"),
                                        tr("Show the roof sections of the shown floor on the plan, with their type. Click one to edit it (Alt+R)"),
                                        {QKeySequence(Qt::ALT | Qt::Key_R)});
    roofSectionsAction_->setCheckable(true);
    connect(roofSectionsAction_, &QAction::toggled, canvas_, &PlanCanvas::setRoofSectionsShown);
    connect(canvas_, &PlanCanvas::roofSectionClicked, this,
            [this](const QString& id) { selection_->set(SelectionKind::RoofSection, id); });
    showRoofs3dAction_ = addMenuAction(titleBar_->viewMenu(), tr("Show roofs in &3D"),
                                       tr("Show the roofs in the 3D view. Turn off to see the rooms under them"),
                                       {});
    showRoofs3dAction_->setCheckable(true);
    showRoofs3dAction_->setChecked(true);
    connect(showRoofs3dAction_, &QAction::toggled, this, [this]() { applyPreviewRoofOptions(); });
    cutAtFloorAction_ = addMenuAction(titleBar_->viewMenu(), tr("&Cut 3D at the shown floor"),
                                      tr("Show the floors up to the shown one in 3D, without the shown floor's roof"),
                                      {});
    cutAtFloorAction_->setCheckable(true);
    connect(cutAtFloorAction_, &QAction::toggled, this, [this]() { applyPreviewRoofOptions(); });
    sunAction_ = addMenuAction(titleBar_->viewMenu(), tr("Sun in 3&D"),
                               tr("Turn the sun on or off. The sun and sky settings are on the Project tab of the inspector under Sun and sky"),
                               {});
    sunAction_->setCheckable(true);
    connect(sunAction_, &QAction::triggered, this, [this](bool on) { setLightingPart(true, on); });
    skyAction_ = addMenuAction(titleBar_->viewMenu(), tr("Sk&y light in 3D"),
                               tr("Turn the even sky light on or off. The sun and sky settings are on the Project tab of the inspector under Sun and sky"),
                               {});
    skyAction_->setCheckable(true);
    connect(skyAction_, &QAction::triggered, this, [this](bool on) { setLightingPart(false, on); });
    compassAction_ = addMenuAction(titleBar_->viewMenu(), tr("Co&mpass on plan"),
                                   tr("Show the compass in the top right corner of the plan. It points to the project's north"),
                                   {});
    compassAction_->setCheckable(true);
    compassAction_->setChecked(true);
    connect(compassAction_, &QAction::toggled, canvas_, &PlanCanvas::setCompassShown);
    titleBar_->viewMenu()->addSeparator();
    snapGridAction_ = addMenuAction(titleBar_->viewMenu(), tr("Snap to &grid"),
                                    tr("Snap new and moved points to the grid (G)"), {QKeySequence(Qt::Key_G)});
    snapGridAction_->setCheckable(true);
    snapGridAction_->setChecked(tools_->snapToGrid());
    connect(snapGridAction_, &QAction::toggled, this, [this](bool on) { tools_->setSnapToGrid(on); });
    titleBar_->viewMenu()->addSeparator();
    alignImageAction_ = addMenuAction(titleBar_->viewMenu(), tr("&Align plan image"),
                                      tr("Drag the plan image of the shown floor to line it up with the floor below, or nudge it with the arrow keys"),
                                      {});
    alignImageAction_->setCheckable(true);
    connect(alignImageAction_, &QAction::triggered, this, [this](bool on) {
        tools_->setAlignImage(on);
        updateAlignAction();
    });
    floorUpAction_ = addMenuAction(titleBar_->viewMenu(), tr("Floor &above"), tr("Show the next floor up (Ctrl+Page Up)"),
                                   {QKeySequence(Qt::CTRL | Qt::Key_PageUp)});
    connect(floorUpAction_, &QAction::triggered, this, [this]() { stepFloor(1); });
    floorDownAction_ = addMenuAction(titleBar_->viewMenu(), tr("Floor b&elow"), tr("Show the next floor down (Ctrl+Page Down)"),
                                     {QKeySequence(Qt::CTRL | Qt::Key_PageDown)});
    connect(floorDownAction_, &QAction::triggered, this, [this]() { stepFloor(-1); });
    updateAlignAction();
    titleBar_->viewMenu()->addSeparator();
    wallViewAction_ = addMenuAction(titleBar_->viewMenu(), tr("&Wall view"),
                                    tr("Show the face of the selected wall under the plan (E)"),
                                    {QKeySequence(Qt::Key_E)});
    wallViewAction_->setCheckable(true);
    wallViewAction_->setChecked(true);
    connect(wallViewAction_, &QAction::toggled, this, &MainWindow::updateWallView);
    flipWallViewAction_ = addMenuAction(titleBar_->viewMenu(), tr("Fl&ip wall view"),
                                        tr("See the other side of the wall (F)"),
                                        {QKeySequence(Qt::Key_F)});
    flipWallViewAction_->setEnabled(false);
    connect(flipWallViewAction_, &QAction::triggered, wallView_, &WallView::flip);
    titleBar_->viewMenu()->addSeparator();
    terminalAction_ = addMenuAction(titleBar_->viewMenu(), tr("&Terminal"),
                                            tr("Show or hide the terminal on the right side (Ctrl+`)"),
                                            {QKeySequence(Qt::CTRL | Qt::Key_QuoteLeft)});
    connect(terminalAction_, &QAction::triggered, this, [this]() { toggleTerminal(); });

    QMenu* build = titleBar_->buildMenu();
    buildAction_ = addMenuAction(build, tr("&Build"), tr("Build the building (Ctrl+B)"),
                                 {QKeySequence(Qt::CTRL | Qt::Key_B)});
    connect(buildAction_, &QAction::triggered, this, &MainWindow::startBuild);
    checkBuildAction_ = addMenuAction(build, tr("Chec&k build"),
                                      tr("List the problems a build would have the same list as "
                                         "plynth build --check gives (Ctrl+Alt+B)"),
                                      {QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_B)});
    connect(checkBuildAction_, &QAction::triggered, this, &MainWindow::checkBuild);
    cancelBuildAction_ = addMenuAction(build, tr("&Cancel build"), tr("Stop the running build"),
                                       {});
    connect(cancelBuildAction_, &QAction::triggered, this, &MainWindow::cancelWork);
    build->addSeparator();
    reportAction_ = addMenuAction(build, tr("&Problems"),
                                  tr("Show or hide Check build and the problems, files and steps of the last build in the bottom panel (Ctrl+Shift+B)"),
                                  {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_B)});
    connect(reportAction_, &QAction::triggered, this, [this]() {
        showWork();
        bottomPanel_->toggle(BottomPanel::Tab::Problems);
    });
    QAction* buildLogAction = addMenuAction(build, tr("Build &log"), tr("Show the log of the last build in the bottom panel"), {});
    connect(buildLogAction, &QAction::triggered, this, &MainWindow::showBuildLog);
    buildFolderAction_ = addMenuAction(build, tr("&Open build folder"), tr("Open the build folder of the project in Explorer"),
                                       {});
    connect(buildFolderAction_, &QAction::triggered, this, &MainWindow::openBuildFolder);
    save3dPictureAction_ = addMenuAction(build, tr("Save 3D &picture..."),
                                         tr("Save a picture of the last build as the 3D view shows it, with its camera, roofs and cut"),
                                         {});
    connect(save3dPictureAction_, &QAction::triggered, this, &MainWindow::save3dPicture);
    build->addSeparator();
    exportAction_ = addMenuAction(build, tr("&Export"), tr("Write the plain export and its textures into the export folder (Ctrl+E)"),
                                  {QKeySequence(Qt::CTRL | Qt::Key_E)});
    connect(exportAction_, &QAction::triggered, this, [this]() { startExport(true, false); });
    checkExportAction_ = addMenuAction(build, tr("C&heck export"), tr("Run the quality checks and write nothing (Ctrl+Shift+E)"),
                                       {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E)});
    connect(checkExportAction_, &QAction::triggered, this, [this]() { startExport(false, false); });
    exportAnywayAction_ = addMenuAction(build, tr("Export &anyway..."),
                                        tr("Export with the failed checks of the last export left as they are. Asks first"),
                                        {});
    connect(exportAnywayAction_, &QAction::triggered, this, &MainWindow::exportAnyway);
    exportFolderAction_ = addMenuAction(build, tr("Open e&xport folder"), tr("Open the export folder of the project in Explorer"),
                                        {});
    connect(exportFolderAction_, &QAction::triggered, this, &MainWindow::openExportFolder);
    sheetsPdfAction_ = addMenuAction(build, tr("Export plan &sheets (PDF)"),
                                     tr("Write each floor as a measured plan sheet with dimensions, room names and areas, as PDF files in export/sheets"),
                                     {});
    connect(sheetsPdfAction_, &QAction::triggered, this, [this]() { exportSheets(QStringLiteral("pdf")); });
    sheetsSvgAction_ = addMenuAction(build, tr("Export plan sheets (&SVG)"),
                                     tr("Write each floor as a measured plan sheet with dimensions, room names and areas, as SVG files in export/sheets"),
                                     {});
    connect(sheetsSvgAction_, &QAction::triggered, this, [this]() { exportSheets(QStringLiteral("svg")); });
    build->addAction(exportPageAction);
    build->addSeparator();
    variationsAction_ = addMenuAction(build, tr("Make &variations..."),
                                      tr("Save a copy of the project for each of several seeds, to build a street of "
                                         "varied houses from one plan"),
                                      {});
    connect(variationsAction_, &QAction::triggered, this, [this]() { showVariationsDialog(true); });

    guide_ = new GuideHost(this);
    guide_->setScreenshotMode(screenshotMode_);
    connect(guide_, &GuideHost::setupCheckRequested, this, &MainWindow::openSetupCheck);
    QMenu* help = titleBar_->helpMenu();
    QAction* helpAction = addMenuAction(help, tr("&Help"), tr("Open the help pages, with a search across them (F1)"),
                                        {QKeySequence(Qt::Key_F1)});
    connect(helpAction, &QAction::triggered, this, [this]() { guide_->openHelp(); });
    help->addSeparator();
    QAction* setupAction = addMenuAction(help, tr("&Setup check"),
                                         tr("Check that Blender, the library and the projects folder are ready"),
                                         {});
    connect(setupAction, &QAction::triggered, this, &MainWindow::openSetupCheck);
    buildUpdateActions(help);
    QAction* aboutAction = addMenuAction(help, tr("&About Plynth"),
                                         tr("Show the version, the licenses and the third party notices"),
                                         {});
    connect(aboutAction, &QAction::triggered, this, [this]() { guide_->openAbout(); });
}

// Builds the Catalog menu. Import and Rescan are connected where the import queue is made.
void MainWindow::buildCatalogMenu()
{
    QMenu* menu = titleBar_->catalogMenu();
    QAction* show = addMenuAction(menu, tr("&Assets catalog"), tr("Open the Assets window: the catalog of models (Ctrl+Shift+A)"),
                                  {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_A)});
    connect(show, &QAction::triggered, this, [this]() { openToolWindow(QStringLiteral("assets")); });
    importAction_ = addMenuAction(menu, tr("&Import asset..."), tr("Import model files into the library (Ctrl+I)"),
                                  {QKeySequence(Qt::CTRL | Qt::Key_I)});
    rescanAction_ = addMenuAction(menu, tr("&Rescan library"), tr("Read the library folder again and update the index"),
                                  {});
    menu->addSeparator();
    QAction* showIntegrations = addMenuAction(menu, tr("S&ources and integrations"),
                                              tr("Open the Sources window: import from BlenderKit, Fab and your own files (Ctrl+Shift+I)"),
                                              {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I)});
    connect(showIntegrations, &QAction::triggered, this, [this]() { openToolWindow(QStringLiteral("sources")); });
    importBlenderKitAction_ = addMenuAction(menu, tr("Import from &BlenderKit..."),
                                            tr("Open the Sources window with the cursor in the BlenderKit address field"),
                                            {});
    connect(importBlenderKitAction_, &QAction::triggered, this, &MainWindow::importFromBlenderKit);
    importFabAction_ = addMenuAction(menu, tr("Import &Fab zips..."), tr("Pick zips downloaded from Fab and check what is taken from each"),
                                     {});
    connect(importFabAction_, &QAction::triggered, this, [this]() {
        if (storeImports_)
            storeImports_->importFiles(QString::fromLatin1(plynth::kFabIntegrationId.data(), static_cast<qsizetype>(plynth::kFabIntegrationId.size())), false);
    });
    menu->addSeparator();
    QAction* showMaterials = addMenuAction(menu, tr("&Materials catalog"), tr("Open the Materials window: the catalog of surface materials (Ctrl+Shift+M)"),
                                           {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_M)});
    connect(showMaterials, &QAction::triggered, this, [this]() { openToolWindow(QStringLiteral("materials")); });
    importMaterialsAction_ = addMenuAction(menu, tr("Import &materials..."), tr("Open the Import materials window, which imports textures and .blend materials"),
                                           {});
    addSamplesAction_ = addMenuAction(menu, tr("Add the &sample materials"),
                                      tr("Import the sample materials that come with Plynth"),
                                      {});
    addSampleItemsAction_ = addMenuAction(menu, tr("Add the sample &items"),
                                          tr("Add the sample models and materials with license CC0, and the sample shapes and generators"),
                                          {});
    rescanMaterialsAction_ = addMenuAction(menu, tr("Rescan m&aterials"),
                                           tr("Read the materials folder again and update the index"),
                                           {});
    menu->addSeparator();
    openGeneratorsAction_ = addMenuAction(menu, tr("Open the &generators folder"),
                                          tr("Open the folder of generator files in Explorer"),
                                          {});
    connect(openGeneratorsAction_, &QAction::triggered, this, &MainWindow::openGeneratorsFolder);
    reloadGeneratorsAction_ = addMenuAction(menu, tr("Reload g&enerators"),
                                            tr("Read the generators folder again"),
                                            {});
    connect(reloadGeneratorsAction_, &QAction::triggered, this, [this]() {
        host_->reloadGenerators();
        statusBar_->showMessage(tr("%1 generators in the library.").arg(host_->generators().generators.size()));
    });
    addSampleGeneratorsAction_ = addMenuAction(menu, tr("Add the sample gene&rators"),
                                               tr("Copy the sample generators that come with Plynth into the library"),
                                               {});
    connect(addSampleGeneratorsAction_, &QAction::triggered, this,
            [this]() { statusBar_->showMessage(host_->addSampleGenerators()); });
    menu->addSeparator();
    addShapesAction_ = addMenuAction(menu, tr("Add the sample &shapes"),
                                     tr("Copy the sample opening shapes, such as the keyhole, into the library"),
                                     {});
    connect(addShapesAction_, &QAction::triggered, this,
            [this]() { statusBar_->showMessage(host_->addSampleShapes(), false); });
    QAction* rooms = addMenuAction(menu, tr("Room &types and categories..."),
                                   tr("Edit the room types and the categories of the catalog"),
                                   {});
    connect(rooms, &QAction::triggered, this, &MainWindow::editRoomTypes);
    QAction* folder = addMenuAction(menu, tr("&Open library folder"), tr("Open the library folder in Explorer"),
                                    {});
    connect(folder, &QAction::triggered, this, &MainWindow::openLibraryFolder);
}

// Opens Library/generators in Explorer, making it first when it is missing.
void MainWindow::openGeneratorsFolder()
{
    if (!host_->hasLibrary()) {
        showError(tr("Open generators folder"), LibraryHost::noLibraryReason());
        return;
    }
    std::error_code ignored;
    std::filesystem::create_directories(host_->paths().generators, ignored);
    QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(host_->paths().generators.wstring())));
}

// Opens the setup check over the window and keeps it until the user closes it.
void MainWindow::openSetupCheck()
{
    if (setupDialog_) {
        setupDialog_->raise();
        return;
    }
    setupDialog_ = new SetupCheckDialog(*host_, dialogParent(), updates_);
    setupDialog_->setAttribute(Qt::WA_DeleteOnClose);
    connect(setupDialog_, &SetupCheckDialog::settingsRequested, this, &MainWindow::showSettingsFolders);
    setupDialog_->open();
}

// For checks only: opens the setup check.
void MainWindow::showSetupCheck(const QString& scrollToTitle)
{
    setupScrollTo_ = scrollToTitle;
    openSetupCheck();
}

// True when no setup check is open, or the one that is open has its result.
bool MainWindow::setupPictureReady()
{
    if (setupDialog_ && setupDialog_->checkFinished() && !setupScrollTo_.isEmpty()) {
        setupDialog_->scrollToItem(setupScrollTo_);
        setupScrollTo_.clear();
        return false;
    }
    return !setupDialog_ || setupDialog_->checkFinished();
}

// Opens the setup check when the quick check says it is needed.
void MainWindow::openSetupCheckIfNeeded()
{
    const plynth::SetupReport quick = plynth::quickSetupCheck(host_->settings(), host_->settingsExisted(), appGraphics());
    if (plynth::setupNeeded(quick))
        openSetupCheck();
}

// For checks only: shows the Sources window.
void MainWindow::showIntegrationsTab()
{
    integrationsAsked_ = true;
    openToolWindow(QStringLiteral("sources"));
}

// For checks only: fills the BlenderKit address field.
void MainWindow::setBlenderKitAddress(const QString& text)
{
    showIntegrationsTab();
    integrations_->setAddress(text);
}

// For checks only: opens the Fab dialog for one model zip.
void MainWindow::showFabImport(const QString& zip)
{
    QString fab;
    for (const plynth::Integration* integration : plynth::allIntegrations())
        if (isFabIntegration(*integration))
            fab = QString::fromUtf8(integration->id().data(), static_cast<qsizetype>(integration->id().size()));
    fabDialog_ = storeImports_->openFabDialog({zip}, false, fab);
}

// For checks only: opens the Front and top dialog, or runs a turn so the question after it opens.
void MainWindow::turnCheck(const QString& spec)
{
    const QStringList parts = spec.split(QLatin1Char(':'));
    if (parts.size() < 2)
        return;
    turnAsked_ = true;
    const QString id = parts[1];
    assets_->selectAsset(id);
    if (parts[0] == QStringLiteral("dialog")) {
        QTimer::singleShot(0, this, [this]() { assets_->askTurnUpright(); });
        return;
    }
    const QStringList turns = parts.value(2).split(QLatin1Char(','));
    if (auto* turn = findChild<TurnUpright*>())
        turn->turn(id, turns.value(0).toInt(), turns.value(1).toInt(), turns.value(2).toInt());
}

// For checks only: true when no turn was asked for, or its window is open.
bool MainWindow::turnPictureReady() const
{
    return !turnAsked_ || QApplication::activeModalWidget() != nullptr;
}

// For checks only: opens the Lighter copy window, no larger than the picture.
void MainWindow::lighterCheck(const QString& spec)
{
    const QStringList parts = spec.split(QLatin1Char(':'));
    assets_->selectAsset(parts.value(0));
    LighterCompare* window = assets_->showLighter();
    if (window == nullptr)
        return;
    lighterAsked_ = true;
    const int margin = 2 * Theme::instance().dialogMargin();
    window->resize(window->size().boundedTo(size() - QSize(margin, margin)));
    window->setWireframe(parts.contains(QStringLiteral("wireframe")));
    if (parts.contains(QStringLiteral("close")))
        window->lookClose();
}

// For checks only: true when no Lighter copy window was asked for, or its models are drawn.
bool MainWindow::lighterPictureReady() const
{
    return !lighterAsked_ || assets_->lighterWindow() == nullptr || assets_->lighterWindow()->pictureReady();
}

// Another model of an asset is in use. The 3D view shows the last build, so when the project has the asset the user is
// asked to build again.
void MainWindow::assetModelChanged(const QString& assetId, bool lighter)
{
    const std::string id = assetId.toStdString();
    const std::optional<plynth::AssetRecord> record = host_->catalog() ? host_->catalog()->asset(id) : std::nullopt;
    const QString name = record ? fromCore(record->name) : assetId;
    statusBar_->showMessage(lighter ? tr("%1 uses its lighter copy from the next build on.").arg(name)
                                    : tr("%1 uses its original from the next build on.").arg(name),
                            false);
    if (screenshotMode_ || !doc_.hasFolder() || !report_ || workRunning())
        return;
    // The last build's own list, so an asset that is only a door, a column or a railing counts too.
    const plynth::UsedItemsRead used = plynth::readUsedItems(plynth::buildFolder(doc_.folder()) / plynth::kUsedItemsFileName);
    if (std::find(used.items.assets.begin(), used.items.assets.end(), id) == used.items.assets.end())
        return;
    if (parts::confirmAction(dialogParent(), tr("Build again"),
                             tr("The 3D view shows the last build, which has the other model of %1. Build again to see the change?").arg(name),
                             tr("Build"), tr("Build the building now, with the model you chose")))
        startBuild();
}

// For checks only: hands one chosen file to an integration as its import button would.
void MainWindow::importIntegrationFile(const QString& integrationId, const QString& file)
{
    const plynth::Integration* integration = plynth::findIntegration(integrationId.toStdString());
    if (integration == nullptr)
        return;
    const bool material = integration->assetImporters().empty();
    // A Fab zip opens the check dialog instead of a queue row, so the picture does not wait for one.
    if (!isFabIntegration(*integration) && !material)
        importAsked_ = true;
    storeImports_->importChosenFiles(integrationId, {file}, material, false);
}

// For checks only: true when the Sources window was not asked for, or its check has ended.
bool MainWindow::integrationsPictureReady() const
{
    return !integrationsAsked_ || integrations_->checkSettled();
}

// Shows the Sources window and puts the focus in the BlenderKit address field.
void MainWindow::importFromBlenderKit()
{
    openToolWindow(QStringLiteral("sources"));
    integrations_->focusAddress();
}

// Picture of the window. An open setup check is drawn in the middle over a dimmed window.
QImage MainWindow::grabPicture()
{
    if (guide_ && guide_->helpShown())
        return guide_->helpPicture();
    if (ToolWindow* window = toolWindow(pictureWindow_))
        return window->grab().toImage();
    QImage image = grab().toImage();
    QWidget* shownDialog = nullptr;
    if (setupDialog_ && setupDialog_->isVisible())
        shownDialog = setupDialog_;
    else if (lighterAsked_ && assets_->lighterWindow() != nullptr && assets_->lighterWindow()->isVisible())
        shownDialog = assets_->lighterWindow();
    else if (checkPackDialog_ && checkPackDialog_->isVisible())
        shownDialog = checkPackDialog_;
    else if (variationsDialog_ && variationsDialog_->isVisible())
        shownDialog = variationsDialog_;
    else if (updateDialog_ && updateDialog_->isVisible())
        shownDialog = updateDialog_;
    else if (checkNewProjectDialog_ && checkNewProjectDialog_->isVisible())
        shownDialog = checkNewProjectDialog_;
    else if (settingsDialog_ && settingsDialog_->isVisible())
        shownDialog = settingsDialog_;
    else if (checkDialog_ && checkDialog_->isVisible())
        shownDialog = checkDialog_;
    if (shownDialog != nullptr) {
        const Theme& t = Theme::instance();
        const QImage dialog = shownDialog->grab().toImage();
        const QSizeF shown = QSizeF(dialog.size()) / dialog.devicePixelRatio();
        const QSizeF whole = QSizeF(image.size()) / image.devicePixelRatio();
        QPainter p(&image);
        QColor dim = t.ground();
        dim.setAlpha(t.readOnlyDim());
        p.fillRect(QRectF(QPointF(0, 0), whole), dim);
        p.drawImage(QRectF(QPointF((whole.width() - shown.width()) / 2, (whole.height() - shown.height()) / 2), shown),
                    dialog);
    }
    if (fabDialog_ && fabDialog_->isVisible()) {
        const Theme& t = Theme::instance();
        const QImage dialog = fabDialog_->grab().toImage();
        const QSizeF shown = QSizeF(dialog.size()) / dialog.devicePixelRatio();
        const QSizeF whole = QSizeF(image.size()) / image.devicePixelRatio();
        QPainter p(&image);
        QColor dim = t.ground();
        dim.setAlpha(t.readOnlyDim());
        p.fillRect(QRectF(QPointF(0, 0), whole), dim);
        const QRectF at(QPointF((whole.width() - shown.width()) / 2, (whole.height() - shown.height()) / 2), shown);
        p.drawImage(at, dialog);
        p.setPen(t.divider());
        p.drawRect(at.adjusted(0, 0, -1, -1));
    }
    if (QWidget* modal = QApplication::activeModalWidget(); modal != nullptr && turnAsked_) {
        const Theme& t = Theme::instance();
        const QImage dialog = modal->grab().toImage();
        const QSizeF shown = QSizeF(dialog.size()) / dialog.devicePixelRatio();
        const QSizeF whole = QSizeF(image.size()) / image.devicePixelRatio();
        QPainter p(&image);
        QColor dim = t.ground();
        dim.setAlpha(t.readOnlyDim());
        p.fillRect(QRectF(QPointF(0, 0), whole), dim);
        const QRectF at(QPointF((whole.width() - shown.width()) / 2, (whole.height() - shown.height()) / 2), shown);
        p.drawImage(at, dialog);
        p.setPen(t.divider());
        p.drawRect(at.adjusted(0, 0, -1, -1));
    }
    // A menu opened for a check, such as the Build menu, is drawn where it opened.
    if (auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        popup != nullptr && popup != floorTabs_->checkMenu() && popup->isVisible()) {
        const QImage picture = popup->grab().toImage();
        QPainter p(&image);
        p.drawImage(QRectF(mapFromGlobal(popup->pos()), QSizeF(picture.size()) / picture.devicePixelRatio()), picture);
    }
    if (QMenu* menu = floorTabs_->checkMenu(); menu != nullptr && menu->isVisible()) {
        const QImage picture = menu->grab().toImage();
        QPainter p(&image);
        p.drawImage(QRectF(mapFromGlobal(menu->pos()), QSizeF(picture.size()) / picture.devicePixelRatio()), picture);
    }
    return image;
}

// Opens the Make variations dialog for the saved project. It works from the saved folder, so an unsaved project
// is told to save first.
void MainWindow::showVariationsDialog(bool wait)
{
    if (!doc_.hasFolder()) {
        showError(tr("Make variations"), tr("Save the project first. The copies are made from its folder."));
        return;
    }
    if (variationsDialog_ == nullptr) {
        variationsDialog_ = new VariationsDialog(doc_.project(), doc_.folder(), this);
        variationsDialog_->setRunningWork(runningWork_);
        variationsDialog_->setAttribute(Qt::WA_DeleteOnClose);
    }
    if (wait) {
        variationsDialog_->exec();
        return;
    }
    variationsDialog_->setModal(false);
    variationsDialog_->show();
    variationsDialog_->adjustSize();
}

// Opens the Style window. The dialog changes the plan only through the command it hands to the tool controller.
void MainWindow::showStyleDialog(bool wait)
{
    auto* dialog = new StyleDialog(
        *host_, doc_, [this](std::unique_ptr<plynth::Command> command) { return tools_->run(std::move(command)); }, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    if (wait) {
        dialog->exec();
        return;
    }
    dialog->setModal(false);
    dialog->show();
    dialog->adjustSize();
    checkDialog_ = dialog;
}

// Opens the Change many window on a kind of part.
void MainWindow::showChangeManyDialog(bool wait, int kindIndex)
{
    auto* dialog = new ChangeManyDialog(
        *host_, doc_, [this](std::unique_ptr<plynth::Command> command) { return tools_->run(std::move(command)); }, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setKindIndex(kindIndex);
    if (wait) {
        dialog->exec();
        return;
    }
    dialog->setModal(false);
    dialog->show();
    dialog->adjustSize();
    checkDialog_ = dialog;
}

// Selects a room of the shown floor and furnishes it, for checks.
bool MainWindow::furnishRoomForCheck(const QString& roomId, const QString& preset, int seed)
{
    selection_->set(SelectionKind::Room, roomId);
    return tools_->furnishRoom(roomId.toStdString(), preset.toStdString(), static_cast<std::uint32_t>(seed));
}

// Opens the Settings window and waits until it is closed. For checks it stays open without waiting, after
// writing the skill file into the given folder.
void MainWindow::showSettingsDialog(bool wait, const QString& skillsFolder)
{
    if (settingsDialog_ == nullptr) {
        settingsDialog_ = new SettingsDialog(*host_, dialogParent());
        settingsDialog_->setAttribute(Qt::WA_DeleteOnClose);
        connect(settingsDialog_, &SettingsDialog::autosaveChanged, this,
                [this]() { autosaveTimer_->setInterval(host_->settings().autosaveSeconds * 1000); });
    }
    if (!skillsFolder.isEmpty())
        settingsDialog_->installInto(skillsFolder, false);
    if (wait) {
        settingsDialog_->exec();
        return;
    }
    settingsDialog_->open();
}

// Opens Settings on its Folders page without waiting, for the places that need a library folder, Blender or the
// projects folder.
void MainWindow::showSettingsFolders()
{
    showSettingsDialog(false);
    settingsDialog_->showPage(SettingsDialog::Page::Folders);
    settingsDialog_->raise();
}

// For checks only: opens Settings on the page with this name.
bool MainWindow::showSettingsPageForCheck(const QString& name)
{
    const QStringList names = {QStringLiteral("folders"), QStringLiteral("interface"), QStringLiteral("engines"), QStringLiteral("assistant")};
    const qsizetype index = names.indexOf(name.toLower());
    if (index < 0)
        return false;
    showSettingsDialog(false);
    settingsDialog_->showPage(static_cast<SettingsDialog::Page>(index));
    settingsDialog_->raise();
    return true;
}

// For checks only: places a light as the Light tool does.
bool MainWindow::addLightForCheck(double x, double y, const QString& kind)
{
    const std::optional<plynth::LightKind> parsed = plynth::lightKindFromName(kind.toLower().toStdString());
    if (!parsed.has_value())
        return false;
    return tools_->placeLight(plynth::Vec2{x, y}, *parsed, true);
}

// For checks only: adds a canopy over an outline on the shown floor, as the Canopy tool does, and selects it.
bool MainWindow::addCanopyForCheck(const std::vector<plynth::Vec2>& outline, const QString& roofType)
{
    return tools_->placeCanopy(outline, roofType.toLower().toStdString());
}

// For checks only: adds a slat screen on a wall face of the shown floor, as the Slat screen tool does, and selects it.
bool MainWindow::addSlatScreenForCheck(const QString& wall, const QString& side)
{
    const std::optional<plynth::WallSide> face = plynth::wallSideFromName(side.toStdString());
    return face.has_value() && tools_->placeSlatScreen(wall.toStdString(), *face);
}

// For checks only: adds a round shell with the Shell tool's defaults on the shown floor and selects it.
bool MainWindow::addShellForCheck(double x, double y, double radius)
{
    return tools_->placeShell(plynth::Vec2{x, y}, radius);
}

// For checks only: shows the Canopy tool with an outline being drawn.
bool MainWindow::showCanopyDraftForCheck(const std::vector<plynth::Vec2>& corners)
{
    return tools_->showCanopyDraft(corners);
}

// For checks only: adds a light strip as the Light strip tool does. kind "step" takes a stair id, the others a
// line of at least two points in metres.
bool MainWindow::addLightStripForCheck(const QString& kind, const std::vector<plynth::Vec2>& points, const QString& stair)
{
    const std::optional<plynth::LightStripKind> parsed = plynth::lightStripKindFromName(kind.toLower().toStdString());
    if (!parsed.has_value())
        return false;
    if (*parsed == plynth::LightStripKind::Step)
        return tools_->placeStepStrip(stair.toStdString());
    return tools_->placeLightStrip(*parsed, points);
}

// For checks only: shows the Light strip tool drawing a line through these points.
bool MainWindow::showLightStripDraft(const std::vector<plynth::Vec2>& points)
{
    return tools_->showLightStripDraft(points);
}

// For checks only: adds a deck as the Deck tool does.
bool MainWindow::addDeckForCheck(const QList<QPointF>& corners)
{
    std::vector<plynth::Vec2> outline;
    for (const QPointF& corner : corners)
        outline.push_back(plynth::Vec2{corner.x(), corner.y()});
    return tools_->placeDeck(outline);
}

// For checks only: shows a deck outline being drawn with the Deck tool.
bool MainWindow::showDeckDraft(const QList<QPointF>& corners)
{
    std::vector<plynth::Vec2> outline;
    for (const QPointF& corner : corners)
        outline.push_back(plynth::Vec2{corner.x(), corner.y()});
    return tools_->showDeckDraft(outline);
}

// For checks only: adds outside steps as a Stair tool drag would.
bool MainWindow::addStepsForCheck(const QPointF& from, const QPointF& toward, std::optional<double> rise)
{
    return tools_->placeOutsideSteps(plynth::Vec2{from.x(), from.y()}, plynth::Vec2{toward.x(), toward.y()}, rise);
}

// For checks only: adds a railing as the Railing tool does.
bool MainWindow::addRailingForCheck(const QString& style, const std::vector<plynth::Vec2>& points, bool closed)
{
    return tools_->placeRailing(style.toLower().toStdString(), points, closed);
}

// For checks only: adds railings round a deck as a click with the Railing tool does.
bool MainWindow::addDeckRailingsForCheck(const QString& deckId, const QString& style)
{
    return tools_->placeDeckRailings(deckId.toStdString(), style.toLower().toStdString());
}

// For checks only: shows the Railing tool drawing a line through these points.
bool MainWindow::showRailingDraft(const std::vector<plynth::Vec2>& points)
{
    return tools_->showRailingDraft(points);
}

// For checks only: places a dormer as the Dormer tool does, with the default values and a type.
bool MainWindow::addDormerForCheck(double x, double y, const QString& type)
{
    plynth::Dormer dormer;
    dormer.x = x;
    dormer.y = y;
    dormer.type = type.toLower().toStdString();
    return tools_->placeDormer(dormer);
}

// For checks only: shows the outline of a new dormer in the Dormer tool.
bool MainWindow::showDormerPreview(double x, double y)
{
    return tools_->showDormerPreview(x, y);
}

// For checks only: shows the Site tool in a mode, drawing a line when points are given.
bool MainWindow::showSiteToolForCheck(const QString& mode, const std::vector<plynth::Vec2>& points)
{
    for (SiteMode entry : kSiteModes)
        if (siteModeName(entry).compare(mode, Qt::CaseInsensitive) == 0)
            return tools_->showSiteTool(entry, points);
    return false;
}

// For checks only: adds a site element as the Site tool does.
bool MainWindow::addSiteForCheck(const QString& kind, const QString& style, const std::vector<plynth::Vec2>& points,
                                 bool closed)
{
    const QString key = kind.toLower();
    if (key == QStringLiteral("fence"))
        return tools_->placeBoundary(plynth::BoundaryKind::Fence, style.toLower().toStdString(), points, closed);
    if (key == QStringLiteral("wall"))
        return tools_->placeBoundary(plynth::BoundaryKind::Wall, std::string(), points, closed);
    const std::optional<plynth::SiteSurfaceKind> surface = plynth::siteSurfaceKindFromName(key.toStdString());
    return surface.has_value() && tools_->placeSiteSurface(*surface, points);
}

// For checks only: puts a gate in the selected boundary at a distance along its line.
bool MainWindow::addGateForCheck(double offset, bool sliding)
{
    if (selection_->kind() != SelectionKind::Site)
        return false;
    const QString selected = selection_->id();
    const plynth::SiteBoundary* boundary = plynth::findBoundary(doc_.plan(), selected.toStdString());
    if (boundary == nullptr)
        return false;
    const plynth::Id boundaryId = boundary->id;
    const plynth::Vec2 at = plynth::linePointAt(plynth::boundaryLine(*boundary), offset);
    if (!tools_->placeGate(boundaryId, at, sliding))
        return false;
    selection_->set(SelectionKind::Site, selected);
    return true;
}

// For checks only: opens the door and window picker of the selected opening. With no opening selected, the first
// door of the shown floor is selected first.
bool MainWindow::showOpeningAssetPicker(const QString& hoverAsset)
{
    const plynth::Floor* floor = focus_->floor();
    if (selection_->kind() != SelectionKind::Opening && floor != nullptr)
        for (const plynth::Opening& opening : floor->openings)
            if (opening.type == plynth::OpeningType::Door) {
                selection_->set(SelectionKind::Opening, fromCore(opening.id));
                break;
            }
    return panel_->showOpeningAssetPicker(hoverAsset);
}

// For checks only: shows the project page of Properties scrolled to the Trim and Variation groups.
void MainWindow::showProjectFinish()
{
    selection_->clear();
    tools_->setActive(ToolId::Select);
    panel_->scrollToFinish();
}

// For checks only: shows the project page of Properties with the preview of the project's seed.
void MainWindow::showVariationPreview()
{
    selection_->clear();
    tools_->setActive(ToolId::Select);
    panel_->showVariationPreview();
}

// Asks for model files and queues each one.
void MainWindow::importDialog()
{
    importDialogFor(QString());
}

// Asks for model files and queues them, with the Sources card that asked as their origin when there is one.
void MainWindow::importDialogFor(const QString& origin)
{
    if (!host_->hasLibrary())
        return;
    QStringList patterns;
    for (const std::string& suffix : plynth::importableSuffixes())
        patterns << QStringLiteral("*") + fromCore(suffix);
    const QStringList files = QFileDialog::getOpenFileNames(dialogParent(), tr("Import asset"), lastAssetFolder_,
                                                            tr("Models (%1)").arg(patterns.join(QLatin1Char(' '))));
    if (files.isEmpty())
        return;
    lastAssetFolder_ = QFileInfo(files.first()).absolutePath();
    if (!ImportOptionsDialog::ask(files.size() == 1 ? QFileInfo(files.first()).fileName() : tr("%1 files").arg(files.size()),
                                  dialogParent()))
        return;
    importPathsFrom(files, origin);
}

// Queues files and folders for import and shows the Assets window.
void MainWindow::importPaths(const QStringList& paths)
{
    importPathsFrom(paths, QString());
}

// Queues files and folders for import. Without an origin the Assets window opens to show the progress; with
// one the Sources card of that id shows it.
void MainWindow::importPathsFrom(const QStringList& paths, const QString& origin)
{
    if (!host_->hasLibrary())
        return;
    if (origin.isEmpty())
        openToolWindow(QStringLiteral("assets"));
    const ImportOptions& options = ImportOptionsDialog::session();
    for (const QString& path : paths) {
        plynth::ImportRequest request;
        request.source.file = toPath(path);
        request.rotateX = options.rotateX;
        request.rotateY = options.rotateY;
        request.bakeSize = options.bakeSize;
        request.surfaceBake = options.surfaceBake;
        request.normal = plynth::normalConventionFromName(options.normal.toStdString()).value_or(plynth::NormalConvention::Auto);
        queue_->enqueueRequest(request, origin);
    }
}

// For checks only: queues an import of a file or folder.
void MainWindow::importFile(const QString& path)
{
    importAsked_ = true;
    importPaths({path});
}

// For checks only: true when the progress row of the asked import is showing.
bool MainWindow::importPictureReady() const
{
    if (!importAsked_)
        return true;
    for (const QueueItem& item : queue_->items())
        if (item.state == QueueItem::State::Failed || (item.state == QueueItem::State::Running && item.percent > 0))
            return true;
    return false;
}

// Selects a new asset and offers its categories, or reports why an item failed. An import started in the
// Sources window says so on its card there, with a button that shows the asset, instead of opening Assets.
void MainWindow::queueFinished(int kind, bool ok, const QString& assetId, const QString& message, bool thumbnailFailed,
                               const QString& origin)
{
    const bool isRefresh = kind == static_cast<int>(QueueItem::Kind::Refresh);
    host_->assetsEdited();
    if (!ok) {
        statusBar_->showMessage(isRefresh ? tr("The render failed. %1").arg(message) : tr("Import failed. %1").arg(message));
        return;
    }
    if (!message.isEmpty())
        statusBar_->showMessage(message);
    const std::optional<plynth::AssetRecord> record =
        host_->catalog() ? host_->catalog()->asset(assetId.toStdString()) : std::nullopt;
    if (isRefresh || !record)
        return;
    if (!origin.isEmpty()) {
        const QString name = fromCore(record->name);
        const bool noCategories = record->categories.empty();
        QString text = tr("Added %1 to Assets.").arg(name);
        if (noCategories)
            text += QLatin1Char(' ') + tr("Pick its categories there.");
        else if (thumbnailFailed)
            text += QLatin1Char(' ') + tr("The thumbnail render failed.");
        const plynth::AssetInfoRead read = plynth::readAssetInfo(
            record->folder / plynth::pathFromUtf8(plynth::kAssetInfoFileName), record->id);
        bool lying = false;
        if (read.status.ok())
            for (const plynth::BlenderWarning& warning : read.info.warnings) {
                if (warning.code == "maybe_lying")
                    lying = true;
                if (warning.code == "image_missing" || warning.code == "material_not_exact" || warning.code == "look_changed" ||
                    warning.code == "maybe_lying")
                    text += QLatin1Char('\n') + fromCore(warning.message);
            }
        std::function<void()> turnMount;
        QString nowPicture;
        QString turnedPicture;
        if (read.status.ok() && read.info.mount && plynth::mountProposesTurn(*read.info.mount)) {
            const plynth::AssetMount& mount = *read.info.mount;
            const int percent = static_cast<int>(mount.confidence * 100.0 + 0.5);
            const QString sentence = plynth::mountUnsure(mount)
                                         ? tr("It may be a %1 lamp fixed by its %2, but the check is only %3% sure, so it was left as it is.")
                                         : tr("It looks like a %1 lamp fixed by its %2 (%3% sure), so it was not turned.");
            text += QLatin1Char('\n') + sentence.arg(fromCore(std::string(plynth::mountKindName(mount.kind))),
                                                      fromCore(std::string(plynth::mountFaceName(*mount.face))))
                                             .arg(percent);
            const plynth::QuarterTurns turns = mount.turns;
            turnMount = [this, assetId, turns]() { emit assets_->turnUprightRequested(assetId, turns[0], turns[1], turns[2]); };
            std::error_code pictureError;
            const std::filesystem::path turned = record->folder / plynth::pathFromUtf8(plynth::kMountPreviewName);
            if (!record->thumbFile.empty() && std::filesystem::is_regular_file(turned, pictureError)) {
                nowPicture = QString::fromStdWString(record->thumbFile.wstring());
                turnedPicture = QString::fromStdWString(turned.wstring());
            }
        }
        std::function<void()> compare;
        std::error_code compareError;
        const std::filesystem::path picture = record->folder / plynth::pathFromUtf8(plynth::kComparePictureName);
        if (std::filesystem::is_regular_file(picture, compareError))
            compare = [picture]() { QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(picture.wstring()))); };
        integrations_->showAdded(origin, text, tr("Show in Assets"), tr("Open the Assets window with this asset selected"),
                                 [this, assetId, noCategories]() {
                                     openToolWindow(QStringLiteral("assets"));
                                     assets_->selectAsset(assetId);
                                     if (noCategories)
                                         assets_->showCategories();
                                 },
                                 compare,
                                 lying ? std::function<void()>([this, assetId]() { emit assets_->turnUprightRequested(assetId, 90, 0, 0); })
                                       : std::function<void()>(),
                                 turnMount, nowPicture, turnedPicture);
        statusBar_->showMessage(text, false);
        return;
    }
    openToolWindow(QStringLiteral("assets"));
    assets_->selectAsset(assetId);
    const QString name = fromCore(record->name);
    if (record->categories.empty()) {
        statusBar_->showMessage(tr("Imported %1. Pick its categories.").arg(name), false);
        assets_->showCategories();
    } else {
        statusBar_->showMessage(thumbnailFailed ? tr("Imported %1. The thumbnail render failed.").arg(name)
                                                : tr("Imported %1.").arg(name),
                                thumbnailFailed);
    }
    const plynth::AssetInfoRead info =
        plynth::readAssetInfo(record->folder / plynth::pathFromUtf8(plynth::kAssetInfoFileName), record->id);
    if (info.status.ok() && info.info.mount && plynth::mountNeedsTurn(*info.info.mount)) {
        const plynth::QuarterTurns turns = info.info.mount->turns;
        statusBar_->showMessage(tr("Imported %1. It may hang by the wrong face: Front and top, with turns X %2, Y %3, Z %4, fixes it.")
                                    .arg(name)
                                    .arg(turns[0])
                                    .arg(turns[1])
                                    .arg(turns[2]),
                                false);
    }
}

// Opens the room types and categories dialog.
void MainWindow::editRoomTypes()
{
    if (!host_->hasLibrary()) {
        showError(tr("Room types and categories"), LibraryHost::noLibraryReason());
        return;
    }
    RoomTypesDialog dialog(*host_, dialogParent());
    dialog.exec();
}

// Opens the library folder in Explorer.
void MainWindow::openLibraryFolder()
{
    if (!host_->hasLibrary()) {
        showError(tr("Open library folder"), LibraryHost::noLibraryReason());
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(host_->paths().root.wstring())));
}

// Keeps single letter shortcuts from firing while the user types in a text field or picks in a combo box.
bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Close && !windowClosing_ && exportPage_ != nullptr && exportPage_->inOwnWindow() &&
        watched == toolWindow(QStringLiteral("export")))
        QTimer::singleShot(0, this, [this]() { exportPage_->setInOwnWindow(false); });
    if (event->type() == QEvent::ShortcutOverride && watched == QApplication::focusWidget()) {
        const auto* key = static_cast<QKeyEvent*>(event);
        const Qt::KeyboardModifiers plain = key->modifiers() & ~(Qt::ShiftModifier | Qt::KeypadModifier);
        const bool textEntry = qobject_cast<QLineEdit*>(watched) || qobject_cast<QAbstractSpinBox*>(watched) ||
                               qobject_cast<QComboBox*>(watched) || qobject_cast<QTextEdit*>(watched) ||
                               qobject_cast<QPlainTextEdit*>(watched);
        if (textEntry && plain == Qt::NoModifier && !key->text().isEmpty()) {
            event->accept();
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

// Redraws the room labels and the pickers after the room type list changed.
void MainWindow::roomTypesChanged()
{
    refreshOverlay();
    panel_->refresh();
}

// Adds one menu action with its tooltip and shortcuts.
QAction* MainWindow::addMenuAction(QMenu* menu, const QString& text, const QString& tip, const QList<QKeySequence>& keys)
{
    QAction* action = menu->addAction(text);
    action->setShortcuts(keys);
    action->setToolTip(tip);
    return action;
}

// Adds one View menu action that calls a canvas function.
QAction* MainWindow::addViewAction(const QString& text, const QString& tip, const QList<QKeySequence>& keys, void (PlanCanvas::*slot)())
{
    QAction* action = addMenuAction(titleBar_->viewMenu(), text, tip, keys);
    connect(action, &QAction::triggered, canvas_, slot);
    viewActions_.append(action);
    return action;
}

// Enables the View actions only while a plan image or a blank sheet is shown.
void MainWindow::updateViewActions()
{
    const bool in3d = centreStack_ != nullptr && centreStack_->currentWidget() == preview_;
    for (QAction* action : viewActions_)
        action->setEnabled(canvas_->hasSheet() && !in3d);
    if (fitAction_ != nullptr)
        fitAction_->setEnabled(in3d ? preview_->hasModel() : canvas_->hasSheet());
}

// Shows the 3D page or the plan page in the central area and keeps the tabs and the menu in step.
void MainWindow::showCentreView(bool scene3d)
{
    centreStack_->setCurrentWidget(scene3d ? static_cast<QWidget*>(preview_) : static_cast<QWidget*>(splitter_));
    topBar_->setStep(scene3d ? Step::View3d : Step::Plan);
    view3dAction_->setChecked(scene3d);
    floorTabs_->show();
    statusBar_->setPlanItemsShown(!scene3d);
    inspector_->showPageDetails(nullptr);
    updateViewActions();
}

// Shows one step of the work. The Export page sits beside the plan and the 3D view in the same place.
void MainWindow::showPage(Step step)
{
    if (step != Step::Export) {
        showCentreView(step == Step::View3d);
        return;
    }
    // After a restart the choice is restored without its window, so the step opens the window it points to.
    if (exportPage_->inOwnWindow()) {
        ToolWindow* window = toolWindow(QStringLiteral("export"));
        if (window != nullptr && !window->isVisible())
            openToolWindow(QStringLiteral("export"));
    }
    centreStack_->setCurrentWidget(exportPage_);
    topBar_->setStep(Step::Export);
    view3dAction_->setChecked(false);
    // The floors have nothing to do with the export, and the inspector shows the export's details instead.
    floorTabs_->hide();
    statusBar_->setPlanItemsShown(false);
    inspector_->showPageDetails(exportPage_->details());
    updateViewActions();
}

// Keeps View > Export in own window in step with the page, opens or closes the Export window to match and saves
// the choice for the next run.
void MainWindow::exportWindowChosen(bool own)
{
    ownExportWindowAction_->setChecked(own);
    if (restoringExportChoice_)
        return;
    if (!screenshotMode_ && !windowClosing_)
        host_->applyLayout([own](plynth::MachineSettings& settings) { settings.exportInOwnWindow = own; });
    if (own) {
        openToolWindow(QStringLiteral("export"));
        // The page shows a line that the export is in its own window; the inspector has nothing to show for it.
        if (centreStack_->currentWidget() == exportPage_)
            inspector_->showPageDetails(nullptr);
        return;
    }
    if (ToolWindow* window = toolWindow(QStringLiteral("export")); window != nullptr && window->isVisible())
        window->close();
    if (centreStack_->currentWidget() == exportPage_)
        inspector_->showPageDetails(exportPage_->details());
}

// For checks only: opens a dialog by name without waiting, so a picture shows it over the window.
bool MainWindow::showDialogForCheck(const QString& name)
{
    if (name == QStringLiteral("style"))
        showStyleDialog(false);
    else if (name == QStringLiteral("variations"))
        showVariationsDialog(false);
    else if (name == QStringLiteral("change-many"))
        showChangeManyDialog(false, 0);
    else if (name == QStringLiteral("settings"))
        showSettingsDialog(false);
    else if (name == QStringLiteral("new-project"))
        showNewProjectDialogForCheck(QString(), QString());
    else if (name == QStringLiteral("pack"))
        showPackDialogForCheck(QStringLiteral("pack"));
    else if (name == QStringLiteral("room-types") && host_->hasLibrary()) {
        auto* dialog = new RoomTypesDialog(*host_, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
        checkDialog_ = dialog;
    } else if (name == QStringLiteral("crash")) {
        QDialog* dialog = showCrashNoticeForCheck(this);
        if (dialog == nullptr)
            return false;
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        checkDialog_ = dialog;
    } else if (name == QStringLiteral("scale")) {
        // The distance between two marks of 200 pixels, as the Scale tool would measure it.
        auto* dialog = new ScaleDialog(200.0, std::nullopt, false, this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
        checkDialog_ = dialog;
    } else {
        return false;
    }
    return true;
}

// Hands the two roof choices of the View menu to the 3D page, with the shown floor as the cut floor.
void MainWindow::applyPreviewRoofOptions()
{
    preview_->setRoofOptions(showRoofs3d(), cutAtFloor() ? focus_->floorId() : QString(), floorTabs_->hiddenFloors());
}

// Gives the 3D page and the compass the project's sun and sky, and sets the View menu items to match.
void MainWindow::applyLighting()
{
    const plynth::Lighting& lighting = doc_.project().settings.lighting;
    preview_->setLighting(lighting);
    canvas_->setNorth(lighting.sun.north);
    const QSignalBlocker sun(sunAction_);
    const QSignalBlocker sky(skyAction_);
    sunAction_->setChecked(lighting.sun.enabled);
    skyAction_->setChecked(lighting.sky.enabled);
}

// Turns the sun (sun true) or the sky light on or off with a command, so it can be undone.
void MainWindow::setLightingPart(bool sun, bool on)
{
    plynth::Lighting lighting = doc_.project().settings.lighting;
    (sun ? lighting.sun.enabled : lighting.sky.enabled) = on;
    const plynth::Status status = doc_.execute(std::make_unique<plynth::SetLightingCommand>(lighting));
    if (!status.ok())
        statusBar_->showMessage(fromCore(status.message));
    applyLighting();
}

// For checks only: turns the roof sections on the plan on or off.
void MainWindow::setRoofSectionsShown(bool on)
{
    roofSectionsAction_->setChecked(on);
}

// For checks only: shows the floor of the roof section, turns roof sections on and selects it.
void MainWindow::selectRoof(const QString& id)
{
    const qsizetype colon = id.lastIndexOf(QLatin1Char(':'));
    if (colon <= 0)
        return;
    showFloor(id.left(colon));
    roofSectionsAction_->setChecked(true);
    selection_->set(SelectionKind::RoofSection, id);
}

// For checks only: picks a roof type for the selected roof section as the Type box would.
bool MainWindow::setRoofType(const QString& typeId)
{
    QString message;
    const bool ok = panel_->setRoofTypeText(typeId, &message);
    if (!ok)
        statusBar_->showMessage(message);
    return ok;
}

// For checks only: View > Show roofs in 3D.
void MainWindow::setShowRoofs3d(bool on)
{
    showRoofs3dAction_->setChecked(on);
}

// For checks only: View > Cut 3D at the shown floor.
void MainWindow::setCutAtFloor(bool on)
{
    cutAtFloorAction_->setChecked(on);
}

// True when the 3D view shows the roofs.
bool MainWindow::showRoofs3d() const
{
    return showRoofs3dAction_->isChecked();
}

// True when the 3D view is cut at the shown floor.
bool MainWindow::cutAtFloor() const
{
    return cutAtFloorAction_->isChecked();
}

// For checks only: shows the 3D page or the plan.
void MainWindow::showView(const QString& name)
{
    showCentreView(name.toLower() == QStringLiteral("3d"));
}

// For checks only: sets the camera angle of the 3D page: three-quarter or top.
void MainWindow::setPreviewCamera(const QString& name)
{
    preview_->setPreset(name.toLower() == QStringLiteral("top") ? ModelView::Preset::Top
                                                                : ModelView::Preset::ThreeQuarter);
}

// For checks only: true when the 3D page and the asset previews have drawn their models, or have none.
bool MainWindow::previewPictureReady() const
{
    return !swapPending_ && !flyPending_ && !builder_->running() && !exporter_->running() && !overlayRenderer_->busy() &&
           !overlayTimer_->isActive() && !taskStrip_->busy() && !panel_->variationPreviewBusy() &&
           (centreStack_->currentWidget() != preview_ || preview_->pictureReady()) &&
           (lighterAsked_ || assets_->pictureReady()) &&
           (settingsDialog_ == nullptr || settingsDialog_->pictureReady()) &&
           tools_->pickerPreviewReady();
}

// Loads the building of the open project into the 3D page, or shows its empty state.
void MainWindow::refreshPreview()
{
    loadBuildReport();
    preview_->setProject(doc_.hasFolder() ? doc_.folder() : std::filesystem::path(), doc_.plan());
    applyPreviewRoofOptions();
    updateViewActions();
    canvas_->setBuilding3d(QImage(), QRectF());
    overlayCache_.clear();
    refreshBuilding3d();
}

// Sets the Undo and Redo texts and the enabled state of the actions from the document.
void MainWindow::updateActions()
{
    const std::string undoName = doc_.undoName();
    const std::string redoName = doc_.redoName();
    undoAction_->setText(undoName.empty() ? tr("&Undo") : tr("&Undo %1").arg(fromCore(undoName)));
    redoAction_->setText(redoName.empty() ? tr("&Redo") : tr("&Redo %1").arg(fromCore(redoName)));
    const bool editable = !doc_.isReadOnly();
    undoAction_->setEnabled(editable && doc_.canUndo());
    redoAction_->setEnabled(editable && doc_.canRedo());
    // On the home screen with no project behind it, the project actions of the File menu have nothing to act on.
    const bool project = pages_ == nullptr || pages_->currentWidget() != home_ || hasOpenProject();
    saveAction_->setEnabled(editable && project);
    saveAsAction_->setEnabled(editable && project);
    setImageAction_->setEnabled(editable);
    for (QAction* action : {closeAction_, packAction_, unpackAction_})
        if (action != nullptr)
            action->setEnabled(project);
}

// Says whether a project is open, saved or not: a folder, unsaved changes or a plan image.
bool MainWindow::hasOpenProject() const
{
    return doc_.hasFolder() || canvas_->hasImage() || doc_.isModified();
}

// On the home screen hides the Edit, View and Build menus, whose actions all work on an open project, and turns
// their shortcuts off with them. The terminal stays. Back at work they come back as they were.
void MainWindow::applyHomeMenus(bool home)
{
    statusBar_->setHomeMode(home);
    if (!home) {
        for (const QPointer<QAction>& action : std::as_const(homeHidden_))
            if (action)
                action->setVisible(true);
        homeHidden_.clear();
        return;
    }
    if (!homeHidden_.isEmpty())
        return;
    const std::function<void(QMenu*)> hide = [&](QMenu* menu) {
        for (QAction* action : menu->actions()) {
            if (action->menu() != nullptr)
                hide(action->menu());
            if (action == terminalAction_ || !action->isVisible())
                continue;
            action->setVisible(false);
            homeHidden_.append(action);
        }
    };
    for (QMenu* menu : {titleBar_->editMenu(), titleBar_->viewMenu(), titleBar_->buildMenu()}) {
        if (menu == nullptr)
            continue;
        hide(menu);
        if (menu->menuAction()->isVisible()) {
            menu->menuAction()->setVisible(false);
            homeHidden_.append(menu->menuAction());
        }
    }
}

// Shows the project name in the title bar with its save state, and in the window title with a star while there are
// unsaved changes. With no project open, only "Plynth" shows.
void MainWindow::updateTitle()
{
    bool anyImage = false;
    for (const plynth::Floor& floor : doc_.plan().floors)
        anyImage = anyImage || floor.image.has_value();
    if (!doc_.hasFolder() && !doc_.isModified() && !anyImage) {
        titleBar_->setProjectName(QStringLiteral("Plynth"));
        titleBar_->setSaveState(QString());
        setWindowTitle(QStringLiteral("Plynth"));
        return;
    }
    const QString name = projectName();
    titleBar_->setProjectName(name);
    titleBar_->setSaveState(doc_.isReadOnly()    ? tr("Read only")
                            : doc_.isModified()  ? tr("Edited")
                            : doc_.hasFolder()   ? tr("Saved")
                                                 : tr("Not saved"));
    setWindowTitle(QStringLiteral("Plynth - ") + (doc_.isModified() ? name + QStringLiteral(" *") : name));
}

// Reacts to a document change: image, title, menu state and the app state file.
void MainWindow::onDocumentChanged(unsigned changes)
{
    ++planChanges_;
    fingerprint_ = std::move(prefetchedFingerprint_);
    prefetchedFingerprint_.reset();
    if (changes & (plynth::Change::Floors | plynth::Change::Folder)) {
        focus_->revalidate();
        refreshFloorTabs();
    } else if (changes & plynth::Change::FloorImage) {
        refreshFloorTabs();
    }
    if (changes & (plynth::Change::FloorImage | plynth::Change::Floors | plynth::Change::Folder | plynth::Change::Scale))
        refreshImage();
    // Without a build report the export groups can still follow the plan, so the refresh never waits for one.
    buildUiTimer_->start();
    validateSelection();
    wallView_->refresh();
    updateWallView();
    if (changes & plynth::Change::ReadOnly)
        updateReadOnlyUi();
    // The lock and the export mode cannot wait for the timer. A change of folder refreshes further down.
    if ((changes & (plynth::Change::ReadOnly | plynth::Change::Settings)) && !(changes & plynth::Change::Folder))
        updateExportUi();
    floorTabs_->setEditable(!doc_.isReadOnly());
    updateAlignAction();
    tools_->documentChanged(changes);
    updateDeleteAction();
    // While a project opens, the heavy refreshes wait in a queue and run one by one between window events.
    const auto step = [this](std::function<void()> work) {
        if (deferHeavy_)
            openSteps_.push_back(std::move(work));
        else
            work();
    };
    step([this]() {
        tools_->refreshAvailability();
        panel_->refresh();
    });
    if (changes & plynth::Change::Folder) {
        buildCheck_.reset();
        step([this]() { refreshPreview(); });
        step([this]() { loadExportReport(); });
        recoveryPending_ = false;
        terminal_->setWorkingFolder(doc_.hasFolder() ? QString::fromStdWString(doc_.folder().wstring())
                                                     : host_->projectsFolder());
        if (!deferHeavy_)
            QTimer::singleShot(0, this, &MainWindow::syncWatcher);
    }
    if ((changes & plynth::Change::Content) && !(changes & plynth::Change::Folder) && exportPanel_ != nullptr)
        exportPanel_->planChanged();
    if (changes & (plynth::Change::Settings | plynth::Change::Folder))
        step([this]() { applyLighting(); });
    if (changes & (plynth::Change::History | plynth::Change::Settings | plynth::Change::Folder)) {
        updateTitle();
        updateActions();
        if (!deferHeavy_)
            syncAppState();
    }
}

// The filter text for the open image dialog.
QString MainWindow::imageFilter() const
{
    QString filter;
    for (const std::string_view ext : plynth::planImageExtensions())
        filter += QStringLiteral("*.") + QString::fromUtf8(ext.data(), static_cast<qsizetype>(ext.size())) + QLatin1Char(' ');
    return tr("Plan images (%1)").arg(filter.trimmed());
}

// Checks the file with core and decodes it with Qt.
bool MainWindow::decodeImage(const QString& path, QImage* image, QString* error)
{
    const plynth::PlanImageProbe probe = plynth::probePlanImage(toPath(path));
    if (!probe.ok()) {
        if (error != nullptr)
            *error = fromCore(probe.message);
        return false;
    }
    QImageReader reader(path);
    reader.setAutoTransform(true);
    *image = reader.read();
    if (image->isNull()) {
        if (error != nullptr)
            *error = tr("The image could not be decoded.");
        return false;
    }
    return true;
}

// Keeps a decoded image, so a new image, a floor switch or an undo does not decode it again (issue 179). The newest
// images stay within kImageCacheBytes; the newest one always stays.
void MainWindow::cacheImage(const QString& path, const QImage& image)
{
    if (image.isNull())
        return;
    const QString key = imageKey(path);
    imageCache_.remove_if([&key](const CachedImage& kept) { return kept.key == key; });
    imageCache_.push_front(CachedImage{key, image});
    qint64 bytes = 0;
    for (auto it = imageCache_.begin(); it != imageCache_.end();) {
        bytes += it->image.sizeInBytes();
        if (it != imageCache_.begin() && bytes > kImageCacheBytes)
            it = imageCache_.erase(it);
        else
            ++it;
    }
}

// The kept image for this key, moved to the front, or null when there is none.
const QImage* MainWindow::cachedImage(const QString& key)
{
    for (auto it = imageCache_.begin(); it != imageCache_.end(); ++it) {
        if (it->key != key)
            continue;
        imageCache_.splice(imageCache_.begin(), imageCache_, it);
        return &imageCache_.front().image;
    }
    return nullptr;
}

// Decodes the plan images of the other floors on a worker and keeps them, so switching floors shows them at once.
void MainWindow::prefetchFloorImages()
{
    if (screenshotMode_ || (imagePrefetch_ != nullptr && imagePrefetch_->running()))
        return;
    QStringList paths;
    for (const plynth::Floor& floor : doc_.plan().floors) {
        if (!floor.image.has_value())
            continue;
        const QString path = QFileInfo(fromCore(plynth::pathToUtf8(plynth::resolveImagePath(doc_.folder(), *floor.image))))
                                 .absoluteFilePath();
        if (!paths.contains(path) && cachedImage(imageKey(path)) == nullptr)
            paths.append(path);
    }
    if (paths.isEmpty())
        return;
    if (imagePrefetch_ == nullptr) {
        // Reading pictures ahead writes nothing, so it is not on the list of work that a close waits for.
        imagePrefetch_ = new BackgroundTask(nullptr, tr("Read plan images"), this);
        connect(imagePrefetch_, &BackgroundTask::finished, this, [this](const QVariant& result, bool) {
            const QVariantList found = result.toList();
            // Keeping them must not push out the image on screen, so it is kept again last.
            for (const QVariant& entry : found) {
                const QVariantMap item = entry.toMap();
                cacheImage(item.value(QStringLiteral("path")).toString(), item.value(QStringLiteral("image")).value<QImage>());
            }
            if (const plynth::Floor* shown = focus_->floor(); shown != nullptr && shown->image.has_value()) {
                const QString path = QFileInfo(fromCore(plynth::pathToUtf8(
                                                   plynth::resolveImagePath(doc_.folder(), *shown->image))))
                                         .absoluteFilePath();
                cachedImage(imageKey(path));
            }
        });
    }
    imagePrefetch_->start([paths](std::stop_token stop, const std::function<void(const QString&, int)>&) {
        QVariantList found;
        for (const QString& path : paths) {
            if (stop.stop_requested())
                break;
            if (!plynth::probePlanImage(toPath(path)).ok())
                continue;
            QImageReader reader(path);
            reader.setAutoTransform(true);
            const QImage image = reader.read();
            if (image.isNull())
                continue;
            QVariantMap item;
            item.insert(QStringLiteral("path"), path);
            item.insert(QStringLiteral("image"), QVariant::fromValue(image));
            found.append(item);
        }
        return QVariant(found);
    });
}

// Shows the image of the shown floor, or the reason it cannot be shown. Skips the work when the
// same file is already on the sheet, so a save does not refit the view.
void MainWindow::refreshImage()
{
    const plynth::Floor* shown = focus_->floor();
    if (shown == nullptr || !shown->image.has_value()) {
        shownImageKey_.clear();
        imageFailed_ = false;
        statusBar_->clearImageInfo();
        const std::optional<double> ppm = plynth::viewPixelsPerMetre(doc_.plan());
        if (shown != nullptr && ppm.has_value()) {
            canvas_->setBlankSheet(blankSheetRect(doc_.plan(), *ppm), *ppm);
        } else {
            canvas_->clearImage();
            canvas_->setEmptyText(tr("Right-click the floor tab to set a plan image"));
        }
        updateViewActions();
        return;
    }

    const QString path = QFileInfo(fromCore(plynth::pathToUtf8(
        plynth::resolveImagePath(doc_.folder(), *shown->image)))).absoluteFilePath();
    const QString key = imageKey(path);
    if (canvas_->hasImage() && key == shownImageKey_)
        return;

    QImage image;
    if (const QImage* kept = cachedImage(key)) {
        image = *kept;
    } else if (!decodeImage(path, &image, nullptr)) {
        shownImageKey_.clear();
        imageFailed_ = true;
        canvas_->clearImage();
        canvas_->setEmptyText(tr("The plan image %1 could not be opened.").arg(QDir::toNativeSeparators(path)));
        statusBar_->clearImageInfo();
        updateViewActions();
        return;
    }
    cacheImage(path, image);
    imageFailed_ = false;
    shownImageKey_ = key;
    canvas_->setEmptyText(QString());
    canvas_->setImage(image);
    statusBar_->setImageInfo(QFileInfo(path).fileName(), image.width(), image.height());
    updateViewActions();
    prefetchFloorImages();
}

// Redraws the marks of the shown floor on the canvas.
void MainWindow::refreshOverlay()
{
    tools_->refreshOverlay();
}

// Tells the canvas which item is selected.
void MainWindow::refreshSelection()
{
    canvas_->setSelection(selection_->kind(), selection_->id());
    canvas_->setSelectionSet(selection_->entries());
    updateSelectionViewButtons();
    updateToolActions();
    updateDeleteAction();
    updateWallView();
}

// Shows the wall view under the plan while View > Wall view is on and a wall or an opening is selected.
void MainWindow::updateWallView()
{
    const bool show = wallViewAction_ != nullptr && wallViewAction_->isChecked() && wallView_->hasTarget();
    flipWallViewAction_->setEnabled(show);
    if (wallView_->isHidden() == !show)
        return;
    wallView_->setVisible(show);
    if (show)
        QTimer::singleShot(0, this, &MainWindow::sizeWallView);
}

// Gives the wall view its first height, about two fifths of the area, once the window has a real size. After
// that the splitter keeps whatever the user drags it to.
void MainWindow::sizeWallView()
{
    if (wallViewSized_ || !isVisible() || wallView_->isHidden() || splitter_->height() <= 0)
        return;
    wallViewSized_ = true;
    const int total = splitter_->height();
    const int below = std::max(Theme::instance().wallViewMinHeight(), total * 2 / 5);
    splitter_->setSizes({total - below, below});
}

// Deletes the selected objects with everything that depends on them, as one undo step.
void MainWindow::deleteSelection()
{
    if (selection_->isEmpty() || selection_->kind() == SelectionKind::RoofSection || doc_.isReadOnly())
        return;
    if (selection_->isMany()) {
        std::vector<plynth::Id> ids;
        for (const SelectionEntry& entry : selection_->entries())
            if (objectKindOf(entry.kind).has_value() && entry.id != QLatin1String(kGroundSelection))
                ids.push_back(entry.id.toStdString());
        if (ids.empty())
            return;
        plynth::DeleteBuild build = plynth::makeDeleteCommand(doc_.plan(), ids);
        if (!build.status.ok()) {
            statusBar_->showMessage(fromCore(build.status.message));
            return;
        }
        const plynth::Status status = doc_.execute(std::move(build.command));
        if (!status.ok())
            statusBar_->showMessage(fromCore(status.message));
        return;
    }
    const std::string id = selection_->id().toStdString();
    // The ground has no id in the plan, so deleting it turns it off. Every other site element goes through the
    // delete builder below.
    if (selection_->kind() == SelectionKind::Site && id == kGroundSelection) {
        plynth::SiteGround ground = doc_.plan().site.ground;
        ground.enabled = false;
        const plynth::Status status = doc_.execute(std::make_unique<plynth::SetSiteGroundCommand>(ground));
        if (!status.ok())
            statusBar_->showMessage(fromCore(status.message));
        return;
    }
    plynth::DeleteBuild build = plynth::makeDeleteCommand(doc_.plan(), std::span<const plynth::Id>(&id, 1));
    if (!build.status.ok()) {
        statusBar_->showMessage(fromCore(build.status.message));
        return;
    }
    const plynth::Status status = doc_.execute(std::move(build.command));
    if (!status.ok())
        statusBar_->showMessage(fromCore(status.message));
}

// The ids of the selected plan objects that copy and duplicate take, in selection order.
static std::vector<plynth::Id> copyableIds(const Selection& selection)
{
    std::vector<plynth::Id> ids;
    for (const SelectionEntry& entry : selection.entries())
        if (objectKindOf(entry.kind).has_value() && entry.id != QLatin1String(kGroundSelection))
            ids.push_back(entry.id.toStdString());
    return ids;
}

// Puts the selected objects on the clipboard as a clip: the mime type application/x-plynth-clip and the same JSON as
// plain text.
void MainWindow::copySelection()
{
    const std::vector<plynth::Id> ids = copyableIds(*selection_);
    if (ids.empty())
        return;
    const plynth::ClipBuild build = plynth::copyObjects(doc_.plan(), ids);
    if (!build.status.ok()) {
        statusBar_->showMessage(fromCore(build.status.message));
        return;
    }
    const QString text = QString::fromStdString(plynth::clipToJson(build.clip).dump());
    auto* data = new QMimeData;
    data->setData(QStringLiteral("application/x-plynth-clip"), text.toUtf8());
    data->setText(text);
    QApplication::clipboard()->setMimeData(data);
    lastClipText_ = text;
    lastClipFolder_ = doc_.hasFolder() ? doc_.folder() : std::filesystem::path();
    statusBar_->showMessage(tr("Copied %n object(s).", nullptr, static_cast<int>(ids.size())));
}

// Selects what a paste or duplicate added and tells what could not be pasted.
void MainWindow::showPasted(const std::vector<plynth::ObjectRef>& pasted, const std::vector<std::string>& skipped,
                            const QString& verb)
{
    QList<SelectionEntry> entries;
    for (const plynth::ObjectRef& object : pasted) {
        const SelectionKind kind = selectionKindOf(object.kind);
        if (kind != SelectionKind::None)
            entries.append(SelectionEntry{kind, QString::fromStdString(object.id)});
    }
    selection_->setMany(entries);
    QString text = tr("%1 %n object(s).", nullptr, static_cast<int>(pasted.size())).arg(verb);
    for (const std::string& sentence : skipped)
        text += QLatin1Char(' ') + fromCore(sentence);
    statusBar_->showMessage(text);
}

// Pastes the clip on the clipboard onto the shown floor. On the floor it was copied from, the copies move by
// kPasteOffset so they do not sit on the originals; on another floor or project they keep their place.
void MainWindow::pasteClipboard()
{
    const plynth::Floor* floor = focus_->floor();
    if (floor == nullptr || doc_.isReadOnly())
        return;
    const QMimeData* data = QApplication::clipboard()->mimeData();
    QString text;
    if (data != nullptr && data->hasFormat(QStringLiteral("application/x-plynth-clip")))
        text = QString::fromUtf8(data->data(QStringLiteral("application/x-plynth-clip")));
    else if (data != nullptr)
        text = data->text();
    const plynth::Json json = plynth::Json::parse(text.toStdString(), nullptr, false);
    if (json.is_discarded() || !json.is_object()) {
        statusBar_->showMessage(tr("The clipboard holds no Plynth objects."));
        return;
    }
    const plynth::ClipRead read = plynth::clipFromJson(json);
    if (!read.status.ok()) {
        statusBar_->showMessage(fromCore(read.status.message));
        return;
    }
    const bool sameFloor = text == lastClipText_ && read.clip.fromFloor == floor->id &&
                           lastClipFolder_ == (doc_.hasFolder() ? doc_.folder() : std::filesystem::path());
    const double shift = sameFloor ? plynth::kPasteOffset : 0.0;
    auto command = std::make_unique<plynth::PasteObjectsCommand>(read.clip, floor->id, plynth::Vec2{shift, shift});
    // The history keeps the command after execute (a paste never merges into another), so paste stays valid.
    plynth::PasteObjectsCommand* paste = command.get();
    const plynth::Status status = doc_.execute(std::move(command));
    if (!status.ok()) {
        statusBar_->showMessage(fromCore(status.message));
        return;
    }
    showPasted(paste->pasted(), paste->skipped(), tr("Pasted"));
}

// Copies the selected objects and pastes them on their own floor, moved by kPasteOffset.
void MainWindow::duplicateSelection()
{
    if (doc_.isReadOnly())
        return;
    const std::vector<plynth::Id> ids = copyableIds(*selection_);
    if (ids.empty())
        return;
    plynth::DuplicateBuild build = plynth::makeDuplicateCommand(doc_.plan(), ids);
    if (!build.status.ok()) {
        statusBar_->showMessage(fromCore(build.status.message));
        return;
    }
    plynth::PasteObjectsCommand* paste = build.command.get();
    const plynth::Status status = doc_.execute(std::move(build.command));
    if (!status.ok()) {
        statusBar_->showMessage(fromCore(status.message));
        return;
    }
    showPasted(paste->pasted(), paste->skipped(), tr("Duplicated"));
}

// Selects every object of the shown floor.
void MainWindow::selectAllOnFloor()
{
    const plynth::Floor* floor = focus_->floor();
    if (floor == nullptr)
        return;
    QList<SelectionEntry> entries;
    for (const plynth::ObjectRef& object : plynth::objectsOnFloor(doc_.plan(), floor->id)) {
        const SelectionKind kind = selectionKindOf(object.kind);
        if (kind != SelectionKind::None)
            entries.append(SelectionEntry{kind, QString::fromStdString(object.id)});
    }
    selection_->setMany(entries);
}

// Turns Copy, Paste, Duplicate and Select all on only when they can work now.
void MainWindow::updateClipboardActions()
{
    if (copyAction_ == nullptr)
        return;
    const bool editable = !doc_.isReadOnly();
    const bool objects = !copyableIds(*selection_).empty();
    const QMimeData* data = QApplication::clipboard()->mimeData();
    const bool clip = data != nullptr && (data->hasFormat(QStringLiteral("application/x-plynth-clip")) || data->hasText());
    copyAction_->setEnabled(objects);
    duplicateAction_->setEnabled(objects && editable);
    pasteAction_->setEnabled(clip && editable && focus_->floor() != nullptr);
    selectAllAction_->setEnabled(focus_->floor() != nullptr);
}

// Enables Delete only with a selection on an editable project.
void MainWindow::updateDeleteAction()
{
    if (deleteAction_ != nullptr)
        deleteAction_->setEnabled(!selection_->isEmpty() && selection_->kind() != SelectionKind::RoofSection && !doc_.isReadOnly());
    updateClipboardActions();
}

// Clears the selection when its item is gone, for example after undo or a reload.
void MainWindow::validateSelection()
{
    if (selection_->isEmpty())
        return;
    const plynth::Floor* floor = focus_->floor();
    if (selection_->isMany()) {
        QList<SelectionEntry> keep;
        for (const SelectionEntry& entry : selection_->entries())
            if (floor != nullptr && selectionExists(doc_.plan(), *floor, entry.kind, entry.id.toStdString()))
                keep.append(entry);
        if (keep.size() != selection_->count())
            selection_->setMany(keep);
        return;
    }
    const bool found = floor != nullptr && selectionExists(doc_.plan(), *floor, selection_->kind(), selection_->id().toStdString());
    if (!found)
        selection_->clear();
}

// Checks the active tool in the Edit menu and enables the tools that can be used.
void MainWindow::updateToolActions()
{
    for (ToolId id : kToolMenuOrder) {
        QAction* action = toolActions_[static_cast<size_t>(id)];
        if (action == nullptr)
            continue;
        const bool available = tools_->isAvailable(id);
        action->setEnabled(available);
        action->setChecked(tools_->active() == id);
        QString tip = tr("%1 tool (%2)").arg(ToolRail::toolName(id), ToolRail::toolKey(id));
        if (!available)
            tip += QStringLiteral(". ") + tools_->unavailableReason(id);
        action->setToolTip(tip);
    }
    if (acceptDetectionAction_ != nullptr)
        acceptDetectionAction_->setEnabled(tools_->detection().canAccept() && !doc_.isReadOnly());
    const bool itemSelected = selection_ != nullptr && selection_->kind() == SelectionKind::Item && !doc_.isReadOnly();
    if (turnLeftAction_ != nullptr)
        turnLeftAction_->setEnabled(itemSelected);
    if (turnRightAction_ != nullptr)
        turnRightAction_->setEnabled(itemSelected);
    const plynth::Floor* floor = focus_->floor();
    const plynth::Item* item = itemSelected && floor ? plynth::findItem(*floor, selection_->id().toStdString()) : nullptr;
    if (mountAction_ != nullptr)
        mountAction_->setEnabled(item != nullptr && !item->wall.has_value());
    if (takeOffAction_ != nullptr)
        takeOffAction_->setEnabled(item != nullptr && item->wall.has_value());
    if (mountCeilingAction_ != nullptr)
        mountCeilingAction_->setEnabled(item != nullptr && !item->wall.has_value() && !item->onCeiling);
    if (takeOffCeilingAction_ != nullptr)
        takeOffCeilingAction_->setEnabled(item != nullptr && item->onCeiling);
    const bool assetItem = item != nullptr && !plynth::isGeneratorItem(*item) && host_ != nullptr && host_->hasLibrary();
    if (swapAction_ != nullptr)
        swapAction_->setEnabled(assetItem);
    if (updateSizeAction_ != nullptr)
        updateSizeAction_->setEnabled(assetItem);
}

// Shows the cursor position in metres, or nothing when it is off the plan or no scale is set.
void MainWindow::updateCursorText(const QPointF* scene)
{
    const std::optional<double> ppm = plynth::viewPixelsPerMetre(doc_.plan());
    if (scene == nullptr || !ppm.has_value()) {
        statusBar_->setCursorMetres(std::nullopt);
        return;
    }
    statusBar_->setCursorMetres(QPointF(scene->x() / *ppm, scene->y() / *ppm));
}

// For checks only: activates a tool by its name.
bool MainWindow::activateToolByName(const QString& name)
{
    const QString key = name.toLower();
    ToolId id = ToolId::Select;
    if (key == QStringLiteral("select"))
        id = ToolId::Select;
    else if (key == QStringLiteral("scale"))
        id = ToolId::Scale;
    else if (key == QStringLiteral("wall"))
        id = ToolId::Wall;
    else if (key == QStringLiteral("opening"))
        id = ToolId::Opening;
    else if (key == QStringLiteral("room"))
        id = ToolId::Room;
    else if (key == QStringLiteral("furniture"))
        id = ToolId::Furniture;
    else if (key == QStringLiteral("detect"))
        id = ToolId::Detect;
    else if (key == QStringLiteral("stair"))
        id = ToolId::Stair;
    else if (key == QStringLiteral("light"))
        id = ToolId::Light;
    else if (key == QStringLiteral("canopy"))
        id = ToolId::Canopy;
    else if (key == QStringLiteral("light-strip"))
        id = ToolId::LightStrip;
    else if (key == QStringLiteral("deck"))
        id = ToolId::Deck;
    else if (key == QStringLiteral("railing"))
        id = ToolId::Railing;
    else if (key == QStringLiteral("slat-screen"))
        id = ToolId::SlatScreen;
    else if (key == QStringLiteral("column"))
        id = ToolId::Column;
    else if (key == QStringLiteral("awning"))
        id = ToolId::Awning;
    else if (key == QStringLiteral("bay-window"))
        id = ToolId::BayWindow;
    else if (key == QStringLiteral("corner-window"))
        id = ToolId::CornerWindow;
    else if (key == QStringLiteral("dormer"))
        id = ToolId::Dormer;
    else if (key == QStringLiteral("site"))
        id = ToolId::Site;
    else if (key == QStringLiteral("tower"))
        id = ToolId::Tower;
    else if (key == QStringLiteral("floor-void"))
        id = ToolId::FloorVoid;
    else if (key == QStringLiteral("shell"))
        id = ToolId::Shell;
    else
        return false;
    tools_->setActive(id);
    return true;
}

// For checks only: shows the floor with this id.
bool MainWindow::showFloor(const QString& id)
{
    return focus_->setFloorId(id);
}

// For checks only: selects a point, wall, room, opening, item, stair, light, light strip, canopy, deck, railing,
// dormer, site element or cladding zone by its id (or "ground"), switching to its floor first.
void MainWindow::selectById(const QString& id)
{
    selection_->clear();
    // first-wall stands for the first wall of the plan, since ids differ in every project.
    const std::string key = id == QStringLiteral("first-wall") ? plynth::firstWallId(doc_.plan()) : id.toStdString();
    for (const plynth::Floor& floor : doc_.plan().floors) {
        std::optional<SelectionKind> kind;
        // A kind that has no object of this id is skipped; RoofSection ids are not looked up by name here.
        for (const SelectionKind candidate : kSelectableKinds)
            if (selectionExists(doc_.plan(), floor, candidate, key))
                kind = candidate;
        // A shell is selected by its own id, or by the id of one of its openings.
        std::string selectKey = key;
        if (plynth::findShell(floor, key) != nullptr)
            kind = SelectionKind::Shell;
        for (const plynth::Shell& shell : floor.shells)
            for (const plynth::ShellOpening& opening : shell.openings)
                if (opening.id == key) {
                    kind = SelectionKind::Shell;
                    selectKey = shell.id;
                }
        if (!kind.has_value())
            continue;
        focus_->setFloorId(QString::fromStdString(floor.id));
        selection_->set(*kind, QString::fromStdString(selectKey));
        return;
    }
}

// Rebuilds the floor tabs from the plan, with each floor's level from the ground floor.
void MainWindow::refreshFloorTabs()
{
    const plynth::Plan& plan = doc_.plan();
    const std::vector<double> levels = plynth::floorElevations(plan);
    const std::string ground = plan.floors.empty() ? std::string() : plynth::groundLevelFloor(plan).id;
    QList<FloorTabInfo> floors;
    QSet<QString> withImage;
    for (std::size_t i = 0; i < plan.floors.size(); ++i) {
        const plynth::Floor& floor = plan.floors[i];
        FloorTabInfo info;
        info.id = fromCore(floor.id);
        info.name = fromCore(plynth::floorDisplayName(plan, floor));
        info.level = i < levels.size() ? levels[i] : 0.0;
        info.ground = floor.id == ground;
        info.belowGround = !info.ground && info.level < 0.0;
        floors.append(info);
        if (floor.image.has_value())
            withImage.insert(info.id);
    }
    floorTabs_->setImageFloors(withImage);
    floorTabs_->setFloors(floors);
    floorTabs_->setShown(focus_->floorId());
}

// Adds an empty floor above the top one, or below the floor named, and shows it. The name is the next free
// "Floor N", as "plynth floor add" picks it.
void MainWindow::addFloor(bool above, const QString& besideFloor)
{
    if (doc_.isReadOnly())
        return;
    const plynth::Plan& plan = doc_.plan();
    std::optional<std::size_t> position;
    if (!above) {
        for (std::size_t i = 0; i < plan.floors.size(); ++i)
            if (plan.floors[i].id == besideFloor.toStdString())
                position = i;
        if (!position.has_value())
            return;
    }
    auto command = std::make_unique<plynth::AddFloorCommand>(plynth::nextFloorName(plan), position);
    plynth::AddFloorCommand* raw = command.get();
    const plynth::Status status = doc_.execute(std::move(command));
    if (!status.ok()) {
        statusBar_->showMessage(fromCore(status.message));
        return;
    }
    focus_->setFloorId(fromCore(raw->newFloorId()));
    floorTabs_->setShown(focus_->floorId());
}

// Asks for a new name and renames the floor.
void MainWindow::renameFloor(const QString& floorId)
{
    const plynth::Floor* floor = nullptr;
    for (const plynth::Floor& candidate : doc_.plan().floors)
        if (candidate.id == floorId.toStdString())
            floor = &candidate;
    if (floor == nullptr || doc_.isReadOnly() || screenshotMode_)
        return;
    // The dialog lets the plan change underneath, so only copies are kept across it.
    const std::string id = floor->id;
    const std::string oldName = floor->name;
    bool ok = false;
    const QString name = QInputDialog::getText(dialogParent(), tr("Rename floor"), tr("Name of the floor"), QLineEdit::Normal,
                                               fromCore(oldName), &ok)
                             .trimmed();
    if (!ok || name.isEmpty() || name.toStdString() == oldName || doc_.isReadOnly() ||
        plynth::findFloor(doc_.plan(), id) == nullptr)
        return;
    const plynth::Status status = doc_.execute(std::make_unique<plynth::SetFloorNameCommand>(id, name.toStdString()));
    if (!status.ok())
        statusBar_->showMessage(fromCore(status.message));
}

// Makes a floor the one at ground level with SetGroundFloorCommand, so the floors under it go below ground.
void MainWindow::setGroundFloor(const QString& floorId)
{
    if (doc_.isReadOnly() || plynth::findFloor(doc_.plan(), floorId.toStdString()) == nullptr)
        return;
    const plynth::Status status = doc_.execute(std::make_unique<plynth::SetGroundFloorCommand>(floorId.toStdString()));
    if (!status.ok())
        statusBar_->showMessage(fromCore(status.message));
}

// For checks only: makes a floor the ground floor as its tab menu does. False for an unknown floor.
bool MainWindow::setGroundFloorForCheck(const QString& floorId)
{
    if (plynth::findFloor(doc_.plan(), floorId.toStdString()) == nullptr)
        return false;
    setGroundFloor(floorId);
    return true;
}

// For checks only: adds a stair of a type on the shown floor as a drag of the Stair tool from one place to
// another in metres and a pick in its type menu do, and selects it. False when it was refused.
bool MainWindow::addStairForCheck(double fromX, double fromY, double toX, double toY, const QString& type)
{
    return tools_->placeStairForCheck(plynth::Vec2{fromX, fromY}, plynth::Vec2{toX, toY}, type.toStdString());
}

// Asks how many copies to make (count 0 asks, a larger value skips the question), then adds them right above the
// floor as one undo step and shows the first. Says in the status bar when a stair was left off the top floor.
void MainWindow::copyFloor(const QString& floorId, int count)
{
    if (doc_.isReadOnly() || plynth::findFloor(doc_.plan(), floorId.toStdString()) == nullptr)
        return;
    if (count <= 0) {
        if (screenshotMode_)
            return;
        bool ok = false;
        count = QInputDialog::getInt(dialogParent(), tr("Copy floor"), tr("How many copies to add above this floor"), 1, 1,
                                     static_cast<int>(plynth::kMaxCopiedFloors), 1, &ok);
        if (!ok)
            return;
    }
    auto command = std::make_unique<plynth::CopyFloorCommand>(floorId.toStdString(), static_cast<std::size_t>(count));
    plynth::CopyFloorCommand* raw = command.get();
    const plynth::Status status = doc_.execute(std::move(command));
    if (!status.ok()) {
        statusBar_->showMessage(fromCore(status.message));
        return;
    }
    if (!raw->targetFloorIds().empty()) {
        focus_->setFloorId(fromCore(raw->targetFloorIds().front()));
        floorTabs_->setShown(focus_->floorId());
    }
    bool leftOff = false;
    for (const plynth::SkippedStair& stair : raw->skippedStairs())
        if (!stair.toFloorCleared)
            leftOff = true;
    if (leftOff)
        statusBar_->showMessage(tr("Floor copied. A stair that climbs to the next floor was left off the top floor."));
    else if (!raw->skippedStairs().empty())
        statusBar_->showMessage(tr("Floor copied. A stair's top floor was cleared on a floor it does not reach above."));
}

// Asks first, then removes the floor with everything on it as one undo step.
void MainWindow::removeFloor(const QString& floorId)
{
    const plynth::Floor* floor = nullptr;
    for (const plynth::Floor& candidate : doc_.plan().floors)
        if (candidate.id == floorId.toStdString())
            floor = &candidate;
    if (floor == nullptr || doc_.isReadOnly() || doc_.plan().floors.size() < 2)
        return;
    // The dialog lets the plan change underneath, so only copies are kept across it.
    const std::string id = floor->id;
    if (!screenshotMode_) {
        const QString name = floor->name.empty() ? floorId : fromCore(floor->name);
        QMessageBox box(dialogParent());
        box.setIcon(QMessageBox::NoIcon);
        box.setTextFormat(Qt::PlainText);
        box.setWindowTitle(tr("Remove floor"));
        box.setText(tr("Remove %1 with its walls, rooms, openings, furniture and stairs? Undo brings it back.").arg(name));
        QPushButton* remove = box.addButton(tr("Remove"), QMessageBox::DestructiveRole);
        QPushButton* cancel = box.addButton(tr("Cancel"), QMessageBox::RejectRole);
        remove->setToolTip(tr("Remove the floor"));
        cancel->setToolTip(tr("Keep the floor"));
        box.setDefaultButton(cancel);
        box.setEscapeButton(cancel);
        box.exec();
        if (box.clickedButton() != remove)
            return;
    }
    if (doc_.isReadOnly() || doc_.plan().floors.size() < 2 || plynth::findFloor(doc_.plan(), id) == nullptr)
        return;
    const plynth::Status status = doc_.execute(std::make_unique<plynth::RemoveFloorCommand>(id));
    if (!status.ok())
        statusBar_->showMessage(fromCore(status.message));
}

// Shows the floor above (direction 1) or below (-1) the shown one, when there is one.
void MainWindow::stepFloor(int direction)
{
    const int next = focus_->index() + direction;
    const auto& floors = doc_.plan().floors;
    if (next >= 0 && next < static_cast<int>(floors.size()))
        focus_->setFloorId(fromCore(floors[static_cast<std::size_t>(next)].id));
}

// Keeps View > Align plan image and the floor stepping actions in step with the tools and the plan.
void MainWindow::updateAlignAction()
{
    if (alignImageAction_ == nullptr)
        return;
    const bool before = alignImageAction_->blockSignals(true);
    alignImageAction_->setChecked(tools_->alignImage());
    alignImageAction_->blockSignals(before);
    alignImageAction_->setEnabled(!tools_->alignRefusal() || tools_->alignImage());
    if (floorUpAction_ != nullptr) {
        floorUpAction_->setEnabled(focus_->index() + 1 < static_cast<int>(doc_.plan().floors.size()));
        floorDownAction_->setEnabled(focus_->index() > 0);
    }
}

// For checks only: turns image alignment on or off.
void MainWindow::setAlignImage(bool on)
{
    tools_->setAlignImage(on);
    updateAlignAction();
}

// Redraws what depends on the shown floor after another floor was chosen.
void MainWindow::floorShown()
{
    floorTabs_->setShown(focus_->floorId());
    applyPreviewRoofOptions();
    if (overlay3dAction_->isChecked() && !overlayCache_.contains(overlayKey())) {
        overlayRenderer_->cancel();
        overlayPending_.clear();
        canvas_->setBuilding3d(QImage(), QRectF());
        overlayTimer_->start();
    } else {
        refreshBuilding3d();
    }
    selection_->clear();
    refreshImage();
    refreshProblemMarkers();
    wallView_->refresh();
    updateWallView();
    updateDeleteAction();
    updateAlignAction();
    panel_->refresh();
}

// For checks only: copies the sample generators and shows the answer.
void MainWindow::addSampleGenerators()
{
    statusBar_->showMessage(host_->addSampleGenerators());
}

// For checks only: runs a parameter edit through the Properties panel.
bool MainWindow::setGeneratorParam(const QString& assignment)
{
    QString message;
    const bool ok = panel_->setGeneratorParamText(assignment, &message);
    if (!ok)
        statusBar_->showMessage(message);
    return ok;
}

// For checks only: opens the furniture picker over the plan and hovers an asset like the mouse would.
bool MainWindow::showFurniturePicker(double x, double y, const QString& hoverAsset)
{
    return tools_->showFurniturePicker(x, y, hoverAsset);
}

// For checks only: shows the Assets window.
void MainWindow::showAssetsTab()
{
    openToolWindow(QStringLiteral("assets"));
}

// For checks only: selects an asset in the Assets window.
bool MainWindow::selectAsset(const QString& id)
{
    showAssetsTab();
    return assets_->selectAsset(id);
}

// For checks only: scrolls the asset details to the category list.
void MainWindow::showAssetCategories()
{
    assets_->showCategories();
}

// Opens the Import materials window.
void MainWindow::showMaterialImport()
{
    if (!host_->hasLibrary())
        return;
    openToolWindow(QStringLiteral("material-import"));
}

// Queues the sample materials the library does not have, with the samples license, as "Add the sample items"
// queues them.
void MainWindow::addSampleMaterials()
{
    if (!host_->hasLibrary() || host_->catalog() == nullptr || host_->materialCatalog() == nullptr)
        return;
    const std::filesystem::path samples = plynth::resourceFolder(plynth::ResourceKind::Samples);
    if (samples.empty()) {
        statusBar_->showMessage(tr("The samples were not found next to the program."));
        return;
    }
    const plynth::SampleItemRequests requests = plynth::sampleItemRequests(*host_->catalog(), *host_->materialCatalog(), samples);
    if (!requests.status.ok()) {
        statusBar_->showMessage(fromCore(requests.status.message));
        return;
    }
    if (requests.materials.empty()) {
        statusBar_->showMessage(tr("The library has every sample material already."), false);
        return;
    }
    materialImportAsked_ = true;
    openToolWindow(QStringLiteral("materials"));
    for (const plynth::MaterialImportRequest& request : requests.materials)
        materialQueue_->enqueueImport(request);
    statusBar_->showMessage(tr("Adding %1 sample materials.").arg(requests.materials.size()), false);
}

// Queues the imports core lists for the sample items, the same ones "plynth samples add" runs, and copies the
// sample shapes and generators. Items the library has already are left out.
void MainWindow::addSampleItems()
{
    if (!host_->hasLibrary() || host_->catalog() == nullptr || host_->materialCatalog() == nullptr)
        return;
    const std::filesystem::path samples = plynth::resourceFolder(plynth::ResourceKind::Samples);
    if (samples.empty()) {
        statusBar_->showMessage(tr("The samples were not found next to the program."));
        return;
    }
    const plynth::SampleItemRequests requests = plynth::sampleItemRequests(*host_->catalog(), *host_->materialCatalog(), samples);
    if (!requests.status.ok()) {
        statusBar_->showMessage(fromCore(requests.status.message));
        return;
    }
    for (const plynth::ImportRequest& request : requests.assets)
        queue_->enqueueRequest(request);
    host_->addSampleShapes();
    host_->addSampleGenerators();
    if (!requests.materials.empty()) {
        materialImportAsked_ = true;
        openToolWindow(QStringLiteral("materials"));
        for (const plynth::MaterialImportRequest& request : requests.materials)
            materialQueue_->enqueueImport(request);
    }
    statusBar_->showMessage(tr("Adding %1 sample models and %2 sample materials. Items the library has already are left as they are.")
                                .arg(requests.assets.size())
                                .arg(requests.materials.size()),
                            false);
}

// Copies the sample into the projects folder under a free name and opens the copy.
bool MainWindow::openSampleProject(const QString& id)
{
    const std::filesystem::path samples = plynth::resourceFolder(plynth::ResourceKind::Samples);
    const QString projects = host_->projectsFolder();
    if (samples.empty() || projects.isEmpty()) {
        showError(tr("Open sample project"), tr("The samples or the projects folder were not found. Run the setup check."));
        return false;
    }
    const plynth::SampleCopy copy = plynth::copySampleProject(samples, id.toStdString(), std::filesystem::path(projects.toStdWString()), plynth::agentGuideMaster());
    if (!copy.status.ok()) {
        showError(tr("Open sample project"), fromCore(copy.status.message));
        return false;
    }
    if (!screenshotMode_) {
        openProjectAsync(QString::fromStdWString(copy.projectFolder.wstring()));
        return true;
    }
    QString error;
    if (!openProject(QString::fromStdWString(copy.projectFolder.wstring()), &error)) {
        showError(tr("Open sample project"), error);
        return false;
    }
    showWork();
    return true;
}

// For checks only: adds a path to the list of the Import materials window.
void MainWindow::addMaterialSource(const QString& path)
{
    materialImport_->addSources({path});
}

// For checks only: true when no material import was asked for, or everything has been imported and rendered.
bool MainWindow::materialsPictureReady() const
{
    return !materialImportAsked_ || (!materialQueue_->busy() && !materialRefresher_->busy());
}

// Selects a new material and asks for its groups, or reports why an import failed.
void MainWindow::materialImportFinished(bool ok, const QString& materialId, const QString& message, bool skipped,
                                        bool thumbnailFailed, const QString& origin)
{
    host_->materialsEdited();
    if (!ok) {
        statusBar_->showMessage(tr("Material import failed. %1").arg(message));
        return;
    }
    if (!message.isEmpty())
        statusBar_->showMessage(message);
    if (materialId.isEmpty() || host_->materialCatalog() == nullptr || (skipped && origin.isEmpty()))
        return;
    const std::optional<plynth::MaterialRecord> record = host_->materialCatalog()->material(materialId.toStdString());
    if (!record)
        return;
    if (!origin.isEmpty()) {
        const QString name = fromCore(record->name);
        const bool noGroups = record->groups.empty() && !skipped;
        QString text = skipped ? tr("%1 is already in Materials.").arg(name) : tr("Added %1 to Materials.").arg(name);
        if (noGroups)
            text += QLatin1Char(' ') + tr("Pick its groups there.");
        else if (thumbnailFailed && !skipped)
            text += QLatin1Char(' ') + tr("The thumbnail render failed.");
        const plynth::MaterialInfoRead read = plynth::readMaterialInfo(
            record->folder / plynth::pathFromUtf8(plynth::kMaterialInfoFileName), record->id);
        if (read.status.ok())
            for (const plynth::BlenderWarning& warning : read.info.warnings)
                if (warning.code == "image_missing" || warning.code == "material_not_exact")
                    text += QLatin1Char('\n') + fromCore(warning.message);
        integrations_->showAdded(origin, text, tr("Show in Materials"), tr("Open the Materials window with this material selected"),
                                 [this, materialId, noGroups]() {
                                     openToolWindow(QStringLiteral("materials"));
                                     materials_->selectMaterial(materialId);
                                     if (noGroups)
                                         materials_->showGroups();
                                 });
        statusBar_->showMessage(text, false);
        return;
    }
    openToolWindow(QStringLiteral("materials"));
    materials_->selectMaterial(materialId);
    const QString name = fromCore(record->name);
    if (record->groups.empty()) {
        statusBar_->showMessage(tr("Imported %1. Pick its groups.").arg(name), false);
        materials_->showGroups();
    } else {
        statusBar_->showMessage(thumbnailFailed ? tr("Imported %1. The thumbnail render failed.").arg(name)
                                                : tr("Imported %1.").arg(name),
                                thumbnailFailed);
    }
    const plynth::AssetInfoRead info =
        plynth::readAssetInfo(record->folder / plynth::pathFromUtf8(plynth::kAssetInfoFileName), record->id);
    if (info.status.ok() && info.info.mount && plynth::mountNeedsTurn(*info.info.mount)) {
        const plynth::QuarterTurns turns = info.info.mount->turns;
        statusBar_->showMessage(tr("Imported %1. It may hang by the wrong face: Front and top, with turns X %2, Y %3, Z %4, fixes it.")
                                    .arg(name)
                                    .arg(turns[0])
                                    .arg(turns[1])
                                    .arg(turns[2]),
                                false);
    }
}

// Takes one material of an asset asset.blend into the materials catalog, keeping the asset's source and license,
// the same request "plynth materials from-asset" makes.
void MainWindow::addMaterialFromAsset(const QString& assetId, const QString& materialName)
{
    if (!host_->hasLibrary() || host_->catalog() == nullptr)
        return;
    const plynth::AssetMaterialRequest made =
        plynth::assetMaterialRequest(host_->paths(), assetId.toStdString(), materialName.toUtf8().toStdString());
    if (!made.status.ok()) {
        statusBar_->showMessage(fromCore(made.status.message));
        return;
    }
    materialImportAsked_ = true;
    materialQueue_->enqueueImport(made.request);
    statusBar_->showMessage(tr("Adding the material %1 to the materials catalog.").arg(materialName), false);
}

// For checks only: shows the Materials window.
void MainWindow::showMaterialsTab()
{
    openToolWindow(QStringLiteral("materials"));
}

// For checks only: selects a material in the Materials window.
bool MainWindow::selectMaterial(const QString& id)
{
    showMaterialsTab();
    return materials_->selectMaterial(id);
}

// For checks only: shows Properties and opens the material picker for a target.
bool MainWindow::showMaterialPicker(const QString& target, const QString& hoverMaterial, const QString& pickMaterial)
{
    showSidePanel(true, false);
    return panel_->openMaterialPicker(target, hoverMaterial, pickMaterial);
}

// For checks only: chooses the side the wall view is seen from.
void MainWindow::setWallViewSide(plynth::WallSide side)
{
    wallView_->setSide(side);
}

// Opens a project folder with core and makes it the document. A project with an active command
// line session starts read only.
bool MainWindow::openProject(const QString& folder, QString* error)
{
    // A background open that has not ended yet is no longer wanted.
    endOpening();
    const std::filesystem::path before = doc_.hasFolder() ? doc_.folder() : std::filesystem::path();
    const bool dropAutosave = doc_.hasFolder() && !recoveryPending_ && !screenshotMode_;
    const plynth::Status status = doc_.open(toPath(folder));
    if (!status.ok()) {
        if (error != nullptr)
            *error = fromCore(status.message);
        return false;
    }
    // The question about unsaved changes was answered, so the autosave of the project that was left has no use.
    if (dropAutosave)
        plynth::removeAutosave(before);
    exportAfterLink_ = false;
    // The shell belongs to the project it was started in.
    if (before != doc_.folder())
        terminal_->shutdown();
    syncWatcher();
    recordRecent();
    showWork();
    if (!screenshotMode_)
        QTimer::singleShot(0, this, &MainWindow::offerRecovery);
    return true;
}

// Points the watcher at the document's folder and checks the lock state at once.
void MainWindow::syncWatcher()
{
    watcher_->setFolder(doc_.hasFolder() ? doc_.folder() : std::filesystem::path());
    watcher_->acknowledge();
    outsideJob_->setFolder(doc_.hasFolder() ? doc_.folder() : std::filesystem::path());
    // Files that changed after the worker read them are read again, as after any change from outside.
    reloadPending_ = openedStamp_.has_value() && doc_.hasFolder() && *openedStamp_ != projectFilesStamp(doc_.folder());
    openedStamp_.reset();
    handleCheck();
    showProjectBuildLog();
}

// Reads the project files again after an outside change. Keeps trying while the files cannot be read.
bool MainWindow::reloadFromDisk()
{
    const plynth::Status status = doc_.reload();
    reloadPending_ = !status.ok();
    reloadError_ = status.ok() ? QString() : fromCore(status.message);
    if (status.ok())
        watcher_->acknowledge();
    return status.ok();
}

// Decides what to do about the lock and about outside changes to the project files.
void MainWindow::handleCheck()
{
    if (!doc_.hasFolder()) {
        watcher_->setAlwaysCheck(false);
        return;
    }
    const plynth::SessionRead session = plynth::readSession(doc_.folder(), plynth::sessionNow());
    const bool locked = session.state == plynth::SessionState::Active;
    const bool outside = watcher_->outsideChange();

    if (locked) {
        banner_->setTool(fromCore(session.lock.tool));
        if (!doc_.isReadOnly())
            doc_.setReadOnly(true, "The project is being edited from the command line by " + session.lock.tool + ".");
        if (outside || reloadPending_)
            reloadOrAsk();
        watcher_->setAlwaysCheck(true);
        return;
    }

    if (doc_.isReadOnly()) {
        if (outside || reloadPending_)
            reloadOrAsk();
        // A plan that cannot be read is not edited over: the project stays read only until it loads.
        if (reloadPending_) {
            banner_->setProblem(reloadError_);
            if (reloadError_ != shownReloadError_) {
                shownReloadError_ = reloadError_;
                statusBar_->showMessage(tr("The changed plan could not be read: %1").arg(reloadError_));
            }
            watcher_->setAlwaysCheck(true);
            return;
        }
        shownReloadError_.clear();
        doc_.setReadOnly(false);
        watcher_->setAlwaysCheck(false);
        if (recoveryPending_) {
            recoveryPending_ = false;
            QTimer::singleShot(0, this, &MainWindow::offerRecovery);
        }
        return;
    }

    watcher_->setAlwaysCheck(reloadPending_);
    if (!outside && !reloadPending_)
        return;
    reloadOrAsk();
}

// The question asked when a material render stopped because images are missing, naming them.
QString MainWindow::missingImagesQuestion(const QStringList& images) const
{
    return tr("These images could not be found: %1. Go on with a neutral value for them?").arg(images.join(QStringLiteral(", ")));
}

// Reloads after an outside change. When there are unsaved changes, asks first: Load or Keep mine.
void MainWindow::reloadOrAsk()
{
    if (!doc_.isModified()) {
        reloadFromDisk();
        return;
    }
    if (screenshotMode_ || asking_)
        return;

    asking_ = true;
    QMessageBox box(dialogParent());
    box.setIcon(QMessageBox::NoIcon);
    box.setTextFormat(Qt::PlainText);
    box.setWindowTitle(tr("Project changed"));
    box.setText(tr("The plan was changed outside Plynth. Load the new version? Your unsaved changes will be lost."));
    QPushButton* load = box.addButton(tr("Load"), QMessageBox::AcceptRole);
    QPushButton* keep = box.addButton(tr("Keep mine"), QMessageBox::RejectRole);
    load->setToolTip(tr("Load the changed project and drop your unsaved changes"));
    keep->setToolTip(tr("Keep your version. The next save replaces the outside change."));
    box.setDefaultButton(keep);
    box.exec();
    asking_ = false;
    if (box.clickedButton() == load) {
        reloadFromDisk();
    } else {
        reloadPending_ = false;
        watcher_->acknowledge();
    }
}

// Shows or hides the banner and the grey sheet, and greys the editing actions.
void MainWindow::updateReadOnlyUi()
{
    const bool readOnly = doc_.isReadOnly();
    banner_->setVisible(readOnly);
    canvas_->setDimmed(readOnly);
    updateActions();
    updateTitle();
    tools_->refreshAvailability();
    panel_->refresh();
}

// Ends the command line session after a question.
void MainWindow::unlockNow()
{
    if (!doc_.hasFolder())
        return;
    if (!screenshotMode_) {
        QMessageBox box(dialogParent());
        box.setIcon(QMessageBox::NoIcon);
        box.setTextFormat(Qt::PlainText);
        box.setWindowTitle(tr("Unlock now"));
        box.setText(tr("Unlocking ends the command line session. Its next edit will be refused until it begins a new one."));
        QPushButton* unlock = box.addButton(tr("Unlock"), QMessageBox::AcceptRole);
        QPushButton* cancel = box.addButton(tr("Cancel"), QMessageBox::RejectRole);
        unlock->setToolTip(tr("End the session and make the project editable"));
        cancel->setToolTip(tr("Keep the project read only"));
        box.setDefaultButton(cancel);
        box.exec();
        if (box.clickedButton() != unlock)
            return;
    }
    const plynth::Status status = plynth::removeSession(doc_.folder());
    if (!status.ok()) {
        showError(tr("Cannot unlock"), fromCore(status.message));
        return;
    }
    handleCheck();
}

// Shows the home screen. The project that is open stays open behind it.
void MainWindow::showHome()
{
    terminal_->close();
    const bool open = hasOpenProject();
    home_->setOpenProject(open ? projectName() : QString());
    home_->refresh();
    pages_->setCurrentWidget(home_);
    statusBar_->setHint(QString());
    applyHomeMenus(true);
    updateActions();
}

// Shows the plan, tools and panels.
void MainWindow::showWork()
{
    pages_->setCurrentWidget(work_);
    statusBar_->setHint(tools_->hint());
    applyHomeMenus(false);
    updateActions();
}

// Asks about unsaved changes, starts an empty project and shows the home screen.
void MainWindow::closeProject()
{
    if (refuseWhileOpening() || !confirmDiscardChanges())
        return;
    terminal_->shutdown();
    doc_.replace(plynth::makeNewProject(), {}, false);
    showHome();
}

// Opens a project from the recent list.
void MainWindow::openRecent(const QString& folder)
{
    if (refuseWhileOpening() || !confirmDiscardChanges(true))
        return;
    openProjectAsync(folder);
}

// What the worker brings back from opening a project: the files read by core, the plan image of the floor that shows
// first and what the refreshes after the open need. ready is set last, so a worker that threw never counts as good.
struct OpenedProject {
    bool ready = false;
    plynth::ProjectLoad load;
    QString filesStamp;
    QString imagePath;
    QString imageKey;
    QImage image;
    std::optional<plynth::BuildReportRead> build;
    QString buildStamp;
    std::optional<plynth::ExportReportRead> exported;
    QString exportStamp;
    std::optional<std::string> fingerprint;
    std::string overlayFloor;
    std::optional<OverlayData> overlay;
};

namespace {

// Decodes the plan image of a floor on a worker, in the form the canvas draws from when that loses nothing.
void readOpenedImage(OpenedProject& opened, const std::filesystem::path& folder, const plynth::Floor& floor)
{
    const QString path =
        QFileInfo(fromCore(plynth::pathToUtf8(plynth::resolveImagePath(folder, *floor.image)))).absoluteFilePath();
    const QString key = imageKey(path);
    if (!plynth::probePlanImage(toPath(path)).ok())
        return;
    QImageReader reader(path);
    reader.setAutoTransform(true);
    QImage image = reader.read();
    if (image.isNull())
        return;
    if (!image.hasAlphaChannel() && image.depth() <= 32)
        image = std::move(image).convertToFormat(QImage::Format_RGB32);
    opened.image = image;
    opened.imagePath = path;
    opened.imageKey = key;
}

// Reads a project on a worker. The project files must be good; everything after them only saves the window work, so
// when a part of it throws the window does that part itself.
void readOpenedProject(OpenedProject& opened, const std::filesystem::path& folder, const std::string& shownFloor,
                       const std::function<OverlayData(const plynth::Plan&, const std::string&)>& overlayJob,
                       const std::stop_token& stop, const std::function<void(const QString&, int)>& progress)
{
    progress(MainWindow::tr("Reading the plan"), 10);
    opened.filesStamp = projectFilesStamp(folder);
    opened.load = plynth::loadProject(folder);
    if (!opened.load.status.ok() || stop.stop_requested())
        return;
    const plynth::Plan& plan = opened.load.project.plan;
    // The floor the window shows after the open: the one shown now when the new plan has it too, else the first.
    const plynth::Floor* floor = shownFloor.empty() ? nullptr : plynth::findFloor(plan, shownFloor);
    if (floor == nullptr && !plan.floors.empty())
        floor = &plan.floors.front();
    try {
        if (floor != nullptr && floor->image.has_value()) {
            progress(MainWindow::tr("Reading the plan image"), 40);
            readOpenedImage(opened, folder, *floor);
        }
        if (stop.stop_requested())
            return;
        progress(MainWindow::tr("Reading the last build"), 60);
        opened.buildStamp = buildReportStamp(folder);
        opened.build = plynth::readBuildReport(folder);
        opened.exportStamp = exportReportStamp(folder);
        opened.exported = plynth::readExportReport(folder);
        opened.fingerprint = plynth::planFingerprint(opened.load.project);
        if (floor != nullptr && !stop.stop_requested()) {
            progress(MainWindow::tr("Drawing the plan"), 80);
            opened.overlay = overlayJob(plan, floor->id);
            opened.overlayFloor = floor->id;
        }
        // Core keeps the built plan it read last, so the first look at the Export page finds it ready.
        if (!stop.stop_requested())
            plynth::reviewExportGroups(folder, opened.load.project);
    } catch (const std::exception&) {
        // What was read so far is still good.
    }
}

}

// Says that a project is opening and nothing else can be done until it is open.
bool MainWindow::refuseWhileOpening()
{
    if (!opening_)
        return false;
    statusBar_->showMessage(openTask_ != nullptr ? tr("%1 is opening. Wait until it is open, or press Cancel.").arg(openName_)
                                                 : tr("%1 is opening. Wait a moment.").arg(openName_),
                            false);
    return true;
}

// Opens a project folder on a worker thread. The click shows a busy card and a progress line with Cancel at once, and
// input is held back until the project is open. The open project stays untouched until the new one was read.
void MainWindow::openProjectAsync(const QString& folder)
{
    if (refuseWhileOpening())
        return;
    if (screenshotMode_ || qEnvironmentVariableIsSet("PLYNTH_SYNC_OPEN")) {
        QString error;
        if (!openProject(folder, &error))
            showError(tr("Cannot open project"), error);
        return;
    }
    openName_ = QFileInfo(QDir::cleanPath(QDir::fromNativeSeparators(folder))).fileName();
    markPerf(QStringLiteral("opening %1").arg(openName_));
    setPerfBusy(true);
    opening_ = true;
    openChanges_ = planChanges_;
    const int ticket = ++openTicket_;
    const QString label = tr("Opening %1").arg(openName_);
    home_->setOpening(folder);
    canvas_->setDimmed(true);
    statusBar_->showMessage(label + QStringLiteral("..."), false);
    // Not on the list of work a close asks about: reading a project writes nothing, so there is nothing to lose.
    auto* task = new BackgroundTask(nullptr, label, this);
    openTask_ = task;
    taskStrip_->add(task, label, true);
    openGuard_->start({taskStrip_});
    auto opened = std::make_shared<OpenedProject>();
    connect(task, &BackgroundTask::cancelAsked, this, &MainWindow::cancelOpening);
    connect(task, &BackgroundTask::finished, this, [this, task, opened, folder, ticket](const QVariant&, bool) {
        task->deleteLater();
        openedInBackground(opened, folder, ticket);
    });
    const auto overlayJob = tools_->overlayJob();
    const std::string shownFloor = focus_->floorId().toStdString();
    task->start([opened, folder, overlayJob, shownFloor](std::stop_token stop,
                                                         const std::function<void(const QString&, int)>& progress) {
        try {
            readOpenedProject(*opened, toPath(folder), shownFloor, overlayJob, stop, progress);
        } catch (const std::exception& error) {
            opened->load.status = plynth::fail(plynth::ErrorCode::CannotRead,
                                               std::string("The project could not be read. ") + error.what());
        }
        opened->ready = true;
        return QVariant(true);
    });
}

// Takes what the worker read. A question that is open is about the project that is still open, so the new one waits for
// the answer. When that project was changed after the question about unsaved changes, for example by an import that
// ended, the question comes again.
void MainWindow::openedInBackground(const std::shared_ptr<OpenedProject>& opened, const QString& folder, int ticket)
{
    if (ticket != openTicket_ || !opening_)
        return;
    const QWidget* modal = QApplication::activeModalWidget();
    if (modal != nullptr && modal != setupDialog_.data() && modal != updateDialog_.data()) {
        QTimer::singleShot(kOpenWaitMs, this, [this, opened, folder, ticket]() { openedInBackground(opened, folder, ticket); });
        return;
    }
    openTask_ = nullptr;
    plynth::Status status = opened->load.status;
    if (!opened->ready)
        status = plynth::fail(plynth::ErrorCode::CannotRead, "The project could not be read.");
    if (!status.ok()) {
        endOpening();
        statusBar_->showMessage(QString(), false);
        showError(tr("Cannot open project"), fromCore(status.message));
        return;
    }
    if (planChanges_ != openChanges_ && doc_.isModified() && !confirmDiscardChanges(true)) {
        const QString name = openName_;
        endOpening();
        statusBar_->showMessage(tr("%1 was not opened.").arg(name), false);
        return;
    }
    // The question ran its own event loop, so the open may have been dropped while it was up.
    if (ticket != openTicket_ || !opening_)
        return;
    applyOpenedProject(*opened, folder);
}

// Makes a project the worker has read the document. The work that follows an open is cut into small steps, each
// one after the window has handled its events, so the window keeps answering.
void MainWindow::applyOpenedProject(OpenedProject& opened, const QString& folder)
{
    const std::filesystem::path before = doc_.hasFolder() ? doc_.folder() : std::filesystem::path();
    const bool dropAutosave = doc_.hasFolder() && !recoveryPending_;
    openStepTimer_->stop();
    openSteps_.clear();
    exportAfterLink_ = false;
    openedStamp_ = opened.filesStamp;
    // What was read ahead counts only while its file is still the one that was read.
    if (!opened.image.isNull() && imageKey(opened.imagePath) == opened.imageKey)
        cacheImage(opened.imagePath, opened.image);
    if (opened.build.has_value() && opened.buildStamp == buildReportStamp(toPath(folder)))
        prefetchedBuild_ = std::move(opened.build);
    if (opened.exported.has_value() && opened.exportStamp == exportReportStamp(toPath(folder)))
        prefetchedExport_ = std::move(opened.exported);
    prefetchedFingerprint_ = std::move(opened.fingerprint);
    if (opened.overlay.has_value())
        tools_->setPrebuiltOverlay(QString::fromStdString(opened.overlayFloor), std::move(*opened.overlay));
    deferHeavy_ = true;
    doc_.replace(std::move(opened.load.project), toPath(folder), false);
    deferHeavy_ = false;
    // Only now is the old project left, so only now do its autosave and its shell go.
    if (dropAutosave)
        plynth::removeAutosave(before);
    if (before != doc_.folder())
        terminal_->shutdown();
    openSteps_.push_back([this]() {
        prefetchedBuild_.reset();
        prefetchedExport_.reset();
        prefetchedFingerprint_.reset();
        showWork();
        statusBar_->showMessage(QString(), false);
    });
    openSteps_.push_back([this]() { syncWatcher(); });
    openSteps_.push_back([this]() {
        recordRecent();
        syncAppState();
    });
    openSteps_.push_back([this]() { offerRecovery(); });
    openStepTimer_->start();
}

// Runs the queued steps of an open one at a time, each after the window has handled its events. Input is let through
// after the last one, so no edit can come before the question about an autosave.
void MainWindow::runOpenSteps()
{
    if (!openSteps_.empty()) {
        const std::function<void()> work = std::move(openSteps_.front());
        openSteps_.pop_front();
        work();
    }
    // The step may have dropped the open, for example when its question was answered by closing the window.
    if (!opening_)
        return;
    if (openSteps_.empty())
        endOpening();
    else
        openStepTimer_->start();
}

// Stops an open that is still reading and leaves everything as it was. Once the new project is in, it is too late.
void MainWindow::cancelOpening()
{
    if (!opening_ || openTask_ == nullptr)
        return;
    const QString name = openName_;
    endOpening();
    statusBar_->showMessage(tr("Opening %1 was cancelled. The open project stays as it was.").arg(name), false);
}

// Ends a background open, done or not: forgets its read and its steps and lets input through again.
void MainWindow::endOpening()
{
    if (!opening_)
        return;
    opening_ = false;
    ++openTicket_;
    openStepTimer_->stop();
    openSteps_.clear();
    openedStamp_.reset();
    prefetchedBuild_.reset();
    prefetchedExport_.reset();
    prefetchedFingerprint_.reset();
    openGuard_->stop();
    if (BackgroundTask* task = openTask_) {
        openTask_ = nullptr;
        taskStrip_->remove(task);
        task->cancel();
    }
    home_->setOpening(QString());
    canvas_->setDimmed(doc_.isReadOnly());
    markPerf(QStringLiteral("open ended"));
    setPerfBusy(false);
}

// For checks only: walks through the pages and one edit, two seconds apart, so the speed log shows each on its own.
void MainWindow::runSpeedTour()
{
    auto* timer = new QTimer(this);
    timer->setInterval(kTourStepMs);
    setPerfBusy(true);
    auto step = std::make_shared<int>(0);
    connect(timer, &QTimer::timeout, this, [this, timer, step]() {
        // Waits until the project is open and the 3D view, while it shows, has drawn its building.
        if (opening_ || !doc_.hasFolder() || (centreStack_->currentWidget() == preview_ && !preview_->pictureReady()))
            return;
        switch ((*step)++) {
        case 0:
            break;
        case 1:
            markPerf(QStringLiteral("showing the 3D view"));
            showPage(Step::View3d);
            break;
        case 2:
            break;
        case 3:
            markPerf(QStringLiteral("showing the Export page"));
            showPage(Step::Export);
            break;
        case 4:
            markPerf(QStringLiteral("showing the plan"));
            showPage(Step::Plan);
            break;
        case 5:
            markPerf(QStringLiteral("editing the plan"));
            if (const plynth::Floor* floor = focus_->floor())
                doc_.execute(std::make_unique<plynth::SetFloorNameCommand>(floor->id, "Speed check"));
            break;
        case 6:
            markPerf(QStringLiteral("undoing the edit"));
            doc_.undo();
            break;
        default:
            markPerf(QStringLiteral("tour ended"));
            setPerfBusy(false);
            timer->stop();
            timer->deleteLater();
            break;
        }
    });
    timer->start();
}

// Puts the open project on the recent list and saves its small picture for the home screen.
void MainWindow::recordRecent()
{
    if (screenshotMode_ || !doc_.hasFolder())
        return;
    host_->recordProject(doc_.folder(), doc_.project().settings.name);
    writeThumbnailInBackground();
}

// Draws the small picture for the home screen on a worker from the plan in memory and the plan image already
// decoded, so a save neither reads the project again nor decodes its image (issue 179).
void MainWindow::writeThumbnailInBackground()
{
    const plynth::Plan plan = doc_.plan();
    if (plan.floors.empty() || !plan.floors.front().image.has_value())
        return;
    const QString path = QFileInfo(fromCore(plynth::pathToUtf8(
                                       plynth::resolveImagePath(doc_.folder(), *plan.floors.front().image))))
                             .absoluteFilePath();
    const QImage* kept = cachedImage(imageKey(path));
    const QImage image = kept != nullptr ? *kept : QImage();
    const std::filesystem::path folder = doc_.folder();
    // The picture is small and quick to write, so a close does not ask about it.
    auto* task = new BackgroundTask(nullptr, tr("Save the project picture"), this);
    connect(task, &BackgroundTask::finished, this, [this, task](const QVariant& made, bool) {
        if (made.toBool())
            home_->refreshRecent();
        task->deleteLater();
    });
    task->start([folder, plan, image, path](std::stop_token, const std::function<void(const QString&, int)>&) {
        QImage planImage = image;
        if (planImage.isNull()) {
            QImageReader reader(path);
            reader.setAutoTransform(true);
            planImage = reader.read();
        }
        return QVariant(writeRecentThumbnail(folder, plan, planImage));
    });
}

// For checks only: starts an untitled project whose first floor already has the image.
bool MainWindow::newFromImage(const QString& path, QString* error)
{
    QImage image;
    if (!decodeImage(path, &image, error))
        return false;
    plynth::Project project = plynth::makeNewProject();
    project.plan.floors.front().image = plynth::pathToUtf8(std::filesystem::absolute(toPath(path)));
    cacheImage(path, image);
    doc_.replace(std::move(project), {}, false);
    showWork();
    return true;
}

// Sets the floor image with a command so it can be undone.
bool MainWindow::setPlanImage(const QString& path, QString* error)
{
    if (doc_.isReadOnly()) {
        if (error != nullptr)
            *error = tr("The project is read only while the command line edits it.");
        return false;
    }
    QImage image;
    if (!decodeImage(path, &image, error))
        return false;
    cacheImage(path, image);
    const plynth::Status status = doc_.execute(std::make_unique<plynth::SetFloorImageCommand>(
        focus_->floorId().toStdString(), plynth::pathToUtf8(std::filesystem::absolute(toPath(path)))));
    if (!status.ok()) {
        if (error != nullptr)
            *error = fromCore(status.message);
        return false;
    }
    return true;
}

// Asks before leaving a project with unsaved changes. Returns false when the user cancels.
bool MainWindow::confirmDiscardChanges(bool keepAutosave)
{
    if (screenshotMode_)
        return true;
    if (terminal_->hasRunningProgram()) {
        QMessageBox box(dialogParent());
        box.setIcon(QMessageBox::NoIcon);
        box.setTextFormat(Qt::PlainText);
        box.setWindowTitle(tr("Terminal"));
        box.setText(tr("A program is still running in the terminal. Closing the project will stop it."));
        QPushButton* stop = box.addButton(tr("Stop it"), QMessageBox::AcceptRole);
        QPushButton* cancel = box.addButton(tr("Cancel"), QMessageBox::RejectRole);
        stop->setToolTip(tr("Stop the program and close the project"));
        cancel->setToolTip(tr("Go back to the project"));
        box.setDefaultButton(cancel);
        box.exec();
        if (box.clickedButton() != stop)
            return false;
    }
    if (doc_.isModified()) {
        QMessageBox box(dialogParent());
        box.setIcon(QMessageBox::NoIcon);
        box.setTextFormat(Qt::PlainText);
        box.setWindowTitle(tr("Unsaved changes"));
        box.setText(tr("Save changes to %1?").arg(projectName()));
        QPushButton* save = box.addButton(tr("Save"), QMessageBox::AcceptRole);
        QPushButton* discard = box.addButton(tr("Don't save"), QMessageBox::DestructiveRole);
        QPushButton* cancel = box.addButton(tr("Cancel"), QMessageBox::RejectRole);
        save->setToolTip(tr("Save the project, then continue"));
        discard->setToolTip(tr("Continue without saving. The changes are lost."));
        cancel->setToolTip(tr("Go back to the project"));
        box.setDefaultButton(save);
        box.setEscapeButton(cancel);
        box.exec();
        if (box.clickedButton() == cancel)
            return false;
        if (box.clickedButton() == save && !saveDocument())
            return false;
    }
    if (!keepAutosave && doc_.hasFolder() && !recoveryPending_)
        doc_.discardAutosave();
    return true;
}

// Opens the terminal and types the text, for checks of the terminal without a person.
void MainWindow::startTerminalCheck(const QString& text)
{
    terminal_->typeWhenReady(text);
}

// Says whether a picture of the terminal would show the result of the typed text.
bool MainWindow::terminalPictureReady() const
{
    return terminal_->pictureReady();
}

// Says whether a picture would show the first detection result, or the Detect tool is not in use.
bool MainWindow::detectionPictureReady() const
{
    return !tools_->detection().active() || tools_->detection().settled();
}

// Says whether the shell could not be started.
bool MainWindow::terminalFailed() const
{
    return terminal_->startFailed();
}

// Asks for the name and the location of a new empty project, then creates and opens it.
void MainWindow::newProject()
{
    startNewProject(QString());
}

// Asks for the name and the location of a new project, asks about unsaved changes, then makes the project folder,
// saves the new project in it and opens it. With an image, floor 1 starts with it as its plan image. Cancel or a
// failure leaves the open project as it was.
bool MainWindow::startNewProject(const QString& image)
{
    if (refuseWhileOpening())
        return false;
    if (!image.isEmpty()) {
        QImage decoded;
        QString error;
        if (!decodeImage(image, &decoded, &error)) {
            showError(tr("Cannot open image"), error);
            return false;
        }
    }
    const QString base = image.isEmpty() ? tr("New project") : QFileInfo(image).completeBaseName();
    QString name;
    QString folder;
    if (!askNewProject(base, &name, &folder) || !confirmDiscardChanges(true))
        return false;
    return createAndOpen(newProjectContent(name, image), folder);
}

// An empty project with this name. With an image, floor 1 has it as its plan image.
plynth::Project MainWindow::newProjectContent(const QString& name, const QString& image) const
{
    plynth::Project project = plynth::makeNewProject();
    project.settings.name = name.toStdString();
    if (!image.isEmpty())
        project.plan.floors.front().image = plynth::pathToUtf8(std::filesystem::absolute(toPath(image)));
    return project;
}

// For checks only: does what Create in the New project dialog does for this folder, named after it.
bool MainWindow::createProjectForCheck(const QString& folder, const QString& image)
{
    const plynth::Status check = plynth::checkNewProjectFolder(toPath(QFileInfo(folder).absoluteFilePath()));
    if (!check.ok()) {
        statusBar_->showMessage(fromCore(check.message));
        return false;
    }
    return createAndOpen(newProjectContent(QFileInfo(folder).fileName(), image), QFileInfo(folder).absoluteFilePath());
}

// Shows the New project dialog with the projects folder as the location. False when it was cancelled.
bool MainWindow::askNewProject(const QString& baseName, QString* name, QString* folder)
{
    const QString location = host_->projectsFolder();
    NewProjectDialog dialog(location, NewProjectDialog::freeName(location, baseName), dialogParent());
    if (dialog.exec() != QDialog::Accepted)
        return false;
    *name = dialog.name().trimmed();
    *folder = dialog.folder();
    return true;
}

// Makes the project through core, as "plynth project new" does: core checks the folder, saves the project in it,
// adds AGENTS.md and removes a folder it made when saving fails. Then opens it, or shows why it cannot.
bool MainWindow::createAndOpen(plynth::Project project, const QString& folder)
{
    const plynth::NewProjectResult made = plynth::createNewProject(project, toPath(folder), {});
    if (!made.status.ok()) {
        showError(tr("Cannot create project"), fromCore(made.status.message));
        return false;
    }
    terminal_->shutdown();
    QString error;
    if (!openProject(folder, &error)) {
        showError(tr("Cannot open project"), error);
        return false;
    }
    lastFolder_ = QFileInfo(folder).absolutePath();
    // A missing AGENTS.md does not stop the project, so it is only said in the status bar.
    if (!made.agentGuide.status.ok())
        statusBar_->showMessage(
            tr("The project was made without AGENTS.md. %1").arg(fromCore(made.agentGuide.status.message)));
    return true;
}

// Gives a project that has never been saved a name and a folder with the New project dialog, saves it there
// and opens the saved copy, so the title shows its name.
bool MainWindow::saveUntitled()
{
    const QString current = projectName();
    QString name;
    QString folder;
    if (!askNewProject(current == QStringLiteral("Untitled") ? tr("New project") : current, &name, &folder))
        return false;
    plynth::Project project = doc_.project();
    project.settings.name = name.toStdString();
    return createAndOpen(std::move(project), folder);
}

// For checks only: shows the New project dialog without waiting, with the fields filled when given.
void MainWindow::showNewProjectDialogForCheck(const QString& name, const QString& location)
{
    const QString place = host_->projectsFolder();
    auto* dialog = new NewProjectDialog(place, NewProjectDialog::freeName(place, tr("New project")), dialogParent());
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    if (!name.isEmpty() || !location.isEmpty())
        dialog->setFields(name.isEmpty() ? dialog->name() : name, location);
    checkNewProjectDialog_ = dialog;
    dialog->open();
}

// For checks only: opens the menu of a floor's tab without waiting. False for an unknown floor.
bool MainWindow::showFloorMenuForCheck(const QString& floorId)
{
    return floorTabs_->popupMenuForCheck(floorId) != nullptr;
}

// Asks for a project folder and opens it after the save question.
void MainWindow::openProjectDialog()
{
    if (refuseWhileOpening())
        return;
    const QString folder = QFileDialog::getExistingDirectory(dialogParent(), tr("Open project"), lastFolder_);
    if (folder.isEmpty())
        return;
    lastFolder_ = QFileInfo(folder).absolutePath();
    if (!confirmDiscardChanges(true))
        return;
    openProjectAsync(folder);
}

// Shows the floor of the tab that was right-clicked and asks for its plan image.
void MainWindow::setFloorImageDialog(const QString& floorId)
{
    focus_->setFloorId(floorId);
    floorTabs_->setShown(focus_->floorId());
    setImageDialog();
}

// Asks for an image file and sets it on the floor.
void MainWindow::setImageDialog()
{
    const QString file = QFileDialog::getOpenFileName(dialogParent(), tr("Set plan image"), lastFolder_, imageFilter());
    if (file.isEmpty())
        return;
    lastFolder_ = QFileInfo(file).absolutePath();
    QString error;
    if (!setPlanImage(file, &error))
        showError(tr("Cannot open image"), error);
}

// Saves to the project folder. A project that has none yet gets a name and a folder first.
bool MainWindow::saveDocument()
{
    if (!doc_.hasFolder())
        return saveUntitled();
    plynth::SaveReport report;
    const plynth::Status status = doc_.save(&report);
    if (!status.ok()) {
        showError(tr("Cannot save"), fromCore(status.message));
        return false;
    }
    watcher_->acknowledge();
    reportSave(report);
    recordRecent();
    return true;
}

// Asks for a folder and saves the project there. A project that was never saved gets a name and a folder.
bool MainWindow::saveDocumentAs()
{
    if (!doc_.hasFolder())
        return saveUntitled();
    const QString folder = QFileDialog::getExistingDirectory(dialogParent(), tr("Save project as"), lastFolder_);
    if (folder.isEmpty())
        return false;
    lastFolder_ = QFileInfo(folder).absolutePath();
    plynth::SaveReport report;
    const plynth::Status status = doc_.saveAs(toPath(folder), &report);
    if (!status.ok()) {
        showError(tr("Cannot save"), fromCore(status.message));
        return false;
    }
    reportSave(report);
    recordRecent();
    return true;
}

// Says in the status bar when a save upgraded older files and kept them in backup/, or kept the path of a
// plan image that cannot be found.
void MainWindow::reportSave(const plynth::SaveReport& report)
{
    QStringList lines;
    if (!report.backup.files.empty())
        lines << tr("This project was upgraded. The older files are in backup/.");
    if (!report.missingImages.empty())
        lines << tr("The plan image %1 is missing. Its path was kept.").arg(fromCore(report.missingImages.front()));
    if (!lines.isEmpty())
        statusBar_->showMessage(lines.join(QLatin1Char(' ')), !report.missingImages.empty());
}

// Offers to bring back the unsaved changes that an earlier session left in the autosave.
void MainWindow::offerRecovery()
{
    if (screenshotMode_ || !doc_.hasFolder())
        return;
    if (doc_.isReadOnly()) {
        recoveryPending_ = true;
        return;
    }
    const plynth::AutosaveInfo info = plynth::findAutosave(doc_.folder());
    if (!info.exists)
        return;

    const auto system = std::chrono::clock_cast<std::chrono::system_clock>(info.time);
    const QDateTime when = QDateTime::fromSecsSinceEpoch(
        std::chrono::duration_cast<std::chrono::seconds>(system.time_since_epoch()).count());
    QString text = tr("This project has unsaved changes from %1. Recover them?")
                       .arg(QLocale().toString(when, QLocale::ShortFormat));
    if (info.olderThanSaved)
        text += QLatin1Char(' ') + tr("The saved plan is newer.");

    QMessageBox box(dialogParent());
    box.setIcon(QMessageBox::NoIcon);
    box.setTextFormat(Qt::PlainText);
    box.setWindowTitle(tr("Recover changes"));
    box.setText(text);
    QPushButton* recover = box.addButton(tr("Recover"), QMessageBox::AcceptRole);
    QPushButton* discard = box.addButton(tr("Discard"), QMessageBox::DestructiveRole);
    recover->setToolTip(tr("Load the unsaved changes"));
    discard->setToolTip(tr("Delete the unsaved changes and keep the saved project"));
    box.setDefaultButton(recover);
    box.exec();

    if (box.clickedButton() == recover) {
        plynth::ProjectLoad load = plynth::loadAutosave(doc_.folder());
        if (!load.status.ok()) {
            showError(tr("Cannot recover"), fromCore(load.status.message));
            return;
        }
        const std::filesystem::path folder = doc_.folder();
        doc_.replace(std::move(load.project), folder, true);
    } else {
        doc_.discardAutosave();
    }
}

// Writes the autosave when there are changes it does not have yet.
void MainWindow::runAutosave()
{
    if (screenshotMode_)
        return;
    if (doc_.needsAutosave())
        doc_.autosave();
}

// Keeps app-state.json in the project folder in step with the open project and its unsaved state.
void MainWindow::syncAppState()
{
    if (screenshotMode_)
        return;
    const bool hasFolder = doc_.hasFolder();
    if (stateFolder_ != (hasFolder ? doc_.folder() : std::filesystem::path())) {
        removeAppState();
        if (hasFolder)
            stateFolder_ = doc_.folder();
    }
    if (!hasFolder)
        return;
    const bool modified = doc_.isModified();
    if (stateModified_.has_value() && *stateModified_ == modified)
        return;
    plynth::AppState state;
    state.process = self_;
    state.modified = modified;
    state.updated = plynth::sessionNow();
    if (plynth::writeAppState(stateFolder_, state).ok())
        stateModified_ = modified;
}

// Removes app-state.json of the folder this window last wrote it in.
void MainWindow::removeAppState()
{
    if (!stateFolder_.empty())
        plynth::removeAppState(stateFolder_, self_);
    stateFolder_.clear();
    stateModified_.reset();
}

// Asks about unsaved changes, then lets the window close.
void MainWindow::closeEvent(QCloseEvent* event)
{
    // The update asked the close questions once already, before it started the installer.
    const QStringList running = runningJobNames();
    if (!closingForInstaller_ && !screenshotMode_ && !running.isEmpty() &&
        !parts::confirmDanger(dialogParent(), tr("Close Plynth"),
                              tr("This work is still running: %1.").arg(running.join(QStringLiteral(", "))) +
                                  QStringLiteral(" ") +
                                  tr("Stop it and close Plynth? A stopped build or export keeps the files of the last good one."),
                              tr("Stop and close"),
                              tr("Stop the running work, end the Blender and editor jobs it started and close the window"),
                              tr("Keep working"))) {
        event->ignore();
        return;
    }
    if (!closingForInstaller_ && !confirmDiscardChanges()) {
        event->ignore();
        return;
    }
    // A project that is still opening is not wanted any more.
    endOpening();
    // Every job is asked to stop now; their workers end Blender and the editor commands and are waited for when
    // the window goes, after it is already hidden.
    windowWork()->stopAll();
    terminal_->shutdown();
    removeAppState();
    windowClosing_ = true;
    for (ToolWindow* window : std::as_const(toolWindows_))
        window->close();
    event->accept();
}

// Shows a themed message dialog with a core sentence or another reason.
void MainWindow::showError(const QString& title, const QString& message)
{
    QMessageBox box(dialogParent());
    box.setIcon(QMessageBox::NoIcon);
    box.setTextFormat(Qt::PlainText);
    box.setWindowTitle(title);
    box.setText(message);
    box.setStandardButtons(QMessageBox::Ok);
    box.button(QMessageBox::Ok)->setToolTip(tr("Close this message"));
    box.exec();
}

// Accepts a drag only when it carries a local file with a plan image extension.
void MainWindow::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->mimeData()->hasUrls() && !doc_.isReadOnly()) {
        for (const QUrl& url : event->mimeData()->urls()) {
            if (url.isLocalFile() && plynth::hasPlanImageExtension(toPath(url.toLocalFile()))) {
                event->acceptProposedAction();
                return;
            }
        }
    }
    event->ignore();
}

// Sets the first dropped file that has a plan image extension as the plan image, or starts a project from it on
// the home screen.
void MainWindow::dropEvent(QDropEvent* event)
{
    for (const QUrl& url : event->mimeData()->urls()) {
        const QString file = url.toLocalFile();
        if (url.isLocalFile() && plynth::hasPlanImageExtension(toPath(file))) {
            event->acceptProposedAction();
            // On the home screen the project behind it is not shown, so the image starts a new project.
            if (pages_->currentWidget() == home_) {
                if (!screenshotMode_)
                    QTimer::singleShot(0, this, [this, file]() { startNewProject(file); });
                return;
            }
            QString error;
            if (!setPlanImage(file, &error))
                showError(tr("Cannot open image"), error);
            return;
        }
    }
    event->ignore();
}

// Maximizes the window, or restores it when it is already maximized.
void MainWindow::toggleMaximized()
{
    if (isMaximized())
        showNormal();
    else
        showMaximized();
}

// Keeps the maximize button icon in step with the window state.
void MainWindow::changeEvent(QEvent* event)
{
    QMainWindow::changeEvent(event);
    // Blender may have been installed or moved while another program had the focus.
    if (event->type() == QEvent::ActivationChange && isActiveWindow())
        forgetSetupCheck();
    if (event->type() == QEvent::WindowStateChange && placeTimer_ != nullptr)
        placeTimer_->start();
    if (event->type() == QEvent::WindowStateChange && titleBar_ != nullptr)
        titleBar_->setMaximized(isMaximized());
}

// Gives the frameless window its Windows snap, shadow and resize behavior once it has a handle.
void MainWindow::showEvent(QShowEvent* event)
{
    QMainWindow::showEvent(event);
    QTimer::singleShot(0, this, &MainWindow::sizeWallView);
    if (!sidePanelSized_) {
        sidePanelSized_ = true;
        QTimer::singleShot(0, this, &MainWindow::applySidePanelWidth);
    }
#ifdef Q_OS_WIN
    if (!nativeFrameReady_) {
        nativeFrameReady_ = true;
        win::enableNativeFrame(*this);
    }
#endif
}

// Passes window messages to the Windows code for hit testing and frame handling.
bool MainWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result)
{
#ifdef Q_OS_WIN
    if (nativeFrameReady_ && titleBar_ != nullptr && win::handleNativeEvent(*this, *titleBar_, message, result))
        return true;
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}

}
