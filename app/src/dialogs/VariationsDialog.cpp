#include "VariationsDialog.h"

#include "dialogs/DialogParts.h"
#include "theme/Theme.h"
#include "widgets/EmptyState.h"
#include "widgets/ProgressLine.h"
#include "window/BackgroundTask.h"

#include <plynth/core/VariationCopies.h>

#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSizePolicy>
#include <QStackedWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <functional>
#include <memory>
#include <stop_token>

namespace plynth::app {

namespace {

// A path in the form the owner sees in Explorer.
QString nativePath(const std::filesystem::path& path)
{
    return QDir::toNativeSeparators(QString::fromStdWString(path.wstring()));
}

}

// Builds the seeds and folder boxes, the progress line, the list of folders made and the buttons.
VariationsDialog::VariationsDialog(const plynth::Project& project, const std::filesystem::path& projectFolder,
                                   QWidget* parent)
    : DialogFrame(tr("Make variations"),
                  tr("Saves a copy of this project for each seed. Each copy builds its own variation of furniture, "
                     "materials and props, and its files never clash with the others."),
                  parent),
      project_(project), projectFolder_(projectFolder)
{
    const Theme& t = Theme::instance();
    setModal(true);

    auto* section = new InspectorSection(tr("Copies"), this);
    seeds_ = new QLineEdit(QStringLiteral("1-4"), this);
    seeds_->setFont(t.font(TextRole::Mono));
    seeds_->setToolTip(tr("Seeds separated by commas, with ranges such as 5-8. At most %1 at once.")
                           .arg(plynth::kMaxVariationCopies));
    section->addRow(tr("Seeds"), seeds_);
    parts::reserveError(this, section, seeds_);

    auto* place = new QWidget(this);
    auto* placeRow = new QHBoxLayout(place);
    placeRow->setContentsMargins(0, 0, 0, 0);
    placeRow->setSpacing(t.gapTight());
    folder_ = new QLineEdit(nativePath(projectFolder.parent_path()), place);
    folder_->setFont(t.font(TextRole::Mono));
    folder_->setToolTip(tr("The folder the copies go in. Each copy is a folder named after the project and its seed."));
    placeRow->addWidget(folder_, 1);
    QPushButton* browse = parts::button(tr("Browse..."), Role::Secondary, tr("Choose the folder for the copies"), place);
    placeRow->addWidget(browse);
    section->addRow(tr("Folder"), place);
    content()->addWidget(section);

    // The result and the progress share one place, so the line never moves or pops up elsewhere.
    status_ = new QStackedWidget(this);
    result_ = parts::text(QString(), TextRole::Body, status_);
    result_->setToolTip(tr("What the last Make did"));
    status_->addWidget(result_);
    progress_ = new ProgressLine(status_);
    status_->addWidget(progress_);
    status_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    content()->addWidget(status_);

    auto* madeRow = new QHBoxLayout();
    madeRow->setContentsMargins(0, 0, 0, 0);
    madeRow->addWidget(parts::hint(tr("Folders made"), TextRole::Caption, this), 1);
    open_ = parts::button(tr("Open folder"), Role::Ghost, tr("Open the folder of the copies in Explorer"), this);
    madeRow->addWidget(open_);
    content()->addLayout(madeRow);

    madeStack_ = new QStackedWidget(this);
    madeStack_->addWidget(new EmptyState("folder", tr("The copies show here once they are made."), madeStack_));
    made_ = new QListWidget(madeStack_);
    made_->setStyle(t.controlStyle());
    made_->setFont(t.font(TextRole::Mono));
    made_->setToolTip(tr("The project folders made. Open one from the home screen to build it."));
    madeStack_->addWidget(made_);
    madeStack_->setMinimumHeight(t.rowHeight() * 4);
    content()->addWidget(madeStack_, 1);

    setCancel(tr("Close"))->setToolTip(tr("Close this window (Esc)"));
    make_ = setMainAction(tr("Make copies"));
    make_->setToolTip(tr("Save one project folder for each seed. Nothing is overwritten. (Enter)"));
    disconnect(make_, &QPushButton::clicked, this, &QDialog::accept);

    connect(browse, &QPushButton::clicked, this, &VariationsDialog::chooseFolder);
    connect(make_, &QPushButton::clicked, this, &VariationsDialog::make);
    connect(open_, &QPushButton::clicked, this, [this]() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder_->text()));
    });
    connect(seeds_, &QLineEdit::textChanged, this, &VariationsDialog::updateButtons);
    connect(folder_, &QLineEdit::textChanged, this, &VariationsDialog::updateButtons);
    updateButtons();
    parts::fitHeight(this);
    seeds_->setFocus();
}

// Fills the seeds box.
void VariationsDialog::setSeedsText(const QString& text)
{
    seeds_->setText(text);
}

// Asks for the output folder.
void VariationsDialog::chooseFolder()
{
    const QString chosen = QFileDialog::getExistingDirectory(this, tr("Folder for the copies"), folder_->text());
    if (!chosen.isEmpty())
        folder_->setText(QDir::toNativeSeparators(chosen));
}

// Runs makeVariationCopies on a worker, so the window keeps drawing while the copies are saved (issue 179). Core
// makes all copies or none and reports no steps, so the progress line shows the stage with a moving bar and no
// Cancel; the result comes in showMade.
void VariationsDialog::make()
{
    const plynth::SeedListRead seeds = plynth::parseSeedList(seeds_->text().toStdString());
    if (!seeds.status.ok() || (task_ != nullptr && task_->running()))
        return;
    const std::filesystem::path out(folder_->text().toStdWString());
    const plynth::Project project = project_;
    const std::filesystem::path projectFolder = projectFolder_;
    const std::vector<std::uint32_t> list = seeds.seeds;
    auto copies = std::make_shared<plynth::VariationCopies>();
    delete task_;
    task_ = new BackgroundTask(runningWork_, tr("Make variations"), this);
    connect(task_, &BackgroundTask::finished, this, [this, copies](const QVariant&, bool) { showMade(*copies); });
    make_->setEnabled(false);
    progress_->start(tr("Make variations"));
    progress_->setStep(tr("Saving %n copies", nullptr, static_cast<int>(list.size())));
    status_->setCurrentWidget(progress_);
    task_->start([copies, project, projectFolder, list, out](std::stop_token, const std::function<void(const QString&, int)>&) {
        *copies = plynth::makeVariationCopies(project, projectFolder, list, out);
        return QVariant(true);
    });
}

// Shows the folders made, or why none were.
void VariationsDialog::showMade(const plynth::VariationCopies& copies)
{
    progress_->finish();
    status_->setCurrentWidget(result_);
    made_->clear();
    if (!copies.status.ok()) {
        Theme::setTone(result_, Tone::Danger);
        result_->setText(QString::fromStdString(copies.status.message));
        madeStack_->setCurrentIndex(0);
        updateButtons();
        return;
    }
    Theme::setTone(result_, Tone::Neutral);
    result_->setText(tr("Made %n copies.", nullptr, static_cast<int>(copies.folders.size())));
    for (const std::filesystem::path& folder : copies.folders)
        made_->addItem(nativePath(folder));
    madeStack_->setCurrentWidget(made_);
    updateButtons();
}

// Make needs readable seeds and a folder. Open folder needs the folder to be there. Seeds that cannot be read
// show, under the box, the sentence "plynth variation copies --seeds" gives for them.
void VariationsDialog::updateButtons()
{
    const plynth::SeedListRead seeds = plynth::parseSeedList(seeds_->text().toStdString());
    const bool seedsOk = seeds.status.ok();
    setFieldError(seeds_, seedsOk ? QString() : QString::fromStdString(seeds.status.message));
    const bool running = task_ != nullptr && task_->running();
    make_->setEnabled(seedsOk && !running && !folder_->text().trimmed().isEmpty() && !projectFolder_.empty());
    open_->setEnabled(QDir(folder_->text()).exists());
}

}
