#include "UnrealLinkSection.h"

#include "links/LinkRunner.h"
#include "links/UnrealPluginRow.h"
#include "theme/ElideLabel.h"
#include "theme/PlainText.h"
#include "theme/Theme.h"
#include "widgets/InspectorSection.h"
#include "widgets/ProgressLine.h"

#include <plynth/core/EditSession.h>
#include <plynth/core/ExportBudgetReport.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/UnrealLink.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QStringList>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <optional>
#include <system_error>
#include <utility>

namespace plynth::app {

namespace {

// Says in a folded section's header how many of its choices are not at their default, so it can stay folded.
void showChanged(InspectorSection* section, std::initializer_list<bool> changed)
{
    const auto count = std::count(changed.begin(), changed.end(), true);
    if (count > 0)
        section->setTitle(UnrealLinkSection::tr("%1 (%2 changed)").arg(section->title()).arg(count));
}

constexpr int kPollMs = 4000;
// How long quick edits are gathered before they go to Unreal.
constexpr int kLiveWaitMs = 40;
const std::string kLinkId(plynth::kUnrealLinkId);

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// A path in the form the owner sees in Explorer.
QString nativePath(const std::filesystem::path& path)
{
    return QDir::toNativeSeparators(QString::fromStdWString(path.wstring()));
}

// A folder in one form for comparing, so the same project folder written two ways still matches.
QString folderKey(const std::filesystem::path& folder)
{
    return QDir::cleanPath(QString::fromStdWString(folder.wstring()).replace(QLatin1Char('\\'), QLatin1Char('/'))).toLower();
}

// True when both name the same Unreal project folder, as core decides where a sync may go.
bool sameProject(const plynth::EngineTarget& a, const plynth::EngineTarget& b)
{
    return !a.projectRoot.empty() && folderKey(a.projectRoot) == folderKey(b.projectRoot);
}

// The name of an editor's project, or its folder when it gave no name.
QString projectOf(const plynth::EngineTarget& target)
{
    return target.projectName.empty() ? nativePath(target.projectRoot) : fromCore(target.projectName);
}

// "1 mesh" or "3 meshes". many holds %1 for the number.
QString countText(int n, const QString& one, const QString& many)
{
    return n == 1 ? one : many.arg(n);
}

// Says whether a command line session has the project, so the app may not write its files.
bool sessionActive(const std::filesystem::path& folder)
{
    return plynth::readSession(folder, plynth::sessionNow()).state == plynth::SessionState::Active;
}

// Says whether link_report.json of this send is on disk.
bool reportWritten(const plynth::EngineLinkReport& report)
{
    std::error_code ignored;
    return !report.reportFile.empty() && std::filesystem::exists(report.reportFile, ignored);
}

}

// Builds the empty section, its progress line, the kit part and the runner.
UnrealLinkSection::UnrealLinkSection(plynth::ExportEditGuard& guard, QWidget* parent) : QWidget(parent), guard_(guard)
{
    const Theme& t = Theme::instance();
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(t.gap());
    column_ = new QVBoxLayout;
    column_->setSpacing(t.gapTight());
    outer->addLayout(column_);
    progressLine_ = new ProgressLine(this);
    progressLine_->hide();
    outer->addWidget(progressLine_);
    reportColumn_ = new QVBoxLayout;
    reportColumn_->setSpacing(t.unit());
    outer->addLayout(reportColumn_);

    pluginLine_ = new UnrealPluginRow(UnrealPluginRow::Mode::Line, this);
    pluginLine_->setLinkedSource([this]() { return options_.target ? options_.target->projectRoot : std::filesystem::path(); });
    connect(pluginLine_, &UnrealPluginRow::stateChanged, this, [this]() {
        updateEnabled();
        emit statusChanged();
    });

    runner_ = new LinkRunner(this);
    connect(runner_, &LinkRunner::searched, this, &UnrealLinkSection::searched);
    connect(runner_, &LinkRunner::sent, this, &UnrealLinkSection::sent);
    connect(runner_, &LinkRunner::synced, this, &UnrealLinkSection::synced);
    connect(runner_, &LinkRunner::progress, this, [this](const QString& text, int index, int count, int percent) {
        progress_ = text;
        progressLine_->setStep(text, index, count, percent);
    });
    liveTimer_ = new QTimer(this);
    liveTimer_->setSingleShot(true);
    liveTimer_->setInterval(kLiveWaitMs);
    connect(liveTimer_, &QTimer::timeout, this, &UnrealLinkSection::sendLive);
    pollTimer_ = new QTimer(this);
    pollTimer_->setInterval(kPollMs);
    connect(pollTimer_, &QTimer::timeout, this, [this]() {
        if (!runner_->running())
            lookForEditors();
    });
    rebuild();
}

// The runner stops its workers when it goes with the section.
UnrealLinkSection::~UnrealLinkSection() = default;

// Takes the project and the window state, reads the link's options and last report, and redraws.
void UnrealLinkSection::setState(const UnrealSectionState& state)
{
    const bool opened = state.projectFolder != state_.projectFolder;
    if (opened) {
        error_.clear();
        syncLine_.clear();
        liveLine_ = liveMissed_ = false;
        chosenId_.clear();
        fresh_.reset();
    }
    state_ = state;
    readOptions();
    readReport();
    rebuild();
    if (opened)
        warmLive();
}

// Greys the switches and buttons, or lets them follow the state again.
void UnrealLinkSection::setLocked(bool locked)
{
    locked_ = locked;
    updateEnabled();
    emit statusChanged();
}

// Keeps the function that gives the project and settings for a send.
void UnrealLinkSection::setContextSource(LinkContextSource source)
{
    context_ = std::move(source);
}

// Starts or stops looking for the editor every few seconds.
void UnrealLinkSection::setWatching(bool on)
{
    watching_ = on;
    if (on) {
        lookForEditors();
        pollTimer_->start();
    } else {
        pollTimer_->stop();
    }
}

// Starts one search, unless one runs.
void UnrealLinkSection::lookForEditors()
{
    // Without the link there is nothing to wait for, so a screenshot does not wait for an answer.
    if (!runner_->search(kLinkId) && !runner_->searching())
        searchedOnce_ = true;
}

// For screenshots: the status is known, or the section is not shown.
bool UnrealLinkSection::pictureReady() const
{
    return (!watching_ || searchedOnce_) && (!pluginLine_->isVisible() || pluginLine_->looked()) && !sendForCheck_ &&
           !runner_->running();
}

// Reads the link's switches from export-options.json, or why it cannot be read.
void UnrealLinkSection::readOptions()
{
    options_ = plynth::EngineLinkOptions();
    optionsProblem_.clear();
    if (state_.projectFolder.empty())
        return;
    const plynth::ExportOptionsRead read = plynth::readExportOptions(state_.projectFolder);
    if (!read.status.ok()) {
        optionsProblem_ = fromCore(read.status.message);
        return;
    }
    options_ = plynth::engineLinkOptions(read.options, plynth::kUnrealLinkId);
}

// Reads build/links/unreal/link_report.json. The send of this session is kept when it is the one on disk, as only
// it still has the quality checks.
void UnrealLinkSection::readReport()
{
    report_.reset();
    if (state_.projectFolder.empty())
        return;
    const plynth::EngineLinkReportRead read = plynth::readEngineLinkReport(state_.projectFolder, plynth::kUnrealLinkId);
    if (!read.status.ok())
        return;
    if (fresh_ && fresh_->jobId == read.report.jobId && fresh_->startedAt == read.report.startedAt)
        report_ = fresh_;
    else
        report_ = read.report;
}

// The editors that have a project open, the only ones a send can go into.
std::vector<plynth::EngineEditor> UnrealLinkSection::openEditors() const
{
    std::vector<plynth::EngineEditor> out;
    if (!search_)
        return out;
    for (const plynth::EngineEditor& editor : search_->editors)
        if (!editor.target.projectName.empty() || !editor.target.projectRoot.empty())
            out.push_back(editor);
    return out;
}

// True while the editor of the linked project is open.
bool UnrealLinkSection::linkedEditorOpen() const
{
    const std::vector<plynth::EngineEditor> open = openEditors();
    return options_.target && std::any_of(open.begin(), open.end(), [&](const plynth::EngineEditor& editor) {
        return sameProject(*options_.target, editor.target);
    });
}

// The editor a send goes into, chosen the way core chooses: the linked project when it is open, else the only
// one, else the one picked in the list.
std::optional<plynth::EngineEditor> UnrealLinkSection::chosenEditor() const
{
    const std::vector<plynth::EngineEditor> open = openEditors();
    if (options_.target)
        for (const plynth::EngineEditor& editor : open)
            if (sameProject(*options_.target, editor.target))
                return editor;
    if (open.size() == 1)
        return open.front();
    for (const plynth::EngineEditor& editor : open)
        if (editor.id == chosenId_)
            return editor;
    if (!open.empty())
        return open.front();
    return std::nullopt;
}

// True when several projects are open and none is the linked one, so the user picks.
bool UnrealLinkSection::needsPicker() const
{
    const std::vector<plynth::EngineEditor> open = openEditors();
    if (open.size() < 2)
        return false;
    if (options_.target)
        for (const plynth::EngineEditor& editor : open)
            if (sameProject(*options_.target, editor.target))
                return false;
    return true;
}

// Takes the editors found. The section only redraws when they differ, so an open list is not closed every poll.
void UnrealLinkSection::searched(const plynth::EngineEditorSearch& search)
{
    searchedOnce_ = true;
    const bool wasOpen = linkedEditorOpen();
    const bool same = search_ && search_->status.code == search.status.code &&
                      search_->status.message == search.status.message && search_->editors == search.editors;
    search_ = search;
    if (!same)
        rebuild();
    // Edits made while Unreal was closed go over now.
    if (!wasOpen && liveMissed_ && linkedEditorOpen())
        planChanged();
}

// Hides and frees every widget of the section. Deleting later keeps a button that is being clicked alive.
void UnrealLinkSection::clear()
{
    for (QVBoxLayout* layout : {column_, reportColumn_}) {
        while (QLayoutItem* item = layout->takeAt(0)) {
            if (item->widget() == pluginLine_) {
                delete item;
                continue;
            }
            if (QWidget* widget = item->widget()) {
                widget->hide();
                widget->deleteLater();
            }
            delete item;
        }
    }
    switches_.clear();
    sendButton_ = nullptr;
    anywayButton_ = nullptr;
    unlinkButton_ = nullptr;
    removeButton_ = nullptr;
    cleanButton_ = nullptr;
    picker_ = nullptr;
}

// Draws the whole section from what it knows.
void UnrealLinkSection::rebuild()
{
    clear();
    addHeading();
    addEditorStatus();
    column_->addWidget(pluginLine_);
    addTargetLine();
    addSwitches();
    addLooks();
    if (!state_.notice.isEmpty())
        addLine(state_.notice, Tone::Neutral, TextRole::Small, tr("Why Send to Unreal cannot start yet"));
    if (!optionsProblem_.isEmpty())
        addLine(optionsProblem_, Tone::Warning, TextRole::Small, tr("Why the link's switches cannot be read"));
    if (!error_.isEmpty())
        addLine(error_, Tone::Danger, TextRole::Small, tr("Why the last change, send or unlink did not work"));
    if (!syncLine_.isEmpty())
        addLine(liveLine_ ? syncLine_ : tr("After the last build: %1").arg(syncLine_), syncRefusal_ ? Tone::Warning : Tone::Neutral,
                TextRole::Small, tr("What the update after the last good build did"));
    addButtons();
    addLastSend();
    updateEnabled();
    emit statusChanged();
}

// True when an editor with a project is open and a send may start, so Send to Unreal is the page's main action.
bool UnrealLinkSection::sendIsMain() const
{
    return !locked_ && !state_.projectFolder.empty() && optionsProblem_.isEmpty() && state_.notice.isEmpty() &&
           !state_.running && chosenEditor().has_value() && pluginLine_->ready();
}

// The editor's state in one or two words for the card's chip.
QString UnrealLinkSection::statusText() const
{
    if (runner_->running())
        return tr("Sending");
    if (!search_)
        return tr("Looking");
    if (!search_->status.ok())
        return tr("Not reachable");
    if (openEditors().empty())
        return search_->editors.empty() ? tr("Not open") : tr("No project");
    return options_.target ? tr("Linked") : tr("Open");
}

// The tone of the editor's state: working while sending, success when an editor with a project is open.
Tone UnrealLinkSection::statusTone() const
{
    if (runner_->running())
        return Tone::Working;
    if (!search_)
        return Tone::Neutral;
    if (!search_->status.ok())
        return Tone::Warning;
    return openEditors().empty() ? Tone::Neutral : Tone::Success;
}

// Shows the progress line with its clock from zero and Cancel, which stops the send or the update.
void UnrealLinkSection::startProgress(const QString& title)
{
    progressLine_->start(title);
    progressLine_->setStep(progress_);
    progressLine_->setCancel([this]() { runner_->cancel(); });
    progressLine_->show();
}

// Stops the clock and hides the progress line once the send or the update ended.
void UnrealLinkSection::endProgress()
{
    progressLine_->finish();
    progressLine_->setCancel({});
    progressLine_->hide();
}

// Adds a line of plain text in a text role and, unless neutral, the colour of a tone. A neutral Body or Label line
// is in the text colour, a neutral Small line muted.
QLabel* UnrealLinkSection::addLine(const QString& text, Tone tone, TextRole role, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* label = new QLabel(this);
    label->setTextFormat(Qt::PlainText);
    label->setText(text);
    label->setWordWrap(true);
    t.setText(label, role);
    if (tone != Tone::Neutral)
        Theme::setTone(label, tone);
    label->setToolTip(tip);
    column_->addWidget(label);
    return label;
}

// Adds the line that says what the link does. The card around the section has the title.
void UnrealLinkSection::addHeading()
{
    const QString building = fromCore(plynth::unrealBuildingName(state_.projectName));
    addLine(tr("Puts the building into the open Unreal project under Content/Plynth/%1/, with Unreal names and "
               "collision, and updates it there after every good build.")
                .arg(building),
            Tone::Neutral, TextRole::Small, tr("What the Unreal Engine link does"));
}

// Adds whether Unreal Engine is open and with which project, or how to make it reachable.
void UnrealLinkSection::addEditorStatus()
{
    const Theme& t = Theme::instance();
    if (!search_) {
        addLine(tr("Looking for Unreal Engine."), Tone::Neutral, TextRole::Small,
                tr("Plynth asks the Unreal editors on this computer"));
        return;
    }
    if (!search_->status.ok()) {
        addLine(fromCore(search_->status.message), Tone::Warning, TextRole::Body,
                tr("Why Plynth could not look for Unreal Engine"));
        return;
    }
    const std::vector<plynth::EngineEditor> open = openEditors();
    const QString howTo = tr("Open your project in Unreal. Plynth finds it by itself.");
    if (open.empty()) {
        addLine(search_->editors.empty() ? tr("Unreal Engine is not open") : tr("Unreal Engine is open without a project"),
                Tone::Neutral, TextRole::Label,
                tr("No Unreal editor with a project answered. Plynth looks again every few seconds"));
        addLine(search_->editors.empty() ? howTo : tr("Open the project the building should go into."), Tone::Neutral,
                TextRole::Small, tr("Plynth sends to the project open in Unreal through its Plynth Link plugin"));
        return;
    }
    const std::optional<plynth::EngineEditor> chosen = chosenEditor();
    if (!needsPicker() && chosen) {
        addLine(tr("Unreal Engine is open: %1, version %2")
                    .arg(projectOf(chosen->target), fromCore(chosen->target.engineVersion)),
                Tone::Success, TextRole::Label, plainToolTip(nativePath(chosen->target.projectRoot)));
        return;
    }
    addLine(tr("Unreal Engine is open with %1 projects").arg(open.size()), Tone::Success, TextRole::Label,
            tr("Several Unreal editors answered. Pick the project to send to"));
    auto* row = new QWidget(this);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(t.gap());
    auto* label = new QLabel(tr("Send to"), row);
    t.setText(label, TextRole::Label);
    Theme::setRole(label, Role::Hint);
    label->setFixedWidth(t.labelColumn());
    layout->addWidget(label);
    auto* picker = new QComboBox(row);
    picker_ = picker;
    label->setBuddy(picker);
    picker->setToolTip(tr("The open Unreal project the first send goes into. Later builds update only that project"));
    for (const plynth::EngineEditor& editor : open) {
        picker->addItem(tr("%1, version %2").arg(projectOf(editor.target), fromCore(editor.target.engineVersion)),
                        fromCore(editor.id));
        if (chosen && editor.id == chosen->id)
            picker->setCurrentIndex(picker->count() - 1);
    }
    // Connected after the list is filled, as filling it changes the current entry too.
    connect(picker, &QComboBox::currentIndexChanged, this, [this, picker](int index) {
        if (index < 0)
            return;
        chosenId_ = picker->itemData(index).toString().toStdString();
        QTimer::singleShot(0, this, &UnrealLinkSection::rebuild);
    });
    layout->addWidget(picker, 1);
    switches_.append(picker);
    column_->addWidget(row);
}

// Adds where the building goes: the project of the first send, or the linked project.
void UnrealLinkSection::addTargetLine()
{
    const QString building = fromCore(plynth::unrealBuildingName(state_.projectName));
    const std::optional<plynth::EngineEditor> chosen = chosenEditor();
    if (options_.target) {
        const QString linked = projectOf(*options_.target);
        if (chosen && !sameProject(*options_.target, chosen->target)) {
            addLine(tr("Linked to %1, but Unreal Engine has %2 open. Send to Unreal puts the building into %2 and links it there.")
                        .arg(linked, projectOf(chosen->target)),
                    Tone::Warning, TextRole::Small, tr("Builds update only the linked project, and only while it is open"));
            return;
        }
        addLine(options_.syncAfterBuild
                    ? tr("Linked to %1. Sync sends only what changed to Content/Plynth/%2/, and Auto sync does it after every good build.")
                          .arg(linked, building)
                    : tr("Linked to %1. Sync sends only what changed to Content/Plynth/%2/. Auto sync is off.").arg(linked, building),
                Tone::Neutral, TextRole::Body, tr("Only the linked project is updated, and only while it is open. Unlink stops that"));
        return;
    }
    if (chosen) {
        addLine(tr("Sends to %1, into Content/Plynth/%2/.").arg(projectOf(chosen->target), building), Tone::Neutral,
                TextRole::Body, tr("The first send links the building to this project, so later builds update it"));
        return;
    }
    addLine(tr("Not linked yet. The first send puts the building into Content/Plynth/%1/ of the open project.").arg(building),
            Tone::Neutral, TextRole::Small, tr("Nothing is sent until you press Send to Unreal"));
}

// Adds the choices of the link, then what to send, the gameplay data and the starter level switches in a folded
// section whose header counts the ones that are not at their default.
void UnrealLinkSection::addSwitches()
{
    const Theme& t = Theme::instance();
    auto addBox = [&](QWidget* parent, const QString& text, bool on, const QString& tip,
                      std::function<void(bool)> onClick) {
        auto* box = new QCheckBox(text, parent);
        t.setText(box, TextRole::Body);
        box->setChecked(on);
        box->setToolTip(tip);
        connect(box, &QCheckBox::toggled, this, [onClick](bool now) { onClick(now); }, Qt::QueuedConnection);
        switches_.append(box);
        return box;
    };
    column_->addWidget(addBox(this, tr("Pack with materials"), options_.packMaterials,
                              tr("On: the materials and textures go to Unreal as ready material assets on the meshes. "
                                 "Off: meshes only, with Unreal's default material in each named slot"),
                              [this](bool on) {
                                  saveLink([on](plynth::EngineLinkOptions& link) { link.packMaterials = on; });
                              }));
    column_->addWidget(addBox(this, tr("Auto sync"), options_.syncAfterBuild,
                              tr("On: after every good build Plynth syncs the building into the linked Unreal project, "
                                 "sending only what changed. It does nothing until the building has been sent once"),
                              [this](bool on) { setAutoSyncEnabled(on); }));
    liveBox_ = addBox(this, tr("Live sync"), options_.liveSync, {}, [this](bool on) { setLiveSyncEnabled(on); });
    column_->addWidget(liveBox_);
    column_->addWidget(addBox(this, tr("Send as modular kit"), options_.kit,
                              tr("On: every unique wall, corner and opening piece is sent once, with collision, and a "
                                 "layout file saying where each goes, as well as the building. Off: the building only. "
                                 "A plain GLB export always writes the full building"),
                              [this](bool on) { setKitEnabled(on); }));
    addLine(tr("Wall, corner and opening pieces to build with in the engine. They need a library folder."), Tone::Neutral,
            TextRole::Small, tr("What the modular kit is"));
    auto* more = new InspectorSection(tr("Send options"), this);
    const auto sendBox = [&](const QString& text, bool on, const QString& tip, bool plynth::EngineSendSet::*field) {
        more->addWide(addBox(more, text, on, tip, [this, field](bool now) {
            plynth::EngineSendSet set = options_.send;
            set.*field = now;
            setSendSet(set);
        }));
    };
    sendBox(tr("Shell"), options_.send.shell,
            tr("Send the walls, floors, slabs, ceilings and roofs. Used by Send to Unreal, Sync and Auto sync"),
            &plynth::EngineSendSet::shell);
    sendBox(tr("Doors and windows"), options_.send.openings,
            tr("Send the doors and windows, each in its Plynth version or its swapped asset, with the leaves that open"),
            &plynth::EngineSendSet::openings);
    sendBox(tr("Furniture and props"), options_.send.props,
            tr("Send the furniture and everything else that is not shell, doors or windows, each in its Plynth version "
               "or its swapped asset"),
            &plynth::EngineSendSet::props);
    more->addWide(addBox(more, tr("Also send gameplay data"), options_.gameplay,
                         tr("Also send a data file with room volumes, door positions and light positions, for audio "
                            "zones, navigation and spawn points"),
                         [this](bool on) { setGameplayEnabled(on); }));
    more->addWide(addBox(more, tr("Make a starter level"), options_.starterLevel,
                         tr("Also make a level with sky, sun, fog, exposure and reflections set for buildings, the first "
                            "time. A level that is already there, and the level you have open, are never changed"),
                         [this](bool on) { setStarterLevelEnabled(on); }));
    more->addWide(addBox(more, tr("Merge small parts per floor"), options_.mergeParts,
                         tr("Join the trims, frames, rails, posts and placed kit pieces of each floor into a few meshes, "
                            "so many buildings cost less and look the same. Turn it off for games that look up trims or "
                            "kit pieces one by one. On by default"),
                         [this](bool on) { saveLink([on](plynth::EngineLinkOptions& link) { link.mergeParts = on; }); }));
    more->addWide(addBox(more, tr("Rooms floor by floor"), options_.interiorFloors,
                         tr("For buildings with %1 floors or more: send the rooms of each floor as a Blueprint of their own, so "
                            "a game can load and draw them floor by floor while the outside always shows. Stairs stay with "
                            "the building. Walls, windows and doors then show after a build and sync, not live. Off by "
                            "default")
                             .arg(plynth::kInteriorFloorsLeast),
                         [this](bool on) { saveLink([on](plynth::EngineLinkOptions& link) { link.interiorFloors = on; }); }));
    more->setAdvanced(true);
    const plynth::EngineLinkOptions plain;
    showChanged(more, {options_.send != plain.send, options_.gameplay != plain.gameplay,
                       options_.starterLevel != plain.starterLevel, options_.mergeParts != plain.mergeParts,
                       options_.interiorFloors != plain.interiorFloors});
    column_->addWidget(more);
    addGameSettings(addBox);
}

// Adds the folded game settings: the user's own door, window and light classes, World Partition streaming and HLOD
// layer, the building type tag, the draw cost switches (Nanite, distance versions, the light fade distance), how bright
// the lights are (auto from the level's sun, or a fixed scale) and how
// doors and windows reach the game (real actors only near the player, and that distance). A text is saved when its
// field is left, and refused with a line saying why when it is not a path or a type Unreal can take.
void UnrealLinkSection::addGameSettings(
    const std::function<QCheckBox*(QWidget*, const QString&, bool, const QString&, std::function<void(bool)>)>& addBox)
{
    const Theme& t = Theme::instance();
    auto* game = new InspectorSection(tr("Game settings"), this);
    const auto field = [&](const QString& label, const std::string& now, const QString& hint, const QString& tip,
                           bool isType, std::string plynth::EngineLinkOptions::*member) {
        auto* edit = new QLineEdit(fromCore(now), game);
        t.setText(edit, TextRole::Body);
        edit->setPlaceholderText(hint);
        edit->setToolTip(tip);
        edit->setClearButtonEnabled(true);
        connect(edit, &QLineEdit::editingFinished, this, [this, edit, isType, member, label]() {
            const std::string text = edit->text().trimmed().toStdString();
            if (text == options_.*member)
                return;
            const bool good = text.empty() || (isType ? plynth::isBuildingType(text) : plynth::isUnrealContentPath(text));
            if (!good) {
                error_ = isType ? tr("%1 takes up to 40 letters, digits, spaces, _ or -, for example House.").arg(label)
                                : tr("%1 takes an Unreal path such as /Game/Gameplay/BP_MyDoor, or nothing for "
                                     "Plynth's own.").arg(label);
                emit changed();
                return;
            }
            saveLink([text, member](plynth::EngineLinkOptions& link) { link.*member = text; });
        }, Qt::QueuedConnection);
        switches_.append(edit);
        game->addRow(label, edit);
    };
    field(tr("Door class"), options_.doorClass, tr("Plynth's door"),
          tr("Your own door Blueprint, placed in place of Plynth's at each door with the same mesh, place and values "
             "(LeafMesh, OpenAngle, Opening, RoomFront, RoomBack). Empty: Plynth's door, which opens, closes and locks"),
          false, &plynth::EngineLinkOptions::doorClass);
    field(tr("Window class"), options_.windowClass, tr("Plynth's window"),
          tr("Your own window Blueprint, placed in place of Plynth's at each window. Empty: Plynth's window"),
          false, &plynth::EngineLinkOptions::windowClass);
    field(tr("Light class"), options_.lightClass, tr("Plynth's lights"),
          tr("Your own light Blueprint, placed in place of each light with its Intensity, LightColor, AttenuationRadius, "
             "CastShadows and Room. Empty: Plynth's lights and the building's light switch, which turns rooms on, off and dims them"),
          false, &plynth::EngineLinkOptions::lightClass);
    field(tr("Building type"), options_.buildingType, tr("None"),
          tr("The kind of building, for example House. It reaches Unreal as the actor tag Type.House, next to the "
             "size, floor and style tags, so PCG rules and game code can pick buildings by it"),
          true, &plynth::EngineLinkOptions::buildingType);
    game->addWide(addBox(game, tr("Stream with World Partition"), options_.spatiallyLoaded,
                         tr("On: placed copies load and unload with the World Partition grid. Off: always loaded. It "
                            "only matters in a World Partition level"),
                         [this](bool on) {
                             saveLink([on](plynth::EngineLinkOptions& link) { link.spatiallyLoaded = on; });
                         }));
    field(tr("HLOD layer"), options_.hlodLayer, tr("None"),
          tr("The World Partition HLOD layer that merges far copies into one cheap mesh, for example "
             "/Game/Plynth/HLOD_Plynth_Buildings. Plynth makes it when it is missing. Empty: no layer"),
          false, &plynth::EngineLinkOptions::hlodLayer);
    game->addWide(addBox(game, tr("Nanite"), options_.nanite,
                         tr("On: every opaque mesh of the building uses Nanite with all its triangles and a full detail "
                            "fallback, so many copies in one level cost few draws. Glass never uses Nanite. Off: no mesh "
                            "uses Nanite"),
                         [this](bool on) { saveLink([on](plynth::EngineLinkOptions& link) { link.nanite = on; }); }));
    game->addWide(addBox(game, tr("Distance versions without Nanite"), options_.lods,
                         tr("On: meshes that do not use Nanite, such as glass, get distance versions Unreal Engine makes at "
                            "half and a quarter of their triangles. The mesh itself is never changed"),
                         [this](bool on) { saveLink([on](plynth::EngineLinkOptions& link) { link.lods = on; }); }));
    game->addWide(addBox(game, tr("Lighter small props"), options_.cheapSmallProps,
                         tr("On: props up to 0.5 m stay out of Lumen's distance fields and props up to 0.15 m have no "
                            "collision, so many buildings cost less. Off: every prop keeps both"),
                         [this](bool on) {
                             saveLink([on](plynth::EngineLinkOptions& link) { link.cheapSmallProps = on; });
                         }));
    auto* lightDistance = new QDoubleSpinBox(game);
    lightDistance->setDecimals(0);
    lightDistance->setRange(0.0, plynth::kMaxLightDistance);
    lightDistance->setSingleStep(5.0);
    lightDistance->setValue(options_.lightDistance);
    lightDistance->setSuffix(tr(" m"));
    lightDistance->setSpecialValueText(tr("Never"));
    lightDistance->setFont(t.font(TextRole::Mono));
    lightDistance->setStyle(t.controlStyle());
    lightDistance->setToolTip(tr("The distance at which each light of the building fades out, so a street of buildings "
                                 "does not light every room. Lights outside the rooms reach twice as far. 0: never"));
    connect(lightDistance, &QDoubleSpinBox::editingFinished, this, [this, lightDistance] {
        const double value = lightDistance->value();
        if (value == options_.lightDistance)
            return;
        saveLink([value](plynth::EngineLinkOptions& link) { link.lightDistance = value; });
    });
    switches_.append(lightDistance);
    game->addRow(tr("Lights fade at"), lightDistance);
    auto* lightScale = new QDoubleSpinBox(game);
    lightScale->setDecimals(4);
    lightScale->setRange(0.0, plynth::kMaxLightScale);
    lightScale->setSingleStep(0.001);
    lightScale->setValue(options_.lightScale.value_or(0.0));
    lightScale->setPrefix(tr("x "));
    lightScale->setSpecialValueText(tr("Auto, from the level's sun"));
    lightScale->setFont(t.font(TextRole::Mono));
    lightScale->setStyle(t.controlStyle());
    lightScale->setToolTip(tr("How bright the building's lights are in Unreal Engine. Auto: they follow the level's "
                              "sun, with real brightness beside a real sun of 2000 lux or more, less beside a dimmer "
                              "sun, and set to the moon at night. A number multiplies the real lumens of every light "
                              "instead, by day and night, for example 0.005 beside a sun of 10 lux. 0 is Auto"));
    connect(lightScale, &QDoubleSpinBox::editingFinished, this, [this, lightScale] {
        const double value = lightScale->value();
        const std::optional<double> chosen = value > 0.0 ? std::optional<double>(value) : std::nullopt;
        if (chosen == options_.lightScale)
            return;
        saveLink([chosen](plynth::EngineLinkOptions& link) { link.lightScale = chosen; });
    });
    switches_.append(lightScale);
    game->addRow(tr("Light brightness"), lightScale);
    auto* shadowsPerRoom = new QSpinBox(game);
    shadowsPerRoom->setRange(0, plynth::kMaxShadowsPerRoom);
    shadowsPerRoom->setValue(options_.shadowsPerRoom);
    shadowsPerRoom->setSpecialValueText(tr("None"));
    shadowsPerRoom->setFont(t.font(TextRole::Mono));
    shadowsPerRoom->setStyle(t.controlStyle());
    shadowsPerRoom->setEnabled(!options_.allShadows);
    shadowsPerRoom->setToolTip(tr("How many lights in one room cast shadows in Unreal Engine: the room's main light "
                                  "first, then its strongest. The rest light the room without shadows, so Virtual Shadow "
                                  "Maps stay sharp. Outside the rooms only main lights cast shadows. A project light "
                                  "budget that is on decides instead"));
    connect(shadowsPerRoom, &QSpinBox::editingFinished, this, [this, shadowsPerRoom] {
        const int value = shadowsPerRoom->value();
        if (value == options_.shadowsPerRoom)
            return;
        saveLink([value](plynth::EngineLinkOptions& link) { link.shadowsPerRoom = value; });
    });
    switches_.append(shadowsPerRoom);
    game->addRow(tr("Shadows per room"), shadowsPerRoom);
    game->addWide(addBox(game, tr("Every light casts shadows"), options_.allShadows,
                         tr("On: every real light casts shadows with no limit, as before 0.6.1. Many shadowed lights on "
                            "one place make Unreal draw blocky shadows. Off: the shadows per room above"),
                         [this](bool on) { saveLink([on](plynth::EngineLinkOptions& link) { link.allShadows = on; }); }));
    game->addWide(addBox(game, tr("Doors and windows open only near the player"), options_.openingsNear,
                         tr("On: doors and windows are still meshes of the building and become real door and window "
                            "actors that open and close only near the player, so a city of buildings holds few actors. "
                            "They look the same at every distance. Off: every door and window is a real actor everywhere"),
                         [this](bool on) { saveLink([on](plynth::EngineLinkOptions& link) { link.openingsNear = on; }); }));
    auto* openingsRadius = new QDoubleSpinBox(game);
    openingsRadius->setDecimals(0);
    openingsRadius->setRange(1.0, plynth::kMaxOpeningsRadius);
    openingsRadius->setSingleStep(5.0);
    openingsRadius->setValue(options_.openingsRadius);
    openingsRadius->setSuffix(tr(" m"));
    openingsRadius->setFont(t.font(TextRole::Mono));
    openingsRadius->setStyle(t.controlStyle());
    openingsRadius->setToolTip(tr("How near the player a door or window must be to become a real actor that opens"));
    connect(openingsRadius, &QDoubleSpinBox::editingFinished, this, [this, openingsRadius] {
        const double value = openingsRadius->value();
        if (value == options_.openingsRadius)
            return;
        saveLink([value](plynth::EngineLinkOptions& link) { link.openingsRadius = value; });
    });
    switches_.append(openingsRadius);
    game->addRow(tr("Doors open within"), openingsRadius);
    game->addWide(addBox(game, tr("Also send a packed level"), options_.packedLevel,
                         tr("On: also makes a level of the building's still meshes (LV_<Building>_Packed) and the Packed "
                            "Level Actor made from it (BPP_<Building>), placed beside the building, for static buildings "
                            "nobody enters. It has no lights, real doors or windows or interior"),
                         [this](bool on) { saveLink([on](plynth::EngineLinkOptions& link) { link.packedLevel = on; }); }));
    game->setAdvanced(true);
    const plynth::EngineLinkOptions plain;
    showChanged(game, {options_.doorClass != plain.doorClass, options_.windowClass != plain.windowClass,
                       options_.lightClass != plain.lightClass, options_.buildingType != plain.buildingType,
                       options_.spatiallyLoaded != plain.spatiallyLoaded, options_.hlodLayer != plain.hlodLayer,
                       options_.nanite != plain.nanite, options_.lods != plain.lods,
                       options_.cheapSmallProps != plain.cheapSmallProps, options_.lightDistance != plain.lightDistance,
                       options_.openingsNear != plain.openingsNear, options_.openingsRadius != plain.openingsRadius,
                       options_.packedLevel != plain.packedLevel, options_.lightScale != plain.lightScale,
                       options_.shadowsPerRoom != plain.shadowsPerRoom, options_.allShadows != plain.allShadows});
    column_->addWidget(game);
}

// Adds the looks of the building in a folded section whose header counts the ones that are set (issues 245, 253 and
// 257): the variation of the whole Blueprint or of one placed copy, the cheap glass far away and the fake interiors.
void UnrealLinkSection::addLooks()
{
    const Theme& t = Theme::instance();
    auto* looks = new InspectorSection(tr("Variation and windows"), this);
    if (!looksCopy_.empty() && options_.copyVariations.count(looksCopy_) == 0)
        looksCopy_.clear();

    auto* target = new QComboBox(looks);
    target->setToolTip(tr("Change the whole Blueprint, which every placed copy shows, or one placed copy in the open "
                          "Unreal level, found by its label"));
    target->addItem(tr("Every copy"), QString());
    for (const auto& [label, variation] : options_.copyVariations) {
        target->addItem(fromCore(label), fromCore(label));
        if (label == looksCopy_)
            target->setCurrentIndex(target->count() - 1);
    }
    connect(target, &QComboBox::currentIndexChanged, this, [this, target](int index) {
        looksCopy_ = index < 0 ? std::string() : target->itemData(index).toString().toStdString();
        QTimer::singleShot(0, this, &UnrealLinkSection::rebuild);
    });
    switches_.append(target);
    looks->addRow(tr("Changes"), target);

    auto* adding = new QWidget(looks);
    auto* addLayout = new QHBoxLayout(adding);
    addLayout->setContentsMargins(0, 0, 0, 0);
    addLayout->setSpacing(t.gap());
    auto* copyName = new QLineEdit(adding);
    copyName->setPlaceholderText(tr("Label of a placed copy"));
    copyName->setToolTip(tr("The label a placed copy has in the Unreal level, such as %1_2. Its own variation is "
                            "kept in the level at the next send while that level is open")
                             .arg(fromCore(plynth::unrealBuildingName(state_.projectName))));
    auto* addCopy = makeButton(adding, tr("Add copy"), tr("Give this placed copy its own variation"), Role::Secondary);
    connect(addCopy, &QPushButton::clicked, this, [this, copyName] {
        const std::string label = copyName->text().trimmed().toStdString();
        if (label.empty() || label.size() > 255)
            return;
        looksCopy_ = label;
        const plynth::EngineVariation start = options_.variation;
        saveLink([label, start](plynth::EngineLinkOptions& link) { link.copyVariations.emplace(label, start); });
    });
    addLayout->addWidget(copyName, 1);
    addLayout->addWidget(addCopy);
    if (!looksCopy_.empty()) {
        auto* forget = makeButton(adding, tr("Forget copy"), tr("The copy shows the Blueprint's variation again"),
                                  Role::Secondary);
        const std::string label = looksCopy_;
        connect(forget, &QPushButton::clicked, this, [this, label] {
            looksCopy_.clear();
            saveLink([label](plynth::EngineLinkOptions& link) { link.copyVariations.erase(label); });
        });
        addLayout->addWidget(forget);
        switches_.append(forget);
    }
    switches_.append(copyName);
    switches_.append(addCopy);
    looks->addWide(adding);

    const plynth::EngineVariation shown =
        looksCopy_.empty() ? options_.variation : options_.copyVariations.at(looksCopy_);
    const std::string copy = looksCopy_;
    // Stores one change of the variation shown, for the Blueprint or the chosen copy.
    const auto store = [this, copy](std::function<void(plynth::EngineVariation&)> change) {
        saveLink([copy, change](plynth::EngineLinkOptions& link) {
            change(copy.empty() ? link.variation : link.copyVariations[copy]);
        });
    };
    const auto number = [&](double value, double top, double step, const QString& tip) {
        auto* box = new QDoubleSpinBox(looks);
        box->setDecimals(2);
        box->setRange(0.0, top);
        box->setSingleStep(step);
        box->setValue(value);
        box->setFont(t.font(TextRole::Mono));
        box->setStyle(t.controlStyle());
        box->setToolTip(tip);
        switches_.append(box);
        return box;
    };
    auto* tintRow = new QWidget(looks);
    auto* tintLayout = new QHBoxLayout(tintRow);
    tintLayout->setContentsMargins(0, 0, 0, 0);
    tintLayout->setSpacing(t.gap());
    const QStringList parts = {tr("red"), tr("green"), tr("blue")};
    for (int i = 0; i < 3; ++i) {
        auto* box = number(shown.tint[static_cast<std::size_t>(i)], plynth::kEngineTintLimit, 0.05,
                           tr("How much of the %1 of every colour shows: 1 changes nothing").arg(parts[i]));
        connect(box, &QDoubleSpinBox::editingFinished, this, [store, box, i] {
            const double value = box->value();
            store([i, value](plynth::EngineVariation& v) { v.tint[static_cast<std::size_t>(i)] = value; });
        });
        tintLayout->addWidget(box, 1);
    }
    looks->addRow(tr("Tint"), tintRow);
    const auto unitRow = [&](const QString& label, double value, const QString& tip, double plynth::EngineVariation::*field) {
        auto* box = number(value, 1.0, 0.05, tip);
        connect(box, &QDoubleSpinBox::editingFinished, this, [store, box, field] {
            const double now = box->value();
            store([field, now](plynth::EngineVariation& v) { v.*field = now; });
        });
        looks->addRow(label, box);
    };
    unitRow(tr("Wear"), shown.wear, tr("Worn edges, from 0 (none) to 1. With Wear from the building's shape on, it goes "
                                       "on the real edges"), &plynth::EngineVariation::wear);
    unitRow(tr("Dirt"), shown.dirt, tr("Dirt, from 0 (none) to 1. With Wear from the building's shape on, it gathers in "
                                       "the real corners"), &plynth::EngineVariation::dirt);
    unitRow(tr("Random"), shown.random, tr("How much each placed copy varies by where it stands, from 0 to 1, so copies "
                                           "placed by hand or by PCG do not look the same"),
            &plynth::EngineVariation::random);

    auto* farBox = new QCheckBox(tr("Cheap glass far away"), looks);
    t.setText(farBox, TextRole::Body);
    farBox->setChecked(options_.farGlassDistance > 0.0);
    farBox->setToolTip(tr("From the distance below on, windows show an opaque glass that costs far less to draw. Up "
                          "close they keep their see-through glass. On by default. Off keeps see-through glass at every distance"));
    connect(farBox, &QCheckBox::clicked, this, [this](bool on) {
        saveLink([on](plynth::EngineLinkOptions& link) { link.farGlassDistance = on ? plynth::kDefaultFarGlassDistance : 0.0; });
    }, Qt::QueuedConnection);
    switches_.append(farBox);
    looks->addWide(farBox);
    auto* distance = number(options_.farGlassDistance > 0.0 ? options_.farGlassDistance : plynth::kDefaultFarGlassDistance,
                            100000.0, 5.0, tr("The distance in metres from which the opaque glass shows"));
    distance->setDecimals(1);
    distance->setMinimum(1.0);
    distance->setSuffix(tr(" m"));
    distance->setEnabled(options_.farGlassDistance > 0.0);
    connect(distance, &QDoubleSpinBox::editingFinished, this, [this, distance] {
        if (options_.farGlassDistance <= 0.0)
            return;
        const double value = distance->value();
        saveLink([value](plynth::EngineLinkOptions& link) { link.farGlassDistance = value; });
    });
    looks->addRow(tr("From"), distance);
    if (context_) {
        const bool farVersion = context_().project.settings.budget.farProxy.enabledFor(true);
        auto* farNote = new QLabel(farVersion ? tr("Far version of the building: on. Turn it off under Export budget.")
                                              : tr("Far version of the building: off. Turn it on under Export budget."),
                                   looks);
        farNote->setWordWrap(true);
        t.setText(farNote, TextRole::Small);
        farNote->setToolTip(tr("A merged mesh with one baked texture that shows from far away. It makes a send take "
                               "longer because the build bakes it. Nothing changes up close"));
        looks->addWide(farNote);
    }

    auto* interiors = new QCheckBox(tr("Fake interiors"), looks);
    t.setText(interiors, TextRole::Body);
    interiors->setChecked(options_.fakeInteriors);
    interiors->setToolTip(tr("The windows show pictures of rooms that move with the view instead of glass, for a "
                             "building nobody goes into. Its real rooms are still sent"));
    connect(interiors, &QCheckBox::clicked, this, [this](bool on) {
        saveLink([on](plynth::EngineLinkOptions& link) { link.fakeInteriors = on; });
    }, Qt::QueuedConnection);
    switches_.append(interiors);
    looks->addWide(interiors);
    auto* source = new QComboBox(looks);
    source->addItem(tr("The building's own rooms"));
    source->addItem(options_.interiorsFolder.empty() ? tr("A folder of pictures...")
                                                     : tr("Folder %1").arg(fromCore(options_.interiorsFolder)));
    source->setCurrentIndex(options_.interiorsFolder.empty() ? 0 : 1);
    source->setToolTip(tr("Where the room pictures come from: renders of the largest rooms of this building, or PNG "
                          "or JPEG pictures from a folder of your library"));
    source->setEnabled(options_.fakeInteriors);
    connect(source, &QComboBox::activated, this, [this](int index) {
        if (index == 0) {
            saveLink([](plynth::EngineLinkOptions& link) { link.interiorsFolder.clear(); });
            return;
        }
        const QString folder = QFileDialog::getExistingDirectory(this, tr("Folder of room pictures"),
                                                                 fromCore(options_.interiorsFolder));
        if (folder.isEmpty()) {
            QTimer::singleShot(0, this, &UnrealLinkSection::rebuild);
            return;
        }
        const std::string chosen = QDir::fromNativeSeparators(folder).toStdString();
        saveLink([chosen](plynth::EngineLinkOptions& link) { link.interiorsFolder = chosen; });
    });
    switches_.append(source);
    looks->addRow(tr("Pictures"), source);

    looks->setAdvanced(true);
    showChanged(looks, {options_.variation != plynth::EngineVariation{}, !options_.copyVariations.empty(),
                        options_.farGlassDistance != plynth::kDefaultFarGlassDistance, options_.fakeInteriors,
                        !options_.interiorsFolder.empty()});
    column_->addWidget(looks);
}

// Makes a button with a style role. The caller puts it in its row.
QPushButton* UnrealLinkSection::makeButton(QWidget* row, const QString& text, const QString& tip, Role role)
{
    auto* button = new QPushButton(text, row);
    button->setToolTip(tip);
    Theme::setRole(button, role);
    return button;
}

// True when the main button is Sync: the building is linked and the open editor is that project, or none is open
// yet. It is Send to Unreal before the first send and when another project is open.
bool UnrealLinkSection::syncIsNext() const
{
    if (!options_.target)
        return false;
    const std::optional<plynth::EngineEditor> chosen = chosenEditor();
    return !chosen || sameProject(*options_.target, chosen->target);
}

// Adds the buttons in two rows in fixed places. Above: Remove from Unreal at the left and Look again at the right.
// Below: Send anyway after a blocked send and Unlink at the left, Send to Unreal or Sync at the right, filled when it
// is the page's next step. Cancel is on the progress line while a send runs.
void UnrealLinkSection::addButtons()
{
    const Theme& t = Theme::instance();
    const std::optional<plynth::EngineEditor> chosen = chosenEditor();
    const QString building = fromCore(plynth::unrealBuildingName(state_.projectName));

    auto* top = new QWidget(this);
    auto* topRow = new QHBoxLayout(top);
    topRow->setContentsMargins(0, t.unit(), 0, 0);
    topRow->setSpacing(t.gapTight());
    QPushButton* again = makeButton(top, tr("Look again"), tr("Ask the Unreal editors on this computer again"),
                                    Role::Ghost);
    connect(again, &QPushButton::clicked, this, &UnrealLinkSection::lookForEditors, Qt::QueuedConnection);
    removeButton_ = makeButton(top, tr("Remove from Unreal..."),
                               tr("Take %1 out of the level open in Unreal and unlink it. Asks first, and can also delete "
                                  "Content/Plynth/%1/")
                                   .arg(building),
                               Role::Danger);
    connect(removeButton_, &QPushButton::clicked, this, &UnrealLinkSection::removeFromUnreal, Qt::QueuedConnection);
    topRow->addWidget(removeButton_);
    cleanButton_ = makeButton(top, tr("Clean shared materials..."),
                              tr("List the shared material instances and textures in Unreal that no building or other "
                                 "asset uses, then delete them if you agree"),
                              Role::Ghost);
    connect(cleanButton_, &QPushButton::clicked, this, &UnrealLinkSection::cleanShared, Qt::QueuedConnection);
    topRow->addWidget(cleanButton_);
    topRow->addStretch(1);
    topRow->addWidget(again);
    column_->addWidget(top);

    auto* main = new QWidget(this);
    auto* mainRow = new QHBoxLayout(main);
    mainRow->setContentsMargins(0, 0, 0, 0);
    mainRow->setSpacing(t.gapTight());
    if (report_ && report_->status.code == plynth::ErrorCode::QualityFailed) {
        anywayButton_ = makeButton(main, tr("Send anyway..."),
                                   tr("Send with the failed checks left as they are. Asks first"), Role::Danger);
        connect(anywayButton_, &QPushButton::clicked, this, &UnrealLinkSection::sendAnyway, Qt::QueuedConnection);
        mainRow->addWidget(anywayButton_);
    }
    unlinkButton_ = makeButton(main, tr("Unlink"),
                               tr("Forget the linked Unreal project, so builds no longer update it. What is already in "
                                  "Unreal stays as it is"),
                               Role::Ghost);
    connect(unlinkButton_, &QPushButton::clicked, this, &UnrealLinkSection::unlink, Qt::QueuedConnection);
    mainRow->addWidget(unlinkButton_);
    mainRow->addStretch(1);
    const bool syncing = syncIsNext();
    QString sendTip;
    if (syncing) {
        sendTip = tr("Send only what changed since the last send into the linked project. Pieces that did not change are "
                     "left alone, and the ones that did are updated in place so references to them stay");
    } else if (chosen) {
        sendTip = tr("Put the building into %1 under Content/Plynth/%2/ and link it, so Sync and every good build can "
                     "update it")
                      .arg(projectOf(chosen->target), building);
    } else {
        sendTip = tr("Put the building into the open Unreal project. Open Unreal first");
    }
    sendButton_ = makeButton(main, syncing ? tr("Sync") : tr("Send to Unreal"), sendTip, Role::Secondary);
    connect(sendButton_, &QPushButton::clicked, this, [this]() { send(false); }, Qt::QueuedConnection);
    mainRow->addWidget(sendButton_);
    column_->addWidget(main);
}

// Adds what the last send did: when, the result, where it went, what it sent and the checks.
void UnrealLinkSection::addLastSend()
{
    if (!report_)
        return;
    const plynth::EngineLinkReport& r = *report_;
    // When, how long and the result always show, with anything that needs a look. The rest is folded.
    QWidget* top = addGrid(tr("Last send"));
    QWidget* grid = top;
    const QDateTime when = QDateTime::fromSecsSinceEpoch(r.startedAt.time_since_epoch().count()).toLocalTime();
    addRow(grid, tr("At"), when.toString(QStringLiteral("yyyy-MM-dd HH:mm")), true);
    addRow(grid, tr("Took"), tr("%1 s").arg(r.elapsedMs / 1000.0, 0, 'f', 1), true);
    const bool blocked = r.status.code == plynth::ErrorCode::QualityFailed;
    addRow(grid, tr("Result"),
           r.status.ok() && r.removed                    ? tr("Removed from Unreal")
           : r.status.ok() && r.sharedClean == "dry_run" ? tr("Shared materials listed, nothing deleted")
           : r.status.ok() && r.sharedClean == "done"    ? tr("Shared materials cleaned")
           : r.status.ok()            ? (r.exported.forced ? tr("Sent past failed checks") : tr("Sent"))
           : blocked      ? tr("Blocked, nothing sent")
                          : fromCore(r.status.message),
           false);
    auto* details = new InspectorSection(tr("Send details"), this);
    details->setToolTip(tr("What the last send to Unreal did"));
    details->setAdvanced(true);
    grid = makeGrid(details);
    details->addWide(grid);
    reportColumn_->addWidget(details);
    if (r.target)
        addRow(grid, tr("Project"),
               tr("%1, version %2").arg(projectOf(*r.target), fromCore(r.target->engineVersion)), false);
    if (!r.contentPath.empty())
        addRow(grid, tr("Folder"), fromCore(r.contentPath), true);
    if (!r.parts.empty()) {
        QStringList delivered;
        for (const std::string& name : r.parts)
            delivered.append(name == "shell" ? tr("shell") : tr("doors, windows and props"));
        addRow(grid, tr("Sent parts"), delivered.join(QStringLiteral(", ")), false);
    }
    if (r.sync) {
        const plynth::EngineLinkReport::Sync& s = *r.sync;
        if (s.everything) {
            addRow(grid, tr("Changes"), tr("Everything was sent: no earlier send to this project to compare with"), false);
        } else {
            addRow(grid, tr("Changes"),
                   tr("%1 changed, %2 unchanged meshes; %3 materials and %4 textures changed")
                       .arg(s.changedMeshes)
                       .arg(s.unchangedMeshes)
                       .arg(s.changedMaterials)
                       .arg(s.changedTextures),
                   false);
        }
    }
    if (r.timing) {
        const plynth::EngineLinkReport::Timing& tm = *r.timing;
        const QString worker = tm.workerMs > 0 ? tr(" (export %1 s)").arg(tm.workerMs / 1000.0, 0, 'f', 1) : tr(" (kept)");
        QString time = tr("Export %1 s%2, Unreal import %3 s, whole send %4 s")
                           .arg(tm.exportMs / 1000.0, 0, 'f', 1)
                           .arg(worker)
                           .arg(tm.editorMs / 1000.0, 0, 'f', 1)
                           .arg(r.elapsedMs / 1000.0, 0, 'f', 1);
        if (tm.buildingMs > 0) time += tr(", building in Unreal after %1 s").arg(tm.buildingMs / 1000.0, 0, 'f', 1);
        addRow(grid, tr("Time"), time, true);
    }
    if (!r.exported.materialsFile.empty())
        addRow(grid, tr("Materials file"), nativePath(r.exported.materialsFile), true);
    addRow(grid, tr("Choices"), r.packMaterials ? tr("Pack with materials") : tr("Meshes only"), false);

    const plynth::ExportBudgetReport& measure = r.exported.budget;
    if (measure.performance.measured) {
        const plynth::PerformanceCounts& b = measure.performance.building;
        const auto of = [](long long value, const std::optional<long long>& limit) {
            return limit ? UnrealLinkSection::tr("%1 of %2").arg(value).arg(*limit) : QString::number(value);
        };
        const std::optional<long long> drawLimit = measure.budget.drawCalls ? std::optional<long long>(*measure.budget.drawCalls) : std::nullopt;
        const std::optional<long long> lightLimit = measure.budget.lights ? std::optional<long long>(*measure.budget.lights) : std::nullopt;
        const std::optional<long long> shadowLimit = measure.budget.shadowLights ? std::optional<long long>(*measure.budget.shadowLights) : std::nullopt;
        addRow(grid, tr("Draw calls"), of(b.drawCalls, drawLimit), false);
        addRow(grid, tr("Texture memory"),
               measure.budget.textureMemory ? tr("%1 of %2").arg(fromCore(plynth::memoryWords(b.textureMemory)),
                                                                  fromCore(plynth::memoryWords(*measure.budget.textureMemory)))
                                            : fromCore(plynth::memoryWords(b.textureMemory)),
               false);
        addRow(grid, tr("Lights"), tr("%1, %2 cast shadows").arg(of(b.lights, lightLimit), of(b.shadowLights, shadowLimit)), false);
    }

    int meshes = 0, textures = 0, materials = 0, files = 0;
    int created = 0, updated = 0, unchanged = 0, removed = 0;
    for (const plynth::EngineAssetResult& asset : r.assets) {
        if (asset.action == "removed") {
            ++removed;
            continue;
        }
        if (asset.action == "created")
            ++created;
        else if (asset.action == "updated")
            ++updated;
        else
            ++unchanged;
        if (asset.kind == "static_mesh")
            ++meshes;
        else if (asset.kind == "texture")
            ++textures;
        else if (asset.kind == "material" || asset.kind == "material_instance")
            ++materials;
        else
            ++files;
    }
    if (!r.assets.empty()) {
        QStringList sentParts{countText(meshes, tr("1 mesh"), tr("%1 meshes"))};
        if (textures > 0)
            sentParts.append(countText(textures, tr("1 texture"), tr("%1 textures")));
        if (materials > 0)
            sentParts.append(countText(materials, tr("1 material"), tr("%1 materials")));
        if (files > 0)
            sentParts.append(countText(files, tr("1 data file"), tr("%1 data files")));
        addRow(grid, tr("Sent"), sentParts.join(QStringLiteral(", ")), false);
        QStringList changes;
        if (created > 0)
            changes.append(tr("%1 new").arg(created));
        if (updated > 0)
            changes.append(tr("%1 updated in place").arg(updated));
        if (unchanged > 0)
            changes.append(tr("%1 unchanged").arg(unchanged));
        if (removed > 0)
            changes.append(tr("%1 removed").arg(removed));
        addRow(grid, tr("Assets"), changes.join(QStringLiteral(", ")), false);
    }
    if (!r.actors.empty()) {
        int spawned = 0, kept = 0, gone = 0;
        for (const plynth::EngineActorResult& actor : r.actors) {
            if (actor.action == "spawned")
                ++spawned;
            else if (actor.action == "kept")
                ++kept;
            else
                ++gone;
        }
        QStringList parts;
        if (spawned > 0)
            parts.append(tr("%1 placed").arg(spawned));
        if (kept > 0)
            parts.append(tr("%1 kept where they were").arg(kept));
        if (gone > 0)
            parts.append(tr("%1 removed").arg(gone));
        addRow(grid, tr("In the level"), parts.join(QStringLiteral(", ")), false);
    }
    if (!r.userSlots.empty()) {
        QStringList kept, gone;
        for (const plynth::EngineSlotResult& slot : r.userSlots) {
            const QString name = fromCore(slot.slot);
            if (slot.state == "gone")
                gone.append(name);
            else
                kept.append(tr("%1 (%2)").arg(name, fromCore(slot.material)));
        }
        if (!kept.isEmpty())
            addRow(grid, tr("Your materials kept"), kept.join(QStringLiteral(", ")), false);
        if (!gone.isEmpty())
            addRow(top, tr("Your materials gone"),
                   tr("%1. The wall or part is no longer in the building, so these slots are not used.")
                       .arg(gone.join(QStringLiteral(", "))),
                   false);
    }
    if (!r.exported.checks.empty()) {
        int pass = 0, warn = 0, failed = 0, broke = 0;
        for (const plynth::QualityCheckResult& check : r.exported.checks) {
            if (check.status == plynth::QualityStatus::Pass)
                ++pass;
            else if (check.status == plynth::QualityStatus::Warning)
                ++warn;
            else if (check.status == plynth::QualityStatus::Fail)
                ++failed;
            else if (check.status == plynth::QualityStatus::Error)
                ++broke;
        }
        QString checks = tr("%1 passed, %2, %3")
                             .arg(pass)
                             .arg(countText(warn, tr("1 warning"), tr("%1 warnings")), tr("%1 failed").arg(failed));
        // A check that broke does not block the send (issue 186), but it is still counted.
        if (broke > 0)
            checks += tr(", %1 check errors").arg(broke);
        addRow(grid, tr("Checks"), checks, false);
    }
    if (!r.checks.empty()) {
        int pass = 0;
        for (const plynth::EngineCheckResult& check : r.checks)
            if (check.status == "pass")
                ++pass;
        addRow(grid, tr("Unreal checks"), tr("%1 of %2 passed").arg(pass).arg(r.checks.size()), false);
        for (const plynth::EngineCheckResult& check : r.checks)
            if (check.status != "pass" && check.status != "skipped" && !check.message.empty())
                addRow(top, tr("Unreal warns"), fromCore(check.message), false);
    }
    if (!r.notes.empty()) {
        QStringList notes;
        for (const std::string& note : r.notes)
            notes.append(fromCore(note));
        addRow(top, tr("Notes"), notes.join(QStringLiteral(" ")), false);
    }
    if (!r.reportFile.empty())
        addRow(grid, tr("Report"), nativePath(r.reportFile), true);
    if (blocked) {
        QStringList failedNames;
        for (const plynth::QualityCheckResult& check : r.exported.checks)
            if (check.status == plynth::QualityStatus::Fail)
                failedNames.append(fromCore(check.name));
        QLabel* line = addLine(failedNames.isEmpty()
                                   ? tr("Some quality checks failed, so nothing was sent. Press Check to see them.")
                                   : tr("Not sent because these checks failed: %1.").arg(failedNames.join(QStringLiteral(", "))),
                               Tone::Warning, TextRole::Small,
                               tr("The same quality checks as the plain export, with the Unreal rules"));
        column_->removeWidget(line);
        reportColumn_->addWidget(line);
    }
}

// Starts a titled grid of names and values and returns it.
QWidget* UnrealLinkSection::addGrid(const QString& title)
{
    const Theme& t = Theme::instance();
    auto* heading = new QLabel(title, this);
    t.setText(heading, TextRole::Caption);
    heading->setContentsMargins(0, t.gapTight(), 0, 0);
    heading->setToolTip(tr("What the last send to Unreal did"));
    reportColumn_->addWidget(heading);
    QWidget* host = makeGrid(this);
    reportColumn_->addWidget(host);
    return host;
}

// Makes an empty grid of names and values.
QWidget* UnrealLinkSection::makeGrid(QWidget* parent)
{
    const Theme& t = Theme::instance();
    auto* host = new QWidget(parent);
    auto* grid = new QGridLayout(host);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(t.gap());
    grid->setVerticalSpacing(t.unit());
    grid->setColumnMinimumWidth(0, t.labelColumn());
    grid->setColumnStretch(1, 1);
    return host;
}

// Adds a name and a value in the next row of a grid. Numbers and paths use the mono font.
void UnrealLinkSection::addRow(QWidget* host, const QString& name, const QString& value, bool mono)
{
    const Theme& t = Theme::instance();
    auto* grid = static_cast<QGridLayout*>(host->layout());
    const int row = grid->rowCount();
    auto* label = new QLabel(name, host);
    t.setText(label, TextRole::Label);
    Theme::setRole(label, Role::Hint);
    auto* shown = new ElideLabel(value, host);
    t.setText(shown, mono ? TextRole::Mono : TextRole::Body);
    shown->setToolTip(plainToolTip(value));
    grid->addWidget(label, row, 0);
    grid->addWidget(shown, row, 1);
}

// Lets each switch and button follow the lock, the window's work, the link's own run and the editor search.
void UnrealLinkSection::updateEnabled()
{
    const bool running = runner_->running();
    if (running != shownBusy_) {
        shownBusy_ = running;
        emit busyChanged();
    }
    const bool usable = !locked_ && !state_.projectFolder.empty() && optionsProblem_.isEmpty();
    for (const QPointer<QWidget>& widget : switches_)
        if (widget)
            widget->setEnabled(usable && !running);
    if (liveBox_) {
        const QString blocked = liveSyncBlocked();
        liveBox_->setEnabled(usable && !running && blocked.isEmpty());
        liveBox_->setToolTip(!blocked.isEmpty()
                                 ? blocked
                                 : tr("On: furniture and lights you move, turn or remove in Plynth, and copies of furniture "
                                      "already sent, show in Unreal at once, without a build. So do walls, windows, doors "
                                      "and paint with a material sent before. Other changes need a build. "
                                      "Off: nothing changes in Unreal while you edit"));
    }
    const bool canSend = usable && !running && !state_.running && state_.notice.isEmpty() && chosenEditor().has_value() &&
                         pluginLine_->ready();
    if (sendButton_) {
        sendButton_->setEnabled(canSend);
        if (!pluginLine_->ready() && !pluginLine_->reason().isEmpty())
            sendButton_->setToolTip(pluginLine_->reason());
        Theme::setRole(sendButton_, sendIsMain() ? Role::Primary : Role::Secondary);
    }
    if (anywayButton_)
        anywayButton_->setEnabled(canSend);
    if (unlinkButton_)
        unlinkButton_->setEnabled(usable && !running && options_.target.has_value());
    if (removeButton_)
        removeButton_->setEnabled(usable && !running && !state_.running && options_.target.has_value() &&
                                  chosenEditor().has_value());
    if (cleanButton_)
        cleanButton_->setEnabled(usable && !running && !state_.running && chosenEditor().has_value());
    if (sendForCheck_ && sendIsMain()) {
        sendForCheck_ = false;
        QTimer::singleShot(0, this, [this]() { send(false); });
    }
}

// Changes the link's options through core and writes them, unless a command line session has the project.
void UnrealLinkSection::saveLink(const std::function<void(plynth::EngineLinkOptions&)>& change)
{
    if (state_.projectFolder.empty())
        return;
    if (sessionActive(state_.projectFolder)) {
        error_ = fromCore(std::string(plynth::kExportSessionLockMessage));
        emit changed();
        return;
    }
    plynth::ExportOptionsRead read = plynth::readExportOptions(state_.projectFolder);
    if (!read.status.ok()) {
        error_ = fromCore(read.status.message);
        emit changed();
        return;
    }
    plynth::EngineLinkOptions link = plynth::engineLinkOptions(read.options, plynth::kUnrealLinkId);
    change(link);
    read.options.links[kLinkId] = link;
    const plynth::Status written = plynth::writeExportOptions(state_.projectFolder, read.options);
    error_ = written.ok() ? QString() : fromCore(written.message);
    emit changed();
}

// Takes the guard's answer to a kit or gameplay switch: a refusal or a failed write is shown in the section.
void UnrealLinkSection::tookGuardResult(const plynth::ExportEditResult& result, const QString& what)
{
    if (result.decision != plynth::ExportEditDecision::Allowed) {
        const std::string reason = guard_.message();
        error_ = tr("%1 was not saved: %2")
                     .arg(what, fromCore(reason.empty() ? std::string(plynth::kExportSessionLockMessage) : reason));
    } else if (!result.status.ok()) {
        error_ = tr("%1 was not saved: %2").arg(what, fromCore(result.status.message));
    } else {
        error_.clear();
    }
    emit changed();
}

// Switches the modular kit of the link through the guard.
void UnrealLinkSection::setKitEnabled(bool enabled)
{
    tookGuardResult(guard_.setKit(plynth::sessionNow(), enabled), tr("The modular kit switch"));
}

// Switches the gameplay data of the link through the guard.
void UnrealLinkSection::setGameplayEnabled(bool enabled)
{
    tookGuardResult(guard_.setGameplay(plynth::sessionNow(), enabled), tr("The gameplay data switch"));
}

// Switches the starter level of the link through the guard.
void UnrealLinkSection::setStarterLevelEnabled(bool enabled)
{
    tookGuardResult(guard_.setStarterLevel(plynth::sessionNow(), enabled), tr("The starter level switch"));
}

// Switches Auto sync, the sync after every good build.
void UnrealLinkSection::setAutoSyncEnabled(bool enabled)
{
    saveLink([enabled](plynth::EngineLinkOptions& link) { link.syncAfterBuild = enabled; });
}

// Switches Live sync. Turning it on brings the edits made while it was off.
void UnrealLinkSection::setLiveSyncEnabled(bool enabled)
{
    saveLink([enabled](plynth::EngineLinkOptions& link) { link.liveSync = enabled; });
    if (enabled)
        planChanged();
}

// Live sync needs the linked project open in Unreal and a first send of the whole building.
QString UnrealLinkSection::liveSyncBlocked() const
{
    if (!options_.target || !plynth::hasLiveBase(state_.projectFolder, plynth::kUnrealLinkId))
        return tr("Send the whole building to Unreal first. Live sync works from that send on");
    for (const plynth::EngineEditor& editor : openEditors()) {
        if (sameProject(*options_.target, editor.target))
            return {};
    }
    return tr("Open %1 in Unreal Engine to use Live sync").arg(projectOf(*options_.target));
}

// Stores what a send delivers. At least one part must stay on.
void UnrealLinkSection::setSendSet(const plynth::EngineSendSet& set)
{
    if (!set.shell && !set.openings && !set.props) {
        error_ = tr("Keep at least one of Shell, Doors and windows, and Furniture and props switched on.");
        rebuild();
        return;
    }
    saveLink([set](plynth::EngineLinkOptions& link) { link.send = set; });
}

// Forgets the linked project through core. The assets in Unreal stay.
void UnrealLinkSection::unlink()
{
    if (state_.projectFolder.empty())
        return;
    if (sessionActive(state_.projectFolder)) {
        error_ = fromCore(std::string(plynth::kExportSessionLockMessage));
        emit changed();
        return;
    }
    const plynth::Status done = plynth::unlinkEngine(state_.projectFolder, plynth::kUnrealLinkId);
    error_ = done.ok() ? QString() : fromCore(done.message);
    emit message(done.ok() ? tr("Unlinked from Unreal Engine. Builds no longer update it.") : error_, !done.ok());
    emit changed();
}

// Asks first, then takes the building out of the open Unreal level and unlinks it. A box in the question also deletes
// the building's content folder and the shared kit pieces no other building uses. The level is left unsaved, so
// the user can still undo it in Unreal.
void UnrealLinkSection::removeFromUnreal()
{
    if (!context_ || runner_->running() || !options_.target)
        return;
    LinkContext context = context_();
    if (context.projectFolder.empty())
        return;
    if (sessionActive(context.projectFolder)) {
        error_ = fromCore(std::string(plynth::kExportSessionLockMessage));
        rebuild();
        return;
    }
    const std::optional<plynth::EngineEditor> chosen = chosenEditor();
    if (!chosen)
        return;
    const QString building = fromCore(plynth::unrealBuildingName(state_.projectName));
    QMessageBox ask(QMessageBox::Warning, tr("Remove from Unreal"),
                    tr("Take %1 out of the level open in %2 and unlink it?\n\nThe level is not saved, so you can still "
                       "undo this in Unreal until you save it.")
                        .arg(building, projectOf(chosen->target)),
                    QMessageBox::Cancel, this);
    QPushButton* confirm = ask.addButton(tr("Remove"), QMessageBox::DestructiveRole);
    ask.setDefaultButton(QMessageBox::Cancel);
    auto* folder = new QCheckBox(tr("Also delete Content/Plynth/%1/ (its Blueprint, meshes, materials and textures) and "
                                    "the kit pieces no other building uses. This cannot be undone.")
                                     .arg(building),
                                 &ask);
    ask.setCheckBox(folder);
    ask.exec();
    if (ask.clickedButton() != confirm)
        return;
    plynth::EngineLinkRequest request;
    request.projectFolder = context.projectFolder;
    request.project = context.project;
    request.link = kLinkId;
    request.action = plynth::EngineAction::Remove;
    request.removeFolder = folder->isChecked();
    request.editor = chosen->id;
    lastWasSync_ = false;
    lastWasRemove_ = true;
    error_.clear();
    progress_ = tr("Starting");
    if (runner_->send(std::move(request), std::move(context.settings)))
        startProgress(tr("Remove from Unreal"));
    rebuild();
}

// Looks through the shared materials and textures of the open Unreal project. When the run is back, the list of what
// no building or other asset uses is shown and nothing is deleted until the user agrees (askToDeleteShared).
void UnrealLinkSection::cleanShared()
{
    if (!context_ || runner_->running())
        return;
    LinkContext context = context_();
    if (context.projectFolder.empty())
        return;
    if (sessionActive(context.projectFolder)) {
        error_ = fromCore(std::string(plynth::kExportSessionLockMessage));
        rebuild();
        return;
    }
    const std::optional<plynth::EngineEditor> chosen = chosenEditor();
    if (!chosen)
        return;
    plynth::EngineLinkRequest request;
    request.projectFolder = context.projectFolder;
    request.project = context.project;
    request.link = kLinkId;
    request.action = plynth::EngineAction::CleanShared;
    request.cleanDelete = false;
    request.editor = chosen->id;
    // The delete goes to this same editor, and only deletes what its list showed.
    cleanEditor_ = chosen->id;
    lastWasSync_ = false;
    lastWasRemove_ = false;
    error_.clear();
    progress_ = tr("Starting");
    cleanStage_ = 1;
    if (runner_->send(std::move(request), std::move(context.settings)))
        startProgress(tr("Clean shared materials"));
    else
        cleanStage_ = 0;
    rebuild();
}

// Shows what the listing run found no use for and asks before deleting it. Deleting cannot be undone in Unreal.
void UnrealLinkSection::askToDeleteShared(const plynth::EngineLinkReport& listed)
{
    QStringList unused;
    std::vector<std::string> confirmed;
    for (const plynth::EngineAssetResult& asset : listed.assets)
        if (asset.action == "would_remove") {
            unused.append(fromCore(asset.path));
            confirmed.push_back(asset.path);
        }
    if (unused.isEmpty()) {
        emit message(tr("No unused shared materials or textures in %1.")
                         .arg(listed.target ? projectOf(*listed.target) : tr("Unreal Engine")),
                     false);
        return;
    }
    QMessageBox ask(QMessageBox::Warning, tr("Clean shared materials"),
                    tr("%n shared material instance(s) and texture(s) are used by no building and no other asset.\n\n"
                       "Delete them? This cannot be undone.",
                       "", static_cast<int>(unused.size())),
                    QMessageBox::Cancel, this);
    QPushButton* confirm = ask.addButton(tr("Delete"), QMessageBox::DestructiveRole);
    ask.setDefaultButton(QMessageBox::Cancel);
    ask.setDetailedText(unused.join(QLatin1Char('\n')));
    ask.exec();
    if (ask.clickedButton() != confirm || !context_ || runner_->running())
        return;
    LinkContext context = context_();
    if (context.projectFolder.empty())
        return;
    plynth::EngineLinkRequest request;
    request.projectFolder = context.projectFolder;
    request.project = context.project;
    request.link = kLinkId;
    request.action = plynth::EngineAction::CleanShared;
    request.cleanDelete = true;
    // Only what the user saw and confirmed, in the editor that made the list. Core refuses when that editor is gone or
    // has another project open, and the editor keeps any listed asset that something uses by now.
    request.cleanOnly = std::move(confirmed);
    request.cleanTarget = listed.target;
    request.editor = cleanEditor_;
    error_.clear();
    progress_ = tr("Starting");
    cleanStage_ = 2;
    if (runner_->send(std::move(request), std::move(context.settings)))
        startProgress(tr("Clean shared materials"));
    else
        cleanStage_ = 0;
    rebuild();
}

// Starts a send of the project as it is in memory.
void UnrealLinkSection::send(bool force)
{
    if (!context_ || runner_->running())
        return;
    LinkContext context = context_();
    if (context.projectFolder.empty())
        return;
    if (sessionActive(context.projectFolder)) {
        error_ = fromCore(std::string(plynth::kExportSessionLockMessage));
        rebuild();
        return;
    }
    plynth::EngineLinkRequest request;
    request.projectFolder = context.projectFolder;
    request.project = context.project;
    request.link = kLinkId;
    request.library = context.library;
    request.settings.write = true;
    request.settings.force = force;
    lastWasSync_ = syncIsNext();
    lastWasRemove_ = false;
    if (needsPicker())
        if (const std::optional<plynth::EngineEditor> chosen = chosenEditor())
            request.editor = chosen->id;
    if (request.editor.empty() && options_.target) {
        const std::optional<plynth::EngineEditor> other = chosenEditor();
        if (other && !sameProject(*options_.target, other->target)) {
            const QMessageBox::StandardButton answer = QMessageBox::question(
                this, tr("Send to another project"),
                tr("This building is linked to %1, but Unreal Engine has %2 open.\n\nSend the building into %2 and link it there?")
                    .arg(projectOf(*options_.target), projectOf(other->target)),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
            if (answer != QMessageBox::Yes)
                return;
            request.editor = other->id;
        }
    }
    error_.clear();
    progress_ = tr("Starting");
    if (runner_->send(std::move(request), std::move(context.settings)))
        startProgress(lastWasSync_ ? tr("Sync to Unreal") : tr("Send to Unreal"));
    rebuild();
}

void UnrealLinkSection::sendForCheck()
{
    sendForCheck_ = true;
    updateEnabled();
}

// Asks first, then sends again with the failed checks of the last send left as they are.
void UnrealLinkSection::sendAnyway()
{
    if (!report_ || runner_->running())
        return;
    QStringList failed;
    for (const plynth::QualityCheckResult& check : report_->exported.checks)
        if (check.status == plynth::QualityStatus::Fail)
            failed.append(fromCore(check.name));
    const QString which = failed.isEmpty() ? tr("Some quality checks failed.")
                                           : tr("These checks failed: %1.").arg(failed.join(QStringLiteral(", ")));
    const QMessageBox::StandardButton answer = QMessageBox::question(
        this, tr("Send anyway"),
        tr("%1\n\nThe send will go past them and the report will say so. Send to Unreal anyway?").arg(which),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (answer == QMessageBox::Yes)
        send(true);
}

// Takes the end of a send: keeps its report, says how it went in the status bar and looks for the editor again.
void UnrealLinkSection::sent(const plynth::EngineLinkReport& report)
{
    progress_.clear();
    endProgress();
    if (livePending_)
        liveTimer_->start();
    warmLive();
    const int cleanStage = std::exchange(cleanStage_, 0);
    if (reportWritten(report)) {
        fresh_ = report;
        error_.clear();
        if (report.status.ok()) {
            syncLine_.clear(); // the last send below says it all
            liveLine_ = liveMissed_ = false;
        }
    } else if (!report.status.ok()) {
        error_ = fromCore(report.status.message);
    }
    if (cleanStage == 2 && report.status.ok()) {
        int deleted = 0;
        for (const plynth::EngineAssetResult& asset : report.assets)
            if (asset.action == "removed")
                ++deleted;
        emit message(tr("Cleaned the shared materials in Unreal: %n asset(s) deleted.", "", deleted), false);
    } else if (cleanStage == 1 && report.status.ok()) {
        // The list is shown after the section has redrawn, below.
    } else if (report.status.ok() && lastWasRemove_) {
        const QString project = report.target ? projectOf(*report.target) : tr("Unreal Engine");
        emit message(report.usedElsewhere.empty()
                         ? tr("Removed from Unreal: %1. Save the level there to keep it that way.").arg(project)
                         : tr("Removed from Unreal: %1. Some assets were kept because other levels or assets use them.")
                               .arg(project),
                     false);
    } else if (report.status.ok()) {
        const QString project = report.target ? projectOf(*report.target) : tr("Unreal Engine");
        emit message(lastWasSync_ ? tr("Synced to Unreal: %1").arg(project) : tr("Sent to Unreal: %1").arg(project), false);
    } else if (report.status.code == plynth::ErrorCode::QualityFailed) {
        const int fails = report.exported.failCount();
        emit message(fails == 1 ? tr("Not sent to Unreal: 1 quality check failed.")
                                : tr("Not sent to Unreal: %1 quality checks failed.").arg(fails),
                     true);
    } else {
        emit message(fromCore(report.status.message), report.status.code != plynth::ErrorCode::Cancelled);
    }
    readOptions();
    readReport();
    rebuild();
    emit changed();
    lookForEditors();
    if (cleanStage == 1 && report.status.ok())
        QTimer::singleShot(0, this, [this, report]() { askToDeleteShared(report); });
}

// True while a send, a clean or the sync after a build runs.
bool UnrealLinkSection::busy() const
{
    return runner_->running();
}

// Asks the running send or sync to stop.
void UnrealLinkSection::cancelRun()
{
    runner_->cancel();
}

// Starts the update of the linked project after a good build. Nothing runs when the building was never sent.
void UnrealLinkSection::syncAfterBuild()
{
    if (!context_ || runner_->running())
        return;
    LinkContext context = context_();
    if (context.projectFolder.empty())
        return;
    const plynth::ExportOptionsRead read = plynth::readExportOptions(context.projectFolder);
    if (!read.status.ok())
        return;
    const plynth::EngineLinkOptions options = plynth::engineLinkOptions(read.options, plynth::kUnrealLinkId);
    if (!options.syncAfterBuild || !options.target)
        return;
    plynth::EngineLinkRequest base;
    base.projectFolder = context.projectFolder;
    base.project = context.project;
    base.library = context.library;
    base.settings.write = true;
    progress_ = tr("Syncing to Unreal: %1").arg(projectOf(*options.target));
    if (runner_->sync(std::move(base), std::move(context.settings)))
        startProgress(tr("Auto sync to Unreal"));
    rebuild();
}

// Starts the short wait before an edit goes to Unreal, so a drag sends its newest place and not every step.
void UnrealLinkSection::planChanged()
{
    livePending_ = true;
    if (!liveRunning_ && !runner_->running() && !liveTimer_->isActive())
        liveTimer_->start();
}

// Gets ready for the first edit after a project opens or a send ends, so it shows as soon as the ones after it.
void UnrealLinkSection::warmLive()
{
    if (!options_.liveSync || !options_.target || state_.projectFolder.empty())
        return;
    liveWarm_ = true;
    if (!liveRunning_ && !runner_->running() && !liveTimer_->isActive())
        liveTimer_->start();
}

// Hands the plan as it is now to the linked editor on a thread of its own. Without Live sync nothing is sent.
void UnrealLinkSection::sendLive()
{
    if ((!livePending_ && !liveWarm_) || liveRunning_ || runner_->running() || !context_)
        return;
    const bool edited = std::exchange(livePending_, false);
    const bool warm = std::exchange(liveWarm_, false);
    LinkContext context = context_();
    if (context.projectFolder.empty())
        return;
    liveRunning_ = true;
    liveWorker_ = std::jthread([this, edited, warm, context = std::move(context)](std::stop_token stop) {
        plynth::LiveReport report;
        report.skipped = true;
        const plynth::ExportOptionsRead read = plynth::readExportOptions(context.projectFolder);
        if (read.status.ok()) {
            const plynth::EngineLinkOptions options = plynth::engineLinkOptions(read.options, plynth::kUnrealLinkId);
            if (warm && options.liveSync && options.target && context.library)
                plynth::warmLiveLink(context.projectFolder, plynth::kUnrealLinkId, context.project, *context.library);
            if (edited && options.liveSync && options.target)
                report = plynth::runLiveLink(context.projectFolder, plynth::kUnrealLinkId, context.project, stop, context.library);
        }
        QMetaObject::invokeMethod(this, [this, report, edited]() { liveDone(report, edited); }, Qt::QueuedConnection);
    });
}

// Takes the end of a live change, says once what still needs a build, and sends the newest edit when there is one.
void UnrealLinkSection::liveDone(const plynth::LiveReport& report, bool edited)
{
    liveRunning_ = false;
    if (edited) {
        liveMissed_ = report.skipped;
        if (report.skipped && liveLine_) {
            syncLine_.clear(); // it told of an earlier edit
            liveLine_ = false;
            rebuild();
        }
    }
    if (!report.skipped) {
        QString text;
        if (!report.status.ok())
            text = tr("Not shown in Unreal yet: %1").arg(fromCore(report.status.message));
        else if (!report.waits.empty())
            text = fromCore(report.waits);
        else if (report.onlyFar)
            text = tr("Unreal shows your latest changes. Build to update the view from far away too.");
        else if (report.needsBuild)
            text = tr("Build to bring the rest of your changes to Unreal.");
        else
            text = tr("Unreal shows your latest changes.");
        if (text != syncLine_) {
            syncLine_ = text;
            liveLine_ = true;
            syncRefusal_ = !report.status.ok();
            rebuild();
        }
    }
    if (livePending_)
        liveTimer_->start();
}

// Takes the end of the sync after a build and puts one line in the status bar and in the section.
void UnrealLinkSection::synced(const std::vector<plynth::EngineLinkReport>& reports)
{
    progress_.clear();
    endProgress();
    if (livePending_)
        liveTimer_->start();
    warmLive();
    for (const plynth::EngineLinkReport& report : reports) {
        if (report.link != kLinkId)
            continue;
        QString text;
        bool refusal = false;
        if (report.skipped) {
            text = fromCore(report.skippedReason);
        } else if (report.status.ok()) {
            text = tr("Synced to Unreal: %1").arg(report.target ? projectOf(*report.target) : tr("Unreal Engine"));
        } else if (report.status.code == plynth::ErrorCode::QualityFailed) {
            const int fails = report.exported.failCount();
            text = fails == 1 ? tr("Not synced to Unreal: 1 quality check failed.")
                              : tr("Not synced to Unreal: %1 quality checks failed.").arg(fails);
            refusal = true;
        } else {
            text = tr("Not synced to Unreal: %1").arg(fromCore(report.status.message));
            refusal = true;
        }
        if (!report.skipped && reportWritten(report))
            fresh_ = report;
        syncLine_ = text;
        liveLine_ = false;
        syncRefusal_ = refusal;
        emit message(text, refusal);
    }
    readOptions();
    readReport();
    rebuild();
    emit changed();
}

}
