#pragma once

#include "widgets/DialogFrame.h"

#include <QString>

#include <plynth/core/Settings.h>

#include <filesystem>
#include <functional>
#include <string_view>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QTimer;

namespace plynth::app {

class ElideLabel;
class LibraryHost;
class UnrealPluginRow;

// The Settings window (issue 314): a side list of pages and the page of the chosen one. Folders holds the library
// and projects folders and the Blender path, Interface holds the interface scale and the autosave interval, Engines
// has one row for each game engine with its plugin's state and Install button (UnrealPluginRow), and
// Coding assistant sets up the user's own coding assistant: a folder picker for the skills folder the assistant
// reads, then core's installSkill writes plynth/SKILL.md there (AgentFiles.h). Every change is saved at once.
class SettingsDialog : public DialogFrame {
    Q_OBJECT
public:
    enum class Page { Folders, Interface, Engines, Assistant };

    explicit SettingsDialog(LibraryHost& host, QWidget* parent = nullptr);

    // Shows one page.
    void showPage(Page page);

    // Writes the skill file into this skills folder and shows the result. When the file is there already, it is
    // replaced only when askBeforeReplace is true and the user says yes. False when nothing was written.
    bool installInto(const QString& skillsFolder, bool askBeforeReplace);

    // For checks only: true once the Engines page knows its state, or is not shown.
    bool pictureReady() const;

    // For checks only: the same as the buttons, without a file dialog.
    bool chooseLibraryFolder(const std::filesystem::path& folder);
    bool chooseProjectsFolder(const std::filesystem::path& folder);

signals:
    // The autosave interval was changed and saved.
    void autosaveChanged();

private:
    QWidget* addSection(std::string_view iconName, const QString& name, const QString& tip);
    QWidget* buildFoldersPage();
    QWidget* buildInterfacePage();
    QWidget* buildEnginesPage();
    QWidget* buildAssistantPage();
    void refreshFolders();
    void browseFolder(bool library);
    void browseBlender();
    bool applyChange(const std::function<void(plynth::MachineSettings&)>& change);
    void showProblem(const QString& text);
    void chooseSkillsFolder();
    bool askReplace(const QString& file);
    void showResult(const QString& text, bool refused);

    LibraryHost& host_;
    QListWidget* sections_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    ElideLabel* library_ = nullptr;
    ElideLabel* projects_ = nullptr;
    ElideLabel* blender_ = nullptr;
    QLabel* problem_ = nullptr;
    QComboBox* scale_ = nullptr;
    QComboBox* engine_ = nullptr;
    QSpinBox* autosave_ = nullptr;
    QTimer* autosaveTimer_ = nullptr;
    QPushButton* setUp_ = nullptr;
    UnrealPluginRow* unrealRow_ = nullptr;
    QLabel* result_ = nullptr;
    QString lastFolder_;
};

}
