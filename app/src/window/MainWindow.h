#pragma once

#include "tools/Tool.h"
#include "window/BackgroundTask.h"

#include <plynth/core/Build.h>
#include <plynth/core/BuildCheck.h>
#include <plynth/core/Document.h>
#include <plynth/core/EditSession.h>
#include <plynth/core/Export.h>
#include <plynth/core/SetupCheck.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/Pack.h>
#include <plynth/core/PlanObjects.h>
#include <plynth/core/Geometry.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/Render.h>

#include <QEvent>
#include <QHash>
#include <QPair>
#include <QImage>
#include <QKeySequence>
#include <QList>
#include <QMainWindow>
#include <QPointF>
#include <QPointer>
#include <QSize>
#include <QStringList>
#include <QRectF>

#include <deque>
#include <filesystem>
#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <vector>

class QAbstractButton;
class QAction;
class QDialog;
class QCloseEvent;
class QDragEnterEvent;
class QDropEvent;
class QMenu;
class QMoveEvent;
class QResizeEvent;
class QMessageBox;
class QSplitter;
class QStackedWidget;
class QTimer;

namespace plynth::app {

class AssetsPanel;
class MaterialImportQueue;
class MaterialImportScreen;
class MaterialRefresher;
class MaterialsPanel;
class BuildController;
class BuildPanel;
class DocumentBridge;
class FloorFocus;
class FloorTabs;
class ExportController;
class ExportPanel;
class GuideHost;
class HomeScreen;
class OpenGuard;
struct OpenedProject;
class ImportQueue;
class ImportQueueView;
class IntegrationsPanel;
class FabImportDialog;
class StoreImports;
class LibraryHost;
class LibraryWatcher;
class SetupCheckDialog;
class SettingsDialog;
class VariationsDialog;
class StyleDialog;
class ChangeManyDialog;
class ProjectWatcher;
class OutsideJobWatch;
class TerminalDock;
class ReadOnlyBanner;
class TitleBar;
class UpdateBar;
class UpdateController;
class UpdateDialog;
class PlanCanvas;
class OverlayRenderer;
class PreviewView;
class PropertiesPanel;
class Inspector;
class BottomPanel;
class ExportPage;
class TopBar;
class ToolRail;
enum class Step;
class RunningWork;
class TaskStrip;
class Selection;
class StatusBar;
class ToolController;
class ToolWindow;
class WallView;

// The main application window with its own title bar. It owns the one document of the app and
// runs every change through it.
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    QString projectName() const;
    TitleBar* titleBar() const { return titleBar_; }

    // Puts the window where it was left, saved as "main" with the other window places: size, position, screen and
    // maximized. False when there is no saved place or it is on no screen now; the caller then places it.
    bool restorePlace();

    // Screenshot mode: no dialogs, no autosave, nothing written to the project folder.
    void setScreenshotMode(bool on);

    // Open a project folder, replacing the document. No questions asked. On failure the document is unchanged.
    bool openProject(const QString& folder, QString* error);
    // Opens a project folder in the background, as a click on a home screen card does: asks about unsaved changes, then
    // shows the progress. A failure shows its reason.
    void openInBackground(const QString& folder) { openRecent(folder); }
    // For checks only: once the project is open, shows the 3D view, the Export page and the plan one after the other,
    // renames the shown floor and undoes it, with a mark in the speed log before each. The project is not saved.
    void runSpeedTour();
    // For checks only: starts an untitled project whose floor has this image. No undo step.
    bool newFromImage(const QString& path, QString* error);
    // Asks for the name and the location of a new project, creates its folder, saves it there and opens it.
    // With an image, floor 1 starts with it. False when it was cancelled or failed; the open project stays.
    bool startNewProject(const QString& image);
    // For checks only: makes and opens a new project in this folder, named after it, as Create in the New
    // project dialog does. With an image, floor 1 starts with it. False when it cannot.
    bool createProjectForCheck(const QString& folder, const QString& image);
    // For checks only: shows the New project dialog without waiting, with the fields filled when given.
    void showNewProjectDialogForCheck(const QString& name, const QString& location);
    // For checks only: opens the menu of a floor's tab without waiting. False for an unknown floor.
    bool showFloorMenuForCheck(const QString& floorId);
    // For checks only: makes a floor the ground floor as its tab menu does. False for an unknown floor.
    bool setGroundFloorForCheck(const QString& floorId);
    // For checks only: adds a stair of a type such as "ramp" on the shown floor from one place to another in
    // metres, as the Stair tool does, and selects it. False when it was refused.
    bool addStairForCheck(double fromX, double fromY, double toX, double toY, const QString& type);
    // Sets the image of the shown floor with an undoable command.
    bool setPlanImage(const QString& path, QString* error);
    // True when the shown floor has an image that could not be opened.
    bool planImageFailed() const { return imageFailed_; }
    // Asks whether to recover the autosave of the open project, when there is one.
    void offerRecovery();

    void showError(const QString& title, const QString& message);

    // For checks only: activates a tool by name (select, scale, wall, room, detect). False for an unknown name.
    bool activateToolByName(const QString& name);
    // For checks only: drives the plan with mouse events (see MainWindowWallCheck.cpp) and writes a report.
    bool runWallCheck(const QString& spec, const QString& report, const QString& middlePicture);
    // For checks only: shows the floor with this id. False for an unknown id.
    bool showFloor(const QString& id);
    // For checks only: selects the point, wall or room with this id, switching to its floor first. An unknown id selects nothing.
    void selectById(const QString& id);
    // For checks only: turns image alignment of the shown floor on or off, as View > Align plan image.
    void setAlignImage(bool on);
    // For checks only: turns the roof sections of the shown floor on the plan on or off, as View > Roof sections.
    void setRoofSectionsShown(bool on);
    // For checks only: shows the floor of a roof section ("<floor id>:<index>"), turns roof sections on and selects it.
    void selectRoof(const QString& id);
    // For checks only: picks a roof type by id, such as saltbox, for the selected roof section. False when refused.
    bool setRoofType(const QString& typeId);
    // For checks only: View > Show roofs in 3D and View > Cut 3D at the shown floor.
    void setShowRoofs3d(bool on);
    void setCutAtFloor(bool on);
    bool showRoofs3d() const;
    bool cutAtFloor() const;
    // For checks only: sets a parameter of the selected generator item ("diameter=0.5"). False when refused.
    bool setGeneratorParam(const QString& assignment);
    // For checks only: the Catalog menu's Add the sample generators.
    void addSampleGenerators();
    // For checks only: undoes the last change once.
    void undoOnce() { doc_.undo(); }
    // For checks only: chooses the side the wall view is seen from.
    void setWallViewSide(plynth::WallSide side);

    // Picture of the window for screenshots: the setup check, when open, is drawn over a dimmed window. With a
    // picture window set, the picture is of that window alone.
    QImage grabPicture();
    // For checks only: opens the setup check and keeps it open.
    void showSetupCheck(const QString& scrollToTitle = QString());
    // For checks only: shows the pack dialog ("pack", from a check that writes nothing) or the unpack dialog
    // ("unpack") without waiting, so a screenshot includes it.
    void showPackDialogForCheck(const QString& kind);
    // For checks only: once the 3D page has drawn the building, copies the build folder given over the project's
    // build folder and loads it as a finished build does, so a picture shows whether the new building appears.
    void swapBuildForCheck(const QString& buildFolder);
    // For checks only: once the 3D page has drawn the building, flies with the right button held: "look" turns
    // the camera, "move" also holds W and turns the wheel, "frame" then presses F. The status bar says which
    // keys the 3D view took.
    void flyForCheck(const QString& mode);
    // For checks only: true when no setup check is open, or its check has finished.
    bool setupPictureReady();
    // For checks only: queues an import of a file or folder.
    void importFile(const QString& path);
    // For checks only: true when no import was asked for, or its progress row is showing.
    bool importPictureReady() const;
    // Opens the setup check at start when this is the first run, after an update, or a required item blocks.
    void openSetupCheckIfNeeded();
    // Starts the update check of this start once the setup check, when it is open, has closed.
    void startUpdateCheck();
    // For checks only: shows a canned update state (see UpdateController::cannedNames). False for an unknown name.
    bool showUpdateStateForCheck(const QString& name);
    UpdateController* updates() const { return updates_; }

    // For checks only: opens the furniture picker at a place on the plan (metres) and hovers an asset when
    // an id is given. False when there is no scale or no library.
    bool showFurniturePicker(double x, double y, const QString& hoverAsset);

    // The Help window.
    GuideHost* guide() const { return guide_; }

    // Opens one of the app's own windows by name (assets, materials, sources, material-import, export or gallery),
    // or brings it to the front when it is open. False for an unknown name.
    bool openToolWindow(const QString& name);
    ToolWindow* toolWindow(const QString& name) const;
    QStringList toolWindowNames() const;
    // Opens or closes the inspector. With remember, the settings keep the new state.
    void showSidePanel(bool open, bool remember);
    bool sidePanelOpen() const;
    // Shows the Terminal tab of the inspector, or folds the inspector when that tab is already open.
    void toggleTerminal();
    // For checks only: the picture is of the window with this name instead of the main window.
    void setPictureWindow(const QString& name);

    // The regions of the main window, for the check switches.
    TopBar* topBar() const { return topBar_; }
    ToolRail* rail() const { return rail_; }
    Inspector* inspector() const { return inspector_; }
    BottomPanel* bottomPanel() const { return bottomPanel_; }
    // Shows one step of the work: the plan, the 3D view or the Export page.
    void showPage(Step step);
    // For checks only: opens a dialog by name without waiting (scale, room-types, style, variations, change-many,
    // settings, new-project, pack, crash). False when that dialog cannot be shown for a check.
    bool showDialogForCheck(const QString& name);
    // For checks only: the size the app's other windows take when they open, instead of their default size.
    void setScreenshotSize(const QSize& size);
    // For checks only: the panel of the Export window.
    ExportPanel* exportPanel() const { return exportPanel_; }

    // Shows the home screen over the work area. A project that is open stays open behind it.
    void showHome();
    // Shows the work area (plan, panels) again.
    void showWork();
    // Closes the project after the save question and shows the home screen.
    void closeProject();

    // For checks only: shows the Sources window.
    void showIntegrationsTab();
    // For checks only: fills the BlenderKit address field of the Sources window.
    void setBlenderKitAddress(const QString& text);
    // For checks only: opens the Fab import dialog for a zip without waiting for it.
    void showFabImport(const QString& zip);
    // For checks only: "dialog:<asset>" opens Front and top for that asset, "run:<asset>:<x>,<y>,<z>" turns it through
    // the queue, so the Update sizes question follows. The picture waits for the window that opens.
    void turnCheck(const QString& spec);
    bool turnPictureReady() const;
    // For checks only: opens the Lighter copy window for "<asset>", or for "<asset>:wireframe" with the edges shown.
    void lighterCheck(const QString& spec);
    // For checks only: true when no Lighter copy window was asked for, or its models are drawn.
    bool lighterPictureReady() const;
    // For checks only: does what an integration's import button does once this file is chosen. Assets when
    // the integration imports assets, otherwise materials.
    void importIntegrationFile(const QString& integrationId, const QString& file);
    // For checks only: true when the Sources window was not asked for, or its check has ended.
    bool integrationsPictureReady() const;
    // For checks only: shows the Assets window.
    void showAssetsTab();
    // For checks only: selects an asset in the Assets window. False when it is not listed.
    bool selectAsset(const QString& id);
    // For checks only: scrolls the asset details to the category list.
    void showAssetCategories();

    // Opens the Import materials window.
    void showMaterialImport();
    // Shows the Sources window and puts the focus in the BlenderKit address field.
    void importFromBlenderKit();
    // Queues every folder of samples/materials, skipping ids already in the library.
    void addSampleMaterials();
    // Adds every sample model and material with license cc0 and copies the sample shapes and generators, as
    // "plynth samples add" does. Items the library has already are skipped.
    void addSampleItems();
    // Copies a sample project into the projects folder and opens the copy. False when it cannot.
    bool openSampleProject(const QString& id);
    // For checks only: takes a material of an asset into the materials catalog, as its button does.
    void addAssetMaterialForCheck(const QString& assetId, const QString& materialName) { addMaterialFromAsset(assetId, materialName); }
    // For checks only: adds a path to the list of the Import materials window.
    void addMaterialSource(const QString& path);
    // For checks only: true when no material import was asked for, or the queue and the renders are done.
    bool materialsPictureReady() const;
    // For checks only: shows the Materials window.
    void showMaterialsTab();
    // For checks only: selects a material in the Materials window. False when it is not listed.
    bool selectMaterial(const QString& id);
    // For checks only: selects the wall or room a material target such as "w3.outside" names (nothing for a
    // default such as "default.floor"), shows Properties and opens its material picker, hovering a material
    // when an id is given. False when the target is unknown.
    // With pickMaterial, chooses that material at once, as a click would.
    bool showMaterialPicker(const QString& target, const QString& hoverMaterial, const QString& pickMaterial = QString());

    // For checks only: opens the terminal and types the text once the shell has printed something.
    void startTerminalCheck(const QString& text);
    bool terminalPictureReady() const;
    bool terminalFailed() const;
    // Starts a build of the project in memory. Asks to save a project that was never saved.
    void startBuild();
    void beginBuild();
    // Lists the problems a build of the project in memory would have, as "plynth build --check" does, in the
    // Problems tab. Runs no Blender and writes nothing.
    void checkBuild();
    // For checks only: marks build/building.glb as written now, as a new build does, so the last export dates
    // from an older build. Only the file time changes.
    void touchBuildForCheck();
    // For checks only: previews the project's seed in the Variation group of Properties.
    void showVariationPreview();
    // For checks only: shows the plan at 100 percent.
    void setActualSize();
    // For checks only: turns the 3D overlay on the plan on or off.
    void setOverlay3d(bool on);
    // For checks only: shows the Problems tab of the bottom panel.
    void showBuildTab();
    // Starts an export of the last build, or only its quality checks when write is false. Force goes past failed checks.
    void startExport(bool write, bool force);
    // Shows the Export page, or the Export window when the export is in its own window (3 or Ctrl+Shift+X).
    void showExportTab();
    // Opens Build > Make variations. For checks it opens without waiting, so a screenshot shows it.
    void showVariationsDialog(bool wait = true);
    // Opens Edit > Style. For checks it opens without waiting, so a screenshot shows it.
    void showStyleDialog(bool wait = true);
    // Opens Edit > Change many on a kind of part (0 walls, 1 openings, 2 items, 3 rooms). For checks it opens without
    // waiting, so a screenshot shows it.
    void showChangeManyDialog(bool wait = true, int kindIndex = 0);
    // For checks only: selects a room of the shown floor and furnishes it with a preset (empty for the one that suits
    // its type) and a seed, as the Furnish group of Properties does.
    bool furnishRoomForCheck(const QString& roomId, const QString& preset, int seed);
    // Opens File > Settings. For checks it opens without waiting, so a screenshot shows it, and first writes the
    // skill file into skillsFolder when one is given, without asking about a file that is there.
    void showSettingsDialog(bool wait = true, const QString& skillsFolder = QString());
    void showSettingsFolders();
    // For checks only: opens Settings on a page by name (folders, interface, engines or assistant). False for another name.
    bool showSettingsPageForCheck(const QString& name);
    // For checks only: places a light marker of a kind ("ceiling", "wall" or "standing") on the shown floor at a
    // place in metres, as the Light tool does, and selects it. False when it was refused.
    bool addLightForCheck(double x, double y, const QString& kind);
    // For checks only: adds a canopy over an outline in metres with a roof type id on the shown floor, as the
    // Canopy tool does, and selects it. False when it was refused.
    bool addCanopyForCheck(const std::vector<plynth::Vec2>& outline, const QString& roofType);
    // For checks only: adds a slat screen on the left or right face of a wall of the shown floor and selects it.
    bool addSlatScreenForCheck(const QString& wall, const QString& side);
    // For checks only: adds a round shell with its centre and radius in metres on the shown floor and selects it.
    bool addShellForCheck(double x, double y, double radius);
    // For checks only: switches to the Canopy tool and shows an outline being drawn through places in metres.
    bool showCanopyDraftForCheck(const std::vector<plynth::Vec2>& corners);
    // For checks only: adds a light strip on the shown floor as the Light strip tool does and selects it. kind is
    // "cove", "soffit", "edge" with a line in metres, or "step" with a stair id. False when it was refused.
    bool addLightStripForCheck(const QString& kind, const std::vector<plynth::Vec2>& points, const QString& stair);
    // For checks only: shows the Light strip tool in the middle of drawing a line through these points, in metres.
    bool showLightStripDraft(const std::vector<plynth::Vec2>& points);
    // For checks only: adds a deck with an outline of corners in metres on the shown floor, as the Deck tool does,
    // and selects it. False when it was refused.
    bool addDeckForCheck(const QList<QPointF>& corners);
    // For checks only: switches to the Deck tool and shows an outline being drawn, the cursor at its last corner.
    bool showDeckDraft(const QList<QPointF>& corners);
    // For checks only: adds outside steps on the shown floor as a Stair tool drag from one place toward another
    // in metres would, with a rise when one is given, and selects them. False when it was refused.
    bool addStepsForCheck(const QPointF& from, const QPointF& toward, std::optional<double> rise);
    // For checks only: adds a railing of a style ("glass", "posts_rails" and so on) along a line in metres on the
    // shown floor, as the Railing tool does, and selects it. False when it was refused.
    bool addRailingForCheck(const QString& style, const std::vector<plynth::Vec2>& points, bool closed);
    // For checks only: adds railings of a style round the open edges of a deck, as a click with the Railing tool
    // does, and selects the first. False when it was refused.
    bool addDeckRailingsForCheck(const QString& deckId, const QString& style);
    // For checks only: shows the Railing tool in the middle of drawing a line through these points, in metres.
    bool showRailingDraft(const std::vector<plynth::Vec2>& points);
    // For checks only: places a dormer of a type ("gable" or "shed") with its front at a place in metres on the
    // shown floor, as the Dormer tool does, and selects it. False when it was refused.
    bool addDormerForCheck(double x, double y, const QString& type);
    // For checks only: switches to the Dormer tool and shows where a new dormer would go at a place in metres.
    bool showDormerPreview(double x, double y);
    // For checks only: switches to the Site tool in a mode ("path", "fence", "wall", "gate" or "ground") and, with
    // points in metres, shows a line being drawn through them. False when the tool or the mode is not available.
    bool showSiteToolForCheck(const QString& mode, const std::vector<plynth::Vec2>& points);
    // For checks only: adds a site element as the Site tool does and selects it. kind is "path", "driveway",
    // "paving", "lawn", "wall" or "fence", style a railing style for a fence. False when it was refused.
    bool addSiteForCheck(const QString& kind, const QString& style, const std::vector<plynth::Vec2>& points,
                         bool closed);
    // For checks only: puts a gate in the selected fence or boundary wall at a distance along its line, as a click
    // with the Gate mode does, then selects the fence or wall again. False when it was refused.
    bool addGateForCheck(double offset, bool sliding);
    // For checks only: adds a cladding zone from "wall,side,start,end,bottom,top,material", side "right" or "left"
    // and the wall "first-wall" for the plan's first wall, as Add cladding does. False when it was refused.
    bool addCladdingForCheck(const QString& spec);
    // For checks only: sets the fill of an opening from "opening=fill", with fill "none" for the type's own and
    // the opening "first-window" or "first-door" for the first of that type on the shown floor. False when refused.
    bool setOpeningFillForCheck(const QString& spec);
    // For checks only: opens the door and window picker of the selected opening, hovering an asset when given.
    bool showOpeningAssetPicker(const QString& hoverAsset);
    // For checks only: shows the project page of Properties scrolled to the Trim and Variation groups.
    void showProjectFinish();
    // For checks only: shows the 3D page ("3d") or the plan ("plan").
    void showView(const QString& name);
    // For checks only: sets the camera of the 3D page: "three-quarter" or "top".
    void setPreviewCamera(const QString& name);
    // For checks only: true when the 3D page has drawn its model, or is not shown, or has none.
    bool previewPictureReady() const;
    // For checks only: true when the Detect tool is off, or its first detection has finished or failed.
    bool detectionPictureReady() const;

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void changeEvent(QEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void limitMinimumSize();
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;

private:
    void sendPlanMouse(QEvent::Type type, double x, double y, Qt::MouseButton button, Qt::MouseButtons buttons);
    QWidget* dialogParent() const;
    void makeToolWindows();
    void makeSidePanelToggle();
    void keepSectionFolds();
    void makeBottomPanel();
    void applySidePanelWidth();
    void saveSidePanel();
    // Writes whether the bottom panel is open, its height and its tab, except in screenshot mode.
    void saveBottomPanel();
    void saveWindowPlace(const ToolWindow* window);
    void saveMainPlace();
    void toggleMaximized();
    void recordRecent();
    void openRecent(const QString& folder);
    // Opens a project folder on a worker: reads the files and the plan image there, then applies them on the window.
    // Until the project is open, input is held back (OpenGuard), so nothing can change the project that is replaced.
    void openProjectAsync(const QString& folder);
    void openedInBackground(const std::shared_ptr<OpenedProject>& opened, const QString& folder, int ticket);
    void applyOpenedProject(OpenedProject& opened, const QString& folder);
    void runOpenSteps();
    // True, with a line in the status bar, while a project opens.
    bool refuseWhileOpening();
    void cancelOpening();
    void endOpening();
    void buildCatalogMenu();
    void openSetupCheck();
    void buildUpdateActions(QMenu* help);
    void openUpdateDialog();
    void updateUpdateActions();
    QString updateBusyReason() const;
    // The names of every long job of the window that runs now, for the close and update questions.
    QStringList runningJobNames() const;
    void closeForInstaller();
    void importDialog();
    void importDialogFor(const QString& origin);
    void importPaths(const QStringList& paths);
    void importPathsFrom(const QStringList& paths, const QString& origin);
    void materialImportFinished(bool ok, const QString& materialId, const QString& message, bool skipped, bool thumbnailFailed,
                                const QString& origin);
    void addMaterialFromAsset(const QString& assetId, const QString& materialName);
    void queueFinished(int kind, bool ok, const QString& assetId, const QString& message, bool thumbnailFailed,
                       const QString& origin);
    void editRoomTypes();
    void openLibraryFolder();
    void openGeneratorsFolder();
    void roomTypesChanged();
    void reportSave(const plynth::SaveReport& report);
    void buildMenus();
    void newProject();
    bool askNewProject(const QString& baseName, QString* name, QString* folder);
    plynth::Project newProjectContent(const QString& name, const QString& image) const;
    bool createAndOpen(plynth::Project project, const QString& folder);
    bool saveUntitled();
    void openProjectDialog();
    void setImageDialog();
    void setFloorImageDialog(const QString& floorId);
    bool saveDocument();
    bool saveDocumentAs();
    // Asks before leaving a project with unsaved changes. False when the user cancels. keepAutosave leaves the autosave
    // for the caller to remove once the project is really left, so a failed or cancelled open loses nothing.
    bool confirmDiscardChanges(bool keepAutosave = false);
    void onDocumentChanged(unsigned changes);
    void updateTitle();
    void updateActions();
    void updateViewActions();
    void refreshImage();
    void refreshFloorTabs();
    void floorShown();
    void addFloor(bool above, const QString& besideFloor);
    void renameFloor(const QString& floorId);
    void removeFloor(const QString& floorId);
    void copyFloor(const QString& floorId, int count = 0);
    void setGroundFloor(const QString& floorId);
    void stepFloor(int direction);
    void updateAlignAction();
    void refreshOverlay();
    void refreshPreview();
    void applyPreviewRoofOptions();
    void applyLighting();
    void setLightingPart(bool sun, bool on);
    void refreshProblemMarkers();
    void refreshBuilding3d();
    void buildFinished(const plynth::BuildReport& report);
    void assetModelChanged(const QString& assetId, bool lighter);
    void updateBuildUi();
    void loadBuildReport();
    void showProblem(const QString& objectId);
    void openBuildFolder();
    void save3dPicture();
    void showSelectionIn3d(int mode);
    void updateSelectionViewButtons();
    plynth::RenderOptions currentRenderOptions() const;
    void packProjectDialog();
    void unpackProjectDialog();
    void cleanLibraryCacheDialog();
    void unpackChosen(const plynth::UnpackOptions& options);
    BackgroundTask* runTask(const QString& name, BackgroundTask::Work work, std::function<void(bool cancelled)> done,
                            bool canCancel);
    void showWorkProgress(const QString& text, int percent);
    // Shows a step of the running build on the Build log tab, with step N of M and the percent.
    void showBuildStep(const QString& message, int index, int count, int percent);
    // Shows the Build log tab with the log of the last build.
    void showBuildLog();
    // Builds and, when the build ends well, exports, as the Build button's menu asks.
    void startBuildAndExport();
    // Keeps View > Export in own window in step and opens or closes the Export window.
    void exportWindowChosen(bool own);
    void showBuildCheck();
    void forgetSetupCheck();
    const std::string& planFingerprintNow() const;
    plynth::ExportOptionsRead readExportOptionsNow() const;
    const plynth::ExportGroupReview& exportReviewNow();
    void prefetchFloorImages();
    void writeThumbnailInBackground();
    QString overlayKey() const;
    // The question asked when a material render stopped because images are missing, naming them.
    QString missingImagesQuestion(const QStringList& images) const;
    bool buildBlocked(QString* reason) const;
    QString exportNotice(bool* offerBuild) const;
    void exportFinished(const plynth::ExportReport& report);
    void exportAnyway();
    void loadExportReport();
    void updateExportUi();
    void connectExportPanel();
    void openExportFolder();
    void exportSheets(const QString& format);
    void cancelWork();
    bool workRunning() const;
    void outsideJobEnded(const QString& kind, const QString& jobId);
    void showCentreView(bool scene3d);
    void refreshSelection();
    void deleteSelection();
    void copySelection();
    void pasteClipboard();
    void duplicateSelection();
    void selectAllOnFloor();
    void updateClipboardActions();
    // Puts the pasted objects of a finished paste or duplicate in the selection and says what was left out.
    void showPasted(const std::vector<plynth::ObjectRef>& pasted, const std::vector<std::string>& skipped,
                    const QString& verb);
    void updateDeleteAction();
    void updateWallView();
    void sizeWallView();
    void validateSelection();
    void updateToolActions();
    void updateCursorText(const QPointF* scene);
    void syncWatcher();
    bool hasOpenProject() const;
    void applyHomeMenus(bool home);
    void showProjectBuildLog();
    void handleCheck();
    bool reloadFromDisk();
    void reloadOrAsk();
    void updateReadOnlyUi();
    void unlockNow();
    bool decodeImage(const QString& path, QImage* image, QString* error);
    void cacheImage(const QString& path, const QImage& image);
    const QImage* cachedImage(const QString& key);
    void syncAppState();
    void removeAppState();
    void runAutosave();
    QString imageFilter() const;
    QAction* addMenuAction(QMenu* menu, const QString& text, const QString& tip, const QList<QKeySequence>& keys);
    QAction* addViewAction(const QString& text, const QString& tip, const QList<QKeySequence>& keys, void (PlanCanvas::*slot)());

    plynth::Document doc_;
    std::unique_ptr<DocumentBridge> bridge_;
    plynth::ProcessIdentity self_;

    TitleBar* titleBar_ = nullptr;
    FloorFocus* focus_ = nullptr;
    FloorTabs* floorTabs_ = nullptr;
    PlanCanvas* canvas_ = nullptr;
    Selection* selection_ = nullptr;
    ToolController* tools_ = nullptr;
    ToolRail* rail_ = nullptr;
    PropertiesPanel* panel_ = nullptr;
    AssetsPanel* assets_ = nullptr;
    MaterialsPanel* materials_ = nullptr;
    MaterialRefresher* materialRefresher_ = nullptr;
    MaterialImportQueue* materialQueue_ = nullptr;
    MaterialImportScreen* materialImport_ = nullptr;
    bool materialImportAsked_ = false;
    Inspector* inspector_ = nullptr;
    QSplitter* sideSplitter_ = nullptr;
    TopBar* topBar_ = nullptr;
    BottomPanel* bottomPanel_ = nullptr;
    QSplitter* bottomSplitter_ = nullptr;
    QTimer* bottomPanelTimer_ = nullptr;
    ExportPage* exportPage_ = nullptr;
    QPointer<QDialog> checkDialog_;
    QAction* panelAction_ = nullptr;
    QAction* ownExportWindowAction_ = nullptr;
    bool exportAfterBuild_ = false;
    bool exportAfterLink_ = false;
    QString reloadError_;
    QString shownReloadError_;
    bool outsideShown_ = false;
    QString lastLogStep_;
    int buildStepIndex_ = 0;
    int buildStepCount_ = 0;
    QTimer* panelWidthTimer_ = nullptr;
    bool sidePanelSized_ = false;
    QList<ToolWindow*> toolWindows_;
    QString pictureWindow_;
    QSize screenshotSize_;
    QAction* exitAction_ = nullptr;
    LibraryHost* host_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QStackedWidget* centreStack_ = nullptr;
    PreviewView* preview_ = nullptr;
    QAction* view3dAction_ = nullptr;
    BuildController* builder_ = nullptr;
    OverlayRenderer* overlayRenderer_ = nullptr;
    QAction* overlay3dAction_ = nullptr;
    QAction* roofSectionsAction_ = nullptr;
    QAction* showRoofs3dAction_ = nullptr;
    QAction* cutAtFloorAction_ = nullptr;
    QAction* sunAction_ = nullptr;
    QAction* skyAction_ = nullptr;
    QAction* compassAction_ = nullptr;
    QAction* problemsOnPlanAction_ = nullptr;
    BuildPanel* buildPanel_ = nullptr;
    ExportController* exporter_ = nullptr;
    ExportPanel* exportPanel_ = nullptr;
    QAction* exportAction_ = nullptr;
    QAction* checkExportAction_ = nullptr;
    QAction* exportAnywayAction_ = nullptr;
    QAction* exportFolderAction_ = nullptr;
    QAction* sheetsPdfAction_ = nullptr;
    QAction* sheetsSvgAction_ = nullptr;
    std::optional<plynth::ExportReport> exportReport_;
    QString exportError_;
    QAction* buildAction_ = nullptr;
    QAction* checkBuildAction_ = nullptr;
    std::optional<plynth::BuildCheck> buildCheck_;
    QAction* cancelBuildAction_ = nullptr;
    QAction* reportAction_ = nullptr;
    QAction* buildFolderAction_ = nullptr;
    QAction* save3dPictureAction_ = nullptr;
    QPointer<QDialog> checkPackDialog_;
    QPointer<QDialog> checkNewProjectDialog_;
    std::optional<plynth::BuildReport> report_;
    QTimer* buildUiTimer_ = nullptr;
    QString buildProgressText_;
    int buildProgressPercent_ = 0;
    QAction* fitAction_ = nullptr;
    QWidget* work_ = nullptr;
    HomeScreen* home_ = nullptr;
    GuideHost* guide_ = nullptr;
    QAction* homeAction_ = nullptr;
    QAction* closeAction_ = nullptr;
    QAction* packAction_ = nullptr;
    QAction* unpackAction_ = nullptr;
    QAction* terminalAction_ = nullptr;
    // The actions and menus the home screen hid, to show again at work.
    QList<QPointer<QAction>> homeHidden_;
    QAction* importAction_ = nullptr;
    QAction* rescanAction_ = nullptr;
    QAction* rescanMaterialsAction_ = nullptr;
    QAction* importMaterialsAction_ = nullptr;
    QAction* importBlenderKitAction_ = nullptr;
    QAction* importFabAction_ = nullptr;
    QAction* addSamplesAction_ = nullptr;
    QAction* addSampleItemsAction_ = nullptr;
    QAction* addShapesAction_ = nullptr;
    QAction* reloadGeneratorsAction_ = nullptr;
    QAction* addSampleGeneratorsAction_ = nullptr;
    QAction* openGeneratorsAction_ = nullptr;
    ImportQueue* queue_ = nullptr;
    ImportQueueView* queueView_ = nullptr;
    LibraryWatcher* libraryWatcher_ = nullptr;
    QPointer<SetupCheckDialog> setupDialog_;
    QPointer<VariationsDialog> variationsDialog_;
    QPointer<SettingsDialog> settingsDialog_;
    QAction* variationsAction_ = nullptr;
    QAction* styleAction_ = nullptr;
    QAction* changeManyAction_ = nullptr;
    IntegrationsPanel* integrations_ = nullptr;
    StoreImports* storeImports_ = nullptr;
    QPointer<FabImportDialog> fabDialog_;
    bool integrationsAsked_ = false;
    bool importAsked_ = false;
    bool turnAsked_ = false;
    bool lighterAsked_ = false;
    QString setupScrollTo_;
    QSplitter* splitter_ = nullptr;
    WallView* wallView_ = nullptr;
    QAction* wallViewAction_ = nullptr;
    QAction* flipWallViewAction_ = nullptr;
    bool wallViewSized_ = false;
    QAction* toolActions_[kToolCount] = {};
    QAction* alignImageAction_ = nullptr;
    QAction* floorUpAction_ = nullptr;
    QAction* floorDownAction_ = nullptr;
    QAction* acceptDetectionAction_ = nullptr;
    QAction* turnLeftAction_ = nullptr;
    QAction* turnRightAction_ = nullptr;
    QAction* mountAction_ = nullptr;
    QAction* takeOffAction_ = nullptr;
    QAction* mountCeilingAction_ = nullptr;
    QAction* takeOffCeilingAction_ = nullptr;
    QAction* swapAction_ = nullptr;
    QAction* updateSizeAction_ = nullptr;
    QAction* snapGridAction_ = nullptr;
    QAction* deleteAction_ = nullptr;
    QAction* copyAction_ = nullptr;
    QAction* pasteAction_ = nullptr;
    QAction* duplicateAction_ = nullptr;
    QAction* selectAllAction_ = nullptr;
    // The clip this window put on the clipboard last, and where it came from, so a paste on the same floor of the
    // same project can offset the copies.
    QString lastClipText_;
    std::filesystem::path lastClipFolder_;
    StatusBar* statusBar_ = nullptr;
    QTimer* autosaveTimer_ = nullptr;
    ReadOnlyBanner* banner_ = nullptr;
    UpdateController* updates_ = nullptr;
    UpdateBar* updateBar_ = nullptr;
    QPointer<UpdateDialog> updateDialog_;
    QAction* checkUpdatesAction_ = nullptr;
    QAction* updateAction_ = nullptr;
    QAction* updateAtStartAction_ = nullptr;
    bool closingForInstaller_ = false;
    // True once the main window closes, so closing its own windows then does not count as the user's choice.
    bool windowClosing_ = false;
    // True while the Export window choice of the last run is put back, which must not open the window.
    bool restoringExportChoice_ = false;
    ProjectWatcher* watcher_ = nullptr;
    OutsideJobWatch* outsideJob_ = nullptr;
    TerminalDock* terminal_ = nullptr;
    QList<QAction*> viewActions_;
    QAction* newAction_ = nullptr;
    QAction* openAction_ = nullptr;
    QAction* setImageAction_ = nullptr;
    QAction* saveAction_ = nullptr;
    QAction* saveAsAction_ = nullptr;
    QAction* undoAction_ = nullptr;
    QAction* redoAction_ = nullptr;

    QString lastFolder_;
    QString lastAssetFolder_;
    QString shownImageKey_;
    // Decoded plan images by imageKey (path, size and write time), newest first, within kImageCacheBytes.
    struct CachedImage {
        QString key;
        QImage image;
    };
    std::list<CachedImage> imageCache_;
    BackgroundTask* imagePrefetch_ = nullptr;
    // The shared job list from windowWork(), owned by the application.
    RunningWork* runningWork_ = nullptr;
    TaskStrip* taskStrip_ = nullptr;
    // What a build or export refresh reads, kept until the plan, a file or the settings change (issue 180).
    mutable std::optional<std::pair<bool, QString>> setupBlock_;
    mutable std::optional<plynth::SetupReport> setupReport_;
    mutable std::optional<std::string> fingerprint_;
    mutable QString exportOptionsStamp_;
    mutable plynth::ExportOptionsRead exportOptions_;
    QString reviewStamp_;
    plynth::ExportGroupReview review_;
    unsigned planChanges_ = 0;
    // The 3D overlay of each floor by overlayKey, so going back to a floor shows it at once.
    QHash<QString, QPair<QImage, QRectF>> overlayCache_;
    QString overlayPending_;
    QTimer* overlayTimer_ = nullptr;
    QTimer* placeTimer_ = nullptr;
    bool imageFailed_ = false;
    bool screenshotMode_ = false;
    bool recoveryPending_ = false;
    // True from the start of a background open until the last of its steps ran.
    bool opening_ = false;
    OpenGuard* openGuard_ = nullptr;
    QPointer<BackgroundTask> openTask_; // the read that runs, null once its result was taken
    QString openName_;                  // the folder name of the project that opens, for the messages
    int openTicket_ = 0;                // tells the open that is wanted from one that was cancelled
    unsigned openChanges_ = 0;          // planChanges_ when the open started
    QTimer* openStepTimer_ = nullptr;
    // The stamps of the project files as the worker read them, until the watcher took them over.
    std::optional<QString> openedStamp_;
    // The folder of the project the last build and the last export were started for.
    std::filesystem::path builtProject_;
    std::filesystem::path exportedProject_;
    // What the worker read while a project opened, used once by the refresh that follows the open.
    std::optional<plynth::BuildReportRead> prefetchedBuild_;
    std::optional<plynth::ExportReportRead> prefetchedExport_;
    std::optional<std::string> prefetchedFingerprint_;
    bool deferHeavy_ = false;
    std::deque<std::function<void()>> openSteps_;
    bool swapPending_ = false;
    bool flyPending_ = false;
    bool reloadPending_ = false;
    bool asking_ = false;
    bool nativeFrameReady_ = false;

    std::filesystem::path stateFolder_;
    std::optional<bool> stateModified_;
};

}
