#pragma once

#include <plynth/core/Export.h>
#include <plynth/core/ExportBudget.h>
#include <plynth/core/ExportEditGuard.h>
#include <plynth/core/ExportGroups.h>

#include "links/UnrealLinkSection.h"

#include <QHash>
#include <QList>
#include <QPointer>
#include <QString>
#include <QWidget>

#include <filesystem>
#include <map>
#include <string>

class QCheckBox;
class QFileSystemWatcher;
class QGridLayout;
class QHideEvent;
class QLabel;
class QPushButton;
class QResizeEvent;
class QScrollArea;
class QShowEvent;
class QStackedWidget;
class QTimer;
class QTreeWidget;
class QVBoxLayout;

namespace plynth::app {

class Card;
class ExportBudgetGroup;
class ExportBudgetList;
class ExportChoicesGroup;
class ExportGroupsList;
class ExportSlotsList;
class InspectorSection;
class ProgressLine;
class QualityCheckGroup;
class StateChip;

// What the Export page needs to know besides the report.
struct ExportPanelState {
    bool running = false;      // an export or a build is running, so the buttons wait
    bool exporting = false;    // the app's own export runs, so the plain export card shows its progress
    bool canRun = false;       // there is a build and setup is fine
    QString notice;            // why it cannot run, shown under the checks line; empty when it can
    bool offerBuild = false;   // show the Build button beside the notice
    QString error;             // the sentence of the last export that failed before it had a report
    bool folderExists = false; // the export folder is there to open
    bool grouped = false;      // the project exports one file for each group
    bool readOnly = false;     // the project is read only, so the game budget cannot be changed
    bool built = false;        // the project has a build, so its groups can be shown
    bool reportOutOfDate = false; // the last export was made from an older build than the one there now
    QString optionsProblem;    // why export-options.json cannot be read; empty when it can
    bool optionsRepairable = false; // the bad file may be replaced; false for one written by a newer Plynth
    bool licensesEnabled = false; // export-options.json switches the license report on
    QString licensesFile;      // where the report goes, export/<Stem>_licenses.json; empty without a folder
    std::filesystem::path projectFolder;               // empty when the project is not saved
    const plynth::Project* project = nullptr;          // used only during setReport; null when there is no project
    const plynth::ExportGroupReview* review = nullptr; // as core gave it, in every mode; null without a project folder
    std::map<std::string, std::string> slotLabels;     // part slot name to its plain label from core; a missing one is worked out from the name
    plynth::PlainExportOptions plain;                  // the saved file format of the plain export and its textures switch
    plynth::SharedExportOptions shared;                // the saved export options both targets use (issue 307)
    plynth::ExportMode exportMode = plynth::ExportMode::Single; // the project's export mode, one file or one for each group
};

// The content of the Export page. At the top a line of four checks (plan, build, problems, exported), then one card
// per target: Unreal Engine, the plain FBX or GLB export with its file format, groups and switches, the modular
// kit and the project pack; above them the Export options block both targets use (export mode, the shared
// switches and the game budget); then the quality checks and material slots of the last export. Its details (the
// numbers, weight and files of the last export, the quality check) are a separate widget the page shows in the
// inspector, or inside this panel when it lives in its own window.
class ExportPanel : public QWidget {
    Q_OBJECT
public:
    explicit ExportPanel(QWidget* parent = nullptr);
    ~ExportPanel() override;

    // Shows a report, or the empty text when it is null.
    void setReport(const plynth::ExportReport* report, const ExportPanelState& state);
    // Tells the hidden panel which project is open and whether work runs. It builds nothing: the first show after this
    // asks for a report. When the project is another one, nothing can be written into the old one from here on.
    void waitForShow(const std::filesystem::path& projectFolder, bool running);
    // For checks only: opens every group of the list, now and after each refresh.
    void setGroupsExpanded(bool expanded);
    // Switches the license report on or off in the project's export options, as the checkbox does.
    void setLicensesEnabled(bool enabled);
    // Switches the modular kit or the gameplay data of the Unreal Engine link, as its boxes do.
    void setKitEnabled(bool enabled);
    void setGameplayEnabled(bool enabled);
    // Gives the Unreal Engine section the window's project and settings for a send or the sync after a build.
    void setLinkContext(LinkContextSource source);
    // Updates the linked Unreal project after a good build of the app.
    void syncLinksAfterBuild();
    // Shows a plan edit in the linked Unreal project at once, as far as it goes without a build.
    void planChanged();
    // True while the Unreal Engine link sends or syncs, work the window must not overlap with a build or an export.
    bool linkBusy() const;
    // Asks the link's running send or sync to stop.
    void cancelLink();
    // For screenshots: the Unreal Engine section knows whether the editor is open.
    bool linkPictureReady() const;
    // For checks only: scrolls the page so the Unreal Engine card is at the top.
    void scrollToUnrealForCheck();
    // For checks only: sends to Unreal as Send to Unreal does, once an editor that can take it is found.
    void sendToUnrealForCheck();
    // True when the next plain export packs occlusion, roughness and metallic into one image, as its box says.
    bool packOrm() const { return packOrm_; }
    bool keepHiddenFaces() const { return keepHiddenFaces_; }
    // Ticks or clears the box that packs occlusion, roughness and metallic for the next export.
    void setPackOrm(bool on);
    void setKeepHiddenFaces(bool on);
    // Saves the export options both targets share (atlas, trim sheets, wear, rooms apart, outside only version) in the
    // project's export options, as the boxes of the Export options block do. The same choices as "plynth export options set".
    void setSharedOptions(const plynth::SharedExportOptions& shared);
    // Saves the plain export's file format and textures switch in the project's export options, as the format row
    // does. The same keys as "plynth export --format" and "--embed-textures" and "--lods" read when they are not given.
    void setPlainOptions(const plynth::PlainExportOptions& plain);
    // The details of the last export for the inspector, in their own scroll area.
    QWidget* details() const;
    // Puts the details at the bottom of this panel (its own window) or hands them out through details() (the page).
    void setDetailsInside(bool inside);
    // Shows the running export's step on the plain export card: the step, its number and count (0 when not
    // known) and the percent (-1 when not known).
    void showExportStep(const QString& step, int index, int count, int percent);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

signals:
    void exportRequested();
    void checkRequested();
    void exportAnywayRequested();
    void buildRequested();
    void openFolderRequested();
    // The Project pack card asks for the Pack project dialog.
    void packRequested();
    // Cancel on the export's progress line.
    void cancelRequested();
    // The link's send or sync started or ended.
    void linkBusyChanged();
    // A finding was clicked: the plan id of its object.
    void findingActivated(const QString& planId);
    // The groups were edited, an options file appeared or changed, or the window was shown: ask for a new review.
    void refreshRequested();
    // The game budget was edited to numbers core accepts; the window runs SetExportBudgetCommand with them.
    void budgetEdited(const plynth::ExportBudget& budget);
    // The Export mode box of the Export options block was changed; the window runs SetExportModeCommand with it.
    void exportModeEdited(plynth::ExportMode mode);
    // A quality target was picked; the window runs SetQualityTargetCommand with its id.
    void qualityTargetPicked(const QString& id);
    // A line from the Unreal Engine link for the status bar. refusal shows it in amber.
    void linkMessage(const QString& text, bool refusal);

private:
    void clearBody();
    void addChecksLine(const plynth::ExportReport* report, const ExportPanelState& state);
    void addNotices(const ExportPanelState& state);
    void addCards(const plynth::ExportReport* report, const ExportPanelState& state);
    Card* makeUnrealCard(const ExportPanelState& state);
    Card* makeOptionsCard(const ExportPanelState& state);
    Card* makePlainCard(const plynth::ExportReport* report, const ExportPanelState& state);
    Card* makePackCard(const ExportPanelState& state);
    void layoutCards();
    int cardColumns() const;
    void addChecksCard(const plynth::ExportReport* report, const ExportPanelState& state);
    void addSlotsCard(const plynth::ExportReport& report, const ExportPanelState& state);
    void addDetails(const plynth::ExportReport* report, const ExportPanelState& state);
    void updatePlainStatus(const plynth::ExportReport* report, const ExportPanelState& state);
    void updateMainAction();
    InspectorSection* addSection(const QString& title);
    void addRow(InspectorSection* section, const QString& name, const QString& value, bool mono);
    QWidget* fieldRow(QWidget* parent, const QString& label, QWidget* field, const QString& tip);
    QLabel* addNote(QVBoxLayout* layout, QWidget* parent, const QString& text, Tone tone, const QString& tip);
    void addGroups(InspectorSection* section, const ExportPanelState& state);
    void addLicensesSwitch(InspectorSection* section, const ExportPanelState& state);
    void addPackOrmSwitch(InspectorSection* section, const ExportPanelState& state);
    void addKeepHiddenFacesSwitch(InspectorSection* section);
    void addSharedSwitches(QVBoxLayout* layout, QWidget* parent, const ExportPanelState& state);
    void addFormatRow(QVBoxLayout* layout, QWidget* parent, const ExportPanelState& state);
    void addFormatReport(const plynth::ExportReport& report);
    void addWeightReport(const plynth::ExportReport& report);
    void addLicensesReport(const plynth::ExportReport& report);
    void addGameplayReport(const plynth::ExportReport& report);
    void addKitReport(const plynth::ExportReport& report);
    void addLockLine(InspectorSection* section);
    void addOptionsProblem(InspectorSection* section, const ExportPanelState& state);
    void resetOptions();
    void updateLock();
    void lookAgain();
    void askForReview();
    void afterWrite();
    void fitGroupsTree();
    void fitGroupsColumns();
    void watchFolder(const std::filesystem::path& folder);

    QScrollArea* scroll_ = nullptr;
    QVBoxLayout* column_ = nullptr;
    QWidget* body_ = nullptr;
    QWidget* parking_ = nullptr; // hidden; holds the kept widgets between redraws, so a card going does not free them
    QHash<QString, bool> expanded_;
    plynth::ExportEditGuard guard_; // the one judge of every write to export-options.json
    ExportGroupsList* groups_ = nullptr;
    ExportBudgetGroup* budgetGroup_ = nullptr; // kept across redraws so a number being typed is not lost
    ExportBudgetList* budgetList_ = nullptr;
    ExportChoicesGroup* choicesGroup_ = nullptr; // kept across redraws like the budget group
    QualityCheckGroup* qualityCheck_ = nullptr; // kept across redraws so the target picked there is kept
    UnrealLinkSection* unreal_ = nullptr; // kept across redraws, like the groups list
    QStackedWidget* plainStatus_ = nullptr; // kept: the last export's sentence, or the progress line while exporting
    QLabel* plainStatusLine_ = nullptr;
    ProgressLine* exportProgress_ = nullptr;
    bool exportRunning_ = false;
    QPointer<QScrollArea> detailsScroll_; // the details as the inspector shows them
    QWidget* detailsBody_ = nullptr;
    QVBoxLayout* detailsColumn_ = nullptr;
    bool detailsInside_ = false;
    QWidget* cardsHost_ = nullptr;
    QGridLayout* cardsGrid_ = nullptr;
    QList<QPointer<Card>> targetCards_; // Unreal Engine, plain export, project pack
    int shownColumns_ = 0;
    QPointer<Card> unrealCard_;
    QPointer<QWidget> checksCard_;
    QPointer<QPushButton> exportButton_;
    QPointer<QPushButton> buildButton_;
    bool waiting_ = false;      // the body is from before a change made while the panel was hidden
    bool stale_ = false;        // the last review was out of date, so the old body is shown greyed
    bool refreshDue_ = false;   // a refresh waits for the name editor to close
    bool refreshAsked_ = false; // a request for a new review is on its way
    QPointer<QCheckBox> licensesBox_;
    QPointer<QCheckBox> packOrmBox_;
    QPointer<QCheckBox> keepHiddenBox_;
    QString plainError_; // why the last change of the format row was not saved; empty when it was
    bool running_ = false;      // an export or a build runs, so the folder watcher waits
    bool missedFolderEvent_ = false; // the folder changed while work ran
    bool packOrm_ = false; // for the next plain export only; not saved
    bool keepHiddenFaces_ = false; // for the next plain export only; not saved
    plynth::SharedExportOptions shared_; // what the Export options block shows, kept so two quick clicks both count
    QString sharedError_; // why the last change of the export options was not saved; empty when it was
    QPointer<QPushButton> repairButton_;
    QPointer<QLabel> lockLine_; // the guard's message where the list is not shown
    QTreeWidget* groupsTree_ = nullptr;
    plynth::ExportGroupReview review_;
    bool groupsExpanded_ = false;
    bool groupsExpandedDone_ = false;
    QFileSystemWatcher* watcher_ = nullptr;
    QTimer* watchTimer_ = nullptr;
    QTimer* lockTimer_ = nullptr; // looks again while something is locked
    std::filesystem::path watched_;
    std::filesystem::path projectFolder_;
    QString licensesError_; // why the last change of the license report switch was not saved; empty when it was
};

}
