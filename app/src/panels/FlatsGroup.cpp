#include "FlatsGroup.h"

#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/Flats.h>
#include <plynth/core/commands/FlatCommands.h>

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>
#include <string>
#include <memory>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Adds a muted title that spans the page, above a group of rows.
void addTitle(QGridLayout* grid, const QString& title, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* label = new QLabel(title, grid->parentWidget());
    label->setFont(t.uiFont(t.sizeSmall(), QFont::DemiBold));
    label->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    label->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(label, row, 0, 1, 2, Qt::AlignBottom);
    grid->setRowMinimumHeight(row, t.unit() * 6);
}

// Adds a muted name in the left column of a row.
QLabel* addName(QGridLayout* grid, const QString& text, const QString& tip, int row)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(text, grid->parentWidget());
    name->setFont(t.uiFont(t.sizeSmall()));
    name->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    name->setToolTip(tip);
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    return name;
}

// Adds a row with a drop down list.
QComboBox* addCombo(QGridLayout* grid, const QString& text, const QString& tip, QLabel** nameOut = nullptr)
{
    const Theme& t = Theme::instance();
    const int row = grid->rowCount();
    QLabel* name = addName(grid, text, tip, row);
    if (nameOut != nullptr)
        *nameOut = name;
    auto* combo = new QComboBox(grid->parentWidget());
    combo->setFont(t.uiFont(t.sizeNormal()));
    combo->setStyle(t.controlStyle());
    combo->setToolTip(tip);
    grid->addWidget(combo, row, 1);
    return combo;
}

// Adds a row with a text value.
QLabel* addValue(QGridLayout* grid, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    const int row = grid->rowCount();
    addName(grid, text, tip, row);
    auto* value = new QLabel(grid->parentWidget());
    value->setTextFormat(Qt::PlainText);
    value->setFont(t.monoFont(t.sizeNormal()));
    value->setWordWrap(true);
    value->setToolTip(tip);
    grid->addWidget(value, row, 1, Qt::AlignTop);
    return value;
}

// A new flat name that no flat of the floor has: "Flat 1", "Flat 2" and so on.
std::string freshName(const plynth::Floor& floor)
{
    for (std::size_t n = floor.flats.size() + 1;; ++n) {
        const std::string name = "Flat " + std::to_string(n);
        const bool taken = std::any_of(floor.flats.begin(), floor.flats.end(), [&](const plynth::Flat& f) { return f.name == name; });
        if (!taken)
            return name;
    }
}

}

FlatsGroup::FlatsGroup(plynth::Document& document, ToolController& controller, QObject* parent)
    : QObject(parent), document_(document), controller_(controller)
{
}

// Adds the Flats group: the flat list, its name, New and Remove buttons, and what the plan check says.
void FlatsGroup::buildFloorSection(QGridLayout* grid)
{
    const Theme& t = Theme::instance();
    addTitle(grid, tr("Flats"),
             tr("Groups of rooms on this floor, each with one front door. A flat is exported as its own FBX when the "
                "export is grouped. Put a room in a flat from the room's own properties."));
    flatCombo_ = addCombo(grid, tr("Flat"), tr("The flats of this floor"));
    connect(flatCombo_, &QComboBox::activated, this, [this](int index) {
        if (refreshing_)
            return;
        currentFlat_ = flatCombo_->itemData(index).toString().toStdString();
        refresh();
    });

    flatRows_ = new QWidget(grid->parentWidget());
    auto* rowsGrid = new QGridLayout(flatRows_);
    rowsGrid->setContentsMargins(0, 0, 0, 0);
    rowsGrid->setHorizontalSpacing(t.unit() * 3);
    rowsGrid->setVerticalSpacing(t.unit() * 2);
    rowsGrid->setColumnStretch(1, 1);
    const int nameRow = rowsGrid->rowCount();
    addName(rowsGrid, tr("Name"), tr("The name of the flat. It names the export group."), nameRow);
    name_ = new QLineEdit(flatRows_);
    name_->setFont(t.uiFont(t.sizeNormal()));
    name_->setStyle(t.controlStyle());
    name_->setToolTip(tr("The name of the flat. It names the export group."));
    name_->setMaxLength(static_cast<int>(plynth::kMaxFlatName));
    rowsGrid->addWidget(name_, nameRow, 1);
    editors_.push_back(name_);
    connect(name_, &QLineEdit::editingFinished, this, [this]() { renameFlat(); });
    rooms_ = addValue(rowsGrid, tr("Rooms"), tr("The rooms of the flat. Change them from a room's properties."));
    frontDoor_ = addValue(rowsGrid, tr("Front door"), tr("The flat's front door. Set it from the door's properties."));
    grid->addWidget(flatRows_, grid->rowCount(), 0, 1, 2);

    auto* buttons = new QWidget(grid->parentWidget());
    auto* buttonLayout = new QHBoxLayout(buttons);
    buttonLayout->setContentsMargins(0, 0, 0, 0);
    buttonLayout->setSpacing(t.unit() * 2);
    newButton_ = new QPushButton(tr("New flat"), buttons);
    newButton_->setToolTip(tr("Add an empty flat to this floor"));
    removeButton_ = new QPushButton(tr("Remove flat"), buttons);
    removeButton_->setToolTip(tr("Remove the flat. Its rooms and door stay"));
    buttonLayout->addWidget(newButton_);
    buttonLayout->addWidget(removeButton_);
    buttonLayout->addStretch(1);
    grid->addWidget(buttons, grid->rowCount(), 1);
    editors_.push_back(newButton_);
    editors_.push_back(removeButton_);
    connect(newButton_, &QPushButton::clicked, this, [this]() { newFlat(); });
    connect(removeButton_, &QPushButton::clicked, this, [this]() { removeFlat(); });

    problems_ = new QLabel(grid->parentWidget());
    problems_->setTextFormat(Qt::PlainText);
    problems_->setFont(t.uiFont(t.sizeSmall()));
    problems_->setWordWrap(true);
    problems_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    problems_->setToolTip(tr("What the plan check finds about this flat: its front door should open onto a corridor "
                             "(a room of type hall) that reaches a stair"));
    problems_->setVisible(false);
    grid->addWidget(problems_, grid->rowCount(), 0, 1, 2);
}

// Adds the Flat row of the room page.
void FlatsGroup::buildRoomRow(QGridLayout* grid)
{
    roomFlat_ = addCombo(grid, tr("Flat"), tr("The flat this room belongs to. A room is in one flat at most."));
    editors_.push_back(roomFlat_);
    connect(roomFlat_, &QComboBox::activated, this, [this](int index) { chooseRoomFlat(index); });
}

// Adds the Front door of row of the opening page.
void FlatsGroup::buildDoorRow(QGridLayout* grid)
{
    QLabel* name = nullptr;
    doorFlat_ = addCombo(grid, tr("Front door of"),
                         tr("Make this door the front door of a flat. It should open onto a corridor that reaches a stair."), &name);
    doorName_ = name;
    editors_.push_back(doorFlat_);
    connect(doorFlat_, &QComboBox::activated, this, [this](int index) { chooseDoorFlat(index); });
}

// The flat the floor page shows. Null when the floor has none.
const plynth::Flat* FlatsGroup::currentFlat() const
{
    const plynth::Floor* floor = controller_.floor();
    if (floor == nullptr || floor->flats.empty())
        return nullptr;
    if (const plynth::Flat* flat = plynth::findFlat(*floor, currentFlat_))
        return flat;
    return &floor->flats.front();
}

// Shows the flats of the current floor.
void FlatsGroup::refresh()
{
    if (flatCombo_ == nullptr)
        return;
    const plynth::Floor* floor = controller_.floor();
    const plynth::Flat* shown = currentFlat();
    refreshing_ = true;
    {
        const QSignalBlocker blocker(flatCombo_);
        flatCombo_->clear();
        if (floor != nullptr)
            for (const plynth::Flat& flat : floor->flats)
                flatCombo_->addItem(fromCore(flat.name), fromCore(flat.id));
        if (flatCombo_->count() == 0)
            flatCombo_->addItem(tr("No flats"), QString());
        if (shown != nullptr)
            flatCombo_->setCurrentIndex(std::max(0, flatCombo_->findData(fromCore(shown->id))));
    }
    flatCombo_->setEnabled(shown != nullptr);
    flatRows_->setVisible(shown != nullptr);
    removeButton_->setEnabled(shown != nullptr && !document_.isReadOnly());
    QStringList problems;
    if (shown != nullptr) {
        currentFlat_ = shown->id;
        if (!name_->hasFocus())
            name_->setText(fromCore(shown->name));
        QStringList rooms;
        for (const plynth::Id& room : shown->rooms)
            rooms << fromCore(room);
        rooms_->setText(rooms.isEmpty() ? tr("None") : rooms.join(QStringLiteral(", ")));
        frontDoor_->setText(shown->frontDoor ? fromCore(*shown->frontDoor) : tr("None"));
        for (const plynth::BuildProblem& problem : plynth::flatProblems(document_.plan(), *floor))
            if (problem.object == shown->id)
                problems << fromCore(problem.message);
    }
    problems_->setText(problems.join(QLatin1Char('\n')));
    problems_->setVisible(!problems.isEmpty());
    refreshing_ = false;
}

// Fills a drop down with None and the flats of a floor, and picks the flat with the given id.
static void fillFlatCombo(QComboBox* combo, const plynth::Floor& floor, const plynth::Id& chosen, bool offerNew)
{
    const QSignalBlocker blocker(combo);
    combo->clear();
    combo->addItem(QObject::tr("None"), QString());
    for (const plynth::Flat& flat : floor.flats)
        combo->addItem(fromCore(flat.name), fromCore(flat.id));
    if (offerNew)
        combo->addItem(QObject::tr("New flat..."), QStringLiteral("*new"));
    combo->setCurrentIndex(std::max(0, combo->findData(fromCore(chosen))));
}

// Shows the flat a room is in.
void FlatsGroup::refreshRoom(const plynth::Floor& floor, const plynth::Room& room)
{
    if (roomFlat_ == nullptr)
        return;
    roomId_ = room.id;
    const plynth::Flat* flat = plynth::flatOfRoom(floor, room.id);
    fillFlatCombo(roomFlat_, floor, flat ? flat->id : plynth::Id(), true);
}

// Shows the flat a door is the front door of.
void FlatsGroup::refreshDoor(const plynth::Floor& floor, const plynth::Opening& opening)
{
    if (doorFlat_ == nullptr)
        return;
    const bool door = opening.type == plynth::OpeningType::Door;
    doorFlat_->setVisible(door);
    doorName_->setVisible(door);
    if (!door)
        return;
    doorId_ = opening.id;
    plynth::Id owner;
    for (const plynth::Flat& flat : floor.flats)
        if (flat.frontDoor == opening.id)
            owner = flat.id;
    fillFlatCombo(doorFlat_, floor, owner, false);
}

// Adds an empty flat with a fresh name and shows it.
void FlatsGroup::newFlat()
{
    const plynth::Floor* floor = controller_.floor();
    if (refreshing_ || floor == nullptr)
        return;
    plynth::Flat flat;
    flat.name = freshName(*floor);
    auto add = std::make_unique<plynth::AddFlatCommand>(floor->id, flat);
    const plynth::AddFlatCommand* raw = add.get();
    if (controller_.run(std::move(add)).ok())
        currentFlat_ = raw->newFlatId();
    refresh();
}

// Gives the shown flat the name in the box.
void FlatsGroup::renameFlat()
{
    const plynth::Flat* flat = currentFlat();
    if (refreshing_ || flat == nullptr)
        return;
    const std::string text = name_->text().toStdString();
    if (plynth::trimmedFlatName(text) == flat->name)
        return;
    plynth::Flat values = *flat;
    values.name = text;
    if (!controller_.run(std::make_unique<plynth::SetFlatCommand>(flat->id, values)).ok())
        name_->setText(fromCore(flat->name));
    refresh();
}

// Removes the shown flat.
void FlatsGroup::removeFlat()
{
    const plynth::Flat* flat = currentFlat();
    if (refreshing_ || flat == nullptr)
        return;
    controller_.run(std::make_unique<plynth::RemoveFlatCommand>(flat->id));
    refresh();
}

// Moves the selected room to the flat picked in its row: out of the flat it was in, into the new one.
void FlatsGroup::chooseRoomFlat(int index)
{
    const plynth::Floor* floor = controller_.floor();
    if (refreshing_ || floor == nullptr || roomFlat_ == nullptr)
        return;
    const std::string target = roomFlat_->itemData(index).toString().toStdString();
    const plynth::Flat* old = plynth::flatOfRoom(*floor, roomId_);
    if ((old == nullptr && target.empty()) || (old != nullptr && old->id == target))
        return;
    auto group = std::make_unique<plynth::CommandGroup>("Change flat");
    if (old != nullptr) {
        plynth::Flat values = *old;
        std::erase(values.rooms, roomId_);
        group->add(std::make_unique<plynth::SetFlatCommand>(old->id, values));
    }
    if (target == "*new") {
        plynth::Flat flat;
        flat.name = freshName(*floor);
        flat.rooms = {roomId_};
        group->add(std::make_unique<plynth::AddFlatCommand>(floor->id, flat));
    } else if (!target.empty()) {
        if (const plynth::Flat* flat = plynth::findFlat(*floor, target)) {
            plynth::Flat values = *flat;
            values.rooms.push_back(roomId_);
            group->add(std::make_unique<plynth::SetFlatCommand>(target, values));
        }
    }
    controller_.run(std::move(group));
    if (const plynth::Floor* now = controller_.floor())
        if (const plynth::Room* room = plynth::findRoom(*now, roomId_))
            refreshRoom(*now, *room);
}

// Makes the selected door the front door of the flat picked in its row, and takes it off any other flat.
void FlatsGroup::chooseDoorFlat(int index)
{
    const plynth::Floor* floor = controller_.floor();
    if (refreshing_ || floor == nullptr || doorFlat_ == nullptr)
        return;
    const std::string target = doorFlat_->itemData(index).toString().toStdString();
    auto group = std::make_unique<plynth::CommandGroup>("Change front door");
    for (const plynth::Flat& flat : floor->flats) {
        if (flat.frontDoor == doorId_ && flat.id != target) {
            plynth::Flat values = flat;
            values.frontDoor.reset();
            group->add(std::make_unique<plynth::SetFlatCommand>(flat.id, values));
        }
    }
    if (const plynth::Flat* flat = plynth::findFlat(*floor, target)) {
        if (flat->frontDoor != doorId_) {
            plynth::Flat values = *flat;
            values.frontDoor = doorId_;
            group->add(std::make_unique<plynth::SetFlatCommand>(target, values));
        }
    }
    if (group->empty())
        return;
    controller_.run(std::move(group));
    if (const plynth::Floor* now = controller_.floor())
        if (const plynth::Opening* opening = plynth::findOpening(*now, doorId_))
            refreshDoor(*now, *opening);
}

}
