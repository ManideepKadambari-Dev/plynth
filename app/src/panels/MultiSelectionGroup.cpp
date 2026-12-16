#include "MultiSelectionGroup.h"

#include "catalog/LibraryHost.h"
#include "document/Selection.h"
#include "theme/Icons.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/DisplayNames.h>
#include <plynth/core/Items.h>
#include <plynth/core/Openings.h>
#include <plynth/core/RoomTypes.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/catalog/BuildChoices.h>
#include <plynth/core/commands/ItemCommands.h>
#include <plynth/core/commands/SelectionCommands.h>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <map>
#include <string>

namespace plynth::app {

namespace {

const QString kMixedData = QStringLiteral("\x01mixed");

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// The text a value in a spin box is stored as: lower than the real minimum means Mixed.
double realMinimum(const QDoubleSpinBox* spin)
{
    return spin->property("realMin").toDouble();
}

// Says whether every value is the same. Empty for no values or values that differ.
template <typename T>
std::optional<T> shared(const std::vector<T>& values)
{
    if (values.empty())
        return std::nullopt;
    for (const T& value : values)
        if (value != values.front())
            return std::nullopt;
    return values.front();
}

// The plural name of a kind for the count line.
QString kindWords(ObjectKind kind, int count)
{
    switch (kind) {
    case ObjectKind::Point: return count == 1 ? QObject::tr("point") : QObject::tr("points");
    case ObjectKind::Wall: return count == 1 ? QObject::tr("wall") : QObject::tr("walls");
    case ObjectKind::Room: return count == 1 ? QObject::tr("room") : QObject::tr("rooms");
    case ObjectKind::Opening: return count == 1 ? QObject::tr("opening") : QObject::tr("openings");
    case ObjectKind::Item: return count == 1 ? QObject::tr("item") : QObject::tr("items");
    case ObjectKind::Stair: return count == 1 ? QObject::tr("stair") : QObject::tr("stairs");
    case ObjectKind::Light: return count == 1 ? QObject::tr("light") : QObject::tr("lights");
    case ObjectKind::LightStrip: return count == 1 ? QObject::tr("light strip") : QObject::tr("light strips");
    case ObjectKind::Canopy: return count == 1 ? QObject::tr("canopy") : QObject::tr("canopies");
    case ObjectKind::Deck: return count == 1 ? QObject::tr("deck") : QObject::tr("decks");
    case ObjectKind::Railing: return count == 1 ? QObject::tr("railing") : QObject::tr("railings");
    case ObjectKind::Dormer: return count == 1 ? QObject::tr("dormer") : QObject::tr("dormers");
    case ObjectKind::Site: return count == 1 ? QObject::tr("site part") : QObject::tr("site parts");
    case ObjectKind::Cladding: return count == 1 ? QObject::tr("cladding zone") : QObject::tr("cladding zones");
    case ObjectKind::SlatScreen: return count == 1 ? QObject::tr("slat screen") : QObject::tr("slat screens");
    case ObjectKind::Column: return count == 1 ? QObject::tr("column") : QObject::tr("columns");
    case ObjectKind::Pergola: return count == 1 ? QObject::tr("pergola") : QObject::tr("pergolas");
    case ObjectKind::Awning: return count == 1 ? QObject::tr("awning") : QObject::tr("awnings");
    case ObjectKind::Band: return count == 1 ? QObject::tr("band") : QObject::tr("bands");
    case ObjectKind::LightWell: return count == 1 ? QObject::tr("light well") : QObject::tr("light wells");
    case ObjectKind::BayWindow: return count == 1 ? QObject::tr("bay window") : QObject::tr("bay windows");
    case ObjectKind::FloorVoid: return count == 1 ? QObject::tr("floor void") : QObject::tr("floor voids");
    case ObjectKind::FixtureSet: return count == 1 ? QObject::tr("fixture set") : QObject::tr("fixture sets");
    case ObjectKind::Shell: return count == 1 ? QObject::tr("shell") : QObject::tr("shells");
    }
    return QString();
}

}

// Builds the count line, the rows for walls, openings and rooms, and the Delete button.
MultiSelectionGroup::MultiSelectionGroup(ToolController& controller, Selection& selection, QWidget* parent)
    : QWidget(parent), controller_(controller), selection_(selection)
{
    const Theme& t = Theme::instance();
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(t.gap());

    count_ = new QLabel(this);
    count_->setTextFormat(Qt::PlainText);
    count_->setWordWrap(true);
    t.setText(count_, TextRole::Body);
    count_->setToolTip(tr("What is selected on this floor"));
    column->addWidget(count_);

    auto* rowsHost = new QWidget(this);
    grid_ = new QGridLayout(rowsHost);
    grid_->setContentsMargins(0, 0, 0, 0);
    grid_->setHorizontalSpacing(t.gap());
    grid_->setVerticalSpacing(t.rowHeight() - t.controlHeight());
    grid_->setColumnMinimumWidth(0, t.labelColumn());
    grid_->setColumnStretch(1, 1);
    grid_->setAlignment(Qt::AlignTop);
    column->addWidget(rowsHost);

    QDoubleSpinBox* spin = addSpin(tr("Thickness"), 0.01, 10.0, 0.01, tr("Thickness of every selected wall"), &wallThickness_);
    connectSpin(spin, SelectKind::Wall, [](PartChange& change, double value) { change.thickness = value; });
    spin = addSpin(tr("Height"), 0.1, 100.0, 0.05, tr("Height of every selected wall"), &wallHeight_);
    connectSpin(spin, SelectKind::Wall, [](PartChange& change, double value) { change.height = value; });
    QComboBox* combo = addCombo(tr("Inside"), tr("The material of the wall face that looks into a room"), &wallInside_);
    connectCombo(combo, SelectKind::Wall, [](PartChange& change, const QString& id) { change.materialInside = id.toStdString(); });
    combo = addCombo(tr("Outside"), tr("The material of the wall face that looks outside"), &wallOutside_);
    connectCombo(combo, SelectKind::Wall, [](PartChange& change, const QString& id) { change.materialOutside = id.toStdString(); });

    combo = addCombo(tr("Type"), tr("The type of every selected opening"), &openingType_);
    combo->addItem(tr("Door"), QStringLiteral("door"));
    combo->addItem(tr("Window"), QStringLiteral("window"));
    combo->addItem(tr("Plain opening"), QStringLiteral("plain"));
    connectCombo(combo, SelectKind::Opening, [](PartChange& change, const QString& id) { change.type = id.toStdString(); });
    spin = addSpin(tr("Width"), 0.1, 20.0, 0.05, tr("Width of every selected opening"), &openingWidth_);
    connectSpin(spin, SelectKind::Opening, [](PartChange& change, double value) { change.width = value; });
    spin = addSpin(tr("Height"), 0.1, 20.0, 0.05, tr("Height of every selected opening"), &openingHeight_);
    connectSpin(spin, SelectKind::Opening, [](PartChange& change, double value) { change.height = value; });
    spin = addSpin(tr("Sill"), 0.0, 20.0, 0.05, tr("Height of the bottom of every selected opening above the floor"), &openingSill_);
    connectSpin(spin, SelectKind::Opening, [](PartChange& change, double value) { change.sill = value; });

    combo = addCombo(tr("Type"), tr("The type of every selected room"), &roomType_);
    combo->addItem(tr("No type"), QString());
    for (const RoomType& type : roomTypes())
        combo->addItem(fromCore(type.name), fromCore(type.id));
    connectCombo(combo, SelectKind::Room, [](PartChange& change, const QString& id) { change.type = id.toStdString(); });
    combo = addCombo(tr("Floor"), tr("The floor material of every selected room"), &roomFloor_);
    connectCombo(combo, SelectKind::Room, [](PartChange& change, const QString& id) { change.floorMaterial = id.toStdString(); });
    combo = addCombo(tr("Walls"), tr("The material of the wall faces inside every selected room"), &roomWalls_);
    connectCombo(combo, SelectKind::Room, [](PartChange& change, const QString& id) { change.wallMaterial = id.toStdString(); });
    combo = addCombo(tr("Ceiling"), tr("The ceiling material of every selected room"), &roomCeiling_);
    connectCombo(combo, SelectKind::Room, [](PartChange& change, const QString& id) { change.ceilingMaterial = id.toStdString(); });

    spin = addSpin(tr("Length"), kItemSizeMin, kItemSizeMax, 0.05, tr("Length of every selected item along its own left to right axis (its width)"),
                   &itemLength_);
    connectItemSize(spin, 0);
    spin = addSpin(tr("Breadth"), kItemSizeMin, kItemSizeMax, 0.05, tr("Breadth of every selected item from its back to its front (its depth)"),
                   &itemBreadth_);
    connectItemSize(spin, 1);
    spin = addSpin(tr("Height"), kItemSizeMin, kItemSizeMax, 0.05, tr("Height of every selected item. Each asset is scaled to it"),
                   &itemHeight_);
    connectItemSize(spin, 2);
    itemButtons_ = new QWidget(rowsHost);
    {
        auto* box = new QHBoxLayout(itemButtons_);
        box->setContentsMargins(0, 0, 0, 0);
        box->setSpacing(t.unit() * 2);
        itemLock_ = new QPushButton(itemButtons_);
        itemLock_->setCheckable(true);
        itemLock_->setIcon(icon("unlock"));
        itemLock_->setToolTip(tr("Lock the proportions: changing one side scales the other two of each item with it"));
        itemReset_ = new QPushButton(tr("Reset sizes"), itemButtons_);
        itemReset_->setToolTip(tr("Put back the size the library gives each selected asset"));
        box->addWidget(itemLock_);
        box->addWidget(itemReset_);
        box->addStretch(1);
        grid_->addWidget(itemButtons_, grid_->rowCount(), 0, 1, 2);
        connect(itemLock_, &QPushButton::toggled, this, [this](bool locked) {
            itemLock_->setIcon(icon(locked ? "lock" : "unlock"));
            itemLock_->setToolTip(locked ? tr("Proportions locked: changing one side scales the other two of each item with it. Click to unlock")
                                         : tr("Lock the proportions: changing one side scales the other two of each item with it"));
        });
        connect(itemReset_, &QPushButton::clicked, this, [this]() {
            if (!refreshing_)
                applyItemSizes(std::nullopt, 0.0, true);
        });
    }

    auto* deleteRow = new QWidget(this);
    auto* deleteLayout = new QHBoxLayout(deleteRow);
    deleteLayout->setContentsMargins(0, 0, 0, 0);
    delete_ = new QPushButton(tr("Delete"), deleteRow);
    Theme::setRole(delete_, Role::Danger);
    delete_->setToolTip(tr("Delete every selected object and what depends on it (Delete). One Undo brings them all back."));
    connect(delete_, &QPushButton::clicked, this, &MultiSelectionGroup::deleteRequested);
    deleteLayout->addWidget(delete_);
    deleteLayout->addStretch(1);
    column->addWidget(deleteRow);
    editors_.push_back(delete_);
    column->addStretch(1);
    showRows(std::nullopt);
}

// Adds a row with a number box. The box can show Mixed, which sits one step below the real minimum.
QDoubleSpinBox* MultiSelectionGroup::addSpin(const QString& name, double min, double max, double step, const QString& tip,
                                             Row* row)
{
    const Theme& t = Theme::instance();
    auto* label = new QLabel(name, grid_->parentWidget());
    t.setText(label, TextRole::Label);
    t.setRole(label, Role::Hint);
    label->setToolTip(tip);
    auto* spin = new QDoubleSpinBox(grid_->parentWidget());
    spin->setDecimals(3);
    spin->setRange(min - step, max);
    spin->setSingleStep(step);
    spin->setSuffix(tr(" m"));
    spin->setSpecialValueText(tr("Mixed"));
    spin->setProperty("realMin", min);
    t.setText(spin, TextRole::Mono);
    spin->setKeyboardTracking(false);
    spin->setStyle(t.controlStyle());
    spin->setToolTip(tip);
    const int line = grid_->rowCount();
    grid_->addWidget(label, line, 0, Qt::AlignVCenter);
    grid_->addWidget(spin, line, 1);
    editors_.push_back(spin);
    row->label = label;
    row->field = spin;
    rows_.push_back(row);
    return spin;
}

// Adds a row with a drop-down. A value the selected objects do not share shows as Mixed.
QComboBox* MultiSelectionGroup::addCombo(const QString& name, const QString& tip, Row* row)
{
    const Theme& t = Theme::instance();
    auto* label = new QLabel(name, grid_->parentWidget());
    t.setText(label, TextRole::Label);
    t.setRole(label, Role::Hint);
    label->setToolTip(tip);
    auto* combo = new QComboBox(grid_->parentWidget());
    t.setText(combo, TextRole::Body);
    combo->setStyle(t.controlStyle());
    combo->setToolTip(tip);
    const int line = grid_->rowCount();
    grid_->addWidget(label, line, 0, Qt::AlignVCenter);
    grid_->addWidget(combo, line, 1);
    editors_.push_back(combo);
    row->label = label;
    row->field = combo;
    rows_.push_back(row);
    return combo;
}

// Sends the value of a number box to every selected object once the user is done editing it.
void MultiSelectionGroup::connectSpin(QDoubleSpinBox* spin, SelectKind kind, void (*set)(PartChange&, double))
{
    connect(spin, &QDoubleSpinBox::editingFinished, this, [this, spin, kind, set]() {
        if (refreshing_)
            return;
        const double value = spin->value();
        if (value < realMinimum(spin) - 1e-9)
            return;
        if (spin->property("shown").isValid() && std::abs(spin->property("shown").toDouble() - value) < 1e-9)
            return;
        PartChange change;
        set(change, value);
        apply(kind, change);
    });
}

// Sends the pick of a drop-down to every selected object.
void MultiSelectionGroup::connectCombo(QComboBox* combo, SelectKind kind, void (*set)(PartChange&, const QString&))
{
    connect(combo, &QComboBox::activated, this, [this, combo, kind, set](int index) {
        if (refreshing_)
            return;
        const QString id = combo->itemData(index).toString();
        if (id == kMixedData)
            return;
        PartChange change;
        set(change, id);
        apply(kind, change);
    });
}

// Fills a material drop-down: no material, then every material of the library by name.
void MultiSelectionGroup::fillMaterials(QComboBox* combo)
{
    const QSignalBlocker blocker(combo);
    combo->clear();
    combo->addItem(tr("None"), QString());
    LibraryHost* library = controller_.library();
    if (library == nullptr)
        return;
    const BuildChoices choices = buildChoicesFrom(library->catalog(), library->materialCatalog());
    for (const MaterialChoice& material : choices.materials) {
        combo->addItem(fromCore(materialDisplayName(library->materialCatalog(), material.id)), fromCore(material.id));
        combo->setItemData(combo->count() - 1, fromCore(material.id), Qt::ToolTipRole);
    }
}

// Sends the value of a size box to every selected asset item once the user is done editing it.
void MultiSelectionGroup::connectItemSize(QDoubleSpinBox* spin, int axis)
{
    connect(spin, &QDoubleSpinBox::editingFinished, this, [this, spin, axis]() {
        if (refreshing_)
            return;
        const double value = spin->value();
        if (value < realMinimum(spin) - 1e-9)
            return;
        if (spin->property("shown").isValid() && std::abs(spin->property("shown").toDouble() - value) < 1e-9)
            return;
        applyItemSizes(axis, value, false);
    });
}

// Gives every selected asset item the value on one axis (0 length, 1 breadth, 2 height), or with the lock on scales each
// item by the same factor on all three, or puts every library size back. One undo step.
void MultiSelectionGroup::applyItemSizes(std::optional<int> axis, double value, bool reset)
{
    const Floor* floor = controller_.floor();
    if (floor == nullptr)
        return;
    auto group = std::make_unique<CommandGroup>(reset ? "Reset item sizes" : "Set item sizes");
    for (const SelectionEntry& entry : selection_.entries()) {
        const Item* item = findItem(*floor, entry.id.toStdString());
        if (item == nullptr || isGeneratorItem(*item))
            continue;
        if (reset) {
            if (item->assetSize)
                group->add(std::make_unique<SetItemSizeCommand>(item->id, std::nullopt));
            continue;
        }
        ItemSize size = item->size;
        double* sides[3] = {&size.width, &size.depth, &size.height};
        const double factor = *sides[*axis] > 0.0 ? value / *sides[*axis] : 1.0;
        if (itemLock_->isChecked()) {
            for (double* side : sides)
                *side = std::clamp(*side * factor, kItemSizeMin, kItemSizeMax);
        }
        *sides[*axis] = value;
        group->add(std::make_unique<SetItemSizeCommand>(item->id, size));
    }
    if (group->empty())
        return;
    if (!controller_.run(std::move(group)).ok())
        refresh();
}

// Shows the rows of one kind and hides the others.
void MultiSelectionGroup::showRows(std::optional<SelectKind> kind, bool items)
{
    shown_ = kind;
    for (Row* row : {&itemLength_, &itemBreadth_, &itemHeight_}) {
        row->label->setVisible(items);
        row->field->setVisible(items);
    }
    itemButtons_->setVisible(items);
    const auto show = [&](std::initializer_list<Row*> rows, SelectKind of) {
        for (Row* row : rows) {
            row->label->setVisible(kind && *kind == of);
            row->field->setVisible(kind && *kind == of);
        }
    };
    show({&wallThickness_, &wallHeight_, &wallInside_, &wallOutside_}, SelectKind::Wall);
    show({&openingType_, &openingWidth_, &openingHeight_, &openingSill_}, SelectKind::Opening);
    show({&roomType_, &roomFloor_, &roomWalls_, &roomCeiling_}, SelectKind::Room);
}

// Shows a value in a number box, or Mixed.
void MultiSelectionGroup::showMixed(QDoubleSpinBox* spin, std::optional<double> value)
{
    const QSignalBlocker blocker(spin);
    if (value) {
        spin->setValue(*value);
        spin->setProperty("shown", *value);
    } else {
        spin->setValue(spin->minimum());
        spin->setProperty("shown", spin->minimum());
    }
}

// Shows a value in a drop-down, or a Mixed entry at the top.
void MultiSelectionGroup::showMixed(QComboBox* combo, const std::optional<QString>& value)
{
    const QSignalBlocker blocker(combo);
    const int mixed = combo->findData(kMixedData);
    if (value) {
        if (mixed >= 0)
            combo->removeItem(mixed);
        const int index = combo->findData(*value);
        combo->setCurrentIndex(index);
        return;
    }
    if (mixed < 0)
        combo->insertItem(0, tr("Mixed"), kMixedData);
    combo->setCurrentIndex(0);
}

// The selected walls, openings, items or rooms as parts of the shown floor.
std::vector<PartRef> MultiSelectionGroup::parts() const
{
    std::vector<PartRef> result;
    const Floor* floor = controller_.floor();
    if (floor == nullptr)
        return result;
    for (const SelectionEntry& entry : selection_.entries())
        result.push_back(PartRef{entry.id.toStdString(), floor->id});
    return result;
}

// Runs one change on every selected object as one undo step. A refusal shows as a message and the fields come back.
void MultiSelectionGroup::apply(SelectKind kind, const PartChange& change)
{
    const Status status = controller_.run(std::make_unique<BulkChangeCommand>(kind, parts(), change));
    if (!status.ok())
        refresh();
}

// Counts the selection by kind, and fills the rows when all of it is walls, openings or rooms.
void MultiSelectionGroup::refresh()
{
    refreshing_ = true;
    const Floor* floor = controller_.floor();
    std::map<ObjectKind, int> counts;
    for (const SelectionEntry& entry : selection_.entries())
        if (const std::optional<ObjectKind> kind = objectKindOf(entry.kind))
            ++counts[*kind];
    QStringList words;
    for (const auto& [kind, count] : counts)
        words << QStringLiteral("%1 %2").arg(count).arg(kindWords(kind, count));
    count_->setText(tr("%1 selected: %2").arg(selection_.count()).arg(words.join(QStringLiteral(", "))));

    std::optional<SelectKind> only;
    if (counts.size() == 1 && floor != nullptr) {
        switch (counts.begin()->first) {
        case ObjectKind::Wall: only = SelectKind::Wall; break;
        case ObjectKind::Opening: only = SelectKind::Opening; break;
        case ObjectKind::Room: only = SelectKind::Room; break;
        default: break;
        }
    }
    std::vector<const Item*> assetItems;
    if (counts.size() == 1 && floor != nullptr && counts.begin()->first == ObjectKind::Item) {
        for (const SelectionEntry& entry : selection_.entries())
            if (const Item* item = findItem(*floor, entry.id.toStdString()); item != nullptr && !isGeneratorItem(*item))
                assetItems.push_back(item);
    }
    showRows(only, !assetItems.empty());
    if (!assetItems.empty()) {
        std::vector<double> length, breadth, height;
        bool anyResized = false;
        for (const Item* item : assetItems) {
            length.push_back(item->size.width);
            breadth.push_back(item->size.depth);
            height.push_back(item->size.height);
            anyResized = anyResized || item->assetSize.has_value();
        }
        showMixed(static_cast<QDoubleSpinBox*>(itemLength_.field), shared(length));
        showMixed(static_cast<QDoubleSpinBox*>(itemBreadth_.field), shared(breadth));
        showMixed(static_cast<QDoubleSpinBox*>(itemHeight_.field), shared(height));
        itemReset_->setEnabled(anyResized && !controller_.document().isReadOnly());
    }
    if (only && *only == SelectKind::Wall) {
        std::vector<double> thickness, height;
        std::vector<QString> inside, outside;
        for (const SelectionEntry& entry : selection_.entries()) {
            const std::string id = entry.id.toStdString();
            for (const Wall& wall : floor->walls) {
                if (wall.id != id)
                    continue;
                thickness.push_back(wall.thickness);
                height.push_back(wallHeight(*floor, wall));
                inside.push_back(fromCore(wall.materialInside.value_or(std::string())));
                outside.push_back(fromCore(wall.materialOutside.value_or(std::string())));
            }
        }
        showMixed(static_cast<QDoubleSpinBox*>(wallThickness_.field), shared(thickness));
        showMixed(static_cast<QDoubleSpinBox*>(wallHeight_.field), shared(height));
        fillMaterials(static_cast<QComboBox*>(wallInside_.field));
        fillMaterials(static_cast<QComboBox*>(wallOutside_.field));
        showMixed(static_cast<QComboBox*>(wallInside_.field), shared(inside));
        showMixed(static_cast<QComboBox*>(wallOutside_.field), shared(outside));
    } else if (only && *only == SelectKind::Opening) {
        std::vector<double> width, height, sill;
        std::vector<QString> type;
        for (const SelectionEntry& entry : selection_.entries()) {
            if (const Opening* opening = findOpening(*floor, entry.id.toStdString())) {
                width.push_back(opening->width);
                height.push_back(opening->height);
                sill.push_back(opening->sill);
                type.push_back(opening->type == OpeningType::Door     ? QStringLiteral("door")
                               : opening->type == OpeningType::Window ? QStringLiteral("window")
                                                                      : QStringLiteral("plain"));
            }
        }
        showMixed(static_cast<QDoubleSpinBox*>(openingWidth_.field), shared(width));
        showMixed(static_cast<QDoubleSpinBox*>(openingHeight_.field), shared(height));
        showMixed(static_cast<QDoubleSpinBox*>(openingSill_.field), shared(sill));
        showMixed(static_cast<QComboBox*>(openingType_.field), shared(type));
    } else if (only && *only == SelectKind::Room) {
        std::vector<QString> type, floorMaterial, wallMaterial, ceilingMaterial;
        for (const SelectionEntry& entry : selection_.entries()) {
            const std::string id = entry.id.toStdString();
            for (const Room& room : floor->rooms) {
                if (room.id != id)
                    continue;
                type.push_back(fromCore(room.type.value_or(std::string())));
                floorMaterial.push_back(fromCore(room.floorMaterial.value_or(std::string())));
                wallMaterial.push_back(fromCore(room.wallMaterial.value_or(std::string())));
                ceilingMaterial.push_back(fromCore(room.ceilingMaterial.value_or(std::string())));
            }
        }
        showMixed(static_cast<QComboBox*>(roomType_.field), shared(type));
        for (Row* row : {&roomFloor_, &roomWalls_, &roomCeiling_})
            fillMaterials(static_cast<QComboBox*>(row->field));
        showMixed(static_cast<QComboBox*>(roomFloor_.field), shared(floorMaterial));
        showMixed(static_cast<QComboBox*>(roomWalls_.field), shared(wallMaterial));
        showMixed(static_cast<QComboBox*>(roomCeiling_.field), shared(ceilingMaterial));
    }
    const bool readOnly = controller_.document().isReadOnly();
    for (QWidget* editor : editors_)
        editor->setEnabled(!readOnly);
    refreshing_ = false;
}

}
