#include "SettingsDialog.h"

#include "catalog/LibraryHost.h"
#include "dialogs/DialogParts.h"
#include "dialogs/PlainForm.h"
#include "dialogs/Prompts.h"
#include "links/UnrealPluginRow.h"
#include "theme/ElideLabel.h"
#include "theme/Icons.h"
#include "theme/Theme.h"

#include <plynth/core/AgentFiles.h>
#include <plynth/core/Library.h>
#include <plynth/core/SettingsChecks.h>
#include <plynth/core/native/BuildEngine.h>

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSizePolicy>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <filesystem>
#include <string>

namespace plynth::app {

namespace {

// Turns a Qt path into a standard path without losing non English letters.
std::filesystem::path toPath(const QString& text)
{
    return std::filesystem::path(text.toStdWString());
}

// Turns a standard path into Qt text with the separators Windows shows.
QString fromPath(const std::filesystem::path& path)
{
    return QDir::toNativeSeparators(QString::fromStdWString(path.wstring()));
}

// Turns a core sentence into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

}

// Builds the window: the side list of pages, the page of each and the Done button.
SettingsDialog::SettingsDialog(LibraryHost& host, QWidget* parent)
    : DialogFrame(tr("Settings"), tr("How Plynth works on this computer. Every change is saved at once."), parent, true),
      host_(host)
{
    const Theme& t = Theme::instance();
    setModal(true);
    lastFolder_ = QDir::homePath();

    auto* row = new QHBoxLayout();
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(t.sectionGap());
    sections_ = new QListWidget(this);
    sections_->setStyle(t.controlStyle());
    sections_->setFont(t.font(TextRole::Label));
    sections_->setIconSize(QSize(t.iconSizeSmall(), t.iconSizeSmall()));
    sections_->setFixedWidth(t.helpListWidth());
    sections_->setToolTip(tr("The pages of the settings. Up and Down move between them"));
    row->addWidget(sections_);
    pages_ = new QStackedWidget(this);
    row->addWidget(pages_, 1);
    content()->addLayout(row, 1);

    QWidget* folders = addSection("folder", tr("Folders"), tr("The library and projects folders and the Blender to use"));
    auto* foldersColumn = new QVBoxLayout(folders);
    foldersColumn->setContentsMargins(0, 0, 0, 0);
    foldersColumn->addWidget(buildFoldersPage());
    foldersColumn->addStretch(1);

    QWidget* interface = addSection("settings", tr("Interface"), tr("The size of the app and how often it saves for you"));
    auto* interfaceColumn = new QVBoxLayout(interface);
    interfaceColumn->setContentsMargins(0, 0, 0, 0);
    interfaceColumn->addWidget(buildInterfacePage());
    interfaceColumn->addStretch(1);

    QWidget* engines = addSection("export", tr("Engines"), tr("The game engines Plynth sends to and their plugins"));
    auto* enginesColumn = new QVBoxLayout(engines);
    enginesColumn->setContentsMargins(0, 0, 0, 0);
    enginesColumn->addWidget(buildEnginesPage());
    enginesColumn->addStretch(1);

    QWidget* assistant = addSection("terminal", tr("Coding assistant"), tr("Set up a coding assistant you run yourself"));
    auto* assistantColumn = new QVBoxLayout(assistant);
    assistantColumn->setContentsMargins(0, 0, 0, 0);
    assistantColumn->addWidget(buildAssistantPage());
    assistantColumn->addStretch(1);

    connect(sections_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
    sections_->setCurrentRow(0);
    refreshFolders();

    setMainAction(tr("Done"))->setToolTip(tr("Close the settings (Enter)"));
    resize(width() + t.unit() * 10, t.rowHeight() * 13);
    setMinimumWidth(width());
}

// Shows one page.
void SettingsDialog::showPage(Page page)
{
    sections_->setCurrentRow(static_cast<int>(page));
    if (page == Page::Folders)
        refreshFolders();
}

// Adds a section to the side list and returns its empty page.
QWidget* SettingsDialog::addSection(std::string_view iconName, const QString& name, const QString& tip)
{
    auto* item = new QListWidgetItem(icon(iconName), name, sections_);
    item->setToolTip(tip);
    auto* page = new QWidget(pages_);
    pages_->addWidget(page);
    return page;
}

// The folders page: the library folder, the projects folder and the Blender, each with its button, and a line
// for a refusal.
QWidget* SettingsDialog::buildFoldersPage()
{
    const Theme& t = Theme::instance();
    auto* form = new PlainForm(this);

    const auto folderRow = [&](ElideLabel*& shown, const QString& label, const QString& tip, const QString& buttonTip,
                               const std::function<void()>& browse, QPushButton** extra) {
        auto* line = new QWidget(this);
        auto* lineRow = new QHBoxLayout(line);
        lineRow->setContentsMargins(0, 0, 0, 0);
        lineRow->setSpacing(t.gapTight());
        shown = new ElideLabel(line);
        t.setText(shown, TextRole::Mono);
        shown->setToolTip(tip);
        shown->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        lineRow->addWidget(shown, 1);
        QPushButton* choose = parts::button(tr("Choose..."), Role::Secondary, buttonTip, line);
        connect(choose, &QPushButton::clicked, this, browse);
        lineRow->addWidget(choose);
        if (extra) {
            *extra = parts::button(QString(), Role::Ghost, QString(), line);
            lineRow->addWidget(*extra);
        }
        form->addRow(label, line);
    };

    folderRow(library_, tr("Library"), tr("The folder that holds your assets, materials and generators"),
              tr("Choose the folder that holds the library. A folder that is not a library can be made into one"),
              [this]() { browseFolder(true); }, nullptr);
    folderRow(projects_, tr("Projects"), tr("Where new projects go and where the terminal starts"),
              tr("Choose the folder new projects go in"), [this]() { browseFolder(false); }, nullptr);
    QPushButton* useNewest = nullptr;
    folderRow(blender_, tr("Blender"), tr("The blender.exe Plynth builds with"),
              tr("Pick blender.exe by hand. Blender is started once to read its version"), [this]() { browseBlender(); },
              &useNewest);
    useNewest->setText(tr("Use newest"));
    useNewest->setToolTip(tr("Go back to the newest supported Blender Plynth finds on this computer"));
    connect(useNewest, &QPushButton::clicked, this, [this]() {
        if (applyChange([](plynth::MachineSettings& s) { s.blender.reset(); }))
            refreshFolders();
    });

    engine_ = new QComboBox(this);
    engine_->setStyle(t.controlStyle());
    engine_->setToolTip(tr("What builds and exports the building. Blender is the proven engine. Native (preview) works "
                           "without Blender, writes a GLB file and draws the 3D view with instancing, but is not complete "
                           "for every part yet"));
    for (const plynth::BuildEngine engine : {plynth::BuildEngine::Blender, plynth::BuildEngine::Native})
        engine_->addItem(QString::fromStdString(std::string(plynth::buildEngineLabel(engine))), static_cast<int>(engine));
    for (int i = 0; i < engine_->count(); ++i)
        if (engine_->itemData(i).toInt() == static_cast<int>(host_.settings().buildEngine))
            engine_->setCurrentIndex(i);
    connect(engine_, &QComboBox::activated, this, [this](int index) {
        const auto engine = static_cast<plynth::BuildEngine>(engine_->itemData(index).toInt());
        applyChange([engine](plynth::MachineSettings& s) { s.buildEngine = engine; });
    });
    form->addRow(tr("Build engine"), engine_);
    form->addWide(parts::hint(tr("Applies to the next build and export."), TextRole::Small, this));

    problem_ = parts::text(QString(), TextRole::Body, this);
    Theme::setTone(problem_, Tone::Danger);
    problem_->setMinimumHeight(t.textStyle(TextRole::Body).lineHeight);
    problem_->setToolTip(tr("Why the last change was refused"));
    form->addWide(problem_);
    return form;
}

// The interface page: the scale, which applies at the next start, and the autosave interval.
QWidget* SettingsDialog::buildInterfacePage()
{
    const Theme& t = Theme::instance();
    auto* form = new PlainForm(this);

    scale_ = new QComboBox(this);
    scale_->setStyle(t.controlStyle());
    scale_->setToolTip(tr("The size of everything in the app. It applies after a restart"));
    for (const int percent : plynth::kInterfaceScales)
        scale_->addItem(tr("%1 percent").arg(percent), percent);
    const int current = host_.settings().interfaceScale;
    for (int i = 0; i < scale_->count(); ++i)
        if (scale_->itemData(i).toInt() == current)
            scale_->setCurrentIndex(i);
    connect(scale_, &QComboBox::activated, this, [this](int index) {
        const int percent = scale_->itemData(index).toInt();
        applyChange([percent](plynth::MachineSettings& s) { s.interfaceScale = percent; });
    });
    form->addRow(tr("Interface size"), scale_);
    form->addWide(parts::hint(tr("Applies after a restart."), TextRole::Small, this));

    autosave_ = new QSpinBox(this);
    autosave_->setStyle(t.controlStyle());
    autosave_->setRange(plynth::kMinAutosaveSeconds, plynth::kMaxAutosaveSeconds);
    autosave_->setSuffix(tr(" seconds"));
    autosave_->setValue(host_.settings().autosaveSeconds);
    autosave_->setToolTip(tr("How often the open project is saved in the background, from %1 to %2 seconds")
                              .arg(plynth::kMinAutosaveSeconds)
                              .arg(plynth::kMaxAutosaveSeconds));
    autosaveTimer_ = new QTimer(this);
    autosaveTimer_->setSingleShot(true);
    autosaveTimer_->setInterval(500);
    connect(autosave_, &QSpinBox::valueChanged, autosaveTimer_, qOverload<>(&QTimer::start));
    connect(autosaveTimer_, &QTimer::timeout, this, [this]() {
        const int seconds = autosave_->value();
        if (applyChange([seconds](plynth::MachineSettings& s) { s.autosaveSeconds = seconds; }))
            emit autosaveChanged();
    });
    form->addRow(tr("Autosave every"), autosave_);
    return form;
}

// The engines page: what a plugin is for, then one row for each engine.
QWidget* SettingsDialog::buildEnginesPage()
{
    const Theme& t = Theme::instance();
    auto* page = new QWidget(this);
    auto* column = new QVBoxLayout(page);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(t.gap());
    column->addWidget(parts::hint(tr("Plynth sends buildings to a game engine through a small plugin in your engine project. "
                                     "Install it once in each project, then restart the engine."),
                                  TextRole::Body, page));
    unrealRow_ = new UnrealPluginRow(UnrealPluginRow::Mode::Row, page);
    column->addWidget(unrealRow_);
    return page;
}

bool SettingsDialog::pictureReady() const
{
    return !unrealRow_->isVisible() || unrealRow_->looked();
}

// The coding assistant page: what it does, its one button and the line for the result.
QWidget* SettingsDialog::buildAssistantPage()
{
    const Theme& t = Theme::instance();
    auto* page = new QWidget(this);
    auto* column = new QVBoxLayout(page);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(t.gapTight());
    column->addWidget(parts::hint(tr("Give a coding assistant you run yourself the steps to make a Plynth project from a "
                                     "plan image. Choose the skills folder that your assistant's documentation names."),
                                  TextRole::Body, page));

    auto* line = new QWidget(page);
    auto* lineRow = new QHBoxLayout(line);
    lineRow->setContentsMargins(0, t.unit(), 0, 0);
    setUp_ = parts::button(tr("Set up my coding assistant..."), Role::Secondary,
                           tr("Choose the skills folder of your coding assistant. Plynth writes plynth\\SKILL.md in it"),
                           line);
    connect(setUp_, &QPushButton::clicked, this, &SettingsDialog::chooseSkillsFolder);
    lineRow->addWidget(setUp_);
    lineRow->addStretch(1);
    column->addWidget(line);

    result_ = new QLabel(page);
    result_->setTextFormat(Qt::RichText);
    result_->setWordWrap(true);
    t.setText(result_, TextRole::Body);
    result_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    result_->setToolTip(tr("What the last set up did, or why it could not"));
    result_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    column->addWidget(result_);
    return page;
}

// Shows the folders and the Blender as they are saved now.
void SettingsDialog::refreshFolders()
{
    const plynth::MachineSettings& s = host_.settings();
    const auto show = [](ElideLabel* label, const std::optional<std::filesystem::path>& path, const QString& none) {
        label->setText(path ? fromPath(*path) : none);
        label->setToolTip(path ? fromPath(*path) : none);
    };
    show(library_, s.library, LibraryHost::noLibraryTitle());
    show(projects_, s.projects, tr("Not chosen. Documents is used"));
    show(blender_, s.blender, tr("The newest one found"));
}

// Saves a change at once and shows a refusal under the folders. True when it was saved.
bool SettingsDialog::applyChange(const std::function<void(plynth::MachineSettings&)>& change)
{
    const plynth::Status status = host_.apply(change);
    showProblem(status.ok() ? QString() : fromCore(status.message));
    return status.ok();
}

// Shows why the last change was refused; empty text clears the line.
void SettingsDialog::showProblem(const QString& text)
{
    problem_->setText(text);
}

// Asks for a library or projects folder and saves it.
void SettingsDialog::browseFolder(bool library)
{
    const plynth::MachineSettings& s = host_.settings();
    const std::optional<std::filesystem::path>& current = library ? s.library : s.projects;
    const std::filesystem::path suggested = library ? plynth::defaultLibraryFolder() : plynth::defaultProjectsFolder();
    QString start = fromPath(current ? *current : suggested);
    while (!start.isEmpty() && !QDir(start).exists())
        start = QFileInfo(start).absolutePath() == start ? QString() : QFileInfo(start).absolutePath();
    const QString folder = QFileDialog::getExistingDirectory(
        this, library ? tr("Choose the library folder") : tr("Choose the projects folder"), start);
    if (folder.isEmpty())
        return;
    const std::filesystem::path chosen = std::filesystem::absolute(toPath(folder));
    if (library)
        chooseLibraryFolder(chosen);
    else
        chooseProjectsFolder(chosen);
}

// Checks a library folder as "plynth settings set library" does and saves it. A folder that is not a library can be
// made into one after asking.
bool SettingsDialog::chooseLibraryFolder(const std::filesystem::path& folder)
{
    plynth::Status status = plynth::checkLibraryChoice(folder);
    if (status.code == plynth::ErrorCode::NoLibrary) {
        if (!parts::confirmAction(this, tr("Choose the library folder"),
                                  fromCore(status.message) + QLatin1Char(' ') + tr("Make a new library in this folder?"),
                                  tr("Make library"), tr("Make the library folders and databases in this folder (Enter)"))) {
            showProblem(fromCore(status.message));
            return false;
        }
        status = plynth::initLibrary(folder);
        if (status.ok())
            status = plynth::checkLibraryChoice(folder);
    }
    if (!status.ok()) {
        showProblem(fromCore(status.message));
        return false;
    }
    const bool saved = applyChange([folder](plynth::MachineSettings& s) { s.library = folder; });
    refreshFolders();
    return saved;
}

// Checks a projects folder as "plynth settings set projects" does and saves it.
bool SettingsDialog::chooseProjectsFolder(const std::filesystem::path& folder)
{
    const plynth::Status status = plynth::checkProjectsChoice(folder);
    if (!status.ok()) {
        showProblem(fromCore(status.message));
        return false;
    }
    const bool saved = applyChange([folder](plynth::MachineSettings& s) { s.projects = folder; });
    refreshFolders();
    return saved;
}

// Asks for blender.exe, starts it once to read its version and saves it when it can be used.
void SettingsDialog::browseBlender()
{
    const QString file = QFileDialog::getOpenFileName(this, tr("Choose blender.exe"), QString(),
                                                      tr("Blender (blender.exe);;Programs (*.exe)"));
    if (file.isEmpty())
        return;
    const std::filesystem::path chosen = std::filesystem::absolute(toPath(file));
    QApplication::setOverrideCursor(Qt::BusyCursor);
    const plynth::BlenderPickCheck check = plynth::checkBlenderChoice(chosen);
    QApplication::restoreOverrideCursor();
    if (!check.status.ok()) {
        showProblem(fromCore(check.status.message));
        return;
    }
    applyChange([chosen](plynth::MachineSettings& s) { s.blender = chosen; });
    refreshFolders();
}

// Asks for the skills folder, then writes the skill file there.
void SettingsDialog::chooseSkillsFolder()
{
    const QString folder =
        QFileDialog::getExistingDirectory(this, tr("Choose the skills folder of your coding assistant"), lastFolder_);
    if (folder.isEmpty())
        return;
    lastFolder_ = folder;
    installInto(folder, true);
}

// Writes the skill file through core. A file that is there is kept unless the user agrees to replace it.
bool SettingsDialog::installInto(const QString& skillsFolder, bool askBeforeReplace)
{
    const std::filesystem::path folder = toPath(skillsFolder);
    plynth::AgentFileWrite write = plynth::installSkill(folder, false);
    if (write.status.ok() && write.result == plynth::AgentFileResult::Kept) {
        const QString file = fromPath(write.file);
        if (!askBeforeReplace || !askReplace(file)) {
            showResult(tr("The skill file %1 is there already and was kept.").arg(file), false);
            return false;
        }
        write = plynth::installSkill(folder, true);
    }
    if (!write.status.ok()) {
        showResult(tr("Not set up. %1").arg(fromCore(write.status.message)), true);
        return false;
    }
    showResult(tr("Wrote %1. Start your coding assistant again so it reads the skill.").arg(fromPath(write.file)), false);
    return true;
}

// Asks whether to replace the skill file that is there. True when the user chose Replace.
bool SettingsDialog::askReplace(const QString& file)
{
    return parts::confirmDanger(this, tr("Replace the skill file"),
                                tr("%1 is there already. Replace it with the one from this version of Plynth? Changes "
                                   "made to it are lost.")
                                    .arg(file),
                                tr("Replace"), tr("Write the skill file of this version over the one that is there"),
                                tr("Keep"));
}

// Shows the result under the button: in the text colour when it worked or kept the file, in the danger colour
// when it was refused.
void SettingsDialog::showResult(const QString& text, bool refused)
{
    Theme::setTone(result_, refused ? Tone::Danger : Tone::Neutral);
    result_->setText(Theme::instance().withMonoPaths(text));
}

}
