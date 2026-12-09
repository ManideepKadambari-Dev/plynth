#pragma once

#include <plynth/core/Project.h>
#include <plynth/core/VariationCopies.h>

#include "widgets/DialogFrame.h"

#include <filesystem>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;

namespace plynth::app {

class BackgroundTask;
class ProgressLine;
class RunningWork;

// Build > Make variations: saves the project once per seed as <Stem>_v<seed> folders in an output folder, so a
// street of houses can be built from one plan. Shows a progress line while the copies are saved, then lists the
// folders made, with Open folder.
class VariationsDialog : public DialogFrame {
    Q_OBJECT
public:
    VariationsDialog(const plynth::Project& project, const std::filesystem::path& projectFolder, QWidget* parent = nullptr);

    // For checks only: fills the seeds box.
    void setSeedsText(const QString& text);
    // The window's list of running work, so a close asks before it stops a run of Make copies.
    void setRunningWork(RunningWork* runningWork) { runningWork_ = runningWork; }

private:
    void chooseFolder();
    void make();
    void updateButtons();
    void showMade(const plynth::VariationCopies& copies);

    const plynth::Project& project_;
    std::filesystem::path projectFolder_;
    QLineEdit* seeds_ = nullptr;
    QLineEdit* folder_ = nullptr;
    QPushButton* make_ = nullptr;
    QStackedWidget* status_ = nullptr;
    QLabel* result_ = nullptr;
    ProgressLine* progress_ = nullptr;
    QStackedWidget* madeStack_ = nullptr;
    QListWidget* made_ = nullptr;
    QPushButton* open_ = nullptr;
    RunningWork* runningWork_ = nullptr;
    BackgroundTask* task_ = nullptr;
};

}
