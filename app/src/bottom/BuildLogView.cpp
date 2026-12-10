#include "BuildLogView.h"

#include "theme/ElideLabel.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"
#include "widgets/EmptyState.h"
#include "widgets/ProgressLine.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QTextCursor>
#include <QTextDocument>
#include <QUrl>
#include <QVBoxLayout>

#include <utility>

namespace plynth::app {

namespace {

constexpr int kEmptyPage = 0;
constexpr int kLogPage = 1;
constexpr int kPathFoot = 0;
constexpr int kProgressFoot = 1;

}

// Builds the empty page, the log text and the foot line.
BuildLogView::BuildLogView(QWidget* parent) : QWidget(parent)
{
    const Theme& t = Theme::instance();
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    pages_ = new QStackedWidget(this);
    auto* empty = new EmptyState("build-log", tr("No build yet. Build to see its log here."), pages_);
    QPushButton* build = empty->setAction(tr("Build"));
    build->setToolTip(tr("Build the building (Ctrl+B)"));
    connect(build, &QPushButton::clicked, this, &BuildLogView::buildRequested);
    pages_->insertWidget(kEmptyPage, empty);
    log_ = new QPlainTextEdit(pages_);
    log_->setReadOnly(true);
    log_->setFrameShape(QFrame::NoFrame);
    log_->setFont(t.font(TextRole::Mono));
    log_->setLineWrapMode(QPlainTextEdit::NoWrap);
    log_->setTabChangesFocus(true);
    log_->document()->setDocumentMargin(t.gap());
    log_->setToolTip(tr("The log of the last build. Select text to copy a part of it"));
    pages_->insertWidget(kLogPage, log_);
    column->addWidget(pages_, 1);

    auto* rule = new QFrame(this);
    rule->setFixedHeight(1);
    Theme::setRole(rule, Role::Divider);
    column->addWidget(rule);

    auto* foot = new QWidget(this);
    foot->setFixedHeight(t.rowHeight() + t.unit());
    auto* row = new QHBoxLayout(foot);
    row->setContentsMargins(t.gap(), 0, t.gapTight(), 0);
    row->setSpacing(t.gapTight());
    foot_ = new QStackedWidget(foot);
    path_ = new ElideLabel(foot_);
    t.setText(path_, TextRole::Mono);
    Theme::setRole(path_, Role::Hint);
    progress_ = new ProgressLine(foot_);
    foot_->insertWidget(kPathFoot, path_);
    foot_->insertWidget(kProgressFoot, progress_);
    row->addWidget(foot_, 1);
    copy_ = new QPushButton(tr("Copy"), foot);
    Theme::setRole(copy_, Role::Ghost);
    copy_->setToolTip(tr("Copy the whole log to the clipboard"));
    copy_->installEventFilter(this);
    row->addWidget(copy_);
    open_ = new QPushButton(tr("Open file"), foot);
    Theme::setRole(open_, Role::Ghost);
    open_->setToolTip(tr("Open the log file in the program Windows uses for text files"));
    row->addWidget(open_);
    column->addWidget(foot);

    connect(copy_, &QPushButton::clicked, this, &BuildLogView::copyAll);
    connect(open_, &QPushButton::clicked, this, &BuildLogView::openFile);
    setFocusProxy(log_);
    updateState();
}

// Loads a log file and scrolls to its end.
void BuildLogView::setLogFile(const QString& file)
{
    const bool otherFile = file != file_;
    file_ = file;
    QFile in(file);
    if (in.open(QIODevice::ReadOnly | QIODevice::Text)) {
        log_->setPlainText(QString::fromUtf8(in.readAll()));
        log_->moveCursor(QTextCursor::End);
    } else if (otherFile) {
        // Another project with no log yet: the lines of the project before must not stay.
        log_->clear();
    }
    updateState();
}

// Adds one line at the end. The view follows the end while it is scrolled there.
void BuildLogView::appendLine(const QString& line)
{
    log_->appendPlainText(line);
    if (pages_->currentIndex() != kLogPage || !copy_->isEnabled())
        updateState();
}

// Empties the log and forgets the file of the build before.
void BuildLogView::clear()
{
    log_->clear();
    file_.clear();
    updateState();
}

// Shows the running build in the foot line, starting its clock at the first step.
void BuildLogView::showProgress(const QString& step, int index, int count, int percent)
{
    if (!building_) {
        building_ = true;
        progress_->start(tr("Building"));
        foot_->setCurrentIndex(kProgressFoot);
    }
    progress_->setStep(step, index, count, percent);
}

// Shows or hides Cancel in the progress line.
void BuildLogView::setCancel(std::function<void()> cancel)
{
    progress_->setCancel(std::move(cancel));
}

// Stops the clock and shows the file name again.
void BuildLogView::endProgress()
{
    if (!building_)
        return;
    building_ = false;
    progress_->finish();
    progress_->setCancel({});
    foot_->setCurrentIndex(kPathFoot);
    updateState();
}

// Puts the file name back in the foot line once the mouse or the keyboard leaves Copy.
bool BuildLogView::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == copy_ && noted_ && (event->type() == QEvent::Leave || event->type() == QEvent::FocusOut))
        updateState();
    return QWidget::eventFilter(watched, event);
}

// Copies every line of the log and says so in the foot line.
void BuildLogView::copyAll()
{
    QGuiApplication::clipboard()->setText(log_->toPlainText());
    showNote(tr("Copied the log to the clipboard."), false);
}

// Opens the log file with the program Windows uses for it, or says in the foot line that it is gone.
void BuildLogView::openFile()
{
    if (file_.isEmpty() || !QFileInfo::exists(file_)) {
        showNote(tr("The log file is not there any more. Build again to make it."), true);
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(file_));
}

// Shows the empty page or the log, the file name in the foot line, and turns the buttons on when they can work.
void BuildLogView::updateState()
{
    const bool empty = log_->document()->isEmpty() && !building_;
    pages_->setCurrentIndex(empty ? kEmptyPage : kLogPage);
    copy_->setEnabled(!log_->document()->isEmpty());
    open_->setEnabled(!file_.isEmpty());
    const QString shown = file_.isEmpty() ? QString() : QDir::toNativeSeparators(file_);
    showNote(shown, false);
    path_->setToolTip(plainToolTip(shown));
    noted_ = false;
}

// Writes a short note in place of the file name: quiet, or in the danger tone for a problem.
void BuildLogView::showNote(const QString& note, bool problem)
{
    path_->setText(note);
    path_->setToolTip(plainToolTip(note));
    Theme::setTone(path_, problem ? Tone::Danger : Tone::Neutral);
    noted_ = true;
}

}
