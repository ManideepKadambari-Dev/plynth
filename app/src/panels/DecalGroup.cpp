#include "DecalGroup.h"

#include "document/Selection.h"
#include "inspector/Sections.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Decals.h>
#include <plynth/core/Document.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/commands/ShapeCommands.h>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>
#include <cmath>
#include <memory>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Adds a muted name in the left column of a new row and returns the row.
int addName(QGridLayout* grid, const QString& text, const QString& tip, std::vector<QWidget*>& rows)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(text, grid->parentWidget());
    t.setText(name, TextRole::Label);
    t.setRole(name, Role::Hint);
    name->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    rows.push_back(name);
    return row;
}

// Adds a row with a combo box.
QComboBox* addCombo(QGridLayout* grid, const QString& text, const QString& tip, std::vector<QWidget*>& rows)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip, rows);
    auto* combo = new QComboBox(grid->parentWidget());
    t.setText(combo, TextRole::Body);
    combo->setStyle(t.controlStyle());
    combo->setToolTip(tip);
    grid->addWidget(combo, row, 1);
    rows.push_back(combo);
    return combo;
}

// Adds a button in the right column.
QPushButton* addButton(QGridLayout* grid, const QString& text, const QString& tip, std::vector<QWidget*>& rows)
{
    const Theme& t = Theme::instance();
    auto* button = new QPushButton(text, grid->parentWidget());
    t.setText(button, TextRole::Body);
    button->setToolTip(tip);
    grid->addWidget(button, grid->rowCount(), 1);
    rows.push_back(button);
    return button;
}

// Adds a row with a spin box; the suffix is " m" or the one given.
QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& text, double min, double max, const QString& suffix,
                        const QString& tip, std::vector<QWidget*>& rows)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip, rows);
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setDecimals(2);
    spin->setRange(min, max);
    spin->setSingleStep(0.05);
    spin->setSuffix(suffix);
    t.setText(spin, TextRole::Mono);
    spin->setKeyboardTracking(false);
    spin->setStyle(t.controlStyle());
    spin->setToolTip(tip);
    grid->addWidget(spin, row, 1);
    rows.push_back(spin);
    return spin;
}

// Sets a spin box without sending its signals.
void setSpin(QDoubleSpinBox* spin, double value)
{
    if (std::abs(spin->value() - value) < 1e-9)
        return;
    const QSignalBlocker blocker(spin);
    spin->setValue(value);
}

}

// Adds the rows of the group.
DecalGroup::DecalGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                       Mode mode, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection), mode_(mode)
{
    InspectorSection* section = nullptr;
    grid = openSection(grid, tr("Decals"), false, &section);
    rows_.push_back(section);

    kind_ = addCombo(grid, tr("Decal"), tr("The stain, crack, leak or dirt to lay. Its picture must be in the library: add the "
                                          "sample items under Catalog to get them."), rows_);
    for (const plynth::DecalEntry* entry : plynth::allDecalEntries())
        kind_->addItem(tr("%1 (%2)").arg(fromCore(entry->name()), fromCore(entry->category())), fromCore(entry->id()));

    if (mode_ == Mode::Wall) {
        addRight_ = addButton(grid, tr("Add on the right face"), tr("Lays the decal on the right face of the wall, as seen on the plan from its first point to its second, at the middle of the wall."), rows_);
        addLeft_ = addButton(grid, tr("Add on the left face"), tr("Lays the decal on the left face of the wall, at the middle of the wall."), rows_);
        rule_ = addCombo(grid, tr("Rule"), tr("Lays decals on every wall of the floor by where they belong. The same plan gives the same result."), rows_);
        for (const plynth::DecalRule* rule : plynth::allDecalRules())
            rule_->addItem(fromCore(rule->name()), fromCore(rule->id()));
        place_ = addButton(grid, tr("Place by rule on this floor"), tr("Adds decals on the floor with the rule above, one undo step. Uses the decal chosen above."), rows_);
        editors_ = {kind_, addRight_, addLeft_, rule_, place_};
    } else {
        addFloor_ = addButton(grid, tr("Add to the floor"), tr("Lays the decal on the floor at the middle of the room."), rows_);
        addCeiling_ = addButton(grid, tr("Add to the ceiling"), tr("Lays the decal on the ceiling at the middle of the room."), rows_);
        editors_ = {kind_, addFloor_, addCeiling_};
    }

    decals_ = addCombo(grid, tr("Edit"), tr("The decals here. Choose one to move, size, turn or remove it."), rows_);
    if (mode_ == Mode::Wall)
        along_ = addSpin(grid, tr("Along"), 0.0, 1000.0, tr(" m"), tr("Where the decal is along the wall from its first point."), rows_);
    z_ = addSpin(grid, tr("Height"), 0.0, 100.0, tr(" m"), tr("Height of the middle of the decal above the floor."), rows_);
    width_ = addSpin(grid, tr("Width"), 0.01, 20.0, tr(" m"), tr("Width of the decal on its surface."), rows_);
    height_ = addSpin(grid, tr("Length"), 0.01, 20.0, tr(" m"), tr("Height of the decal on its surface."), rows_);
    rotation_ = addSpin(grid, tr("Turn"), 0.0, 359.99, tr(" deg"), tr("Turns the decal in its surface, anticlockwise seen from the front."), rows_);
    rotation_->setSingleStep(5.0);
    remove_ = addButton(grid, tr("Remove decal"), tr("Takes the chosen decal off."), rows_);
    editors_.insert(editors_.end(), {decals_, width_, height_, rotation_, remove_, z_});
    if (along_)
        editors_.push_back(along_);

    if (addRight_) {
        connect(addRight_, &QPushButton::clicked, this, [this]() { add(plynth::DecalSurface::Wall, plynth::WallSide::Right); });
        connect(addLeft_, &QPushButton::clicked, this, [this]() { add(plynth::DecalSurface::Wall, plynth::WallSide::Left); });
        connect(place_, &QPushButton::clicked, this, [this]() { placeByRule(); });
    } else {
        connect(addFloor_, &QPushButton::clicked, this, [this]() { add(plynth::DecalSurface::Floor, plynth::WallSide::Right); });
        connect(addCeiling_, &QPushButton::clicked, this, [this]() { add(plynth::DecalSurface::Ceiling, plynth::WallSide::Right); });
    }
    connect(decals_, &QComboBox::activated, this, [this]() { refresh(); });
    connect(remove_, &QPushButton::clicked, this, [this]() {
        if (const plynth::Decal* decal = current())
            controller_.run(std::make_unique<plynth::RemoveDecalCommand>(decal->id));
    });
    connect(width_, &QDoubleSpinBox::valueChanged, this, [this](double v) { change([v](plynth::Decal& d) { d.width = v; }); });
    connect(height_, &QDoubleSpinBox::valueChanged, this, [this](double v) { change([v](plynth::Decal& d) { d.height = v; }); });
    connect(rotation_, &QDoubleSpinBox::valueChanged, this, [this](double v) { change([v](plynth::Decal& d) { d.rotation = v; }); });
    connect(z_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        change([v](plynth::Decal& d) {
            if (d.surface == plynth::DecalSurface::Wall)
                d.z = v;
        });
    });
    if (along_) {
        connect(along_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
            const plynth::Floor* f = floor();
            const plynth::Wall* wall = f != nullptr ? plynth::findWall(*f, selectedPart()) : nullptr;
            if (wall == nullptr)
                return;
            const plynth::WallCurve curve = plynth::wallCurve(*f, *wall);
            const plynth::Vec2 at = plynth::pointAlong(curve, std::clamp(v, 0.0, curve.length));
            change([at](plynth::Decal& d) {
                d.x = at.x;
                d.y = at.y;
            });
        });
    }
}

// The floor of the selected wall or room, or null.
const plynth::Floor* DecalGroup::floor() const
{
    const SelectionKind wanted = mode_ == Mode::Wall ? SelectionKind::Wall : SelectionKind::Room;
    if (selection_.kind() != wanted)
        return nullptr;
    return plynth::findFloorContaining(document_.plan(), selection_.id().toStdString());
}

// The id of the selected wall or room.
const plynth::Id DecalGroup::selectedPart() const
{
    return selection_.id().toStdString();
}

// The decals the group lists: those on the selected wall, or the floor and ceiling decals of the room's floor.
std::vector<const plynth::Decal*> DecalGroup::listed(const plynth::Floor& floor) const
{
    std::vector<const plynth::Decal*> out;
    for (const plynth::Decal& decal : floor.decals) {
        const bool onWall = decal.surface == plynth::DecalSurface::Wall;
        if (mode_ == Mode::Wall ? (onWall && decal.wall == std::optional<plynth::Id>(selectedPart())) : !onWall)
            out.push_back(&decal);
    }
    return out;
}

// The decal chosen in the Edit box, or null.
const plynth::Decal* DecalGroup::current() const
{
    const plynth::Floor* f = floor();
    if (f == nullptr || decals_->currentIndex() < 0)
        return nullptr;
    return plynth::findDecal(*f, decals_->currentData().toString().toStdString());
}

// Adds the chosen library decal: on the selected wall's face at its middle, or on the room's floor or ceiling at its middle.
void DecalGroup::add(plynth::DecalSurface surface, plynth::WallSide side)
{
    const plynth::Floor* f = floor();
    if (f == nullptr || kind_->currentIndex() < 0)
        return;
    std::optional<plynth::Decal> decal = plynth::newDecalOf(kind_->currentData().toString().toStdString(), surface);
    if (!decal)
        return;
    if (mode_ == Mode::Wall) {
        const plynth::Wall* wall = plynth::findWall(*f, selectedPart());
        if (wall == nullptr)
            return;
        const plynth::WallCurve curve = plynth::wallCurve(*f, *wall);
        const plynth::Vec2 middle = plynth::pointAlong(curve, curve.length / 2.0);
        decal->x = middle.x;
        decal->y = middle.y;
        decal->wall = wall->id;
        decal->side = side;
    } else {
        const plynth::Room* room = plynth::findRoom(*f, selectedPart());
        plynth::Vec2 sum{0.0, 0.0};
        int count = 0;
        for (const plynth::Id& wallId : room != nullptr ? room->walls : std::vector<plynth::Id>{}) {
            if (const plynth::Wall* wall = plynth::findWall(*f, wallId)) {
                const plynth::WallCurve curve = plynth::wallCurve(*f, *wall);
                sum.x += curve.from.x;
                sum.y += curve.from.y;
                ++count;
            }
        }
        if (count == 0)
            return;
        decal->x = sum.x / count;
        decal->y = sum.y / count;
    }
    controller_.run(std::make_unique<plynth::AddDecalCommand>(f->id, *decal));
}

// Changes the chosen decal with one command. The rows go back to the real values on a refusal.
void DecalGroup::change(const std::function<void(plynth::Decal&)>& edit)
{
    if (refreshing_)
        return;
    const plynth::Decal* decal = current();
    if (decal == nullptr)
        return;
    plynth::Decal values = *decal;
    edit(values);
    if (values == *decal)
        return;
    if (!controller_.run(std::make_unique<plynth::SetDecalCommand>(decal->id, values)).ok())
        refresh();
}

// Lays decals on the whole floor with the chosen rule and decal, as one step.
void DecalGroup::placeByRule()
{
    const plynth::Floor* f = floor();
    if (f == nullptr || rule_->currentIndex() < 0 || kind_->currentIndex() < 0)
        return;
    controller_.run(std::make_unique<plynth::PlaceDecalsCommand>(
        f->id, rule_->currentData().toString().toStdString(), kind_->currentData().toString().toStdString(), 1u));
}

// Fills the rows from the selected wall or room.
void DecalGroup::refresh()
{
    const plynth::Floor* f = floor();
    for (QWidget* row : rows_)
        row->setVisible(f != nullptr);
    if (f == nullptr)
        return;
    refreshing_ = true;
    const QString keep = decals_->currentData().toString();
    {
        const QSignalBlocker blocker(decals_);
        decals_->clear();
        for (const plynth::Decal* decal : listed(*f)) {
            const plynth::DecalEntry* entry = plynth::findDecalEntry(decal->decal);
            decals_->addItem(QStringLiteral("%1  %2").arg(fromCore(decal->id), entry ? fromCore(entry->name()) : fromCore(decal->decal)),
                             fromCore(decal->id));
        }
        decals_->setCurrentIndex(std::max(0, decals_->findData(keep)));
    }
    const plynth::Decal* decal = current();
    const bool has = decal != nullptr;
    for (QWidget* w : {static_cast<QWidget*>(z_), static_cast<QWidget*>(width_), static_cast<QWidget*>(height_),
                       static_cast<QWidget*>(rotation_), static_cast<QWidget*>(remove_), static_cast<QWidget*>(along_)})
        if (w != nullptr)
            w->setEnabled(has);
    if (has) {
        setSpin(z_, decal->z);
        z_->setEnabled(decal->surface == plynth::DecalSurface::Wall);
        setSpin(width_, decal->width);
        setSpin(height_, decal->height);
        setSpin(rotation_, decal->rotation);
        if (along_ != nullptr) {
            const plynth::Wall* wall = plynth::findWall(*f, selectedPart());
            if (wall != nullptr)
                setSpin(along_, plynth::projectOntoCurve({decal->x, decal->y}, plynth::wallCurve(*f, *wall)).offset);
        }
    }
    refreshing_ = false;
}

}
