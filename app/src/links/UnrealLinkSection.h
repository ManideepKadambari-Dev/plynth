#pragma once

#include <plynth/core/EngineLink.h>
#include <plynth/core/ExportEditGuard.h>
#include <plynth/core/Library.h>
#include <plynth/core/LiveLink.h>
#include <plynth/core/Project.h>
#include <plynth/core/Settings.h>

#include "theme/Theme.h"

#include <QList>
#include <QPointer>
#include <QString>
#include <QWidget>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <thread>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QTimer;
class QVBoxLayout;

namespace plynth::app {

class LinkRunner;
class ProgressLine;
class UnrealPluginRow;

// What a send or a sync needs from the window: the project as it is in memory and the machine settings.
struct LinkContext {
    std::filesystem::path projectFolder;
    plynth::Project project;
    std::optional<plynth::LibraryPaths> library;
    plynth::MachineSettings settings;
};
using LinkContextSource = std::function<LinkContext()>;

// What the Export page tells the section each time it redraws.
struct UnrealSectionState {
    std::filesystem::path projectFolder; // empty when the project is not saved
    std::string projectName;
    QString notice;              // why a send cannot start, such as no build; empty when it can
    bool running = false;        // a build or an export of the window runs
};

// The body of the Unreal Engine card on the Export page (DESIGN.md section 7.16, owner 2026-11-27): whether the
// editor is open and with which project, the choices Pack with materials, Auto sync and Send as modular kit, the
// Send options (what to send, gameplay data, starter level), Send to Unreal before the first send and Sync after it,
// Unlink, Remove from Unreal (asks first, and can delete the building's content folder too), the progress of a send
// and the last send.
// Its switches save through core; the search, the send and the sync after a build run off the window's thread.
class UnrealLinkSection : public QWidget {
    Q_OBJECT
public:
    UnrealLinkSection(plynth::ExportEditGuard& guard, QWidget* parent = nullptr);
    ~UnrealLinkSection() override;

    // Takes the project and the state of the window and redraws.
    void setState(const UnrealSectionState& state);
    // Greys every switch and button, while a command line session runs or the window shows an old review.
    void setLocked(bool locked);
    // Gives the section the window's project and settings for a send or a sync.
    void setContextSource(LinkContextSource source);
    // Looks for the editor now and every few seconds while on, so the status follows Unreal being opened or closed.
    void setWatching(bool on);
    // Looks for the editor once, unless a search runs.
    void lookForEditors();
    // Updates the linked Unreal project after a good build, when the building has been sent before.
    void syncAfterBuild();
    // Shows a plan edit in the linked Unreal project a moment later, with Auto sync on, as far as it goes without a build.
    void planChanged();
    // True while a send, a clean or the sync after a build runs.
    bool busy() const;
    // Asks the running send or sync to stop.
    void cancelRun();
    // Switches the modular kit or the gameplay data of the link, as the boxes do.
    void setKitEnabled(bool enabled);
    void setGameplayEnabled(bool enabled);
    void setStarterLevelEnabled(bool enabled);
    // Switches Auto sync (the sync after every good build) and what the send, the sync and Auto sync deliver.
    void setAutoSyncEnabled(bool enabled);
    // Switches Live sync: furniture, light, paint, wall, door and window changes show in the linked editor while the plan is edited.
    void setLiveSyncEnabled(bool enabled);
    void setSendSet(const plynth::EngineSendSet& set);
    // For checks only: presses Send to Unreal as soon as a send can start; the picture waits for it to end.
    void sendForCheck();
    // For screenshots: true once the first search after showing has ended.
    bool pictureReady() const;
    // True when Send to Unreal or Sync is the next step: an editor with a project is open and a send may start.
    bool sendIsMain() const;
    // The short state of the editor for the card's chip, such as "Open" or "Not open", and its tone.
    QString statusText() const;
    Tone statusTone() const;

signals:
    // A line for the window's status bar. refusal shows it in amber.
    void message(const QString& text, bool refusal);
    // A switch was saved or a send changed the link: the window reads the options again.
    void changed();
    // The editor state or the main action changed, so the page updates the card's chip and its buttons.
    void statusChanged();
    // A send or a sync started or ended.
    void busyChanged();

private:
    void sendLive();
    void warmLive();
    void liveDone(const plynth::LiveReport& report, bool edited);
    void rebuild();
    void clear();
    void addHeading();
    void addEditorStatus();
    void addTargetLine();
    void addSwitches();
    void addGameSettings(
        const std::function<QCheckBox*(QWidget*, const QString&, bool, const QString&, std::function<void(bool)>)>& addBox);
    void addLooks();
    void addButtons();
    void addLastSend();
    QLabel* addLine(const QString& text, Tone tone, TextRole role, const QString& tip);
    QWidget* addGrid(const QString& title);
    QWidget* makeGrid(QWidget* parent);
    void addRow(QWidget* grid, const QString& name, const QString& value, bool mono);
    QPushButton* makeButton(QWidget* row, const QString& text, const QString& tip, Role role);
    void startProgress(const QString& title);
    void endProgress();
    void updateEnabled();
    void searched(const plynth::EngineEditorSearch& search);
    void sent(const plynth::EngineLinkReport& report);
    void synced(const std::vector<plynth::EngineLinkReport>& reports);
    void send(bool force);
    void sendAnyway();
    void unlink();
    void removeFromUnreal();
    void cleanShared();
    void askToDeleteShared(const plynth::EngineLinkReport& listed);
    void saveLink(const std::function<void(plynth::EngineLinkOptions&)>& change);
    bool syncIsNext() const;
    void tookGuardResult(const plynth::ExportEditResult& result, const QString& what);
    void readOptions();
    void readReport();
    std::vector<plynth::EngineEditor> openEditors() const;
    bool linkedEditorOpen() const;
    std::optional<plynth::EngineEditor> chosenEditor() const;
    bool needsPicker() const;

    plynth::ExportEditGuard& guard_;
    // Live changes: a short wait that gathers quick edits, the thread that hands one over, and whether the plan
    // changed again meanwhile.
    QTimer* liveTimer_ = nullptr;
    std::jthread liveWorker_;
    bool liveRunning_ = false;
    bool liveWarm_ = false; // the last send is to be read ahead of the first edit
    bool livePending_ = false;
    LinkRunner* runner_ = nullptr;
    LinkContextSource context_;
    UnrealSectionState state_;
    plynth::EngineLinkOptions options_;
    QString optionsProblem_;             // why export-options.json cannot be read; empty when it can
    std::optional<plynth::EngineEditorSearch> search_;
    std::string chosenId_;               // the editor picked when several are open
    std::optional<plynth::EngineLinkReport> report_; // the last send, from this session or link_report.json
    std::optional<plynth::EngineLinkReport> fresh_;  // the last send of this session, with its quality checks
    QString progress_;
    QString error_;                      // why the last switch, send or unlink did not work
    QString syncLine_;                   // what the sync after the last build or the last live change did
    bool liveLine_ = false;              // syncLine_ tells of a live change
    bool liveMissed_ = false;            // an edit did not reach Unreal, because it was closed or busy
    bool syncRefusal_ = false;
    bool locked_ = false;
    bool shownBusy_ = false;
    std::string cleanEditor_;
    bool watching_ = false;
    bool searchedOnce_ = false;
    QTimer* pollTimer_ = nullptr;
    QVBoxLayout* column_ = nullptr;       // redrawn: status, target, switches, buttons and notes
    QVBoxLayout* reportColumn_ = nullptr; // redrawn: the last send
    ProgressLine* progressLine_ = nullptr; // kept across redraws, so its clock runs on
    UnrealPluginRow* pluginLine_ = nullptr; // kept across redraws: Plynth Link's state in the project and Install
    // Says why Live sync cannot be used now, or nothing when it can.
    QString liveSyncBlocked() const;
    QPointer<QWidget> liveBox_;
    QList<QPointer<QWidget>> switches_;
    QPointer<QPushButton> sendButton_;
    bool sendForCheck_ = false;          // a check asked for a send that has not started yet
    bool lastWasSync_ = false;           // the last run was started by Sync, for the status line
    bool lastWasRemove_ = false;         // the last run was Remove from Unreal, for the status line
    int cleanStage_ = 0;                 // Clean shared materials: 1 while it lists, 2 while it deletes, else 0
    QPointer<QPushButton> anywayButton_;
    QPointer<QPushButton> unlinkButton_;
    QPointer<QPushButton> removeButton_;
    QPointer<QPushButton> cleanButton_;
    QPointer<QComboBox> picker_;
    std::string looksCopy_;              // the placed copy the variation rows change; empty is the whole Blueprint
};

}
