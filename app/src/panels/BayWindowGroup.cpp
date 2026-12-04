#include "BayWindowGroup.h"

#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/BayWindows.h>
#include <plynth/core/Document.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/commands/BayWindowCommands.h>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QLayoutItem>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>

namespace plynth::app {

namespace {

// The steepest roof pitch a bay window accepts, in degrees.
constexpr double kMaxBayRoofPitch = 75.0;

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Adds a muted title that spans the page, above a group of rows.
void addTitle(QGridLayout* grid, const QString& title)
{
    const Theme& t = Theme::instance();
    auto* label = new QLabel(title, grid->parentWidget());
    label->setFont(t.uiFont(t.sizeSmall(), QFont::DemiBold));
    label->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    const int row = grid->rowCount();
    grid->addWidget(label, row, 0, 1, 2, Qt::AlignBottom);
    grid->setRowMinimumHeight(row, t.unit() * 6);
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

// Adds a row with a text value.
QLabel* addValue(QGridLayout* grid, const QString& text, const QString& tip, bool mono = true)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip);
    auto* value = new QLabel(grid->parentWidget());
    value->setTextFormat(Qt::PlainText);
    value->setFont(mono ? t.monoFont(t.sizeNormal()) : t.uiFont(t.sizeNormal()));
    value->setWordWrap(true);
    value->setToolTip(tip);
    grid->addWidget(value, row, 1, Qt::AlignTop);
    return value;
}

// Adds a row with a spin box that sends its value only when an edit is finished.
QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& text, double min, double max, const QString& tip,
                        const QString& suffix = QObject::tr(" m"))
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip);
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setDecimals(3);
    spin->setRange(min, max);
    spin->setSingleStep(suffix == QObject::tr(" m") ? 0.01 : 1.0);
    spin->setSuffix(suffix);
    spin->setFont(t.monoFont(t.sizeNormal()));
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
    combo->setFont(t.uiFont(t.sizeNormal()));
    combo->setStyle(t.controlStyle());
    combo->setToolTip(tip);
    grid->addWidget(combo, row, 1);
    return combo;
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

// Adds the rows of the group and connects each one to an edit of the selected bay window.
BayWindowGroup::BayWindowGroup(plynth::Document& document, ToolController& controller, Selection& selection,
                               QGridLayout* grid, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection)
{
    const Theme& t = Theme::instance();
    addTitle(grid, tr("Bay window"));
    id_ = addValue(grid, tr("Id"), tr("The id of this bay window. The build names its part after it."));
    wall_ = addValue(grid, tr("Wall"), tr("The wall the bay window stands out from."));
    side_ = addCombo(grid, tr("Side"),
                     tr("The face of the wall the bay stands on, seen from the wall's first point toward its second. "
                        "Auto picks the face that looks into no room."));
    side_->addItem(tr("Auto"), QString());
    side_->addItem(tr("Left"), QStringLiteral("left"));
    side_->addItem(tr("Right"), QStringLiteral("right"));
    offset_ = addSpin(grid, tr("Offset"), 0.0, 1000.0, tr("Where the middle of the bay is along the wall, from the wall's first point."));

    addTitle(grid, tr("Shape"));
    shape_ = addCombo(grid, tr("Shape"), tr("The outline of the bay seen from above."));
    for (const plynth::BayShape* shape : plynth::allBayShapes())
        shape_->addItem(fromCore(std::string(shape->name())), fromCore(std::string(shape->id())));
    const int angleRow = grid->rowCount();
    angle_ = addSpin(grid, tr("Angle"), plynth::kMinBayAngle, plynth::kMaxBayAngle,
                     tr("How far the side panes turn away from the wall."), QObject::tr(" deg"));
    angleName_ = qobject_cast<QLabel*>(grid->itemAtPosition(angleRow, 0)->widget());
    width_ = addSpin(grid, tr("Width"), plynth::kMinBayWidth, plynth::kMaxBayWidth, tr("The width of the bay along the wall."));
    projection_ = addSpin(grid, tr("Projection"), plynth::kMinBayProjection, plynth::kMaxBayProjection,
                          tr("How far the bay stands out from the wall."));

    addTitle(grid, tr("Height"));
    base_ = addSpin(grid, tr("Base"), 0.0, plynth::kMaxBayBase,
                    tr("Where the bottom of the bay is above the floor. Above zero makes an oriel that hangs from the wall."));
    sill_ = addSpin(grid, tr("Sill"), 0.0, plynth::kMaxBaySill, tr("Where the glass starts, above the bottom of the bay."));
    height_ = addSpin(grid, tr("Glass height"), plynth::kMinBayHeight, plynth::kMaxBayHeight,
                      tr("The height of the glass on each floor."));
    toFloor_ = addCombo(grid, tr("To floor"), tr("The highest floor the bay runs through."));

    addTitle(grid, tr("Roof"));
    roofType_ = addCombo(grid, tr("Roof type"), tr("The kind of roof over the bay. Flat gives a sill top."));
    for (const plynth::RoofType* type : plynth::allRoofTypes())
        roofType_->addItem(fromCore(std::string(type->name())), fromCore(std::string(type->id())));
    roofPitch_ = addSpin(grid, tr("Roof pitch"), 0.0, kMaxBayRoofPitch, tr("How steeply the roof rises."), QObject::tr(" deg"));

    addTitle(grid, tr("Materials"));
    material_ = addValue(grid, tr("Walls"), tr("The material of the low walls and the floor edge. Without one, the project's wall material shows."), false);
    roofMaterial_ = addValue(grid, tr("Roof"), tr("The material of the roof covering. Without one, the project's roof material shows."), false);
    frameMaterial_ = addValue(grid, tr("Frame"), tr("The material of the frames and mullions. Without one, the project's frame default shows."), false);

    problems_ = new QLabel(grid->parentWidget());
    problems_->setTextFormat(Qt::PlainText);
    problems_->setFont(t.uiFont(t.sizeSmall()));
    problems_->setWordWrap(true);
    problems_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    grid->addWidget(problems_, grid->rowCount(), 0, 1, 2);

    editors_ = {shape_, angle_, width_, projection_, offset_, side_, base_, sill_, height_, toFloor_, roofType_, roofPitch_};
    for (QDoubleSpinBox* spin : {angle_, width_, projection_, offset_, base_, sill_, height_, roofPitch_}) {
        spin->installEventFilter(this);
        if (auto* text = spin->findChild<QLineEdit*>())
            text->installEventFilter(this);
    }

    connect(shape_, &QComboBox::activated, this, [this](int index) {
        const std::string value = shape_->itemData(index).toString().toStdString();
        edit([value](plynth::BayWindow& b) { b.shape = value; }, false);
    });
    connect(side_, &QComboBox::activated, this, [this](int index) {
        const std::optional<plynth::WallSide> side = plynth::wallSideFromName(side_->itemData(index).toString().toStdString());
        edit([side](plynth::BayWindow& b) { b.side = side; }, false);
    });
    connect(toFloor_, &QComboBox::activated, this, [this](int index) {
        const std::string value = toFloor_->itemData(index).toString().toStdString();
        edit(
            [value](plynth::BayWindow& b) {
                if (value.empty())
                    b.toFloor.reset();
                else
                    b.toFloor = value;
            },
            false);
    });
    connect(roofType_, &QComboBox::activated, this, [this](int index) {
        const std::string value = roofType_->itemData(index).toString().toStdString();
        edit([value](plynth::BayWindow& b) { b.roofType = value; }, false);
    });
    connect(angle_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::BayWindow& b) { b.angle = v; }, true); });
    connect(width_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::BayWindow& b) { b.width = v; }, true); });
    connect(projection_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { edit([v](plynth::BayWindow& b) { b.projection = v; }, true); });
    connect(offset_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::BayWindow& b) { b.offset = v; }, true); });
    connect(base_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::BayWindow& b) { b.base = v; }, true); });
    connect(sill_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::BayWindow& b) { b.sill = v; }, true); });
    connect(height_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::BayWindow& b) { b.height = v; }, true); });
    connect(roofPitch_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { edit([v](plynth::BayWindow& b) { b.roofPitch = v; }, true); });
}

// A new visit to a box starts a new undo step.
bool BayWindowGroup::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::FocusIn)
        key_ = controller_.nextMergeKey();
    return QObject::eventFilter(watched, event);
}

// The bay window the selection names on the shown floor, or null.
const plynth::BayWindow* BayWindowGroup::selected() const
{
    if (selection_.kind() != SelectionKind::BayWindow)
        return nullptr;
    const plynth::Floor* floor = controller_.floor();
    return floor ? plynth::findBayWindow(*floor, selection_.id().toStdString()) : nullptr;
}

// Runs SetBayWindowCommand with the selected bay window after a change. Edits from one visit to a box merge into one
// undo step. The rows go back to the real values on a refusal.
void BayWindowGroup::edit(const std::function<void(plynth::BayWindow&)>& change, bool merge)
{
    if (refreshing_)
        return;
    const plynth::BayWindow* bay = selected();
    if (bay == nullptr)
        return;
    plynth::BayWindow values = *bay;
    change(values);
    if (values == *bay)
        return;
    if (merge && key_ == 0)
        key_ = controller_.nextMergeKey();
    const plynth::Id id = bay->id;
    if (!controller_.run(std::make_unique<plynth::SetBayWindowCommand>(id, values, merge ? key_ : 0)).ok())
        refresh();
}

// Lists "This floor only" and every floor from this one up, keeping a stored floor that is not among them.
void BayWindowGroup::fillFloors(const plynth::Plan& plan, const plynth::Floor& floor, const plynth::BayWindow& bay)
{
    const QSignalBlocker blocker(toFloor_);
    toFloor_->clear();
    toFloor_->addItem(tr("This floor only"), QString());
    const std::optional<std::size_t> index = plynth::floorIndex(plan, floor.id);
    if (index.has_value()) {
        for (std::size_t i = *index; i < plan.floors.size(); ++i) {
            const plynth::Floor& above = plan.floors[i];
            const QString name = above.name.empty() ? fromCore(above.id) : fromCore(above.name);
            toFloor_->addItem(name, fromCore(above.id));
        }
    }
    if (bay.toFloor.has_value() && toFloor_->findData(fromCore(*bay.toFloor)) < 0)
        toFloor_->addItem(tr("%1 (not above)").arg(fromCore(*bay.toFloor)), fromCore(*bay.toFloor));
    toFloor_->setCurrentIndex(std::max(0, toFloor_->findData(bay.toFloor ? fromCore(*bay.toFloor) : QString())));
}

// Fills the rows from the selected bay window.
void BayWindowGroup::refresh()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::BayWindow* bay = selected();
    if (floor == nullptr || bay == nullptr)
        return;
    const plynth::Plan& plan = document_.plan();
    refreshing_ = true;
    id_->setText(fromCore(bay->id));
    wall_->setText(fromCore(bay->wall));
    {
        const QSignalBlocker blocker(side_);
        side_->setCurrentIndex(std::max(0, side_->findData(bay->side ? fromCore(std::string(plynth::wallSideName(*bay->side))) : QString())));
    }
    {
        const QSignalBlocker blocker(shape_);
        shape_->setCurrentIndex(std::max(0, shape_->findData(fromCore(bay->shape))));
    }
    const plynth::BayShape* shape = plynth::findBayShape(bay->shape);
    const bool usesAngle = shape != nullptr && shape->usesAngle();
    angle_->setVisible(usesAngle);
    angleName_->setVisible(usesAngle);
    setSpin(angle_, bay->angle);
    setSpin(width_, bay->width);
    setSpin(projection_, bay->projection);
    setSpin(offset_, bay->offset);
    setSpin(base_, bay->base);
    setSpin(sill_, bay->sill);
    setSpin(height_, bay->height);
    fillFloors(plan, *floor, *bay);
    {
        const QSignalBlocker blocker(roofType_);
        roofType_->setCurrentIndex(std::max(0, roofType_->findData(fromCore(bay->roofType))));
    }
    const plynth::RoofType* roof = plynth::findRoofType(bay->roofType);
    roofPitch_->setEnabled(roof == nullptr || roof->usesPitch());
    setSpin(roofPitch_, bay->roofPitch);
    material_->setText(bay->material ? fromCore(*bay->material) : tr("Project default"));
    roofMaterial_->setText(bay->roofMaterial ? fromCore(*bay->roofMaterial) : tr("Project default"));
    frameMaterial_->setText(bay->frameMaterial ? fromCore(*bay->frameMaterial) : tr("Project default"));

    QStringList lines;
    const plynth::Status valid = plynth::checkBayWindow(*bay, plan, *floor);
    if (!valid.ok())
        lines << fromCore(valid.message);
    const std::optional<std::size_t> index = plynth::floorIndex(plan, floor->id);
    if (index.has_value() && plynth::bayWindowStoreys(plan, *index, *bay).cut)
        lines << tr("It stops below the floor it was set to reach.");
    problems_->setText(lines.join(QLatin1Char('\n')));
    problems_->setVisible(!lines.isEmpty());
    refreshing_ = false;
}

}
