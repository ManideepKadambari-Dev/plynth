#include "InteriorStyleGroup.h"

#include "catalog/LibraryHost.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/Library.h>
#include <plynth/core/Plan.h>
#include <plynth/core/commands/InteriorStyleCommands.h>

#include <QComboBox>
#include <QGridLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Adds a muted name in the left column of a new row and returns the row.
int addName(QGridLayout* grid, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(text, grid->parentWidget());
    name->setFont(t.uiFont(t.sizeSmall()));
    name->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    name->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    return row;
}

// A style id made from a name: lower case letters and digits, with "_" for anything else, starting with a letter and
// at most 64 characters.
std::string idFromName(const QString& name)
{
    std::string id;
    for (const QChar c : name.toLower()) {
        const char16_t u = c.unicode();
        if ((u >= 'a' && u <= 'z') || (u >= '0' && u <= '9'))
            id.push_back(static_cast<char>(u));
        else if (!id.empty() && id.back() != '_')
            id.push_back('_');
    }
    while (!id.empty() && id.back() == '_')
        id.pop_back();
    if (id.empty() || id.front() < 'a' || id.front() > 'z')
        id.insert(0, "style_");
    if (id.size() > 64)
        id.resize(64);
    while (!id.empty() && id.back() == '_')
        id.pop_back();
    return id;
}

}

// Adds the title, the style picker, the apply and save buttons and the note.
InteriorStyleGroup::InteriorStyleGroup(ToolController& controller, Selection& selection, QGridLayout* grid, Target target,
                                       QObject* parent)
    : QObject(parent), controller_(controller), selection_(selection), target_(target)
{
    const Theme& t = Theme::instance();
    auto* title = new QLabel(tr("Interior style"), grid->parentWidget());
    title->setFont(t.uiFont(t.sizeSmall(), QFont::DemiBold));
    title->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    const int titleRow = grid->rowCount();
    grid->addWidget(title, titleRow, 0, 1, 2, Qt::AlignBottom);
    grid->setRowMinimumHeight(titleRow, t.unit() * 6);

    const QString styleTip = target_ == Target::Room
                                 ? tr("A look for the inside of this room: floor, wall and ceiling materials, a false "
                                      "ceiling and ceiling fixtures. Dressing then prefers assets tagged with the style")
                                 : tr("A look for the inside of every room, with the trim, weathering, ruin amount and "
                                      "window fill of the whole building");
    const int styleRow = addName(grid, tr("Style"), styleTip);
    style_ = new QComboBox(grid->parentWidget());
    style_->setFont(t.uiFont(t.sizeNormal()));
    style_->setStyle(t.controlStyle());
    style_->setToolTip(styleTip);
    grid->addWidget(style_, styleRow, 1);
    editors_.push_back(style_);

    apply_ = new QPushButton(target_ == Target::Room ? tr("Apply to this room") : tr("Apply to the building"),
                             grid->parentWidget());
    apply_->setToolTip(target_ == Target::Room
                           ? tr("Change the inside of this room to the chosen style as one undo step")
                           : tr("Change the inside of every room and the building's trim and look to the chosen style "
                                "as one undo step"));
    grid->addWidget(apply_, grid->rowCount(), 0, 1, 2);
    editors_.push_back(apply_);

    save_ = new QPushButton(tr("Save as a style"), grid->parentWidget());
    save_->setToolTip(target_ == Target::Room
                          ? tr("Save the materials, false ceiling and ceiling fixtures of this room as a new interior "
                               "style of your library")
                          : tr("Save the inside of the first styled room and the building's trim and look as a new "
                               "interior style of your library"));
    grid->addWidget(save_, grid->rowCount(), 0, 1, 2);

    note_ = new QLabel(grid->parentWidget());
    note_->setWordWrap(true);
    note_->setFont(t.uiFont(t.sizeSmall()));
    note_->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    grid->addWidget(note_, grid->rowCount(), 0, 1, 2);

    connect(style_, &QComboBox::currentIndexChanged, this, [this]() {
        if (!refreshing_)
            showNote();
    });
    connect(apply_, &QPushButton::clicked, this, &InteriorStyleGroup::apply);
    connect(save_, &QPushButton::clicked, this, &InteriorStyleGroup::save);
}

// The style chosen in the box, or null.
const plynth::InteriorStyle* InteriorStyleGroup::chosen() const
{
    return plynth::findInteriorStyle(list_, style_->currentData().toString().toStdString());
}

// Runs the command for the chosen style on the selected room or the building.
void InteriorStyleGroup::apply()
{
    const plynth::InteriorStyle* style = chosen();
    if (refreshing_ || style == nullptr)
        return;
    std::optional<plynth::Id> room;
    if (target_ == Target::Room) {
        if (selection_.kind() != SelectionKind::Room)
            return;
        room = selection_.id().toStdString();
    }
    controller_.run(std::make_unique<plynth::ApplyInteriorStyleCommand>(room, *style));
    refresh();
}

// Asks for a name, then saves the inside look of the selected room, or of the building, as a style in the library's
// interior styles folder. A style of the same id that the user saved before is replaced only after asking.
void InteriorStyleGroup::save()
{
    const LibraryHost* library = controller_.library();
    if (library == nullptr || !library->hasLibrary()) {
        controller_.showMessage(tr("There is no library to save the style in. Open the setup check to choose one."));
        return;
    }
    std::optional<plynth::Id> room;
    if (target_ == Target::Room) {
        if (selection_.kind() != SelectionKind::Room)
            return;
        room = selection_.id().toStdString();
    }
    bool ok = false;
    const QString name = QInputDialog::getText(save_->window(), tr("Save interior style"), tr("Name of the new style"),
                                               QLineEdit::Normal, QString(), &ok)
                             .trimmed();
    if (!ok || name.isEmpty())
        return;
    const std::filesystem::path styles = plynth::sampleStylesFolder();
    const std::filesystem::path samples = styles.empty() ? std::filesystem::path() : plynth::sampleInteriorStylesFolder(styles);
    const std::filesystem::path user = plynth::libraryInteriorStylesFolder(library->paths().root);
    const plynth::InteriorStyle style =
        plynth::interiorStyleFromProject(controller_.document().project(), room, idFromName(name), name.toStdString(), {});
    plynth::Status saved = plynth::saveUserInteriorStyle(user, samples, style, false);
    std::error_code ec;
    if (saved.code == plynth::ErrorCode::AlreadyExists &&
        std::filesystem::exists(user / plynth::interiorStyleFileName(style.id), ec)) {
        const auto answer = QMessageBox::question(save_->window(), tr("Save interior style"),
                                                  tr("You already saved a style named %1. Replace it?").arg(name));
        if (answer != QMessageBox::Yes)
            return;
        saved = plynth::saveUserInteriorStyle(user, samples, style, true);
    }
    if (!saved.ok()) {
        controller_.showMessage(fromCore(saved.message));
        return;
    }
    refresh();
    {
        const QSignalBlocker blocker(style_);
        const int index = style_->findData(fromCore(style.id));
        if (index >= 0)
            style_->setCurrentIndex(index);
    }
    showNote();
    controller_.showNotice(tr("Saved the interior style %1.").arg(name));
}

// Fills the picker from the style files and picks the style in use, if any.
void InteriorStyleGroup::refresh()
{
    if (target_ == Target::Room && selection_.kind() != SelectionKind::Room)
        return;
    refreshing_ = true;
    const std::filesystem::path styles = plynth::sampleStylesFolder();
    const std::filesystem::path samples = styles.empty() ? std::filesystem::path() : plynth::sampleInteriorStylesFolder(styles);
    const LibraryHost* library = controller_.library();
    const std::filesystem::path user = library != nullptr && library->hasLibrary()
                                           ? plynth::libraryInteriorStylesFolder(library->paths().root)
                                           : std::filesystem::path();
    list_ = plynth::listInteriorStyles(samples, user);

    std::optional<std::string> inUse;
    const plynth::Plan& plan = controller_.document().plan();
    if (target_ == Target::Room) {
        for (const plynth::Floor& floor : plan.floors) {
            if (const plynth::Room* room = plynth::findRoom(floor, selection_.id().toStdString()))
                inUse = room->interiorStyle;
        }
    } else {
        inUse = plan.interiorStyle;
    }
    const QString keep = inUse ? fromCore(*inUse) : style_->currentData().toString();
    {
        const QSignalBlocker blocker(style_);
        style_->clear();
        for (const plynth::InteriorStyleEntry& entry : list_.styles) {
            const QString name = fromCore(entry.style.name);
            style_->addItem(entry.sample ? name : tr("%1 (yours)").arg(name), fromCore(entry.style.id));
        }
        const int index = style_->findData(keep);
        style_->setCurrentIndex(index < 0 ? 0 : index);
    }
    const bool haveTarget = target_ == Target::Building || selection_.kind() == SelectionKind::Room;
    apply_->setEnabled(haveTarget && !list_.styles.empty() && !controller_.document().isReadOnly());
    save_->setEnabled(haveTarget && library != nullptr && library->hasLibrary());
    refreshing_ = false;
    showNote();
}

// Shows what the chosen style does and which style is in use now.
void InteriorStyleGroup::showNote()
{
    const plynth::InteriorStyle* style = chosen();
    if (style == nullptr) {
        note_->setText(tr("No interior styles were found."));
        return;
    }
    note_->setText(fromCore(style->description));
}

}
