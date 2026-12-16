#include "StyleDialog.h"

#include "catalog/LibraryHost.h"
#include "dialogs/DialogParts.h"
#include "dialogs/Prompts.h"
#include "theme/Theme.h"

#include <plynth/core/Document.h>
#include <plynth/core/DisplayNames.h>
#include <plynth/core/EditSession.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/Library.h>
#include <plynth/core/commands/StyleCommands.h>

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <utility>

namespace plynth::app {

namespace {

constexpr int kIdRole = Qt::UserRole;

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// The id a style gets from the name typed for it: lower case letters and digits with single underscores, starting
// with a letter.
std::string idFromName(const QString& name)
{
    std::string id;
    for (const char c : name.toLower().toStdString()) {
        if (std::isalnum(static_cast<unsigned char>(c)) != 0 && static_cast<unsigned char>(c) < 128)
            id += c;
        else if (!id.empty() && id.back() != '_')
            id += '_';
    }
    while (!id.empty() && id.back() == '_')
        id.pop_back();
    if (id.empty() || std::isdigit(static_cast<unsigned char>(id.front())) != 0)
        id = "style_" + id;
    if (id.size() > 64)
        id.resize(64);
    return id;
}

// One plain line for each part of a style, saying what it sets.
QString describeSets(const plynth::Style& style, const plynth::MaterialCatalog* materials)
{
    QStringList lines;
    if (!style.materials.empty()) {
        QStringList parts;
        for (const plynth::StyleMaterial& material : style.materials)
            parts << QStringLiteral("%1: %2").arg(fromCore(plynth::wordsFromId(plynth::surfaceName(material.surface))),
                                                  fromCore(plynth::materialDisplayName(materials, material.material)));
        lines << QObject::tr("Materials: %1").arg(parts.join(QStringLiteral(", ")));
    }
    if (!style.trim.empty()) {
        QStringList parts;
        for (const plynth::StyleTrimEntry& entry : style.trim)
            parts << fromCore(plynth::wordsFromId(plynth::trimKindName(entry.kind)));
        lines << QObject::tr("Trim: %1").arg(parts.join(QStringLiteral(", ")));
    }
    if (style.roof.has_value()) {
        QString roof = fromCore(plynth::wordsFromId(style.roof->type));
        if (style.roof->pitch.has_value())
            roof += QObject::tr(", pitch %1 degrees").arg(*style.roof->pitch, 0, 'f', 0);
        lines << QObject::tr("Roof: %1").arg(roof);
    }
    if (style.railingStyle.has_value())
        lines << QObject::tr("Railings: %1").arg(fromCore(plynth::wordsFromId(*style.railingStyle)));
    if (style.windows.has_value())
        lines << QObject::tr("Window frames, casings and sills");
    if (style.weathering.has_value()) {
        if (style.weathering->off)
            lines << QObject::tr("Weathering: off");
        else
            lines << QObject::tr("Weathering: amount %1, dirt up to %2 m")
                         .arg(style.weathering->weathering.amount, 0, 'f', 2)
                         .arg(style.weathering->weathering.dirtHeight, 0, 'f', 1);
    }
    if (style.decals.has_value()) {
        if (style.decals->empty()) {
            lines << QObject::tr("Decals: takes away the decals an earlier style laid");
        } else {
            QStringList parts;
            for (const plynth::StyleDecalRule& rule : *style.decals)
                parts << fromCore(plynth::wordsFromId(rule.rule));
            lines << QObject::tr("Decals: %1").arg(parts.join(QStringLiteral(", ")));
        }
    }
    if (style.variation.has_value())
        lines << QObject::tr("Engine variation: wear, dirt and random per copy");
    return lines.join(QLatin1Char('\n'));
}

}

// Builds the list, the description, the keep overrides box and the buttons, then reads the styles.
StyleDialog::StyleDialog(LibraryHost& host, plynth::Document& document, Runner runner, QWidget* parent)
    : DialogFrame(tr("Style"),
                  tr("A style changes the look of the whole house together: materials, trim, roof, railings, "
                     "window frames, weathering and decals. What a style leaves out stays as it is."),
                  parent),
      host_(host), document_(document), runner_(std::move(runner))
{
    const Theme& t = Theme::instance();
    setModal(true);

    auto* stylesTitle = parts::hint(tr("Styles"), TextRole::Caption, this);
    content()->addWidget(stylesTitle);
    styles_ = new QListWidget(this);
    styles_->setStyle(t.controlStyle());
    styles_->setMinimumHeight(t.rowHeight() * 5);
    styles_->setToolTip(tr("The styles that come with Plynth and the ones you saved. Choose one to see what it sets."));
    content()->addWidget(styles_, 1);

    auto* listRow = new QHBoxLayout();
    listRow->setContentsMargins(0, 0, 0, 0);
    listRow->addStretch(1);
    save_ = parts::button(tr("Save current as style..."), Role::Secondary,
                          tr("Keep the look of this project as a style of your own, to use on other projects"), this);
    listRow->addWidget(save_);
    content()->addLayout(listRow);

    // The description keeps room for a few lines, so the rows under it stay put from one style to the next.
    auto* about = new QWidget(this);
    auto* aboutColumn = new QVBoxLayout(about);
    aboutColumn->setContentsMargins(0, 0, 0, 0);
    aboutColumn->setSpacing(t.unit());
    auto* aboutTitle = parts::hint(tr("What it sets"), TextRole::Caption, about);
    aboutColumn->addWidget(aboutTitle);
    description_ = parts::text(QString(), TextRole::Body, about);
    description_->setToolTip(tr("What the chosen style is for"));
    aboutColumn->addWidget(description_);
    sets_ = parts::hint(QString(), TextRole::Body, about);
    sets_->setToolTip(tr("What the chosen style puts on the project"));
    aboutColumn->addWidget(sets_);
    aboutColumn->addStretch(1);
    about->setMinimumHeight(t.textStyle(TextRole::Caption).lineHeight + t.textStyle(TextRole::Body).lineHeight * 2 +
                            t.textStyle(TextRole::Mono).lineHeight * 5 + t.unit() * 3);
    content()->addWidget(about);

    keepOverrides_ = new QCheckBox(tr("Keep materials set on single objects"), this);
    keepOverrides_->setStyle(t.controlStyle());
    keepOverrides_->setToolTip(tr("Off: the style also clears the materials set on single walls, rooms, roof sections, "
                                  "stairs, decks and railings, so the whole house follows it. On: only the project "
                                  "defaults change, and a material you set on an object keeps winning there."));
    content()->addWidget(keepOverrides_);

    // The line for what the last action did is always there, so nothing moves when it shows.
    result_ = parts::text(QString(), TextRole::Body, this);
    result_->setMinimumHeight(t.textStyle(TextRole::Body).lineHeight);
    result_->setToolTip(tr("What the last action did"));
    content()->addWidget(result_);

    remove_ = setDangerAction(tr("Remove"));
    remove_->setToolTip(tr("Delete the chosen style of your own after asking. The styles that come with Plynth stay"));
    setCancel(tr("Close"))->setToolTip(tr("Close this window (Esc)"));
    apply_ = setMainAction(tr("Apply"));
    apply_->setToolTip(tr("Put the chosen style on the whole project as one undo step (Enter)"));
    disconnect(apply_, &QPushButton::clicked, this, &QDialog::accept);

    connect(styles_, &QListWidget::currentRowChanged, this, &StyleDialog::showChosen);
    connect(styles_, &QListWidget::itemDoubleClicked, this, &StyleDialog::apply);
    connect(apply_, &QPushButton::clicked, this, &StyleDialog::apply);
    connect(save_, &QPushButton::clicked, this, &StyleDialog::saveCurrent);
    connect(remove_, &QPushButton::clicked, this, &StyleDialog::removeChosen);
    reload();
    parts::fitHeight(this);
    styles_->setFocus();
}

// Shows what the last action did, in the danger colour when it was refused.
void StyleDialog::say(const QString& text, bool refused)
{
    Theme::setTone(result_, refused ? Tone::Danger : Tone::Neutral);
    result_->setText(text);
}

// Reads the style files again and fills the list, keeping the choice when it is still there.
void StyleDialog::reload()
{
    const plynth::Style* before = chosen();
    const std::string keep = before != nullptr ? before->id : std::string();
    const std::filesystem::path user = host_.hasLibrary() ? plynth::libraryStylesFolder(host_.paths().root) : std::filesystem::path();
    list_ = plynth::listStyles(plynth::sampleStylesFolder(), user);
    styles_->blockSignals(true);
    styles_->clear();
    int row = 0;
    int keepRow = 0;
    for (const plynth::StyleEntry& entry : list_.styles) {
        const QString kind = entry.sample ? tr("built in") : tr("yours");
        auto* item = new QListWidgetItem(QStringLiteral("%1  (%2)").arg(fromCore(entry.style.name), kind), styles_);
        item->setData(kIdRole, fromCore(entry.style.id));
        const plynth::Status usable = plynth::checkStyleReferences(entry.style);
        if (!usable.ok()) {
            item->setToolTip(fromCore(usable.message));
            item->setForeground(Theme::instance().muted());
        } else {
            item->setToolTip(fromCore(entry.style.description));
        }
        if (entry.style.id == keep)
            keepRow = row;
        ++row;
    }
    styles_->blockSignals(false);
    if (styles_->count() > 0)
        styles_->setCurrentRow(keepRow);
    showChosen();
}

// The chosen style, null when none.
const plynth::Style* StyleDialog::chosen() const
{
    const QListWidgetItem* item = styles_->currentItem();
    if (item == nullptr)
        return nullptr;
    return plynth::findStyle(list_, item->data(kIdRole).toString().toStdString());
}

// The list entry of the chosen style. Only called when one is chosen.
plynth::StyleEntry StyleDialog::chosenEntry() const
{
    const plynth::Style* style = chosen();
    for (const plynth::StyleEntry& entry : list_.styles)
        if (style != nullptr && entry.style.id == style->id)
            return entry;
    return {};
}

// Shows the description and what the chosen style sets, and turns the buttons on or off.
void StyleDialog::showChosen()
{
    const plynth::Style* style = chosen();
    const bool haveStyle = style != nullptr;
    description_->setText(haveStyle ? fromCore(style->description) : tr("No styles were found."));
    sets_->setText(haveStyle ? describeSets(*style, host_.materialCatalog()) : QString());
    bool usable = false;
    if (haveStyle) {
        const plynth::Status references = plynth::checkStyleReferences(*style);
        usable = references.ok();
        say(usable ? QString() : fromCore(references.message), !usable);
    }
    apply_->setEnabled(usable && !document_.isReadOnly());
    remove_->setEnabled(haveStyle && !chosenEntry().sample && host_.hasLibrary());
    save_->setEnabled(host_.hasLibrary());
    if (!host_.hasLibrary())
        save_->setToolTip(tr("Open a library first. Your own styles are saved in it."));
}

// Applies the chosen style to the project through the runner and says what happened.
void StyleDialog::apply()
{
    const plynth::Style* style = chosen();
    if (style == nullptr || !apply_->isEnabled())
        return;
    plynth::StyleApplyOptions options;
    options.clearOverrides = !keepOverrides_->isChecked();
    const QString name = fromCore(style->name);
    const plynth::Status status = runner_(std::make_unique<plynth::ApplyStyleCommand>(*style, options));
    if (!status.ok()) {
        say(fromCore(status.message), true);
        return;
    }
    QString text = tr("Applied %1. Undo (Ctrl+Z) takes it back.").arg(name);
    if (style->variation.has_value() && document_.hasFolder()) {
        const std::filesystem::path folder = document_.folder();
        plynth::ExportOptionsRead read = plynth::readExportOptions(folder);
        if (plynth::readSession(folder, plynth::sessionNow()).state == plynth::SessionState::Active) {
            text += QLatin1Char(' ') + tr("The engine variation was not changed: a command line session has the project.");
        } else if (read.status.ok()) {
            plynth::EngineLinkOptions link = plynth::engineLinkOptions(read.options, plynth::kUnrealLinkId);
            if (plynth::applyStyleVariation(*style, link.variation)) {
                read.options.links[std::string(plynth::kUnrealLinkId)] = link;
                const plynth::Status written = plynth::writeExportOptions(folder, read.options);
                if (!written.ok())
                    text += QLatin1Char(' ') + tr("The engine variation was not saved: %1").arg(fromCore(written.message));
            }
        }
    }
    say(text);
}

// Asks for a name and a description, then saves the project's current look as a style in the library.
void StyleDialog::saveCurrent()
{
    parts::NamePrompt prompt;
    prompt.title = tr("Save current as style");
    prompt.help = tr("Keeps the look of this project as a style of your own, saved in the library.");
    prompt.group = tr("Style");
    prompt.label = tr("Name");
    prompt.action = tr("Save");
    prompt.actionTip = tr("Save the style under this name (Enter)");
    prompt.noteLabel = tr("What it is for");
    QString name;
    QString description;
    if (!parts::askName(this, prompt, &name, &description))
        return;
    const std::string id = idFromName(name);
    const std::filesystem::path samples = plynth::sampleStylesFolder();
    const std::filesystem::path user = plynth::libraryStylesFolder(host_.paths().root);
    bool overwrite = false;
    if (const plynth::Style* existing = plynth::findStyle(list_, id); existing != nullptr) {
        bool sample = false;
        for (const plynth::StyleEntry& entry : list_.styles)
            if (entry.style.id == id)
                sample = entry.sample;
        if (sample) {
            say(tr("A style that comes with Plynth already uses that name. Choose another name."), true);
            return;
        }
        if (!parts::confirmDanger(this, tr("Save current as style"),
                                  tr("You already have a style named %1. Replace it?").arg(fromCore(existing->name)),
                                  tr("Replace"), tr("Write the new style over the one with this name")))
            return;
        overwrite = true;
    }
    plynth::Style made =
        plynth::styleFromProject(document_.project(), id, name.toStdString(), description.toStdString());
    if (document_.hasFolder()) {
        const plynth::ExportOptionsRead options = plynth::readExportOptions(document_.folder());
        if (options.status.ok())
            made.variation = plynth::styleVariationFrom(plynth::engineLinkOptions(options.options, plynth::kUnrealLinkId).variation);
    }
    const plynth::Status status = plynth::saveUserStyle(user, samples, made, overwrite);
    if (!status.ok()) {
        say(fromCore(status.message), true);
        return;
    }
    reload();
    for (int row = 0; row < styles_->count(); ++row)
        if (styles_->item(row)->data(kIdRole).toString().toStdString() == id)
            styles_->setCurrentRow(row);
    say(tr("Saved the style %1.").arg(name));
}

// Removes the chosen user style after asking.
void StyleDialog::removeChosen()
{
    const plynth::Style* style = chosen();
    if (style == nullptr || chosenEntry().sample)
        return;
    const QString name = fromCore(style->name);
    const std::string id = style->id;
    if (!parts::confirmDanger(this, tr("Remove style"),
                              tr("Remove the style %1? Projects that used it keep their look.").arg(name), tr("Remove"),
                              tr("Delete this style of your own")))
        return;
    const plynth::Status status =
        plynth::removeUserStyle(plynth::libraryStylesFolder(host_.paths().root), plynth::sampleStylesFolder(), id);
    if (!status.ok()) {
        say(fromCore(status.message), true);
        return;
    }
    reload();
    say(tr("Removed the style %1.").arg(name));
}

// For checks only: chooses a style by id.
bool StyleDialog::selectStyle(const QString& id)
{
    for (int row = 0; row < styles_->count(); ++row) {
        if (styles_->item(row)->data(kIdRole).toString() == id) {
            styles_->setCurrentRow(row);
            return true;
        }
    }
    return false;
}

// For checks only: the text under the list.
QString StyleDialog::resultText() const
{
    return result_->text();
}

}
