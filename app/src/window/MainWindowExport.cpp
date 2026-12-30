#include "MainWindow.h"

#include <plynth/core/native/NativeBuild.h>

#include "StatusBar.h"
#include "TopBar.h"
#include "dialogs/Prompts.h"
#include "export/ExportPage.h"
#include "building/BuildController.h"
#include "building/ExportController.h"
#include "building/OutsideJobWatch.h"
#include "catalog/LibraryHost.h"
#include "document/FileStamp.h"
#include "panels/ExportPanel.h"

#include <plynth/core/Build.h>
#include <plynth/core/Export.h>
#include <plynth/core/ExportFormat.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/ExportReady.h>
#include <plynth/core/Exporter.h>
#include <plynth/core/PlanSheet.h>
#include <plynth/core/ProjectFiles.h>

#include <QAction>
#include <QDesktopServices>
#include <QMessageBox>
#include <QPushButton>
#include <QStringList>
#include <QUrl>

#include <filesystem>
#include <vector>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

}

// The project's export options, read again only when the file changed.
plynth::ExportOptionsRead MainWindow::readExportOptionsNow() const
{
    if (!doc_.hasFolder())
        return plynth::ExportOptionsRead{};
    const std::filesystem::path file = doc_.folder() / plynth::pathFromUtf8(plynth::kExportOptionsFileName);
    const QString stamp = QString::fromStdWString(doc_.folder().wstring()) + QLatin1Char('|') + fileStamp(file);
    if (stamp != exportOptionsStamp_) {
        exportOptions_ = plynth::readExportOptions(doc_.folder());
        exportOptionsStamp_ = stamp;
    }
    return exportOptions_;
}

// The review of the export groups, worked out again only when the plan, the options or the last build changed.
const plynth::ExportGroupReview& MainWindow::exportReviewNow()
{
    const std::filesystem::path build = plynth::buildFolder(doc_.folder());
    const QString stamp = QString::fromStdWString(doc_.folder().wstring()) + QLatin1Char('|') +
                          QString::number(planChanges_) + QLatin1Char('|') +
                          fileStamp(doc_.folder() / plynth::pathFromUtf8(plynth::kExportOptionsFileName)) +
                          QLatin1Char('|') + fileStamp(build / std::string(plynth::kBuiltPlanFileName)) +
                          QLatin1Char('|') + fileStamp(build / "build.json");
    if (stamp != reviewStamp_) {
        review_ = plynth::reviewExportGroups(doc_.folder(), doc_.project());
        reviewStamp_ = stamp;
    }
    return review_;
}

// The sentence that says why an export cannot start, or an empty text when it can: the first of core's export
// blockers, the same ones "plynth export" checks. offerBuild says a Build button helps.
QString MainWindow::exportNotice(bool* offerBuild) const
{
    if (offerBuild != nullptr)
        *offerBuild = false;
    if (!doc_.hasFolder()) {
        if (offerBuild != nullptr)
            *offerBuild = true;
        return tr("Build the project first.");
    }
    if (doc_.project().settings.exportMode == plynth::ExportMode::Grouped) {
        const plynth::ExportOptionsRead options = readExportOptionsNow();
        if (!options.status.ok())
            return fromCore(options.status.message);
    }
    plynth::ExportNeeds needs;
    const std::vector<plynth::ExportBlocker> blockers = plynth::exportBlockers(doc_.folder(), host_->settings(), needs);
    if (blockers.empty())
        return QString();
    if (offerBuild != nullptr)
        *offerBuild = blockers.front().code == "no_build";
    return fromCore(blockers.front().message);
}

// Starts an export of the last build, or only its checks when write is false.
void MainWindow::startExport(bool write, bool force)
{
    if (workRunning()) {
        if (exportPanel_->linkBusy())
            statusBar_->showMessage(tr("The Unreal Engine update is running. Export when it ends."), false);
        return;
    }
    const QString notice = exportNotice(nullptr);
    if (!notice.isEmpty()) {
        statusBar_->showMessage(notice);
        return;
    }
    plynth::ExportRequest request;
    request.projectFolder = doc_.folder();
    request.project = doc_.project();
    request.settings.write = write;
    request.settings.force = force;
    request.settings.shaping.packOrm = exportPanel_->packOrm();
    request.settings.shaping.removeHiddenFaces = !exportPanel_->keepHiddenFaces();
    // Users see GLB only: a project that saved FBX (the default of its options) exports GLB.
    const plynth::ExportOptionsRead saved = plynth::readExportOptions(doc_.folder());
    if (!saved.status.ok() || saved.options.plain.format == plynth::kFbxFormatId)
        request.format = std::string(plynth::kGlbFormatId);
    if (host_->hasLibrary())
        request.library = host_->paths();
    buildProgressText_ = tr("Starting");
    buildProgressPercent_ = 0;
    exportedProject_ = doc_.folder();
    exporter_->start(std::move(request), host_->settings());
    updateBuildUi();
}

// Asks first, then exports with the failed checks of the last export left as they are.
void MainWindow::exportAnyway()
{
    if (!exportReport_ || workRunning())
        return;
    QStringList failed;
    for (const plynth::QualityCheckResult& check : exportReport_->checks)
        if (check.status == plynth::QualityStatus::Fail)
            failed.append(fromCore(check.name));
    if (parts::confirmAction(dialogParent(), tr("Export anyway"),
                             tr("These checks failed: %1. The export will go past them and the report will say so. Export anyway?")
                                 .arg(failed.join(QStringLiteral(", "))),
                             tr("Export anyway"), tr("Export with the failed checks left as they are")))
        startExport(true, true);
}

// Takes the finished export: keeps its report and shows the Export page, or its own window when the user chose it.
void MainWindow::exportFinished(const plynth::ExportReport& report)
{
    // Another project was opened meanwhile. The result is in the folder of the one that was exported and is not this one's.
    if (exportedProject_ != doc_.folder()) {
        const QString name = QString::fromStdWString(exportedProject_.filename().wstring());
        statusBar_->showMessage(report.status.ok()
                                    ? tr("The export of %1 ended.").arg(name)
                                    : tr("The export of %1 did not finish. %2").arg(name, fromCore(report.status.message)),
                                !report.status.ok());
        updateBuildUi();
        outsideJob_->recheck();
        return;
    }
    if (report.status.code == plynth::ErrorCode::Cancelled) {
        statusBar_->showMessage(tr("The export was cancelled. The last export stays as it was."), false);
    } else if (report.status.ok() || report.status.code == plynth::ErrorCode::QualityFailed) {
        exportReport_ = report;
        exportError_.clear();
        if (report.status.ok())
            statusBar_->showMessage(report.exported ? tr("Exported. The files are in the export folder.")
                                                    : (report.passed() ? tr("Every quality check passed. Nothing was written.")
                                                                       : tr("Some quality checks failed. Nothing was written.")),
                                    false);
        else
            statusBar_->showMessage((report.failCount() == 1 ? tr("Export blocked: 1 quality check failed.")
                                                          : tr("Export blocked: %1 quality checks failed.").arg(report.failCount())));
    } else {
        exportError_ = fromCore(report.status.message);
        statusBar_->showMessage(exportError_);
    }
    updateBuildUi();
    if (report.status.code != plynth::ErrorCode::Cancelled)
        showExportTab();
    // An export refused because another program holds the lock leaves that job to be followed.
    outsideJob_->recheck();
}

// Reads export/export_report.json of the open project, if there is one.
void MainWindow::loadExportReport()
{
    exportReport_.reset();
    exportError_.clear();
    if (prefetchedExport_.has_value()) {
        if (prefetchedExport_->status.ok())
            exportReport_ = prefetchedExport_->report;
        prefetchedExport_.reset();
    } else if (doc_.hasFolder()) {
        const plynth::ExportReportRead read = plynth::readExportReport(doc_.folder());
        if (read.status.ok())
            exportReport_ = read.report;
    }
    updateExportUi();
}

// Fills the Export page and the Export items of the Build menu from the last export and the state of the work. While
// the page is hidden only the menu is kept up to date: the groups, the last build and the cards are read and built when
// the page shows, because they take long on a large project and every edit of the plan comes through here.
void MainWindow::updateExportUi()
{
    if (exportPanel_ == nullptr || exportAction_ == nullptr)
        return;
    const bool running = workRunning();
    ExportPanelState state;
    state.running = running;
    state.exporting = exporter_ != nullptr && exporter_->running();
    state.notice = exportNotice(&state.offerBuild);
    state.canRun = state.notice.isEmpty();
    state.error = exportError_;
    std::error_code ignored;
    state.folderExists = doc_.hasFolder() && std::filesystem::exists(plynth::exportFolder(doc_.folder()), ignored);
    const bool blocked = exportReport_ && !exportReport_->exported && exportReport_->failCount() > 0;
    exportAction_->setEnabled(state.canRun && !running);
    checkExportAction_->setEnabled(state.canRun && !running);
    exportAnywayAction_->setEnabled(state.canRun && !running && blocked);
    exportFolderAction_->setEnabled(state.folderExists);
    sheetsPdfAction_->setEnabled(doc_.hasFolder());
    sheetsSvgAction_->setEnabled(doc_.hasFolder());
    connectExportPanel();
    if (!screenshotMode_ && !exportPanel_->isVisible()) {
        exportPanel_->waitForShow(doc_.hasFolder() ? doc_.folder() : std::filesystem::path(), running);
        return;
    }
    state.grouped = doc_.project().settings.exportMode == plynth::ExportMode::Grouped;
    state.exportMode = doc_.project().settings.exportMode;
    state.built = doc_.hasFolder() &&
                  std::filesystem::exists(plynth::buildFolder(doc_.folder()) / std::string(plynth::kBuildGlbFileName), ignored);
    state.reportOutOfDate = exportReport_ && exportReport_->status.ok() && doc_.hasFolder() &&
                            plynth::exportReportOutOfDate(*exportReport_, doc_.folder());
    state.project = &doc_.project();
    state.readOnly = doc_.isReadOnly();
    if (doc_.hasFolder()) {
        const plynth::ExportOptionsRead options = readExportOptionsNow();
        state.licensesEnabled = options.status.ok() && options.options.licenses.enabled;
        if (options.status.ok()) {
            state.plain = options.options.plain;
            state.shared = options.options.shared;
        }
        const std::string stem = plynth::exportFileStem(doc_.project().settings.name);
        state.licensesFile = QString::fromStdWString(
            (plynth::exportFolder(doc_.folder()) / (stem + std::string(plynth::kLicensesJsonSuffix))).make_preferred().wstring());
        if (!options.status.ok()) {
            state.optionsProblem = fromCore(options.status.message);
            state.optionsRepairable = options.status.code != plynth::ErrorCode::UnsupportedVersion;
        }
    }
    if (doc_.hasFolder()) {
        // Every mode needs the review, because the guard checks the license switch and the repair with it too.
        state.projectFolder = doc_.folder();
        state.review = &exportReviewNow();
    }
    exportPanel_->setReport(exportReport_ ? &*exportReport_ : nullptr, state);
}

// Listens to the Export page and gives its Unreal Engine section the project, each once however often it is called.
void MainWindow::connectExportPanel()
{
    connect(exportPanel_, &ExportPanel::refreshRequested, this, &MainWindow::updateExportUi, Qt::UniqueConnection);
    connect(exportPanel_, &ExportPanel::packRequested, this, &MainWindow::packProjectDialog, Qt::UniqueConnection);
    connect(exportPanel_, &ExportPanel::cancelRequested, this, &MainWindow::cancelWork, Qt::UniqueConnection);
    if (exporter_ != nullptr)
        connect(exporter_, &ExportController::stepChanged, exportPanel_, &ExportPanel::showExportStep,
                Qt::UniqueConnection);
    if (statusBar_ != nullptr)
        connect(exportPanel_, &ExportPanel::linkMessage, statusBar_, &StatusBar::showMessage, Qt::UniqueConnection);
    // The Unreal Engine section asks for the project as it is when a send or a sync starts.
    exportPanel_->setLinkContext([this]() {
        LinkContext context;
        if (doc_.hasFolder())
            context.projectFolder = doc_.folder();
        context.project = doc_.project();
        if (host_->hasLibrary())
            context.library = host_->paths();
        context.settings = host_->settings();
        return context;
    });
}

// Opens the export folder of the project in Explorer.
void MainWindow::openExportFolder()
{
    if (!doc_.hasFolder())
        return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(plynth::exportFolder(doc_.folder()).wstring())));
}

// Writes every floor as a plan sheet in the chosen format into export/sheets and says what happened in the status
// bar. It needs no build and no Blender.
void MainWindow::exportSheets(const QString& format)
{
    if (!doc_.hasFolder()) {
        statusBar_->showMessage(tr("Save the project first."));
        return;
    }
    plynth::SheetExportOptions options;
    options.format = format.toStdString();
    const plynth::SheetExportReport report = plynth::exportPlanSheets(doc_.folder(), doc_.project(), options);
    if (!report.status.ok()) {
        statusBar_->showMessage(fromCore(report.status.message));
        return;
    }
    statusBar_->showMessage(tr("Wrote %n plan sheet(s) to the export/sheets folder.", nullptr, static_cast<int>(report.files.size())));
    updateExportUi();
}

// Stops the running build or export, the app's own or one started by another program on this project.
void MainWindow::cancelWork()
{
    builder_->cancel();
    exporter_->cancel();
    exportAfterLink_ = false;
    exportPanel_->cancelLink();
    if (outsideJob_->active() && !outsideJob_->cancel())
        statusBar_->showMessage(tr("The work from the command line could not be asked to stop."));
}

// Shows the Export page, or the Export window when the user chose to have the export in its own window.
void MainWindow::showExportTab()
{
    if (exportPage_->inOwnWindow()) {
        openToolWindow(QStringLiteral("export"));
        return;
    }
    showWork();
    showPage(Step::Export);
}

}
