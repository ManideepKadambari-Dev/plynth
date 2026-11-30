#include "StyleDialog.h"

#include "catalog/LibraryHost.h"
#include "theme/Theme.h"

#include <plynth/core/Document.h>
#include <plynth/core/Library.h>
#include <plynth/core/commands/StyleCommands.h>

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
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
QString describeSets(const plynth::Style& style)
{
    QStringList lines;
    if (!style.materials.empty()) {
        QStringList parts;
        for (const plynth::StyleMaterial& material : style.materials)
            parts << QStringLiteral("%1: %2").arg(fromCore(plynth::surfaceName(material.surface)), fromCore(material.material));
        lines << QObject::tr("Materials: %1").arg(parts.join(QStringLiteral(", ")));
    }
    if (!style.trim.empty()) {
        QStringList parts;
        for (const plynth::StyleTrimEntry& entry : style.trim)
            parts << fromCore(plynth::trimKindName(entry.kind));
        lines << QObject::tr("Trim: %1").arg(parts.join(QStringLiteral(", ")));
    }
    if (style.roof.has_value()) {
        QString roof = fromCore(style.roof->type);
        if (style.roof->pitch.has_value())
            roof += QObject::tr(", pitch %1 degrees").arg(*style.roof->pitch, 0, 'f', 0);
        lines << QObject::tr("Roof: %1").arg(roof);
    }
    if (style.railingStyle.has_value())
        lines << QObject::tr("Railings: %1").arg(fromCore(*style.railingStyle));
    if (style.windows.has_value())
        lines << QObject::tr("Window frames, casings and sills");
    return lines.join(QLatin1Char('\n'));
}

}

// Builds the list, the description, the keep overrides box and the buttons, then reads the styles.
StyleDialog::StyleDialog(LibraryHost& host, plynth::Document& document, Runner runner, QWidget* parent)
    : QDialog(parent, Qt::Dialog | Qt::MSWindowsFixedSizeDialogHint), host_(host), document_(document), runner_(std::move(runner))
{
    const Theme& t = Theme::instance();
    setWindowTitle(tr("Style"));
    setModal(true);
    setMinimumWidth(t.unit() * 130);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(t.unit() * 5, t.unit() * 5, t.unit() * 5, t.unit() * 4);
    layout->setSpacing(t.unit() * 3);

    auto* intro = new QLabel(tr("A style changes the look of the whole house together: the default materials, the trim, "
                                "the roof, the railings and the window frames. What a style leaves out stays as it is."),
                             this);
    intro->setWordWrap(true);
    intro->setFont(t.uiFont(t.sizeNormal()));
    layout->addWidget(intro);

    styles_ = new QListWidget(this);
    styles_->setFont(t.uiFont(t.sizeNormal()));
    styles_->setMinimumHeight(t.unit() * 36);
    styles_->setToolTip(tr("The styles that come with Plynth and the ones you saved. Choose one to see what it sets."));
    layout->addWidget(styles_);

    description_ = new QLabel(this);
    description_->setWordWrap(true);
    description_->setFont(t.uiFont(t.sizeNormal()));
    description_->setToolTip(tr("What the chosen style is for"));
    layout->addWidget(description_);

    sets_ = new QLabel(this);
    sets_->setWordWrap(true);
    sets_->setTextFormat(Qt::PlainText);
    sets_->setFont(t.monoFont(t.sizeSmall()));
    sets_->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    sets_->setToolTip(tr("What the chosen style puts on the project"));
    layout->addWidget(sets_);

    keepOverrides_ = new QCheckBox(tr("Keep materials set on single objects"), this);
    keepOverrides_->setFont(t.uiFont(t.sizeNormal()));
    keepOverrides_->setToolTip(tr("Off: the style also clears the materials set on single walls, rooms, roof sections, "
                                  "stairs, decks and railings, so the whole house follows it. On: only the project "
                                  "defaults change, and a material you set on an object keeps winning there."));
    layout->addWidget(keepOverrides_);

    result_ = new QLabel(this);
    result_->setWordWrap(true);
    result_->setFont(t.uiFont(t.sizeNormal()));
    result_->setToolTip(tr("What the last action did"));
    layout->addWidget(result_);

    auto* buttons = new QDialogButtonBox(this);
    apply_ = buttons->addButton(tr("Apply"), QDialogButtonBox::ActionRole);
    apply_->setDefault(true);
    apply_->setToolTip(tr("Put the chosen style on the whole project as one undo step"));
    save_ = buttons->addButton(tr("Save current as style..."), QDialogButtonBox::ActionRole);
    save_->setToolTip(tr("Keep the look of this project as a style of your own, to use on other projects"));
    remove_ = buttons->addButton(tr("Remove"), QDialogButtonBox::ActionRole);
    remove_->setToolTip(tr("Delete the chosen style of your own. The styles that come with Plynth stay"));
    QPushButton* close = buttons->addButton(tr("Close"), QDialogButtonBox::RejectRole);
    close->setToolTip(tr("Close this window"));
    layout->addWidget(buttons);

    connect(styles_, &QListWidget::currentRowChanged, this, &StyleDialog::showChosen);
    connect(styles_, &QListWidget::itemDoubleClicked, this, &StyleDialog::apply);
    connect(apply_, &QPushButton::clicked, this, &StyleDialog::apply);
    connect(save_, &QPushButton::clicked, this, &StyleDialog::saveCurrent);
    connect(remove_, &QPushButton::clicked, this, &StyleDialog::removeChosen);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    reload();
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
    sets_->setText(haveStyle ? describeSets(*style) : QString());
    bool usable = false;
    if (haveStyle) {
        const plynth::Status references = plynth::checkStyleReferences(*style);
        usable = references.ok();
        if (!usable)
            result_->setText(fromCore(references.message));
        else
            result_->clear();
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
    result_->setText(status.ok() ? tr("Applied %1. Undo (Ctrl+Z) takes it back.").arg(name) : fromCore(status.message));
}

// Asks for a name and a description, then saves the project's current look as a style in the library.
void StyleDialog::saveCurrent()
{
    bool accepted = false;
    const QString name = QInputDialog::getText(this, tr("Save current as style"), tr("Name of the style"), QLineEdit::Normal,
                                               QString(), &accepted)
                             .trimmed();
    if (!accepted || name.isEmpty())
        return;
    const QString description = QInputDialog::getText(this, tr("Save current as style"), tr("What it is for (optional)"),
                                                      QLineEdit::Normal, QString(), &accepted)
                                    .trimmed();
    if (!accepted)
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
            result_->setText(tr("A style that comes with Plynth already uses that name. Choose another name."));
            return;
        }
        if (QMessageBox::question(this, tr("Save current as style"), tr("You already have a style named %1. Replace it?").arg(fromCore(existing->name))) !=
            QMessageBox::Yes)
            return;
        overwrite = true;
    }
    const plynth::Style made =
        plynth::styleFromProject(document_.project(), id, name.toStdString(), description.toStdString());
    const plynth::Status status = plynth::saveUserStyle(user, samples, made, overwrite);
    if (!status.ok()) {
        result_->setText(fromCore(status.message));
        return;
    }
    reload();
    for (int row = 0; row < styles_->count(); ++row)
        if (styles_->item(row)->data(kIdRole).toString().toStdString() == id)
            styles_->setCurrentRow(row);
    result_->setText(tr("Saved the style %1.").arg(name));
}

// Removes the chosen user style after asking.
void StyleDialog::removeChosen()
{
    const plynth::Style* style = chosen();
    if (style == nullptr || chosenEntry().sample)
        return;
    const QString name = fromCore(style->name);
    const std::string id = style->id;
    if (QMessageBox::question(this, tr("Remove style"), tr("Remove the style %1? Projects that used it keep their look.").arg(name)) !=
        QMessageBox::Yes)
        return;
    const plynth::Status status =
        plynth::removeUserStyle(plynth::libraryStylesFolder(host_.paths().root), plynth::sampleStylesFolder(), id);
    if (!status.ok()) {
        result_->setText(fromCore(status.message));
        return;
    }
    reload();
    result_->setText(tr("Removed the style %1.").arg(name));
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
