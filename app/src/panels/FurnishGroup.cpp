#include "FurnishGroup.h"

#include "catalog/LibraryHost.h"
#include "document/Selection.h"
#include "inspector/Sections.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Furnish.h>
#include <plynth/core/Plan.h>

#include <QComboBox>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>

#include <cstdint>
#include <string>
#include <string_view>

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
    t.setText(name, TextRole::Label);
    t.setRole(name, Role::Hint);
    name->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    return row;
}

}

// Adds the title and rows of the group and connects the two buttons to the controller.
FurnishGroup::FurnishGroup(ToolController& controller, Selection& selection, QGridLayout* grid, QObject* parent)
    : QObject(parent), controller_(controller), selection_(selection)
{
    const Theme& t = Theme::instance();
    grid = openSection(grid, tr("Furnish"));

    const QString presetTip =
        tr("The furniture set to place in this room. The first choice takes the one that suits the room's type");
    const int presetRow = addName(grid, tr("Preset"), presetTip);
    preset_ = new QComboBox(grid->parentWidget());
    t.setText(preset_, TextRole::Body);
    preset_->setStyle(t.controlStyle());
    preset_->setToolTip(presetTip);
    preset_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    preset_->setMinimumContentsLength(10);
    grid->addWidget(preset_, presetRow, 1);
    editors_.push_back(preset_);

    const QString seedTip =
        tr("The same seed always gives the same furnishing. Another seed picks other assets of the same kind");
    const int seedRow = addName(grid, tr("Seed"), seedTip);
    seed_ = new QSpinBox(grid->parentWidget());
    seed_->setRange(0, 999999);
    t.setText(seed_, TextRole::Mono);
    seed_->setStyle(t.controlStyle());
    seed_->setKeyboardTracking(false);
    seed_->setToolTip(seedTip);
    grid->addWidget(seed_, seedRow, 1);
    editors_.push_back(seed_);

    furnish_ = new QPushButton(tr("Furnish this room"), grid->parentWidget());
    furnish_->setToolTip(tr("Fill the room with furniture from the library, clear of its doors and windows, as one "
                            "undo step. Each item can be changed afterwards"));
    grid->addWidget(furnish_, grid->rowCount(), 0, 1, 2);
    editors_.push_back(furnish_);

    another_ = new QPushButton(tr("Try another"), grid->parentWidget());
    another_->setToolTip(tr("Take back the furnishing just made and place other assets of the same kind, with the next seed"));
    grid->addWidget(another_, grid->rowCount(), 0, 1, 2);

    note_ = new QLabel(grid->parentWidget());
    note_->setWordWrap(true);
    t.setText(note_, TextRole::Small);
    t.setRole(note_, Role::Hint);
    grid->addWidget(note_, grid->rowCount(), 0, 1, 2);

    connect(preset_, &QComboBox::currentIndexChanged, this, [this]() {
        if (!refreshing_)
            refresh();
    });
    connect(furnish_, &QPushButton::clicked, this, [this]() {
        if (refreshing_ || selection_.kind() != SelectionKind::Room)
            return;
        controller_.furnishRoom(selection_.id().toStdString(), chosenPreset(), static_cast<std::uint32_t>(seed_->value()));
        refresh();
    });
    connect(another_, &QPushButton::clicked, this, [this]() {
        if (refreshing_ || selection_.kind() != SelectionKind::Room)
            return;
        const int next = static_cast<int>(controller_.lastFurnishSeed()) + 1;
        {
            const QSignalBlocker blocker(seed_);
            seed_->setValue(next);
        }
        controller_.tryAnotherFurnishing(selection_.id().toStdString(), chosenPreset(), static_cast<std::uint32_t>(next));
        refresh();
    });
}

// The id of the preset chosen in the box, empty for the one that suits the room.
std::string FurnishGroup::chosenPreset() const
{
    return preset_->currentData().toString().toStdString();
}

// Fills the preset list, and turns the buttons on or off by whether a library is open and a furnishing can be redone.
void FurnishGroup::refresh()
{
    if (selection_.kind() != SelectionKind::Room)
        return;
    refreshing_ = true;
    const plynth::Floor* floor = controller_.floor();
    const plynth::Room* room = floor == nullptr ? nullptr : plynth::findRoom(*floor, selection_.id().toStdString());
    const QString keep = preset_->currentData().toString();
    const plynth::FurnishPreset* suited =
        room != nullptr && room->type.has_value() ? plynth::furnishPresetForRoomType(*room->type) : nullptr;
    {
        const QSignalBlocker blocker(preset_);
        preset_->clear();
        preset_->addItem(tr("Suits the room"), QString());
        preset_->setItemData(0,
                             suited != nullptr ? tr("The set that suits this room: %1").arg(fromCore(suited->name()))
                                               : tr("No set suits this room yet. Give it a type, or choose a preset."),
                             Qt::ToolTipRole);
        for (const plynth::FurnishPreset* preset : plynth::allFurnishPresets())
            preset_->addItem(fromCore(preset->name()), fromCore(preset->id()));
        const int index = preset_->findData(keep);
        preset_->setCurrentIndex(index < 0 ? 0 : index);
    }
    const bool haveLibrary = controller_.catalog() != nullptr;
    const bool haveRoom = room != nullptr;
    const bool canChoose = chosenPreset().empty() ? suited != nullptr : true;
    furnish_->setEnabled(haveLibrary && haveRoom && canChoose && !controller_.document().isReadOnly());
    another_->setEnabled(haveLibrary && haveRoom && controller_.canTryAnotherFurnishing(room->id));
    furnish_->setToolTip(haveLibrary ? tr("Fill the room with furniture from the library, clear of its doors and windows, "
                                         "as one undo step. Each item can be changed afterwards")
                                     : LibraryHost::noLibraryReason());
    another_->setToolTip(haveLibrary ? tr("Take back the furnishing just made and place other assets of the same kind, "
                                         "with the next seed")
                                     : LibraryHost::noLibraryReason());
    if (!haveLibrary)
        note_->setText(LibraryHost::noLibraryTitle());
    else if (!canChoose)
        note_->setText(tr("Give the room a type, or choose a preset, to furnish it."));
    else if (suited != nullptr && chosenPreset().empty())
        note_->setText(tr("This room takes the %1 set.").arg(fromCore(suited->name())));
    else
        note_->clear();
    refreshing_ = false;
}

}
