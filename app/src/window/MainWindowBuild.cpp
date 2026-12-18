#include "MainWindow.h"

#include "document/FloorFocus.h"

#include "TopBar.h"
#include "bottom/BottomPanel.h"
#include "StatusBar.h"
#include "building/BuildController.h"
#include "building/BuildPanel.h"
#include "building/ExportController.h"
#include "building/OutsideJobWatch.h"
#include "panels/ExportPanel.h"
#include "canvas/PlanCanvas.h"
#include "dialogs/Prompts.h"
#include "widgets/ProgressLine.h"
#include "catalog/LibraryHost.h"
#include "preview/OverlayRenderer.h"
#include "preview/GraphicsProbe.h"
#include "preview/PreviewView.h"
#include "preview/RenderHost.h"
#include "window/RunningWork.h"
#include "window/TaskStrip.h"

#include <plynth/core/PlanView.h>
#include <plynth/core/Blender.h>
#include <plynth/core/BuildCheck.h>
#include <plynth/core/BuildJob.h>
#include <plynth/core/OpenInBlender.h>
#include <plynth/core/Render.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/Shells.h>
#include <plynth/core/SetupCheck.h>

#include <QAction>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFileDialog>
#include <QMessageBox>
#include <QProcess>
#include <QTimer>
#include <QUrl>

#include <chrono>
#include <future>

#include <algorithm>
#include <memory>

namespace plynth::app {

namespace {

// Where a problem about a shell or one of its openings is: the centre of the shell. Core's problemPosition does not
// know shells, so this covers them.
std::optional<plynth::Vec2> shellProblemPosition(const plynth::Plan& plan, const plynth::BuildProblem& problem)
{
    for (const plynth::Floor& floor : plan.floors)
        for (const plynth::Shell& shell : floor.shells) {
            bool named = shell.id == problem.object;
            for (const plynth::ShellOpening& opening : shell.openings)
                named = named || opening.id == problem.object;
            if (!named)
                continue;
            std::vector<plynth::Vec2> ring;
            for (const plynth::PlanXY& p : shell.outline)
                ring.push_back(plynth::Vec2{p.x, p.y});
            return plynth::shellCentre(ring);
        }
    return std::nullopt;
}

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

}

// True when a required item of the setup check blocks building, with the sentence that says what to do. The answer
// is kept until the settings change or the window gets the focus back, because the check searches for Blender.
bool MainWindow::buildBlocked(QString* reason) const
{
    if (!setupBlock_) {
        std::pair<bool, QString> found{false, QString()};
        const plynth::SetupReport quick =
            plynth::quickSetupCheck(host_->settings(), host_->settingsExisted(), appGraphics());
        for (const plynth::SetupItem& item : quick.items)
            if (item.blocks()) {
                found = {true, fromCore(item.name) + QStringLiteral(": ") +
                                   fromCore(item.action.empty() ? item.detail : item.action)};
                break;
            }
        setupBlock_ = found;
        setupReport_ = quick;
    }
    if (setupBlock_->first && reason != nullptr)
        *reason = setupBlock_->second;
    return setupBlock_->first;
}

// Forgets the kept setup check answer, so the next refresh asks again.
void MainWindow::forgetSetupCheck()
{
    setupBlock_.reset();
    setupReport_.reset();
}

// The fingerprint of the plan in memory, worked out once for each change of the document.
const std::string& MainWindow::planFingerprintNow() const
{
    if (!fingerprint_)
        fingerprint_ = plynth::planFingerprint(doc_.project());
    return *fingerprint_;
}

// Keeps a build or export step for the top bar's chip. The full refresh of the chip, the Problems tab and the
// Export page waits until the steps have been quiet for a moment (issue 180).
void MainWindow::showWorkProgress(const QString& text, int percent)
{
    const bool newStep = text != buildProgressText_;
    buildProgressText_ = text;
    buildProgressPercent_ = percent;
    if (newStep)
        buildUiTimer_->start();
}

// Shows a step of the running build on the Build log tab: a new step adds its line, and the progress line under
// the log shows the step, step N of M and the percent.
void MainWindow::showBuildStep(const QString& message, int index, int count, int percent)
{
    buildStepIndex_ = index;
    buildStepCount_ = count;
    if (message != lastLogStep_) {
        lastLogStep_ = message;
        bottomPanel_->appendLogLine(message);
    }
    bottomPanel_->showBuildProgress(message, index, count, percent);
}

// Shows the Build log tab with the log of the last build.
void MainWindow::showBuildLog()
{
    showWork();
    showProjectBuildLog();
    bottomPanel_->open(BottomPanel::Tab::BuildLog);
}

// Builds the project and, when the build ends well, exports it as Build > Export does.
void MainWindow::startBuildAndExport()
{
    beginBuild(false);
    exportAfterBuild_ = builder_->running();
}

// Runs work on a worker thread with a row in the task strip that shows its progress, and a Cancel button when
// canCancel is set. done runs on the window's thread when it has ended. Null when a task of this name runs.
BackgroundTask* MainWindow::runTask(const QString& name, BackgroundTask::Work work,
                                    std::function<void(bool cancelled)> done, bool canCancel)
{
    if (taskStrip_->runs(name)) {
        statusBar_->showMessage(tr("%1 is already running.").arg(name));
        return nullptr;
    }
    auto* task = new BackgroundTask(runningWork_, name, this);
    taskStrip_->add(task, name, canCancel);
    connect(task, &BackgroundTask::finished, this, [task, done = std::move(done)](const QVariant&, bool cancelled) {
        if (done)
            done(cancelled);
        task->deleteLater();
    });
    if (!task->start(std::move(work))) {
        delete task;
        return nullptr;
    }
    return task;
}

// Starts a build of the project as it is in memory. Only the floors that changed are made again when that is safe.
void MainWindow::startBuild()
{
    beginBuild(false);
}

// Starts a build that makes everything again.
void MainWindow::startFullBuild()
{
    beginBuild(true);
}

// Starts a build that makes everything again and keeps nothing from earlier builds.
void MainWindow::startScratchBuild()
{
    beginBuild(true, false);
}

// Starts a build of the project as it is in memory, of everything when full is true, without the kept results of
// earlier builds when reuse is false.
void MainWindow::beginBuild(bool full, bool reuse)
{
    if (workRunning()) {
        if (exportPanel_->linkBusy())
            statusBar_->showMessage(tr("The Unreal Engine update is running. Build when it ends."), false);
        return;
    }
    forgetSetupCheck();
    QString reason;
    if (buildBlocked(&reason)) {
        statusBar_->showMessage(reason);
        if (!screenshotMode_)
            openSetupCheck();
        return;
    }
    if (!doc_.hasFolder()) {
        if (screenshotMode_) {
            statusBar_->showMessage(tr("Save the project before building."));
            return;
        }
        if (!parts::confirmAction(dialogParent(), tr("Build"), tr("The project has to be saved before it can be built. Save it now?"),
                                  tr("Save"), tr("Save the project, then build it")) ||
            !saveDocumentAs() || !doc_.hasFolder())
            return;
    }
    plynth::BuildRequest request;
    request.projectFolder = doc_.folder();
    request.project = doc_.project();
    request.full = full;
    request.reuse = reuse;
    request.engine = host_->settings().buildEngine;
    if (host_->hasLibrary())
        request.library = host_->paths();
    buildProgressText_ = tr("Starting");
    buildProgressPercent_ = 0;
    buildStepIndex_ = 0;
    buildStepCount_ = 0;
    lastLogStep_.clear();
    builder_->start(std::move(request), host_->settings());
    if (builder_->running()) {
        bottomPanel_->clearLog();
        bottomPanel_->setBuildCancel([this]() { cancelWork(); });
        bottomPanel_->showBuildProgress(buildProgressText_, 0, 0, -1);
    }
    updateBuildUi();
}

// Runs core's build check on the project in memory with the open library, keeps what it found and shows it in the
// Problems tab. A project never saved can be checked too.
void MainWindow::checkBuild()
{
    std::optional<plynth::LibraryPaths> library;
    if (host_->hasLibrary())
        library = host_->paths();
    auto result = std::make_shared<plynth::BuildCheck>();
    const plynth::Project project = doc_.project();
    runTask(
        tr("Check build"),
        [result, project, library](std::stop_token, const std::function<void(const QString&, int)>& progress) {
            progress(tr("Looking for problems"), -1);
            *result = plynth::checkBuild(project, library);
            return QVariant(true);
        },
        [this, result](bool) {
            buildCheck_ = *result;
            showBuildCheck();
        },
        false);
}

// Says what the build check found and shows it in the Problems tab.
void MainWindow::showBuildCheck()
{
    if (!buildCheck_)
        return;
    if (!buildCheck_->status.ok())
        statusBar_->showMessage(fromCore(buildCheck_->status.message));
    else if (buildCheck_->problems.empty())
        statusBar_->showMessage(tr("Check build found no problems."), false);
    else
        statusBar_->showMessage(tr("Check build found problems. Errors: %1. Warnings: %2. See the Problems tab.")
                                    .arg(buildCheck_->errors)
                                    .arg(buildCheck_->warnings),
                                buildCheck_->errors > 0);
    updateBuildUi();
    showWork();
    bottomPanel_->open(BottomPanel::Tab::Problems);
}

// For checks only: gives building.blend the time of now and reads the reports again.
void MainWindow::touchBuildForCheck()
{
    if (!doc_.hasFolder())
        return;
    std::error_code ignored;
    const std::filesystem::path blend = plynth::buildFolder(doc_.folder()) / "building.blend";
    if (std::filesystem::exists(blend, ignored))
        std::filesystem::last_write_time(blend, std::filesystem::file_time_type::clock::now(), ignored);
    loadBuildReport();
    loadExportReport();
}

// Takes the finished build: keeps its report, opens the 3D page on a good build and loads the new FBX.
void MainWindow::buildFinished(const plynth::BuildReport& report)
{
    const bool exportNext = exportAfterBuild_ && report.status.ok();
    exportAfterBuild_ = false;
    bottomPanel_->setBuildCancel({});
    bottomPanel_->endBuildProgress();
    showProjectBuildLog();
    if (report.status.code == plynth::ErrorCode::Cancelled) {
        statusBar_->showMessage(tr("The build was cancelled. The last building stays as it was."), false);
    } else {
        report_ = report;
        if (!report.status.ok())
            statusBar_->showMessage(fromCore(report.status.message));
    }
    updateBuildUi();
    if (report.status.ok()) {
        refreshPreview();
        showCentreView(true);
        // A screenshot writes nothing, so it never updates Unreal.
        if (!screenshotMode_)
            exportPanel_->syncLinksAfterBuild();
    }
    // A build refused because another program holds the lock leaves that job to be followed.
    outsideJob_->recheck();
    // The sync after the build holds the project's build lock, so the export waits for it to end.
    if (exportNext && exportPanel_->linkBusy())
        exportAfterLink_ = true;
    else if (exportNext)
        startExport(true, false);
}

// True while the app's own build or export runs, or one started by another program on this project.
bool MainWindow::workRunning() const
{
    return (builder_ != nullptr && builder_->running()) || (exporter_ != nullptr && exporter_->running()) ||
           (outsideJob_ != nullptr && outsideJob_->active()) || (exportPanel_ != nullptr && exportPanel_->linkBusy());
}

// Takes the end of a build or an export another program ran: reads its report and shows it like the app's own.
void MainWindow::outsideJobEnded(const QString& kind, const QString& jobId)
{
    const QString lastBuild = report_ ? fromCore(report_->jobId) : QString();
    if (kind != QStringLiteral("export")) {
        refreshPreview();
        showProjectBuildLog();
        const QString newBuild = report_ ? fromCore(report_->jobId) : QString();
        const bool fresh = report_ && (jobId.isEmpty() ? newBuild != lastBuild : newBuild == jobId);
        if (fresh && report_->status.ok()) {
            statusBar_->showMessage(tr("Built from the command line."), false);
            showCentreView(true);
        } else if (fresh) {
            statusBar_->showMessage(fromCore(report_->status.message));
        } else if (kind == QStringLiteral("build")) {
            statusBar_->showMessage(tr("The build from the command line stopped before it finished. The last building stays as it was."), false);
        }
    }
    if (kind != QStringLiteral("build")) {
        const QString lastExport = exportReport_ ? fromCore(exportReport_->jobId) : QString();
        loadExportReport();
        const QString newExport = exportReport_ ? fromCore(exportReport_->jobId) : QString();
        const bool fresh = exportReport_ && (jobId.isEmpty() ? newExport != lastExport : newExport == jobId);
        if (fresh && exportReport_->status.ok())
            statusBar_->showMessage(exportReport_->exported ? tr("Exported from the command line. The files are in the export folder.")
                                                            : tr("The export checks from the command line ended. Nothing was written."),
                                    false);
        else if (fresh)
            statusBar_->showMessage(fromCore(exportReport_->status.message));
        else if (kind == QStringLiteral("export"))
            statusBar_->showMessage(tr("The export from the command line stopped before it finished. The last export stays as it was."), false);
    }
    updateBuildUi();
}

// Waits until the 3D page has drawn the building, then copies the other build in and loads it like a build.
void MainWindow::swapBuildForCheck(const QString& buildFolder)
{
    if (!doc_.hasFolder())
        return;
    swapPending_ = true;
    auto* timer = new QTimer(this);
    timer->setInterval(200);
    connect(timer, &QTimer::timeout, this, [this, timer, buildFolder]() {
        if (!preview_->hasModel() || !preview_->pictureReady())
            return;
        timer->stop();
        timer->deleteLater();
        std::error_code ignored;
        std::filesystem::copy(buildFolder.toStdWString(), doc_.folder() / std::string(plynth::kBuildFolderName),
                              std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing,
                              ignored);
        swapPending_ = false;
        refreshPreview();
    });
    timer->start();
}

// Sends the 3D view the mouse and keys of a short flight, one step at a time, as a person would.
void MainWindow::flyForCheck(const QString& mode)
{
    flyPending_ = true;
    auto* timer = new QTimer(this);
    timer->setInterval(40);
    auto step = std::make_shared<int>(0);
    auto taken = std::make_shared<QStringList>();
    connect(timer, &QTimer::timeout, this, [this, timer, mode, step, taken]() {
        ModelView* view = preview_->scene();
        if (*step == 0 && (view == nullptr || !preview_->hasModel() || !preview_->pictureReady()))
            return;
        const QPointF centre(view->width() / 2.0, view->height() / 2.0);
        const auto mouse = [view](QEvent::Type type, const QPointF& at, Qt::MouseButton button, Qt::MouseButtons held) {
            QMouseEvent event(type, at, view->mapToGlobal(at), button, held, Qt::NoModifier);
            QCoreApplication::sendEvent(view, &event);
        };
        // A key goes first through the shortcut check, as QApplication does, and only reaches the view when it is taken.
        const auto key = [view, taken](QEvent::Type type, Qt::Key code, const QString& text) {
            if (type == QEvent::KeyPress) {
                QKeyEvent check(QEvent::ShortcutOverride, code, Qt::NoModifier, text);
                QCoreApplication::sendEvent(view, &check);
                if (!check.isAccepted())
                    return;
                taken->append(text.toUpper());
            }
            QKeyEvent event(type, code, Qt::NoModifier, text);
            QCoreApplication::sendEvent(view, &event);
        };
        const int now = (*step)++;
        const int lookEnd = 8;
        const int moveEnd = mode == QStringLiteral("look") ? lookEnd : lookEnd + 20;
        const double turn = mode == QStringLiteral("look") ? 20.0 : 3.0;
        if (now == 0) {
            view->setFocus();
            mouse(QEvent::MouseButtonPress, centre, Qt::RightButton, Qt::RightButton);
        } else if (now <= lookEnd) {
            mouse(QEvent::MouseMove, centre + QPointF(-turn * now, -turn * now / 4), Qt::NoButton, Qt::RightButton);
        } else if (now == lookEnd + 1 && moveEnd > lookEnd) {
            key(QEvent::KeyPress, Qt::Key_W, QStringLiteral("w"));
        } else if (now == moveEnd - 2) {
            QWheelEvent wheel(centre, view->mapToGlobal(centre), QPoint(), QPoint(0, 240), Qt::RightButton, Qt::NoModifier,
                              Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(view, &wheel);
        } else if (now == moveEnd) {
            if (moveEnd > lookEnd)
                key(QEvent::KeyRelease, Qt::Key_W, QStringLiteral("w"));
            mouse(QEvent::MouseButtonRelease, centre + QPointF(-turn * lookEnd, -turn * lookEnd / 4), Qt::RightButton, Qt::NoButton);
            if (mode == QStringLiteral("frame")) {
                key(QEvent::KeyPress, Qt::Key_F, QStringLiteral("f"));
                key(QEvent::KeyRelease, Qt::Key_F, QStringLiteral("f"));
            }
        } else if (now > moveEnd + 4) {
            timer->stop();
            timer->deleteLater();
            statusBar_->showMessage(QStringLiteral("Keys the 3D view took: %1").arg(taken->join(QStringLiteral(", "))), false);
            flyPending_ = false;
        }
    });
    timer->start();
}

// Reads build/build.json of the open project, if there is one.
void MainWindow::loadBuildReport()
{
    report_.reset();
    if (doc_.hasFolder()) {
        const plynth::BuildReportRead read = plynth::readBuildReport(doc_.folder());
        if (read.status.ok())
            report_ = read.report;
    }
    updateBuildUi();
}

// Shows the state of the last build and of the Build button in the bars, the menu and the Problems tab.
void MainWindow::updateBuildUi()
{
    const bool outside = outsideJob_ != nullptr && outsideJob_->active();
    const bool running = workRunning();
    const bool stale = report_ && report_->status.ok() && doc_.hasFolder() &&
                       planFingerprintNow() != report_->planFingerprint;
    const QString outsideKind = outside ? outsideJob_->kind() : QString();
    if (outside) {
        // A build or export started from the command line shows its progress on the Build log tab too.
        const QString what = outsideKind == QStringLiteral("export") ? tr("Exporting from the command line")
                             : outsideKind == QStringLiteral("build") ? tr("Building from the command line")
                                                                       : tr("A build or an export runs from the command line");
        const QString message = outsideJob_->message();
        bottomPanel_->showBuildProgress(message.isEmpty() ? what : tr("%1: %2").arg(what, message), 0, 0,
                                        outsideJob_->percent());
        bottomPanel_->setBuildCancel([this]() { cancelWork(); });
        outsideShown_ = true;
    } else if (outsideShown_) {
        outsideShown_ = false;
        bottomPanel_->setBuildCancel({});
        bottomPanel_->endBuildProgress();
    }
    TopBar::BuildState state;
    state.problems = report_ ? report_->errorCount() + report_->warningCount() : 0;
    state.canCancel = running || outside;
    if (outside || running) {
        state.kind = TopBar::BuildState::Kind::Building;
        const bool linkOnly = !outside && !builder_->running() && !exporter_->running();
        state.percent = outside ? outsideJob_->percent() : (linkOnly ? -1 : buildProgressPercent_);
        state.step = outside ? outsideJob_->message() : (linkOnly ? tr("Updating Unreal Engine") : buildProgressText_);
        state.index = outside ? 0 : buildStepIndex_;
        state.count = outside ? 0 : buildStepCount_;
    } else if (!report_) {
        state.kind = TopBar::BuildState::Kind::NotBuilt;
    } else if (!report_->status.ok()) {
        state.kind = TopBar::BuildState::Kind::Failed;
    } else if (stale) {
        state.kind = TopBar::BuildState::Kind::Outdated;
    } else {
        state.kind = TopBar::BuildState::Kind::Built;
        state.time = QDateTime::fromSecsSinceEpoch(report_->startedAt.time_since_epoch().count())
                         .toLocalTime()
                         .toString(QStringLiteral("HH:mm"));
    }
    QString reason;
    const bool blocked = buildBlocked(&reason);
    state.buildTip = outside   ? tr("A build or an export runs from the command line. Build when it ends")
                     : blocked ? tr("Open the setup check: %1").arg(reason)
                               : tr("Build the building in Blender (Ctrl+B)");
    topBar_->setBuildState(state);
    bottomPanel_->setProblemCount(state.problems);
    statusBar_->setProblemCount(state.problems);
    buildAction_->setEnabled(!running);
    buildEverythingAction_->setEnabled(!running);
    buildScratchAction_->setEnabled(!running);
    cancelBuildAction_->setEnabled(running);
    const bool files = report_ && !report_->blendFile.empty();
    buildFolderAction_->setEnabled(doc_.hasFolder());
    if (variationsAction_ != nullptr)
        variationsAction_->setEnabled(doc_.hasFolder() && !running);
    openBlenderAction_->setEnabled(doc_.hasFolder());
    save3dPictureAction_->setEnabled(files && !running);
    updateSelectionViewButtons();
    const bool checkStale = buildCheck_ && planFingerprintNow() != buildCheck_->planFingerprint;
    buildPanel_->setResults(report_ ? &*report_ : nullptr, stale, buildCheck_ ? &*buildCheck_ : nullptr, checkStale);
    updateExportUi();
    refreshProblemMarkers();
}

// Gives the plan one marker for each problem of the last build that has a place on the shown floor.
void MainWindow::refreshProblemMarkers()
{
    QVector<ProblemMarker> markers;
    const std::optional<double> ppm = plynth::viewPixelsPerMetre(doc_.plan());
    if (report_ && ppm.has_value() && focus_->floor() != nullptr) {
        const plynth::Floor& shown = *focus_->floor();
        for (const plynth::BuildProblem& problem : report_->problems) {
            if (!problem.floor.empty() && problem.floor != shown.id)
                continue;
            std::optional<plynth::Vec2> at = plynth::problemPosition(doc_.plan(), problem);
            if (!at.has_value())
                at = shellProblemPosition(doc_.plan(), problem);
            if (!at.has_value())
                continue;
            ProblemMarker marker;
            marker.position = QPointF(at->x * *ppm, at->y * *ppm);
            marker.error = problem.severity == plynth::BuildSeverity::Error;
            marker.tip = fromCore(problem.message);
            markers.append(marker);
        }
    }
    canvas_->setProblems(markers);
}

// The key of the overlay picture of the shown floor: the built FBX with its size and write time, the floor, the
// plan scale and the plan's fingerprint, so an edit of the plan never shows a picture kept from before it. Empty
// when there is nothing to draw.
QString MainWindow::overlayKey() const
{
    std::error_code ignored;
    const std::filesystem::path fbx = preview_->fbxPath();
    const std::optional<double> ppm = plynth::viewPixelsPerMetre(doc_.plan());
    if (fbx.empty() || !std::filesystem::exists(fbx, ignored) || !ppm.has_value())
        return QString();
    const QFileInfo info(QString::fromStdWString(fbx.wstring()));
    return info.absoluteFilePath() + QLatin1Char('|') + QString::number(info.size()) + QLatin1Char('|') +
           QString::number(info.lastModified().toMSecsSinceEpoch()) + QLatin1Char('|') + focus_->floorId() +
           QLatin1Char('|') + QString::number(*ppm, 'g', 17) + QLatin1Char('|') +
           QString::fromStdString(planFingerprintNow());
}

// Draws the building from above for the plan overlay, when the overlay is on and there is a built FBX. A floor
// drawn before shows its kept picture at once.
void MainWindow::refreshBuilding3d()
{
    overlayTimer_->stop();
    if (!overlay3dAction_->isChecked())
        return;
    const QString key = overlayKey();
    if (key.isEmpty()) {
        canvas_->setBuilding3d(QImage(), QRectF());
        return;
    }
    const auto kept = overlayCache_.constFind(key);
    if (kept != overlayCache_.constEnd()) {
        canvas_->setBuilding3d(kept->first, kept->second);
        canvas_->setBuilding3dShown(true);
        return;
    }
    overlayPending_ = key;
    const std::filesystem::path fbx = preview_->fbxPath();
    overlayRenderer_->render(QUrl::fromLocalFile(QString::fromStdWString(fbx.wstring())), doc_.plan(),
                             *plynth::viewPixelsPerMetre(doc_.plan()), focus_->floorId());
}

// For checks only: shows the plan at 100 percent.
void MainWindow::setActualSize()
{
    canvas_->actualSize();
}

// For checks only: turns the overlay on or off.
void MainWindow::setOverlay3d(bool on)
{
    overlay3dAction_->setChecked(on);
}

// Opens the Plan page, selects the object of a problem and centres the plan on it. A floor id only switches to that
// floor, and a roof entry switches to its floor and selects its section.
void MainWindow::showProblem(const QString& objectId)
{
    showCentreView(false);
    const std::string key = objectId.toStdString();
    if (plynth::findFloor(doc_.plan(), key) != nullptr) {
        selection_->clear();
        showFloor(objectId);
        return;
    }
    if (const plynth::RoofSection* entry = plynth::findRoofSection(doc_.plan(), key)) {
        showFloor(fromCore(entry->floor));
        for (const plynth::RoofArea& area : plynth::roofAreasOf(doc_.plan(), entry->floor))
            if (area.section == key) {
                roofSectionsAction_->setChecked(true);
                selection_->set(SelectionKind::RoofSection, QStringLiteral("%1:%2").arg(fromCore(area.floor)).arg(area.index));
                break;
            }
        if (const std::optional<double> ppm = plynth::viewPixelsPerMetre(doc_.plan()))
            canvas_->centerOn(QPointF(entry->x * *ppm, entry->y * *ppm));
        return;
    }
    selectById(objectId);
    const std::optional<double> ppm = plynth::viewPixelsPerMetre(doc_.plan());
    if (!ppm.has_value())
        return;
    plynth::BuildProblem problem;
    problem.object = objectId.toStdString();
    std::optional<plynth::Vec2> at = plynth::problemPosition(doc_.plan(), problem);
    if (!at.has_value())
        at = shellProblemPosition(doc_.plan(), problem);
    if (at.has_value())
        canvas_->centerOn(QPointF(at->x * *ppm, at->y * *ppm));
}

// Opens the build folder of the project in Explorer.
void MainWindow::openBuildFolder()
{
    if (!doc_.hasFolder())
        return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(plynth::buildFolder(doc_.folder()).wstring())));
}

// The render options of the 3D page: its named view, roofs and cut.
plynth::RenderOptions MainWindow::currentRenderOptions() const
{
    plynth::RenderOptions options;
    options.view = preview_->preset() == ModelView::Preset::Top ? plynth::RenderView::Top : plynth::RenderView::ThreeQuarter;
    options.showRoofs = showRoofs3d();
    if (cutAtFloor() && !focus_->floorId().isEmpty())
        options.cutFloor = focus_->floorId().toStdString();
    return options;
}

// Turns the three selection buttons of the 3D page on for what the plan selection allows.
void MainWindow::updateSelectionViewButtons()
{
    if (preview_ == nullptr)
        return;
    const SelectionKind kind = selection_->kind();
    const bool built = report_ && !report_->blendFile.empty();
    preview_->setSelectionChoices(built && (kind == SelectionKind::Item || kind == SelectionKind::Opening),
                                  built && kind == SelectionKind::Room, built && kind == SelectionKind::Item);
}

// Puts the 3D page's camera where core's render would for the selection: 0 frames an item or opening, 1 stands in
// a room, 2 shows one item alone. The plan it draws is the last build, as in the picture.
void MainWindow::showSelectionIn3d(int mode)
{
    if (!doc_.hasFolder() || selection_->isEmpty())
        return;
    plynth::RenderOptions options = currentRenderOptions();
    // The camera fits the page's own shape, so the picture on the page frames the same way as the saved one.
    if (const ModelView* scene = preview_->scene()) {
        options.width = std::clamp(scene->width(), plynth::kMinRenderSide, plynth::kMaxRenderSide);
        options.height = std::clamp(scene->height(), plynth::kMinRenderSide, plynth::kMaxRenderSide);
    }
    const std::string id = selection_->id().toStdString();
    if (mode == 0)
        options.frame = id;
    else if (mode == 1)
        options.inside = plynth::RenderInside{id, std::nullopt, std::nullopt, plynth::kDefaultEyeHeight};
    else
        options.isolate = id;
    const plynth::RenderPlan plan = plynth::prepareRender(doc_.folder(), doc_.project(), options);
    if (!plan.status.ok()) {
        statusBar_->showMessage(fromCore(plan.status.message));
        preview_->clearSelectionView();
        return;
    }
    preview_->showSelectionView(options, plan);
}

// Saves a picture of the last build as the 3D page shows it: its camera, roofs and cut. It goes through the same
// render as "plynth render", so both give the same picture for the same view.
void MainWindow::save3dPicture()
{
    if (!doc_.hasFolder())
        return;
    plynth::RenderOptions options = currentRenderOptions();
    if (const auto& chosen = preview_->selectionViewOptions()) {
        options.target = chosen->target;
        options.frame = chosen->frame;
        options.inside = chosen->inside;
        options.isolate = chosen->isolate;
        options.fieldOfView = chosen->fieldOfView;
    }
    const std::filesystem::path suggested = doc_.folder() / std::string(plynth::kRendersFolderName) /
                                            (std::string(plynth::renderViewName(options.view)) + ".png");
    const QString file = QFileDialog::getSaveFileName(dialogParent(), tr("Save 3D picture"),
                                                      QString::fromStdWString(suggested.wstring()),
                                                      tr("PNG pictures (*.png)"));
    if (file.isEmpty())
        return;
    options.out = std::filesystem::path(file.toStdWString());
    // The render runs on a worker. Each picture it asks for is drawn by a hidden 3D view on this thread while the
    // window keeps working, and the worker waits for it (issue 179).
    auto report = std::make_shared<plynth::RenderReport>();
    const std::filesystem::path folder = doc_.folder();
    const plynth::Project project = doc_.project();
    // The worker posts each shot to this window. The window outlives the worker: closing it stops and joins the task
    // before the window is gone.
    MainWindow* window = this;
    runTask(
        tr("Save 3D picture"),
        [report, folder, project, options, window](std::stop_token stop,
                                                   const std::function<void(const QString&, int)>& progress) {
            progress(tr("Drawing the picture"), -1);
            const plynth::SceneRenderer renderer = [window](const plynth::RenderShot& shot, std::stop_token shotStop) {
                auto plan = std::make_shared<plynth::RenderPlan>(shot.plan);
                auto answer = std::make_shared<std::promise<plynth::Status>>();
                std::future<plynth::Status> future = answer->get_future();
                const std::filesystem::path png = shot.temporaryPng;
                const std::chrono::seconds timeout = shot.timeout;
                const bool sent = QMetaObject::invokeMethod(
                    window,
                    [window, plan, png, timeout, shotStop, answer]() {
                        startShot(plynth::RenderShot{*plan, png, timeout}, shotStop, window,
                                  [answer, plan](const plynth::Status& status) { answer->set_value(status); });
                    },
                    Qt::QueuedConnection);
                if (!sent)
                    return plynth::fail(plynth::ErrorCode::Cancelled, "The render was stopped.");
                // The shot checks the stop token itself and answers soon after a stop. The wait still ends about two
                // seconds after a stop, because a closing window may never draw the shot.
                int waitsAfterStop = 0;
                while (future.wait_for(std::chrono::milliseconds(50)) != std::future_status::ready) {
                    if (shotStop.stop_requested() && ++waitsAfterStop > 40)
                        return plynth::fail(plynth::ErrorCode::Cancelled, "The render was stopped.");
                }
                return future.get();
            };
            *report = plynth::renderBuilding(folder, project, options, renderer, stop);
            return QVariant(true);
        },
        [this, report](bool) {
            if (report->status.code == plynth::ErrorCode::Cancelled) {
                statusBar_->showMessage(tr("Save 3D picture was cancelled. Nothing was written."), false);
                return;
            }
            if (!report->status.ok()) {
                showError(tr("Save 3D picture"), fromCore(report->status.message));
                return;
            }
            const QString shown = QString::fromStdWString(report->file.wstring());
            if (report->current)
                statusBar_->showMessage(tr("Saved the 3D picture %1").arg(shown), false);
            else
                statusBar_->showMessage(
                    tr("Saved the 3D picture %1. The plan changed since the last build, so it shows the last build.").arg(shown),
                    false);
        },
        true);
}

// Opens the last build in the Blender the settings choose, in a normal window, through the same core call as
// "plynth build open".
void MainWindow::openInBlender()
{
    if (!doc_.hasFolder())
        return;
    // Finding Blender can ask each candidate for its version, so it runs on a worker (issue 179).
    const std::filesystem::path folder = doc_.folder();
    const plynth::MachineSettings settings = host_->settings();
    auto result = std::make_shared<plynth::OpenBuildResult>();
    runTask(
        tr("Open in Blender"),
        [result, folder, settings](std::stop_token, const std::function<void(const QString&, int)>& progress) {
            progress(tr("Finding Blender and starting it"), -1);
            *result = plynth::openBuildInBlender(folder, settings);
            return QVariant(true);
        },
        [this, result](bool) {
            if (!result->status.ok())
                showError(tr("Open in Blender"), fromCore(result->status.message));
        },
        false);
}

// For checks only: shows the Problems tab of the bottom panel.
void MainWindow::showBuildTab()
{
    showWork();
    bottomPanel_->open(BottomPanel::Tab::Problems);
}

// Shows the Build log of the open project, or an empty log when no project is open, unless a build of the app
// is running and sending its lines.
void MainWindow::showProjectBuildLog()
{
    if (bottomPanel_ == nullptr || builder_ == nullptr || builder_->running())
        return;
    if (doc_.hasFolder())
        bottomPanel_->setLogFile(QString::fromStdWString((plynth::buildFolder(doc_.folder()) / "blender.log").wstring()));
    else
        bottomPanel_->clearLog();
}

}
