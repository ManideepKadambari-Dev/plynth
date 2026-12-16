#include "InteriorGroup.h"

#include "document/Selection.h"
#include "inspector/Sections.h"
#include "materials/MaterialRow.h"
#include "panels/HideRow.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/CeilingFixtures.h>
#include <plynth/core/Document.h>
#include <plynth/core/DisplayNames.h>
#include <plynth/core/FalseCeilings.h>
#include <plynth/core/Items.h>
#include <plynth/core/LightOutput.h>
#include <plynth/core/Rooms.h>
#include <plynth/core/commands/CeilingFixtureCommands.h>
#include <plynth/core/commands/FalseCeilingCommands.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QLayoutItem>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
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

// Adds a row with a text value.
QLabel* addValue(QGridLayout* grid, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip);
    auto* value = new QLabel(grid->parentWidget());
    value->setTextFormat(Qt::PlainText);
    t.setText(value, TextRole::Mono);
    value->setWordWrap(true);
    value->setToolTip(tip);
    grid->addWidget(value, row, 1, Qt::AlignTop);
    return value;
}

// Adds a row with a material that opens the material picker when clicked.
MaterialRow* addMaterial(QGridLayout* grid, const QString& text, const QString& tip)
{
    const int row = addName(grid, text, tip);
    auto* material = new MaterialRow(grid->parentWidget());
    material->setToolTip(tip);
    grid->addWidget(material, row, 1);
    return material;
}

// Adds a row with a spin box that sends its value only when an edit is finished.
QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& text, double min, double max, const QString& tip,
                        const QString& suffix = QObject::tr(" m"))
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip);
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setDecimals(suffix == QObject::tr(" m") ? 3 : 1);
    spin->setRange(min, max);
    spin->setSingleStep(suffix == QObject::tr(" m") ? 0.01 : 1.0);
    spin->setSuffix(suffix);
    t.setText(spin, TextRole::Mono);
    spin->setKeyboardTracking(false);
    spin->setStyle(t.controlStyle());
    spin->setToolTip(tip);
    grid->addWidget(spin, row, 1);
    return spin;
}

// Adds a row with a drop down list.
QComboBox* addCombo(QGridLayout* grid, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip);
    auto* combo = new QComboBox(grid->parentWidget());
    t.setText(combo, TextRole::Body);
    combo->setStyle(t.controlStyle());
    combo->setToolTip(tip);
    grid->addWidget(combo, row, 1);
    return combo;
}

// Adds a check box in the right column of a new row.
QCheckBox* addCheck(QGridLayout* grid, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* box = new QCheckBox(text, grid->parentWidget());
    t.setText(box, TextRole::Body);
    box->setToolTip(tip);
    grid->addWidget(box, grid->rowCount(), 1);
    return box;
}

// Sets a spin box without sending its signals.
void setSpin(QDoubleSpinBox* spin, double value)
{
    if (std::abs(spin->value() - value) < 1e-9)
        return;
    const QSignalBlocker blocker(spin);
    spin->setValue(value);
}

// Shows or hides a row: the widget and the name beside it.
void showRow(QWidget* widget, bool shown)
{
    widget->setVisible(shown);
    if (auto* grid = qobject_cast<QGridLayout*>(widget->parentWidget()->layout())) {
        const int index = grid->indexOf(widget);
        if (index < 0)
            return;
        int row = 0, column = 0, rows = 0, columns = 0;
        grid->getItemPosition(index, &row, &column, &rows, &columns);
        if (QLayoutItem* name = grid->itemAtPosition(row, 0); name && name->widget() && name->widget() != widget)
            name->widget()->setVisible(shown);
    }
}

}

// Adds the rows of the room or fixture set part and connects each one to its command.
InteriorGroup::InteriorGroup(plynth::Document& document, ToolController& controller, Selection& selection,
                             QGridLayout* grid, Part part, MaterialHooks materials, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection), part_(part),
      materials_(std::move(materials))
{
    if (part_ == Part::Room)
        buildRoomRows(grid);
    else
        buildFixtureRows(grid);
}

// The false ceiling rows and the fixture set list of the room page.
void InteriorGroup::buildRoomRows(QGridLayout* grid)
{
    grid = openSection(grid, tr("False ceiling"), true);
    ceilingOn_ = addCheck(grid, tr("False ceiling"), tr("Hang a false ceiling below this room's ceiling"));
    style_ = addCombo(grid, tr("Style"), tr("Flat drop, a stepped edge, a cove with a hidden light, or coffers"));
    for (const plynth::FalseCeilingStyle* style : plynth::allFalseCeilingStyles())
        style_->addItem(fromCore(std::string(style->name())), fromCore(std::string(style->id())));
    drop_ = addSpin(grid, tr("Drop"), 0.01, 2.0, tr("How far the false ceiling hangs below the ceiling"));
    border_ = addSpin(grid, tr("Border"), 0.0, 10.0, tr("Width of the lower band along the walls"));
    step_ = addSpin(grid, tr("Step"), 0.0, 1.0, tr("How much higher the middle is than the band"));
    coveLight_ = addCheck(grid, tr("Cove light"), tr("A hidden light strip in the cove that lights the raised middle"));
    cofferSize_ = addSpin(grid, tr("Coffer size"), 0.3, 10.0, tr("The size of each square recess"));
    underside_ = addValue(grid, tr("Underside"), tr("The height of the false ceiling's underside above the floor"));
    ceilingMaterial_ = addMaterial(grid, tr("Material"),
                                   tr("The material of the false ceiling. Click to choose one from the library. Without "
                                      "one, the room's ceiling material shows"));

    grid = openSection(grid, tr("Ceiling fixtures"), true);
    sets_ = addCombo(grid, tr("Sets"), tr("The fixture sets on this room's ceiling"));
    openSet_ = new QPushButton(tr("Open set"), grid->parentWidget());
    openSet_->setToolTip(tr("Show the chosen fixture set to change it"));
    grid->addWidget(openSet_, grid->rowCount(), 1);
    newKind_ = addCombo(grid, tr("New set"), tr("The kind of fixture the new set holds"));
    for (const plynth::FixtureKind* kind : plynth::allFixtureKinds())
        newKind_->addItem(fromCore(std::string(kind->name())), fromCore(std::string(kind->id())));
    addSet_ = new QPushButton(tr("Add fixtures"), grid->parentWidget());
    addSet_->setToolTip(tr("Add a grid of fixtures of this kind to the room's ceiling"));
    grid->addWidget(addSet_, grid->rowCount(), 1);

    editors_ = {ceilingOn_, style_, drop_, border_, step_, coveLight_, cofferSize_, ceilingMaterial_, newKind_, addSet_};
    connect(ceilingMaterial_, &QAbstractButton::clicked, this, &InteriorGroup::pickCeilingMaterial);
    for (QDoubleSpinBox* spin : {drop_, border_, step_, cofferSize_})
        watch(spin);

    connect(ceilingOn_, &QCheckBox::clicked, this, [this](bool on) {
        const plynth::Room* room = selectedRoom();
        if (refreshing_ || room == nullptr)
            return;
        std::optional<plynth::FalseCeiling> values;
        if (on)
            values = plynth::FalseCeiling{};
        if (!controller_.run(std::make_unique<plynth::SetFalseCeilingCommand>(room->id, values)).ok())
            refresh();
    });
    connect(style_, &QComboBox::activated, this, [this](int index) {
        const std::string value = style_->itemData(index).toString().toStdString();
        editCeiling([value](plynth::FalseCeiling& c) { c.style = value; }, false);
    });
    connect(drop_, &QDoubleSpinBox::valueChanged, this, [this](double v) { editCeiling([v](plynth::FalseCeiling& c) { c.drop = v; }, true); });
    connect(border_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editCeiling([v](plynth::FalseCeiling& c) { c.border = v; }, true); });
    connect(step_, &QDoubleSpinBox::valueChanged, this, [this](double v) { editCeiling([v](plynth::FalseCeiling& c) { c.step = v; }, true); });
    connect(coveLight_, &QCheckBox::clicked, this, [this](bool on) { editCeiling([on](plynth::FalseCeiling& c) { c.coveLight = on; }, false); });
    connect(cofferSize_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editCeiling([v](plynth::FalseCeiling& c) { c.cofferSize = v; }, true); });
    connect(openSet_, &QPushButton::clicked, this, [this]() {
        const QString id = sets_->currentData().toString();
        if (!id.isEmpty())
            selection_.set(SelectionKind::FixtureSet, id);
    });
    connect(addSet_, &QPushButton::clicked, this, [this]() {
        const plynth::Room* room = selectedRoom();
        const plynth::Floor* floor = controller_.floor();
        if (refreshing_ || room == nullptr || floor == nullptr)
            return;
        plynth::FixtureSet set;
        set.room = room->id;
        set.kind = newKind_->currentData().toString().toStdString();
        const plynth::Id floorId = floor->id;
        if (!controller_.run(std::make_unique<plynth::AddFixtureSetCommand>(floorId, set)).ok())
            return;
        if (const plynth::Floor* changed = plynth::findFloor(document_.plan(), floorId); changed && !changed->fixtures.empty())
            selection_.set(SelectionKind::FixtureSet, fromCore(changed->fixtures.back().id));
    });
}

// The rows of the fixture set page.
void InteriorGroup::buildFixtureRows(QGridLayout* grid)
{
    const Theme& t = Theme::instance();
    grid = openSection(grid, tr("Ceiling fixtures"));
    setId_ = addValue(grid, tr("Id"), tr("The id of this fixture set. The build names its part after it."));
    hideValueRow(grid, setId_);
    setRoom_ = addValue(grid, tr("Room"), tr("The room whose ceiling holds the fixtures"));
    kind_ = addCombo(grid, tr("Kind"), tr("What each fixture is"));
    for (const plynth::FixtureKind* kind : plynth::allFixtureKinds())
        kind_->addItem(fromCore(std::string(kind->name())), fromCore(std::string(kind->id())));
    layout_ = addCombo(grid, tr("Layout"), tr("How the fixtures are spread over the ceiling"));
    layout_->addItem(tr("Grid"), QStringLiteral("grid"));
    layout_->addItem(tr("Along the walls"), QStringLiteral("edge"));
    layout_->addItem(tr("By count"), QStringLiteral("count"));
    layout_->addItem(tr("One in the middle"), QStringLiteral("point"));
    spacing_ = addSpin(grid, tr("Spacing"), 0.1, 20.0, tr("The distance between fixtures"));
    const int countRow = addName(grid, tr("Count"), tr("How many fixtures the count layout spreads"));
    count_ = new QSpinBox(grid->parentWidget());
    count_->setRange(0, 500);
    t.setText(count_, TextRole::Mono);
    count_->setKeyboardTracking(false);
    count_->setStyle(t.controlStyle());
    grid->addWidget(count_, countRow, 1);
    edgeOffset_ = addSpin(grid, tr("Edge offset"), 0.0, 10.0, tr("How far in from the walls the fixtures keep"));
    rotation_ = addSpin(grid, tr("Rotation"), -360.0, 360.0, tr("The turn of each fixture, clockwise on the plan"), QObject::tr(" deg"));
    ownPower_ = addCheck(grid, tr("Own power"), tr("Give each downlight its own power instead of the kind's"));
    power_ = addSpin(grid, tr("Power"), 0.0, plynth::kMaxFixtureWatts,
                     tr("The watts of each downlight. A fixture gives light for up to %1 W, and less when the room's share "
                        "of light is smaller. The Fixtures row says how much light each one gives")
                         .arg(plynth::kMaxFixtureWatts, 0, 'f', 0),
                     QObject::tr(" W"));
    setMaterial_ = addMaterial(grid, tr("Material"),
                               tr("The material of the fixtures. Click to choose one from the library. Without one, a "
                                  "neutral look shows"));
    placed_ = addValue(grid, tr("Fixtures"), tr("How many fixtures the layout places in the room"));
    problems_ = new QLabel(grid->parentWidget());
    problems_->setTextFormat(Qt::PlainText);
    t.setText(problems_, TextRole::Small);
    problems_->setWordWrap(true);
    t.setTone(problems_, Tone::Warning);
    grid->addWidget(problems_, grid->rowCount(), 0, 1, 2);

    // power_ is left out: refreshSet turns it on only for a set with its own power.
    editors_ = {kind_, layout_, spacing_, count_, edgeOffset_, rotation_, ownPower_, setMaterial_};
    connect(setMaterial_, &QAbstractButton::clicked, this, &InteriorGroup::pickSetMaterial);
    for (QDoubleSpinBox* spin : {spacing_, edgeOffset_, rotation_, power_})
        watch(spin);
    count_->installEventFilter(this);

    connect(kind_, &QComboBox::activated, this, [this](int index) {
        const std::string value = kind_->itemData(index).toString().toStdString();
        editSet([value](plynth::FixtureSet& s) { s.kind = value; }, false);
    });
    connect(layout_, &QComboBox::activated, this, [this](int index) {
        const std::string value = layout_->itemData(index).toString().toStdString();
        editSet([value](plynth::FixtureSet& s) { s.layout = value; }, false);
    });
    connect(spacing_, &QDoubleSpinBox::valueChanged, this, [this](double v) { editSet([v](plynth::FixtureSet& s) { s.spacing = v; }, true); });
    connect(count_, &QSpinBox::valueChanged, this, [this](int v) { editSet([v](plynth::FixtureSet& s) { s.count = v; }, true); });
    connect(edgeOffset_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editSet([v](plynth::FixtureSet& s) { s.edgeOffset = v; }, true); });
    connect(rotation_, &QDoubleSpinBox::valueChanged, this, [this](double v) { editSet([v](plynth::FixtureSet& s) { s.rotation = v; }, true); });
    connect(ownPower_, &QCheckBox::clicked, this, [this](bool on) {
        const double watts = power_->value();
        editSet(
            [on, watts](plynth::FixtureSet& s) {
                if (on)
                    s.power = watts;
                else
                    s.power.reset();
            },
            false);
    });
    connect(power_, &QDoubleSpinBox::valueChanged, this, [this](double v) { editSet([v](plynth::FixtureSet& s) { s.power = v; }, true); });
}

// Lets a spin box start a new undo step each time it gets focus.
void InteriorGroup::watch(QDoubleSpinBox* spin)
{
    spin->installEventFilter(this);
    if (auto* text = spin->findChild<QLineEdit*>())
        text->installEventFilter(this);
}

// A new visit to a box starts a new undo step.
bool InteriorGroup::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::FocusIn)
        key_ = controller_.nextMergeKey();
    return QObject::eventFilter(watched, event);
}

// The room the selection names on the shown floor, or null.
const plynth::Room* InteriorGroup::selectedRoom() const
{
    if (selection_.kind() != SelectionKind::Room)
        return nullptr;
    const plynth::Floor* floor = controller_.floor();
    return floor ? plynth::findRoom(*floor, selection_.id().toStdString()) : nullptr;
}

// The fixture set the selection names on the shown floor, or null.
const plynth::FixtureSet* InteriorGroup::selectedSet() const
{
    if (selection_.kind() != SelectionKind::FixtureSet)
        return nullptr;
    const plynth::Floor* floor = controller_.floor();
    return floor ? plynth::findFixtureSet(*floor, selection_.id().toStdString()) : nullptr;
}

// Runs SetFalseCeilingCommand with the selected room's false ceiling after a change. Edits from one visit to a box
// merge into one undo step. The rows go back to the real values on a refusal.
void InteriorGroup::editCeiling(const std::function<void(plynth::FalseCeiling&)>& change, bool merge)
{
    if (refreshing_)
        return;
    const plynth::Room* room = selectedRoom();
    if (room == nullptr || !room->falseCeiling)
        return;
    plynth::FalseCeiling values = *room->falseCeiling;
    change(values);
    if (values == *room->falseCeiling)
        return;
    if (merge && key_ == 0)
        key_ = controller_.nextMergeKey();
    const plynth::Id id = room->id;
    if (!controller_.run(std::make_unique<plynth::SetFalseCeilingCommand>(id, values, merge ? key_ : 0)).ok())
        refresh();
}

// Runs SetFixtureSetCommand with the selected set after a change, as editCeiling does.
void InteriorGroup::editSet(const std::function<void(plynth::FixtureSet&)>& change, bool merge)
{
    if (refreshing_)
        return;
    const plynth::FixtureSet* set = selectedSet();
    if (set == nullptr)
        return;
    plynth::FixtureSet values = *set;
    change(values);
    if (values == *set)
        return;
    if (merge && key_ == 0)
        key_ = controller_.nextMergeKey();
    const plynth::Id id = set->id;
    if (!controller_.run(std::make_unique<plynth::SetFixtureSetCommand>(id, values, merge ? key_ : 0)).ok())
        refresh();
}

// Opens the material picker for the false ceiling and sets the chosen material, or none, with SetFalseCeilingCommand.
void InteriorGroup::pickCeilingMaterial()
{
    const plynth::Room* room = selectedRoom();
    if (refreshing_ || !materials_.pick || room == nullptr || !room->falseCeiling)
        return;
    const plynth::Id id = room->id;
    materials_.pick(ceilingMaterial_, room->falseCeiling->material, [this, id](const std::optional<std::string>& chosen) {
        const plynth::Room* now = selectedRoom();
        if (now == nullptr || now->id != id)
            return;
        editCeiling([chosen](plynth::FalseCeiling& c) { c.material = chosen; }, false);
    });
}

// Opens the material picker for the fixture set and sets the chosen material, or none, with SetFixtureSetCommand.
void InteriorGroup::pickSetMaterial()
{
    const plynth::FixtureSet* set = selectedSet();
    if (refreshing_ || !materials_.pick || set == nullptr)
        return;
    const plynth::Id id = set->id;
    materials_.pick(setMaterial_, set->material, [this, id](const std::optional<std::string>& chosen) {
        const plynth::FixtureSet* now = selectedSet();
        if (now == nullptr || now->id != id)
            return;
        editSet([chosen](plynth::FixtureSet& s) { s.material = chosen; }, false);
    });
}

// Fills the rows from the selection.
void InteriorGroup::refresh()
{
    refreshing_ = true;
    if (part_ == Part::Room)
        refreshRoom();
    else
        refreshSet();
    refreshing_ = false;
}

// Shows the selected room's false ceiling and lists its fixture sets.
void InteriorGroup::refreshRoom()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Room* room = selectedRoom();
    if (floor == nullptr || room == nullptr)
        return;
    const bool on = room->falseCeiling.has_value();
    const plynth::FalseCeiling values = room->falseCeiling.value_or(plynth::FalseCeiling{});
    const plynth::FalseCeilingStyle* style = plynth::findFalseCeilingStyle(values.style);
    {
        const QSignalBlocker blocker(ceilingOn_);
        ceilingOn_->setChecked(on);
    }
    {
        const QSignalBlocker blocker(style_);
        style_->setCurrentIndex(std::max(0, style_->findData(fromCore(values.style))));
    }
    setSpin(drop_, values.drop);
    setSpin(border_, values.border);
    setSpin(step_, values.step);
    {
        const QSignalBlocker blocker(coveLight_);
        coveLight_->setChecked(values.coveLight);
    }
    setSpin(cofferSize_, values.cofferSize);
    showRow(style_, on);
    showRow(drop_, on);
    showRow(border_, on && style && style->usesBorder());
    showRow(step_, on && style && style->usesStep());
    coveLight_->setVisible(on && style && style->usesCoveLight());
    showRow(cofferSize_, on && style && style->usesCofferSize());
    if (values.material && materials_.show)
        materials_.show(ceilingMaterial_, values.material, plynth::Surface::Ceiling);
    else
        ceilingMaterial_->setContent(QPixmap(), tr("Room ceiling"), tr("follows the room"), QString());
    showRow(ceilingMaterial_, on);
    underside_->setText(tr("%1 m").arg(plynth::roomCeilingUnderside(*floor, *room), 0, 'f', 3));

    const QSignalBlocker blocker(sets_);
    const QString chosen = sets_->currentData().toString();
    sets_->clear();
    for (const plynth::FixtureSet& set : floor->fixtures) {
        if (set.room != room->id)
            continue;
        const plynth::FixtureKind* kind = plynth::findFixtureKind(set.kind);
        const QString name = kind ? fromCore(std::string(kind->name())) : fromCore(set.kind);
        const int count = static_cast<int>(plynth::fixturePositions(*floor, set).size());
        sets_->addItem(tr("%1 %2 (%3)").arg(name, fromCore(set.id)).arg(count), fromCore(set.id));
    }
    if (sets_->count() == 0)
        sets_->addItem(tr("None yet"), QString());
    sets_->setCurrentIndex(std::max(0, sets_->findData(chosen)));
    openSet_->setEnabled(!sets_->currentData().toString().isEmpty());
}

// Shows the selected fixture set.
void InteriorGroup::refreshSet()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::FixtureSet* set = selectedSet();
    if (floor == nullptr || set == nullptr)
        return;
    setId_->setText(fromCore(set->id));
    QString roomName = tr("A room");
    for (const plynth::Room& room : floor->rooms)
        if (room.id == set->room) {
            roomName = fromCore(plynth::roomDisplayName(*floor, room));
            setRoom_->setToolTip(tr("The room whose ceiling holds the fixtures. Its id is %1.").arg(fromCore(room.id)));
        }
    setRoom_->setText(roomName);
    {
        const QSignalBlocker blocker(kind_);
        int index = kind_->findData(fromCore(set->kind));
        if (index < 0) {
            kind_->addItem(tr("%1 (unknown)").arg(fromCore(set->kind)), fromCore(set->kind));
            index = kind_->count() - 1;
        }
        kind_->setCurrentIndex(index);
    }
    {
        const QSignalBlocker blocker(layout_);
        layout_->setCurrentIndex(std::max(0, layout_->findData(fromCore(set->layout))));
    }
    setSpin(spacing_, set->spacing);
    {
        const QSignalBlocker blocker(count_);
        count_->setValue(set->count);
    }
    setSpin(edgeOffset_, set->edgeOffset);
    setSpin(rotation_, set->rotation);
    const plynth::FixtureKind* kind = plynth::findFixtureKind(set->kind);
    const bool lights = kind != nullptr && kind->lights();
    {
        const QSignalBlocker blocker(ownPower_);
        ownPower_->setChecked(set->power.has_value());
    }
    {
        // A power above the most a fixture gives light for is shown as it is, but a new value cannot go above it.
        const double shown = set->power.value_or(kind ? kind->defaultPower() : 0.0);
        const QSignalBlocker blocker(power_);
        power_->setMaximum(std::max(plynth::kMaxFixtureWatts, shown));
    }
    setSpin(power_, set->power.value_or(kind ? kind->defaultPower() : 0.0));
    showRow(spacing_, set->layout == "grid" || set->layout == "edge");
    showRow(count_, set->layout == "count");
    showRow(edgeOffset_, set->layout != "point");
    ownPower_->setVisible(lights);
    showRow(power_, lights);
    power_->setEnabled(set->power.has_value() && !document_.isReadOnly());
    if (set->material && materials_.show)
        materials_.show(setMaterial_, set->material, plynth::Surface::Ceiling);
    else
        setMaterial_->setContent(QPixmap(), tr("Neutral"), tr("built in"), QString());

    const int count = static_cast<int>(plynth::fixturePositions(*floor, *set).size());
    QString placedText = QString::number(count);
    if (lights && count > 0)
        if (const plynth::Room* room = plynth::findRoom(*floor, set->room)) {
            // Each fixture gives its watts as light, within its share of the room, as the build lights it.
            const double each = plynth::fixtureLumens(set->power.value_or(kind->defaultPower()),
                                                      plynth::roomShape(*floor, *room).area, static_cast<std::size_t>(count));
            placedText = tr("%1, %2 lm each").arg(count).arg(each, 0, 'f', 0);
        }
    placed_->setText(placedText);
    QString problem;
    if (plynth::findRoom(*floor, set->room) == nullptr)
        problem = tr("The room %1 is not on this floor, so no fixtures are built.").arg(fromCore(set->room));
    else if (kind == nullptr)
        problem = tr("Plynth does not know the kind %1, so no fixtures are built.").arg(fromCore(set->kind));
    else if (count == 0)
        problem = tr("The layout places no fixtures in the room.");
    else if (plynth::fixturePositionsCapped(*floor, *set))
        problem = tr("The layout gives more than %1 places, so only the first %1 are built. Use a wider spacing.")
                      .arg(plynth::kMaxFixturePlaces);
    problems_->setText(problem);
    problems_->setVisible(!problem.isEmpty());
}

}
