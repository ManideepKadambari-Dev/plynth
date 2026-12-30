#include "UnrealPluginRow.h"

#include "dialogs/DialogParts.h"
#include "theme/Theme.h"

#include <plynth/core/ProjectFiles.h>
#include <plynth/core/UnrealConnection.h>

#include <QDir>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QShowEvent>
#include <QTimer>
#include <QVBoxLayout>

#include <chrono>
#include <utility>

namespace plynth::app {

namespace {

constexpr int kPollMs = 5000;
constexpr std::chrono::milliseconds kLookWait{1500};

QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

QString nativePath(const std::filesystem::path& path)
{
    return QDir::toNativeSeparators(QString::fromStdWString(path.wstring()));
}

}

// Builds the row or the line. The row has the engine's name, its project, its state and the buttons; the line has
// only the state and the button.
UnrealPluginRow::UnrealPluginRow(Mode mode, QWidget* parent) : QWidget(parent), mode_(mode)
{
    const Theme& t = Theme::instance();
    state_ = parts::text(QString(), mode == Mode::Row ? TextRole::Body : TextRole::Small, this);
    state_->setWordWrap(true);
    detail_ = parts::hint(QString(), TextRole::Small, this);
    detail_->setWordWrap(true);
    action_ = parts::button(tr("Install Plynth Link"), mode == Mode::Row ? Role::Primary : Role::Secondary,
                            tr("Copy Plynth Link into the Unreal project and switch it on. Restart Unreal once after"), this);
    connect(action_, &QPushButton::clicked, this, [this]() { install(); }, Qt::QueuedConnection);
    if (mode == Mode::Line) {
        auto* row = new QHBoxLayout(this);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(t.gapTight());
        row->addWidget(state_, 1);
        row->addWidget(action_, 0, Qt::AlignTop);
        detail_->hide();
    } else {
        auto* grid = new QGridLayout(this);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(t.gap());
        grid->setVerticalSpacing(t.gapTight());
        name_ = parts::text(tr("Unreal Engine"), TextRole::Label, this);
        name_->setFixedWidth(t.labelColumn());
        grid->addWidget(name_, 0, 0, Qt::AlignLeft | Qt::AlignTop);
        auto* column = new QVBoxLayout;
        column->setSpacing(t.unit());
        project_ = parts::text(QString(), TextRole::Body, this);
        project_->setWordWrap(true);
        column->addWidget(project_);
        column->addWidget(state_);
        column->addWidget(detail_);
        grid->addLayout(column, 0, 1);
        auto* buttons = new QHBoxLayout;
        buttons->setSpacing(t.gapTight());
        browse_ = parts::button(tr("Choose project..."), Role::Ghost,
                                tr("No Unreal editor is open: choose the .uproject file of the project to install Plynth Link into"), this);
        connect(browse_, &QPushButton::clicked, this, &UnrealPluginRow::browse, Qt::QueuedConnection);
        buttons->addWidget(browse_);
        buttons->addWidget(action_);
        grid->addLayout(buttons, 0, 2, Qt::AlignTop);
        grid->setColumnStretch(1, 1);
    }
    poll_ = new QTimer(this);
    poll_->setInterval(kPollMs);
    connect(poll_, &QTimer::timeout, this, &UnrealPluginRow::refresh);
    redraw();
}

UnrealPluginRow::~UnrealPluginRow() = default;

void UnrealPluginRow::setLinkedSource(std::function<std::filesystem::path()> source)
{
    linked_ = std::move(source);
}

// Looks at the open editors and the plugin on a worker thread and takes the answer back on the window's thread.
void UnrealPluginRow::refresh()
{
    if (looking_)
        return;
    looking_ = true;
    const std::filesystem::path linked = linked_ ? linked_() : std::filesystem::path();
    const std::filesystem::path named = browsed_;
    const int ticket = ++ticket_;
    if (worker_.joinable())
        worker_.join();
    worker_ = std::jthread([this, linked, named, ticket](std::stop_token stop) {
        const plynth::UnrealDiscovery open = plynth::findUnrealEditors(kLookWait, stop);
        std::vector<plynth::UnrealEditorNode> editors = open.editors;
        // A chosen project wins only while no editor is open.
        const plynth::UnrealProjectChoice choice =
            plynth::chooseUnrealProject(editors.empty() ? named : std::filesystem::path(), linked, editors);
        std::optional<plynth::UnrealPluginCheck> check;
        QString problem;
        if (choice.status.ok())
            check = plynth::checkUnrealPlugin(choice.folder, editors);
        else
            problem = fromCore(choice.status.message);
        if (stop.stop_requested())
            return;
        QMetaObject::invokeMethod(this, [this, check, problem, folder = choice.folder, ticket]() {
            if (ticket == ticket_)
                took(check, problem, folder);
        }, Qt::QueuedConnection);
    });
}

void UnrealPluginRow::took(std::optional<plynth::UnrealPluginCheck> check, QString problem, std::filesystem::path folder)
{
    looking_ = false;
    const bool wasReady = ready();
    const QString wasReason = reason();
    check_ = std::move(check);
    problem_ = std::move(problem);
    folder_ = std::move(folder);
    if (check_ && !check_->state.status.ok()) {
        problem_ = fromCore(check_->state.status.message);
        check_.reset();
    }
    redraw();
    if (wasReady != ready() || wasReason != reason())
        emit stateChanged();
}

// Copies the plugin into the project shown and switches it on, then says what is left to do.
bool UnrealPluginRow::install()
{
    if (!check_)
        return false;
    const plynth::UnrealPluginResult result = plynth::installUnrealPlugin(folder_, check_->state.engineVersion);
    const QString project = fromCore(plynth::pathToUtf8(check_->state.uproject.stem()));
    if (!result.status.ok()) {
        done_.clear();
        problem_ = fromCore(result.status.message);
        redraw();
        return false;
    }
    done_ = check_->editor ? tr("Plynth Link is installed in %1. Restart Unreal once so it loads it.").arg(project)
                           : tr("Plynth Link is installed in %1. Open the project in Unreal to send.").arg(project);
    check_->state = plynth::unrealPluginState(folder_, check_->state.engineVersion);
    if (check_->editor && result.installed)
        check_->loaded = false;
    redraw();
    emit stateChanged();
    return true;
}

bool UnrealPluginRow::ready() const
{
    return check_ && check_->editor && plynth::unrealPluginStateName(check_->state) == "installed" && check_->loaded == std::optional<bool>(true);
}

QString UnrealPluginRow::reason() const
{
    if (ready())
        return {};
    if (!problem_.isEmpty())
        return problem_;
    return check_ ? state_->text() : QString();
}

// Asks for the .uproject file when no editor is open.
void UnrealPluginRow::browse()
{
    const QString file = QFileDialog::getOpenFileName(this, tr("Choose the Unreal project"), QDir::homePath(),
                                                      tr("Unreal projects (*.uproject)"));
    if (file.isEmpty())
        return;
    browsed_ = std::filesystem::path(file.toStdWString());
    refresh();
}

// Shows the project, the state, the detail and the button that fit what is known.
void UnrealPluginRow::redraw()
{
    QString state;
    Tone tone = Tone::Neutral;
    QString button;
    QString projectLine;
    QString detail;
    const bool noEditor = !check_ || !check_->editor;
    if (!check_) {
        state = problem_.isEmpty() ? tr("Looking for Unreal Engine.") : problem_;
        tone = problem_.isEmpty() ? Tone::Neutral : Tone::Warning;
        projectLine = tr("No Unreal editor open");
    } else {
        const plynth::UnrealPluginState& s = check_->state;
        const QString project = fromCore(plynth::pathToUtf8(s.uproject.stem()));
        const QString version = fromCore(s.engineVersion);
        projectLine = check_->editor ? tr("%1, open in Unreal %2").arg(project, version) : tr("%1, not open in Unreal").arg(project);
        const std::string_view name = plynth::unrealPluginStateName(s);
        if (name == "missing") {
            state = tr("Plynth Link is not installed in %1.").arg(project);
            tone = Tone::Warning;
            button = tr("Install Plynth Link");
        } else if (name == "old") {
            state = tr("Plynth Link in %1 is older than this Plynth.").arg(project);
            tone = Tone::Warning;
            button = tr("Update Plynth Link");
        } else if (name == "off") {
            state = tr("Plynth Link is switched off in %1.").arg(project);
            tone = Tone::Warning;
            button = tr("Install Plynth Link");
        } else if (check_->editor && check_->loaded != std::optional<bool>(true)) {
            state = tr("Plynth Link is installed in %1, but Unreal has not loaded it yet. Restart Unreal once.").arg(project);
            tone = Tone::Warning;
        } else if (check_->editor) {
            state = tr("Plynth Link %1 is ready in %2.").arg(fromCore(s.installedVersion), project);
            tone = Tone::Success;
        } else {
            state = tr("Plynth Link %1 is installed in %2. Open the project in Unreal to send.").arg(fromCore(s.installedVersion), project);
        }
        detail = s.prebuilt ? tr("Prebuilt for Unreal %1. This Plynth ships Plynth Link %2.").arg(version, fromCore(s.shippedVersion))
                            : tr("Unreal builds Plynth Link from its source when it opens the project. This Plynth ships Plynth Link %1.")
                                  .arg(fromCore(s.shippedVersion));
        if (project_)
            project_->setToolTip(nativePath(s.uproject));
    }
    if (!done_.isEmpty() && check_ && plynth::unrealPluginStateName(check_->state) == "installed" && !ready()) {
        state = done_;
        tone = Tone::Success;
    }
    state_->setText(state);
    Theme::setTone(state_, tone);
    detail_->setText(detail);
    detail_->setVisible(mode_ == Mode::Row && !detail.isEmpty());
    if (project_)
        project_->setText(projectLine);
    action_->setVisible(!button.isEmpty());
    action_->setText(button);
    if (browse_)
        browse_->setVisible(noEditor);
}

void UnrealPluginRow::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refresh();
    poll_->start();
}

void UnrealPluginRow::hideEvent(QHideEvent* event)
{
    poll_->stop();
    QWidget::hideEvent(event);
}

}
