#pragma once

#include "widgets/DialogFrame.h"

class QLabel;
class QPushButton;
class QStackedWidget;

namespace plynth::app {

class ProgressLine;
class UpdateController;

// The update dialog: what is on offer, both versions, the size once known, the link to the release notes, and one
// progress line for the check and the download (megabytes, speed, the server it comes from, percent, time and
// Cancel). It is not modal, so editing goes on during the download. It only shows the controller's state and
// sends the buttons to it.
class UpdateDialog : public DialogFrame {
    Q_OBJECT
public:
    explicit UpdateDialog(UpdateController& updates, QWidget* parent = nullptr);

private:
    void refresh();
    void primaryPressed();
    void secondaryPressed();
    void openReleases();

    UpdateController& updates_;
    QLabel* headline_ = nullptr;
    QLabel* body_ = nullptr;
    QLabel* current_ = nullptr;
    QLabel* next_ = nullptr;
    QLabel* size_ = nullptr;
    QPushButton* releases_ = nullptr;
    QStackedWidget* status_ = nullptr;
    QLabel* problem_ = nullptr;
    ProgressLine* progress_ = nullptr;
    QLabel* warnings_ = nullptr;
    QLabel* note_ = nullptr;
    QPushButton* secondary_ = nullptr;
    QPushButton* primary_ = nullptr;
    // True while the main button only closes this window, in the states that have nothing else to press.
    bool mainCloses_ = false;
    // True while the progress line runs, so its clock starts once for each check or download.
    bool lineRuns_ = false;
};

}
