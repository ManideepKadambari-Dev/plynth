#include "MainWindow.h"

#include "StatusBar.h"
#include "catalog/LibraryHost.h"
#include "dialogs/PackDialog.h"

#include <plynth/core/EngineLink.h>
#include <plynth/core/Pack.h>

#include <QApplication>
#include <QLocale>
#include <QMessageBox>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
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
        const QMessageBox::StandardButton answer =
            QMessageBox::question(dialogParent(), tr("Pack project"), tr("The project has to be saved before it is packed. Save it now?"),
                                  QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Save);
        if (answer != QMessageBox::Save || !saveDocument())
            return;
    }
    plynth::PackRequest request;
    request.projectFolder = doc_.folder();
    request.contents = plynth::packContents(doc_.project(), host_->paths());
    request.library = host_->paths();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const plynth::PackReport report = plynth::packProject(request);
    QApplication::restoreOverrideCursor();
    if (!report.status.ok()) {
        showError(tr("Pack project"), fromCore(report.status.message));
        return;
    }
    PackDialog dialog(report, dialogParent());
    dialog.exec();
}

// Shows one of the two dialogs without blocking, for the screenshot checks. Pack runs as a check, so nothing is
// written; unpack only plans.
void MainWindow::showPackDialogForCheck(const QString& kind)
{
    delete checkPackDialog_.data();
    if (kind == QStringLiteral("missing-images")) {
        auto* box = new QMessageBox(this);
        fillMissingImagesBox(*box, {QStringLiteral("wood_color.png"), QStringLiteral("wood_normal.png")});
        box->setAttribute(Qt::WA_DeleteOnClose);
        checkPackDialog_ = box;
        box->show();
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
        auto* box = new QMessageBox(this);
        box->setWindowTitle(tr("Clean library cache"));
        if (plan.removed == 0) {
            box->setIcon(QMessageBox::Information);
            box->setText(tr("Nothing to remove. %1 cached exports are in use.").arg(plan.kept));
            box->setStandardButtons(QMessageBox::Ok);
        } else {
            box->setIcon(QMessageBox::Question);
            box->setText(tr("Remove %1 cached exports (%2)? They are made again when a building needs them. %3 are kept.")
                             .arg(plan.removed).arg(QLocale().formattedDataSize(plan.bytes)).arg(plan.kept));
            box->setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
            box->setDefaultButton(QMessageBox::Cancel);
        }
        box->setAttribute(Qt::WA_DeleteOnClose);
        checkPackDialog_ = box;
        box->show();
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
    const plynth::UnpackPlan plan = plynth::planUnpack(doc_.folder(), host_->paths());
    if (!plan.status.ok()) {
        showError(tr("Unpack into library"), fromCore(plan.status.message));
        return;
    }
    PackDialog dialog(plan, dialogParent());
    if (dialog.exec() != QDialog::Accepted)
        return;
    plynth::UnpackOptions options;
    options.keepLibrary = dialog.keepsLibrary();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const plynth::UnpackReport report = plynth::unpackProject(doc_.folder(), host_->paths(), options);
    QApplication::restoreOverrideCursor();
    if (!report.status.ok()) {
        showError(tr("Unpack into library"), fromCore(report.status.message));
        return;
    }
    host_->roomTypesEdited();
    host_->assetsEdited();
    host_->materialsEdited();
    statusBar_->showMessage(report.complete ? tr("Unpacked %1 items into the library.").arg(report.added)
                                            : tr("Unpacked %1 items. Some are still to get or missing; see the list.")
                                                  .arg(report.added),
                            false);
}

// File > Clean library cache: says what the cleaning would remove, and on Clean removes it through the same
// cleanEngineLibraryCache as "plynth library cache clean". It never runs by itself.
void MainWindow::cleanLibraryCacheDialog()
{
    if (!host_->hasLibrary()) {
        statusBar_->showMessage(tr("Set a library folder first."));
        return;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const plynth::LibraryCacheClean plan = plynth::cleanEngineLibraryCache(host_->paths(), doc_.project(), true);
    QApplication::restoreOverrideCursor();
    if (!plan.status.ok()) {
        showError(tr("Clean library cache"), fromCore(plan.status.message));
        return;
    }
    if (plan.removed == 0) {
        QMessageBox::information(dialogParent(), tr("Clean library cache"),
                                 tr("Nothing to remove. %1 cached exports are in use.").arg(plan.kept));
        return;
    }
    const QString size = QLocale().formattedDataSize(plan.bytes);
    const QMessageBox::StandardButton answer = QMessageBox::question(
        dialogParent(), tr("Clean library cache"),
        tr("Remove %1 cached exports (%2)? They are made again when a building needs them. %3 are kept.")
            .arg(plan.removed).arg(size).arg(plan.kept),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (answer != QMessageBox::Yes)
        return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const plynth::LibraryCacheClean done = plynth::cleanEngineLibraryCache(host_->paths(), doc_.project(), false);
    QApplication::restoreOverrideCursor();
    if (!done.status.ok()) {
        showError(tr("Clean library cache"), fromCore(done.status.message));
        return;
    }
    statusBar_->showMessage(tr("Removed %1 cached exports (%2).").arg(done.removed).arg(QLocale().formattedDataSize(done.bytes)), false);
}

}
