#pragma once

#include "widgets/DialogFrame.h"

#include <QString>

#include <string_view>

class QLabel;
class QListWidget;
class QPushButton;
class QStackedWidget;

namespace plynth::app {

// The Settings window: a side list of sections and the page of the chosen one. Its one section sets up the user's
// own coding assistant: a folder picker for the skills folder the assistant reads, then core's installSkill writes
// plynth/SKILL.md there (AgentFiles.h).
class SettingsDialog : public DialogFrame {
    Q_OBJECT
public:
    explicit SettingsDialog(QWidget* parent = nullptr);

    // Writes the skill file into this skills folder and shows the result. When the file is there already, it is
    // replaced only when askBeforeReplace is true and the user says yes. False when nothing was written.
    bool installInto(const QString& skillsFolder, bool askBeforeReplace);

private:
    QWidget* addSection(std::string_view iconName, const QString& name, const QString& tip);
    QWidget* buildAssistantPage();
    void chooseSkillsFolder();
    bool askReplace(const QString& file);
    void showResult(const QString& text, bool refused);

    QListWidget* sections_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QPushButton* setUp_ = nullptr;
    QLabel* result_ = nullptr;
    QString lastFolder_;
};

}
