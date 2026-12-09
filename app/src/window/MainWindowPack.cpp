#include "MainWindow.h"

#include "StatusBar.h"
#include "catalog/LibraryHost.h"
#include "dialogs/PackDialog.h"
#include "dialogs/Prompts.h"
#include "widgets/DialogFrame.h"

#include <plynth/core/EngineLink.h>
#include <plynth/core/Pack.h>

#include <QApplication>
#include <QVariant>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>

#include <functional>
#include <memory>
#include <stop_token>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// For checks only: a question in the same frame parts::confirmDanger and parts::confirmAction use, shown without
// waiting. A danger question has its action bottom left and Keep bottom right; a plain one has its action bottom right.
QDialog* checkQuestion(QWidget* parent, const QString& title, const QString& question, const QString& action, bool danger)
{
    auto* dialog = new DialogFrame(title, question, parent);
    dialog->content()->addStretch(1);
    if (danger) {
        dialog->setDangerAction(action);
        dialog->setCancel(QObject::tr("Keep"));
    } else {
        dialog->setCancel();
        dialog->setMainAction(action);
    }
    parts::fitHeight(dialog);
    return dialog;
}

}

// File > Pack project: saves first, then copies the library items the project uses into its pack folder through
// the same packProject as "plynth pack", and lists the result.
void MainWindow::packProjectDialog()
{
    if (!doc_.hasFolder() || !host_->hasLibrary()) {
        statusBar_->showMessage(tr("Open a saved project and set a library folder first."));
        return;
    }
    if (doc_.isModified()) {
        if (!parts::confirmAction(dialogParent(), tr("Pack project"),
                                  tr("The project has to be saved before it is packed. Save it now?"), tr("Save"),
                                  tr("Save the project, then pack it")) ||
            !saveDocument())
            return;
    }
    // The copying runs on a worker with Cancel, so the window stays usable (issue 179).
    const plynth::Project project = doc_.project();
    const plynth::LibraryPaths library = host_->paths();
    const std::filesystem::path folder = doc_.folder();
    auto report = std::make_shared<plynth::PackReport>();
    runTask(
        tr("Pack project"),
        [report, project, library, folder](std::stop_token stop, const std::function<void(const QString&, int)>& progress) {
            progress(tr("Copying the library items the project uses"), -1);
            plynth::PackRequest request;
            request.projectFolder = folder;
            request.contents = plynth::packContents(project, library);
            request.library = library;
            *report = plynth::packProject(request, stop);
            return QVariant(true);
        },
        [this, report](bool) {
            if (report->status.code == plynth::ErrorCode::Cancelled) {
                statusBar_->showMessage(tr("Pack project was cancelled."), false);
                return;
            }
            if (!report->status.ok()) {
                showError(tr("Pack project"), fromCore(report->status.message));
                return;
            }
            PackDialog dialog(*report, dialogParent());
            dialog.exec();
        },
        true);
}

// Shows one of the two dialogs without blocking, for the screenshot checks. Pack runs as a check, so nothing is
// written; unpack only plans.
void MainWindow::showPackDialogForCheck(const QString& kind)
{
    delete checkPackDialog_.data();
    if (kind == QStringLiteral("missing-images")) {
        checkPackDialog_ = checkQuestion(this, tr("Missing images"), missingImagesQuestion({QStringLiteral("wood_color.png"), QStringLiteral("wood_normal.png")}),
                                         tr("Import anyway"), false);
        checkPackDialog_->setAttribute(Qt::WA_DeleteOnClose);
        checkPackDialog_->show();
        return;
    }
    if (!doc_.hasFolder() || !host_->hasLibrary()) {
        statusBar_->showMessage(tr("Open a saved project and set a library folder first."));
        return;
    }
    if (kind == QStringLiteral("clean-cache")) {
        const plynth::LibraryCacheClean plan = plynth::cleanEngineLibraryCache(host_->paths(), doc_.project(), true);
        if (!plan.status.ok()) {
            statusBar_->showMessage(fromCore(plan.status.message));
            return;
        }
        if (plan.removed == 0) {
            statusBar_->showMessage(tr("Nothing to remove. %1 cached exports are in use.").arg(plan.kept), false);
            return;
        }
        checkPackDialog_ = checkQuestion(this, tr("Clean library cache"),
                                         tr("Remove %1 cached exports (%2)? They are made again when a building needs them. %3 are kept.")
                                             .arg(plan.removed).arg(QLocale().formattedDataSize(plan.bytes)).arg(plan.kept),
                                         tr("Remove"), true);
        checkPackDialog_->setAttribute(Qt::WA_DeleteOnClose);
        checkPackDialog_->show();
        return;
    }
    if (kind == QStringLiteral("unpack")) {
        const plynth::UnpackPlan plan = plynth::planUnpack(doc_.folder(), host_->paths());
        if (!plan.status.ok()) {
            statusBar_->showMessage(fromCore(plan.status.message));
            return;
        }
        checkPackDialog_ = new PackDialog(plan, this);
    } else {
        plynth::PackRequest request;
        request.projectFolder = doc_.folder();
        request.contents = plynth::packContents(doc_.project(), host_->paths());
        request.library = host_->paths();
        request.checkOnly = true;
        const plynth::PackReport report = plynth::packProject(request);
        if (!report.status.ok()) {
            statusBar_->showMessage(fromCore(report.status.message));
            return;
        }
        checkPackDialog_ = new PackDialog(report, this);
    }
    checkPackDialog_->setAttribute(Qt::WA_DeleteOnClose);
    checkPackDialog_->show();
}

// File > Unpack into library: shows what the project's pack would add, and on Unpack copies it in through the
// same unpackProject as "plynth unpack". A conflict keeps the library's items.
void MainWindow::unpackProjectDialog()
{
    if (!doc_.hasFolder() || !host_->hasLibrary()) {
        statusBar_->showMessage(tr("Open a project with a pack and set a library folder first."));
        return;
    }
    // Reading the pack and copying it in both run on a worker; the question in between is asked here.
    const std::filesystem::path folder = doc_.folder();
    const plynth::LibraryPaths library = host_->paths();
    auto plan = std::make_shared<plynth::UnpackPlan>();
    runTask(
        tr("Unpack into library"),
        [plan, folder, library](std::stop_token, const std::function<void(const QString&, int)>& progress) {
            progress(tr("Reading the pack"), -1);
            *plan = plynth::planUnpack(folder, library);
            return QVariant(true);
        },
        [this, plan](bool) {
            if (!plan->status.ok()) {
                showError(tr("Unpack into library"), fromCore(plan->status.message));
                return;
            }
            PackDialog dialog(*plan, dialogParent());
            if (dialog.exec() != QDialog::Accepted)
                return;
            plynth::UnpackOptions options;
            options.keepLibrary = dialog.keepsLibrary();
            unpackChosen(options);
        },
        false);
}

// Copies the pack into the library on a worker with Cancel, then tells the library views and the status bar.
void MainWindow::unpackChosen(const plynth::UnpackOptions& options)
{
    if (!doc_.hasFolder() || !host_->hasLibrary())
        return;
    const std::filesystem::path folder = doc_.folder();
    const plynth::LibraryPaths library = host_->paths();
    auto report = std::make_shared<plynth::UnpackReport>();
    runTask(
        tr("Unpack into library"),
        [report, folder, library, options](std::stop_token stop, const std::function<void(const QString&, int)>& progress) {
            progress(tr("Copying the pack into the library"), -1);
            *report = plynth::unpackProject(folder, library, options, stop);
            return QVariant(true);
        },
        [this, report](bool) {
            if (report->status.code == plynth::ErrorCode::Cancelled) {
                statusBar_->showMessage(tr("Unpack was cancelled. The library is as it was."), false);
                return;
            }
            if (!report->status.ok()) {
                showError(tr("Unpack into library"), fromCore(report->status.message));
                return;
            }
            host_->roomTypesEdited();
            host_->assetsEdited();
            host_->materialsEdited();
            statusBar_->showMessage(report->complete ? tr("Unpacked %1 items into the library.").arg(report->added)
                                                     : tr("Unpacked %1 items. Some are still to get or missing; see the list.")
                                                           .arg(report->added),
                                    false);
        },
        true);
}

// File > Clean library cache: says what the cleaning would remove, and on Clean removes it through the same
// cleanEngineLibraryCache as "plynth library cache clean". It never runs by itself.
void MainWindow::cleanLibraryCacheDialog()
{
    if (!host_->hasLibrary()) {
        statusBar_->showMessage(tr("Set a library folder first."));
        return;
    }
    // Both the look and the cleaning walk the cache folder, so both run on a worker. Core cannot stop halfway, so
    // there is no Cancel.
    const plynth::LibraryPaths library = host_->paths();
    const plynth::Project project = doc_.project();
    auto plan = std::make_shared<plynth::LibraryCacheClean>();
    runTask(
        tr("Clean library cache"),
        [plan, library, project](std::stop_token, const std::function<void(const QString&, int)>& progress) {
            progress(tr("Looking at the cached exports"), -1);
            *plan = plynth::cleanEngineLibraryCache(library, project, true);
            return QVariant(true);
        },
        [this, plan, library, project](bool) {
            if (!plan->status.ok()) {
                showError(tr("Clean library cache"), fromCore(plan->status.message));
                return;
            }
            if (plan->removed == 0) {
                statusBar_->showMessage(tr("Nothing to remove. %1 cached exports are in use.").arg(plan->kept), false);
                return;
            }
            const QString size = QLocale().formattedDataSize(plan->bytes);
            if (!parts::confirmDanger(dialogParent(), tr("Clean library cache"),
                                      tr("Remove %1 cached exports (%2)? They are made again when a building needs them. %3 are kept.")
                                          .arg(plan->removed).arg(size).arg(plan->kept),
                                      tr("Remove"), tr("Remove the cached exports that are not in use"), tr("Keep")))
                return;
            auto done = std::make_shared<plynth::LibraryCacheClean>();
            runTask(
                tr("Clean library cache"),
                [done, library, project](std::stop_token, const std::function<void(const QString&, int)>& progress) {
                    progress(tr("Removing cached exports"), -1);
                    *done = plynth::cleanEngineLibraryCache(library, project, false);
                    return QVariant(true);
                },
                [this, done](bool) {
                    if (!done->status.ok()) {
                        showError(tr("Clean library cache"), fromCore(done->status.message));
                        return;
                    }
                    statusBar_->showMessage(tr("Removed %1 cached exports (%2).")
                                                .arg(done->removed)
                                                .arg(QLocale().formattedDataSize(done->bytes)),
                                            false);
                },
                false);
        },
        false);
}

}
