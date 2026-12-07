#include "FloorVoidGroup.h"

#include "document/Selection.h"
#include "materials/MaterialRow.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/FloorVoids.h>
#include <plynth/core/Geometry.h>
#include <plynth/core/Railings.h>
#include <plynth/core/commands/FloorVoidCommands.h>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace plynth::app {

namespace {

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

// Adds a row with a material that opens the material picker when clicked.
MaterialRow* addMaterial(QGridLayout* grid, const QString& text, const QString& tip)
{
    const int row = addName(grid, text, tip);
    auto* material = new MaterialRow(grid->parentWidget());
    material->setToolTip(tip);
    grid->addWidget(material, row, 1);
    return material;
}

// Adds a row with a spin box in metres that sends its value only when an edit is finished.
QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& text, double min, double max, const QString& tip)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip);
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setDecimals(3);
    spin->setRange(min, max);
    spin->setSingleStep(0.01);
    spin->setSuffix(QObject::tr(" m"));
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

// Adds the rows of the group and connects each one to an edit of the selected void.
FloorVoidGroup::FloorVoidGroup(plynth::Document& document, ToolController& controller, Selection& selection,
                               QGridLayout* grid, MaterialHooks materials, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection),
      materials_(std::move(materials))
{
    const Theme& t = Theme::instance();
    addTitle(grid, tr("Floor void"));
    id_ = addValue(grid, tr("Id"), tr("The id of this void. The build names its rail after it."));
    area_ = addValue(grid, tr("Area"), tr("The area of the hole, seen from above."));
    toFloor_ = addCombo(grid, tr("Runs up to"),
                        tr("The highest floor the void opens. A double height room opens this floor only; an atrium "
                           "runs up through the floors above."));

    addTitle(grid, tr("Guard rail"));
    railing_ = addCombo(grid, tr("Rail"), tr("A guard rail along the free edges on every floor the void opens. It never runs along a wall."));
    railing_->addItem(tr("On"), true);
    railing_->addItem(tr("Off"), false);
    style_ = addCombo(grid, tr("Style"), tr("The railing style of the guard rail."));
    for (const plynth::RailingStyle* style : plynth::allRailingStyles())
        style_->addItem(fromCore(std::string(style->name())), fromCore(std::string(style->id())));
    height_ = addSpin(grid, tr("Height"), plynth::kMinDrawnRailingHeight, plynth::kMaxDrawnRailingHeight,
                      tr("The height of the guard rail above the floor."));
    railingMaterial_ = addMaterial(grid, tr("Rail material"),
                                   tr("The material of the posts, rails and shoe. Click to choose one from the library. "
                                      "Without one, the project's railing material shows."));
    glassMaterial_ = addMaterial(grid, tr("Glass material"),
                                 tr("The material of glass panels. Click to choose one from the library. Without one, the "
                                    "project's glass material shows."));

    problems_ = new QLabel(grid->parentWidget());
    problems_->setTextFormat(Qt::PlainText);
    problems_->setFont(t.uiFont(t.sizeSmall()));
    problems_->setWordWrap(true);
    problems_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    grid->addWidget(problems_, grid->rowCount(), 0, 1, 2);

    editors_ = {toFloor_, railing_, style_, height_, railingMaterial_, glassMaterial_};
    connect(railingMaterial_, &QAbstractButton::clicked, this, [this]() { pickMaterial(false); });
    connect(glassMaterial_, &QAbstractButton::clicked, this, [this]() { pickMaterial(true); });
    height_->installEventFilter(this);
    if (auto* text = height_->findChild<QLineEdit*>())
        text->installEventFilter(this);

    connect(toFloor_, &QComboBox::activated, this, [this](int index) {
        const std::string value = toFloor_->itemData(index).toString().toStdString();
        edit(
            [value](plynth::FloorVoid& v) {
                if (value.empty())
                    v.toFloor.reset();
                else
                    v.toFloor = value;
            },
            false);
    });
    connect(railing_, &QComboBox::activated, this, [this](int index) {
        const bool on = railing_->itemData(index).toBool();
        edit([on](plynth::FloorVoid& v) { v.railing = on; }, false);
    });
    connect(style_, &QComboBox::activated, this, [this](int index) {
        const std::string value = style_->itemData(index).toString().toStdString();
        edit([value](plynth::FloorVoid& v) { v.railingStyle = value; }, false);
    });
    connect(height_, &QDoubleSpinBox::valueChanged, this,
            [this](double value) { edit([value](plynth::FloorVoid& v) { v.railingHeight = value; }, true); });
}

// A new visit to a box starts a new undo step.
bool FloorVoidGroup::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::FocusIn)
        key_ = controller_.nextMergeKey();
    return QObject::eventFilter(watched, event);
}

// The void the selection names on the shown floor, or null.
const plynth::FloorVoid* FloorVoidGroup::selected() const
{
    if (selection_.kind() != SelectionKind::FloorVoid)
        return nullptr;
    const plynth::Floor* floor = controller_.floor();
    return floor ? plynth::findFloorVoid(*floor, selection_.id().toStdString()) : nullptr;
}

// Runs SetFloorVoidCommand with the selected void after a change. Edits from one visit to a box merge into one undo
// step. The rows go back to the real values on a refusal.
void FloorVoidGroup::edit(const std::function<void(plynth::FloorVoid&)>& change, bool merge)
{
    if (refreshing_)
        return;
    const plynth::FloorVoid* current = selected();
    if (current == nullptr)
        return;
    plynth::FloorVoid values = *current;
    change(values);
    if (values == *current)
        return;
    if (merge && key_ == 0)
        key_ = controller_.nextMergeKey();
    const plynth::Id id = current->id;
    if (!controller_.run(std::make_unique<plynth::SetFloorVoidCommand>(id, values, merge ? key_ : 0)).ok())
        refresh();
}

// Opens the material picker for the rail or its glass and sets the chosen material, or none, on the selected void.
void FloorVoidGroup::pickMaterial(bool glass)
{
    const plynth::FloorVoid* current = selected();
    if (refreshing_ || !materials_.pick || current == nullptr)
        return;
    const plynth::Id id = current->id;
    MaterialRow* row = glass ? glassMaterial_ : railingMaterial_;
    materials_.pick(row, glass ? current->glassMaterial : current->railingMaterial,
                    [this, id, glass](const std::optional<std::string>& chosen) {
                        const plynth::FloorVoid* now = selected();
                        if (now == nullptr || now->id != id)
                            return;
                        edit(
                            [glass, chosen](plynth::FloorVoid& v) {
                                if (glass)
                                    v.glassMaterial = chosen;
                                else
                                    v.railingMaterial = chosen;
                            },
                            false);
                    });
}

// Lists "This floor only" and every floor above this one, keeping a stored floor that is not among them.
void FloorVoidGroup::fillFloors(const plynth::Plan& plan, const plynth::Floor& floor, const plynth::FloorVoid& floorVoid)
{
    const QSignalBlocker blocker(toFloor_);
    toFloor_->clear();
    toFloor_->addItem(tr("This floor only"), QString());
    const std::optional<std::size_t> index = plynth::floorIndex(plan, floor.id);
    if (index.has_value()) {
        for (std::size_t i = *index + 1; i < plan.floors.size(); ++i) {
            const plynth::Floor& above = plan.floors[i];
            const QString name = above.name.empty() ? fromCore(above.id) : fromCore(above.name);
            toFloor_->addItem(name, fromCore(above.id));
        }
    }
    if (floorVoid.toFloor.has_value() && toFloor_->findData(fromCore(*floorVoid.toFloor)) < 0)
        toFloor_->addItem(tr("%1 (not above)").arg(fromCore(*floorVoid.toFloor)), fromCore(*floorVoid.toFloor));
    toFloor_->setCurrentIndex(std::max(0, toFloor_->findData(floorVoid.toFloor ? fromCore(*floorVoid.toFloor) : QString())));
}

// Fills the rows from the selected void.
void FloorVoidGroup::refresh()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::FloorVoid* current = selected();
    if (floor == nullptr || current == nullptr)
        return;
    const plynth::Plan& plan = document_.plan();
    refreshing_ = true;
    id_->setText(fromCore(current->id));
    std::vector<plynth::Vec2> ring;
    for (const plynth::PlanXY& p : current->outline)
        ring.push_back(plynth::Vec2{p.x, p.y});
    area_->setText(QStringLiteral("%1 m²").arg(std::abs(plynth::signedArea(ring)), 0, 'f', 2));
    fillFloors(plan, *floor, *current);
    {
        const QSignalBlocker blocker(railing_);
        railing_->setCurrentIndex(current->railing ? 0 : 1);
    }
    {
        const QSignalBlocker blocker(style_);
        int at = style_->findData(fromCore(current->railingStyle));
        if (at < 0) {
            style_->addItem(tr("%1 (not known)").arg(fromCore(current->railingStyle)), fromCore(current->railingStyle));
            at = style_->count() - 1;
        }
        style_->setCurrentIndex(at);
    }
    setSpin(height_, current->railingHeight);
    style_->setEnabled(current->railing && !document_.isReadOnly());
    height_->setEnabled(current->railing && !document_.isReadOnly());
    if (materials_.show) {
        materials_.show(railingMaterial_, current->railingMaterial, plynth::Surface::Railing);
        materials_.show(glassMaterial_, current->glassMaterial, plynth::Surface::Glass);
    }
    railingMaterial_->setEnabled(current->railing && !document_.isReadOnly());
    glassMaterial_->setEnabled(current->railing && !document_.isReadOnly());

    QStringList lines;
    const plynth::Status valid = plynth::checkFloorVoid(*current, plan, *floor);
    if (!valid.ok())
        lines << fromCore(valid.message);
    problems_->setText(lines.join(QLatin1Char('\n')));
    problems_->setVisible(!lines.isEmpty());
    refreshing_ = false;
}

}
