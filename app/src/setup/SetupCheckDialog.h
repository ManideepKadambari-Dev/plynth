#pragma once

#include "widgets/DialogFrame.h"
#include "window/WorkerThreads.h"

#include <plynth/core/BlenderDownload.h>
#include <plynth/core/SetupCheck.h>

#include <QElapsedTimer>
#include <QPointer>
#include <QStringList>

#include <filesystem>
#include <functional>
#include <optional>
#include <stop_token>
#include <thread>

class QLabel;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QVBoxLayout;
class QWidget;

namespace plynth::app {

class BackgroundTask;
class Card;
class LibraryHost;
class ProgressLine;
class StateChip;
class UpdateController;

// The setup check screen (DESIGN.md section 7.19b). It shows what core's setup check found, one card per
// item with its state, and lets the user fix each one: pick a Blender, choose or create the folders. Every change
// is saved at once and the check runs again on a worker thread, with a progress line in place while it runs.
class SetupCheckDialog : public DialogFrame {
    Q_OBJECT
public:
    explicit SetupCheckDialog(LibraryHost& host, QWidget* parent = nullptr, UpdateController* updates = nullptr);
    ~SetupCheckDialog() override;

    // Runs the check again on the worker thread.
    void recheck();
    // True when no check is running and a result is shown.
    // For checks only: scrolls the list until the row with this title is in view.
    void scrollToItem(const QString& title);
    bool checkFinished() const { return !checking_ && report_.has_value(); }
    // True when the shown result has no required item that blocks.
    bool ready() const { return report_.has_value() && report_->ready; }

    // For checks only: the dialogs opened from now on pretend no Blender was found and show "Get Blender for me"
    // in this made up state with a made up offer. Nothing is sent, downloaded or saved by it.
    static void useCannedDownload(const QString& name);
    // The made up states useCannedDownload takes.
    static QStringList cannedDownloadNames();

signals:
    // The user asked for Settings, where the folders and the Blender path are changed too.
    void settingsRequested();

private:
    // The steps of "Get Blender for me".
    enum class GetStep { Idle, Looking, Question, Downloading, Failed, Stopped };

    void showReport(const plynth::SetupReport& report);
    void rebuildRows();
    void addRow(const plynth::SetupItem& item);
    void addDownloadPanel(QVBoxLayout* box, QWidget* row);
    void showProblem(const QString& text);
    void setGetStep(GetStep step);
    void lookForOffer();
    void offerFound(const plynth::BlenderOfferCheck& check);
    void startDownload();
    void stopDownload();
    void showDownloadProgress(const plynth::BlenderDownloadProgress& progress);
    void refreshProgress();
    void downloadFinished(const plynth::BlenderDownload& result);
    void showGetFailure(const plynth::Status& status, bool whileLooking);
    bool downloadBusy() const { return getStep_ == GetStep::Looking || getStep_ == GetStep::Downloading; }
    void addUpdateRow();
    void updateSummary();
    void applySettings(const std::function<void(plynth::MachineSettings&)>& change);
    bool acceptChoice(const plynth::Status& status);
    bool checkLibraryFolder(const std::filesystem::path& folder);
    void pickBlender(const std::filesystem::path& file);
    void chooseFolder(bool library);
    void createFolder(bool library);
    void browseBlender();
    void finish();
    void openLink(const QString& link);

    LibraryHost& host_;
    UpdateController* updates_ = nullptr;
    std::optional<plynth::SetupReport> report_;
    bool checking_ = false;
    int generation_ = 0;
    std::stop_source stop_;
    WorkerThreads workers_;
    // The check of a picked blender.exe, which starts Blender once.
    BackgroundTask* pickTask_ = nullptr;

    QString canned_;
    GetStep getStep_ = GetStep::Idle;
    std::optional<plynth::BlenderOffer> offer_;
    plynth::BlenderDownloadProgress progress_;
    QString getProblem_;
    QString getDetail_;
    QString getDone_;
    std::stop_source downloadStop_;
    std::jthread downloadWorker_;
    QPointer<ProgressLine> getLine_;
    // The download speed, worked out from the bytes that arrive, because core reports none for Blender.
    QElapsedTimer speedClock_;
    long long speedBytes_ = 0;
    long long speed_ = 0;

    StateChip* summary_ = nullptr;
    QStackedWidget* top_ = nullptr;
    ProgressLine* checkLine_ = nullptr;
    bool checkLineRuns_ = false;
    QLabel* note_ = nullptr;
    QLabel* problem_ = nullptr;
    QWidget* rowsHost_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    QVBoxLayout* rows_ = nullptr;
    QPushButton* again_ = nullptr;
    QPushButton* done_ = nullptr;
};

}
