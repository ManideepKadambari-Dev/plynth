#include "SettingsDialog.h"

#include "dialogs/DialogParts.h"
#include "theme/Icons.h"
#include "theme/Theme.h"
#include "widgets/InspectorSection.h"

#include <plynth/core/AgentFiles.h>

#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSizePolicy>
#include <QStackedWidget>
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

// Builds the window: the side list of sections, the page of each and the Done button.
SettingsDialog::SettingsDialog(QWidget* parent)
    : DialogFrame(tr("Settings"), tr("How Plynth works on this computer. Every change is saved at once."), parent, true)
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
    sections_->setToolTip(tr("The sections of the settings. Up and Down move between them"));
    row->addWidget(sections_);
    pages_ = new QStackedWidget(this);
    row->addWidget(pages_, 1);
    content()->addLayout(row, 1);

    QWidget* assistant = addSection("terminal", tr("Coding assistant"), tr("Set up a coding assistant you run yourself"));
    auto* assistantColumn = new QVBoxLayout(assistant);
    assistantColumn->setContentsMargins(0, 0, 0, 0);
    assistantColumn->addWidget(buildAssistantPage());
    assistantColumn->addStretch(1);

    connect(sections_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
    sections_->setCurrentRow(0);

    setMainAction(tr("Done"))->setToolTip(tr("Close the settings (Enter)"));
    resize(width(), t.rowHeight() * 13);
    setMinimumWidth(width());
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

// The coding assistant section: what it does, its one button and the line for the result.
QWidget* SettingsDialog::buildAssistantPage()
{
    const Theme& t = Theme::instance();
    auto* section = new InspectorSection(tr("Coding assistant"), this);
    section->addWide(parts::hint(tr("Give a coding assistant you run yourself the steps to make a Plynth project from a "
                                    "plan image. Choose the skills folder that your assistant's documentation names."),
                                 TextRole::Body, this));

    auto* line = new QWidget(this);
    auto* lineRow = new QHBoxLayout(line);
    lineRow->setContentsMargins(0, t.unit(), 0, 0);
    setUp_ = parts::button(tr("Set up my coding assistant..."), Role::Secondary,
                           tr("Choose the skills folder of your coding assistant. Plynth writes plynth\\SKILL.md in it"),
                           line);
    connect(setUp_, &QPushButton::clicked, this, &SettingsDialog::chooseSkillsFolder);
    lineRow->addWidget(setUp_);
    lineRow->addStretch(1);
    section->addWide(line);

    result_ = new QLabel(this);
    result_->setTextFormat(Qt::RichText);
    result_->setWordWrap(true);
    t.setText(result_, TextRole::Body);
    result_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    result_->setToolTip(tr("What the last set up did, or why it could not"));
    result_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    section->addWide(result_);
    return section;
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
    QMessageBox box(this);
    box.setIcon(QMessageBox::NoIcon);
    box.setTextFormat(Qt::PlainText);
    box.setWindowTitle(tr("Replace the skill file"));
    box.setText(tr("%1 is there already. Replace it with the one from this version of Plynth? Changes made to it "
                   "are lost.")
                    .arg(file));
    QPushButton* replace = box.addButton(tr("Replace"), QMessageBox::DestructiveRole);
    QPushButton* keep = box.addButton(tr("Keep"), QMessageBox::RejectRole);
    replace->setToolTip(tr("Write the skill file of this version over the one that is there"));
    keep->setToolTip(tr("Leave the skill file as it is"));
    box.setDefaultButton(keep);
    box.setEscapeButton(keep);
    box.exec();
    return box.clickedButton() == replace;
}

// Shows the result under the button: in the text colour when it worked or kept the file, in the danger colour
// when it was refused.
void SettingsDialog::showResult(const QString& text, bool refused)
{
    Theme::setTone(result_, refused ? Tone::Danger : Tone::Neutral);
    result_->setText(Theme::instance().withMonoPaths(text));
}

}
