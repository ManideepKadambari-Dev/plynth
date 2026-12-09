#include "UpdateDialog.h"

#include "UpdateController.h"
#include "dialogs/DialogParts.h"
#include "theme/Theme.h"
#include "widgets/InspectorSection.h"
#include "widgets/ProgressLine.h"

#include <plynth/core/Update.h>

#include <QCoreApplication>
#include <QDesktopServices>
#include <QLabel>
#include <QPushButton>
#include <QSizePolicy>
#include <QStackedWidget>
#include <QStringList>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace plynth::app {

namespace {

constexpr double kMegabyte = 1024.0 * 1024.0;

// A size in megabytes with one decimal.
QString megabytes(long long bytes)
{
    return QString::number(static_cast<double>(bytes) / kMegabyte, 'f', 1);
}

// A download speed in MB/s with one decimal, or in whole KB/s below one MB/s.
QString speedText(long long bytesPerSecond)
{
    if (bytesPerSecond >= 1024 * 1024)
        return QCoreApplication::translate("UpdateDialog", "%1 MB/s").arg(megabytes(bytesPerSecond));
    return QCoreApplication::translate("UpdateDialog", "%1 KB/s").arg(std::max<long long>(1, bytesPerSecond / 1024));
}

// A value of the release rows, in the mono font.
QLabel* valueLabel(const QString& tip, QWidget* parent)
{
    QLabel* label = parts::text(QString(), TextRole::Mono, parent);
    label->setWordWrap(false);
    label->setToolTip(tip);
    return label;
}

// Lets a widget keep its place while hidden, so the rows under it never move.
void keepPlace(QWidget* widget)
{
    QSizePolicy policy = widget->sizePolicy();
    policy.setRetainSizeWhenHidden(true);
    widget->setSizePolicy(policy);
}

}

// Builds the headline, the release rows, the progress line and the buttons, then shows the controller's state.
UpdateDialog::UpdateDialog(UpdateController& updates, QWidget* parent)
    : DialogFrame(tr("Update Plynth"),
                  tr("Updates are downloaded, checked against their signature and installed only when you ask."), parent),
      updates_(updates)
{
    const Theme& t = Theme::instance();
    setModal(false);

    headline_ = parts::text(QString(), TextRole::Heading, this);
    content()->addWidget(headline_);
    body_ = parts::text(QString(), TextRole::Body, this);
    body_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    body_->setMinimumHeight(t.textStyle(TextRole::Body).lineHeight * 2);
    content()->addWidget(body_);

    auto* release = new InspectorSection(tr("Release"), this);
    current_ = valueLabel(tr("The version of Plynth that runs now"), this);
    release->addRow(tr("This version"), current_);
    next_ = valueLabel(tr("The newest signed release"), this);
    release->addRow(tr("New version"), next_);
    size_ = valueLabel(tr("The size of the installer, known once the download starts"), this);
    release->addRow(tr("Size"), size_);
    releases_ = parts::button(tr("Open release page"), Role::Link,
                              tr("Read what is new on the Plynth Releases page on GitHub, in your browser"), this);
    releases_->setCursor(Qt::PointingHandCursor);
    connect(releases_, &QPushButton::clicked, this, &UpdateDialog::openReleases);
    release->addRow(tr("Release notes"), releases_);
    content()->addWidget(release);

    // A problem and the progress share one place, so the line never moves or pops up elsewhere.
    status_ = new QStackedWidget(this);
    problem_ = parts::text(QString(), TextRole::Body, status_);
    problem_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    problem_->setMinimumHeight(t.textStyle(TextRole::Body).lineHeight * 2);
    problem_->setToolTip(tr("Why the last step did not go through"));
    Theme::setTone(problem_, Tone::Danger);
    status_->addWidget(problem_);
    progress_ = new ProgressLine(status_);
    status_->addWidget(progress_);
    status_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    content()->addWidget(status_);

    warnings_ = parts::hint(QString(), TextRole::Small, this);
    warnings_->setToolTip(tr("Releases that were skipped and why"));
    content()->addWidget(warnings_);
    note_ = parts::hint(tr("Plynth closes while the installer runs and opens again at Home. Settings, libraries and "
                           "projects are kept."),
                        TextRole::Small, this);
    keepPlace(note_);
    content()->addWidget(note_);
    content()->addStretch(1);

    secondary_ = setCancel();
    disconnect(secondary_, &QPushButton::clicked, this, &QDialog::reject);
    connect(secondary_, &QPushButton::clicked, this, &UpdateDialog::secondaryPressed);
    keepPlace(secondary_);
    primary_ = setMainAction(tr("Close"));
    disconnect(primary_, &QPushButton::clicked, this, &QDialog::accept);
    connect(primary_, &QPushButton::clicked, this, &UpdateDialog::primaryPressed);

    connect(&updates_, &UpdateController::changed, this, &UpdateDialog::refresh);
    refresh();
    parts::fitHeight(this);
}

// Fills the labels, the progress line and the buttons for the controller's state.
void UpdateDialog::refresh()
{
    using State = UpdateController::State;
    const State state = updates_.state();
    const QString current = updates_.currentVersion();
    const QString next = updates_.offerVersion();
    const long long total = updates_.downloadSize();

    QString title;
    QString body;
    QString problem;
    QString primary;
    QString primaryTip;
    QString secondary = tr("Close");
    QString secondaryTip = tr("Close this window (Esc). A download goes on, and Help, Update shows it again");
    bool showNote = false;
    bool showReleases = false;
    // The step of the progress line; empty when nothing runs.
    QString step;
    int percent = -1;

    switch (state) {
    case State::Idle:
        title = tr("No update is known");
        body = tr("Check for updates asks GitHub for the newest signed release.");
        primary = tr("Check for updates");
        primaryTip = tr("Ask GitHub for the newest signed release now (Enter)");
        break;
    case State::Checking:
        title = tr("Checking for updates");
        body = tr("Asking GitHub for the newest signed release.");
        step = tr("Asking GitHub");
        break;
    case State::UpToDate:
        title = tr("Plynth is up to date");
        body = tr("%1 is the newest signed release.").arg(current);
        break;
    case State::CheckFailed:
        title = tr("The check failed");
        problem = updates_.message();
        primary = tr("Check again");
        primaryTip = tr("Ask GitHub for the newest signed release again (Enter)");
        break;
    case State::Offer:
        title = tr("Plynth %1 is available").arg(next);
        body = (updates_.offer() && updates_.offer()->earlyPreview ? tr("This is an early preview. ") : QString()) +
               tr("Update downloads the installer and checks its signature. You can keep working while it downloads.");
        primary = tr("Update");
        primaryTip = tr("Download and verify the installer of Plynth %1 (Enter)").arg(next);
        showNote = true;
        showReleases = true;
        break;
    case State::Downloading: {
        title = tr("Downloading Plynth %1").arg(next);
        body = tr("You can keep working. The installer runs only when its signature is verified.");
        showNote = true;
        const long long done = updates_.downloaded();
        step = total > 0 ? tr("%1 of %2 MB").arg(megabytes(done), megabytes(total)) : tr("%1 MB").arg(megabytes(done));
        if (updates_.downloadSpeed() > 0)
            step += QStringLiteral(", ") + speedText(updates_.downloadSpeed());
        if (!updates_.downloadSource().isEmpty())
            step += QStringLiteral(", ") + tr("from %1").arg(updates_.downloadSource());
        if (total > 0)
            percent = static_cast<int>(std::clamp<long long>(done * 100 / total, 0, 100));
        break;
    }
    case State::Verified:
        title = tr("Ready to install Plynth %1").arg(next);
        body = tr("The installer is downloaded and its signature is verified.");
        problem = updates_.message();
        primary = tr("Install now");
        primaryTip = tr("Ask about unsaved changes, start the installer and close Plynth (Enter)");
        secondary = tr("Cancel");
        secondaryTip = tr("Let the installer go. Nothing is installed");
        showNote = true;
        break;
    case State::Refused:
        title = tr("Finish this first");
        problem = updates_.message();
        if (updates_.hasInstaller()) {
            primary = tr("Install now");
            primaryTip = tr("Check again and start the installer when nothing is busy (Enter)");
            secondary = tr("Cancel");
            secondaryTip = tr("Let the installer go. Nothing is installed");
        } else {
            primary = tr("Try again");
            primaryTip = tr("Check again and start the download when nothing is busy (Enter)");
        }
        showNote = true;
        break;
    case State::Failed:
        title = tr("The update failed");
        problem = updates_.message();
        body = tr("Nothing was installed.");
        primary = tr("Try again");
        primaryTip = tr("Check and download again (Enter)");
        break;
    case State::Starting:
        title = tr("Starting the installer");
        body = tr("Plynth closes now and opens again at Home when the installer is done.");
        break;
    case State::NotInstalled:
        title = tr("This copy cannot update itself");
        body = QString::fromUtf8(plynth::kNotInstalledMessage.data(),
                                 static_cast<qsizetype>(plynth::kNotInstalledMessage.size()));
        showReleases = true;
        break;
    }

    headline_->setText(title);
    body_->setText(body);
    const bool offered = !next.isEmpty() && state != State::NotInstalled;
    current_->setText(current);
    next_->setText(offered ? next : tr("None known"));
    size_->setText(offered && total > 0 ? tr("%1 MB").arg(megabytes(total)) : tr("Not known yet"));
    releases_->setEnabled(showReleases);

    const QStringList warnings = updates_.warnings();
    const bool showWarnings = !warnings.isEmpty() && state != State::NotInstalled;
    warnings_->setText(showWarnings ? warnings.join(QLatin1Char('\n')) : QString());
    warnings_->setVisible(showWarnings);

    const bool runs = !step.isEmpty();
    if (runs) {
        if (!lineRuns_) {
            progress_->start(state == State::Checking ? tr("Check") : tr("Download"));
            progress_->setCancel([this]() { updates_.cancel(); });
        }
        progress_->setStep(step, 0, 0, percent);
        status_->setCurrentWidget(progress_);
    } else {
        if (lineRuns_)
            progress_->finish();
        problem_->setText(problem);
        status_->setCurrentWidget(problem_);
    }
    lineRuns_ = runs;
    note_->setVisible(showNote);

    // The main button is always there, bottom right. A state with nothing else to do makes it Close.
    mainCloses_ = primary.isEmpty();
    primary_->setText(mainCloses_ ? tr("Close") : primary);
    primary_->setToolTip(mainCloses_ ? tr("Close this window (Enter). A check or a download goes on") : primaryTip);
    secondary_->setText(secondary);
    secondary_->setToolTip(secondaryTip);
    secondary_->setVisible(!mainCloses_);
}

// Sends the main button to the controller, or hides the window when the state has nothing else to press.
void UpdateDialog::primaryPressed()
{
    using State = UpdateController::State;
    if (mainCloses_) {
        hide();
        return;
    }
    switch (updates_.state()) {
    case State::Idle:
    case State::CheckFailed:
        updates_.checkByHand();
        break;
    case State::Offer:
    case State::Failed:
        updates_.update();
        break;
    case State::Verified:
        updates_.install();
        break;
    case State::Refused:
        if (updates_.hasInstaller())
            updates_.install();
        else
            updates_.update();
        break;
    default:
        break;
    }
}

// Cancel lets a verified installer go. Close only hides the window, so a download goes on.
void UpdateDialog::secondaryPressed()
{
    using State = UpdateController::State;
    const State state = updates_.state();
    if (state == State::Checking || state == State::Downloading || state == State::Verified ||
        (state == State::Refused && updates_.hasInstaller()))
        updates_.cancel();
    hide();
}

// Opens the Releases page, or the page of the offered release, only when the button is pressed.
void UpdateDialog::openReleases()
{
    if (updates_.canned())
        return;
    const bool release = updates_.state() != UpdateController::State::NotInstalled && updates_.offer() &&
                         !updates_.offer()->releaseUrl.empty();
    const std::string_view link = release ? std::string_view(updates_.offer()->releaseUrl) : plynth::kReleasesPage;
    QDesktopServices::openUrl(QUrl(QString::fromUtf8(link.data(), static_cast<qsizetype>(link.size()))));
}

}
