#include "StairCoreGroup.h"

#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/BuildJob.h>
#include <plynth/core/Document.h>
#include <plynth/core/StairCores.h>
#include <plynth/core/commands/StairCoreCommands.h>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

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
int addName(QGridLayout* grid, const QString& text, const QString& tip, QWidget** nameOut = nullptr)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(text, grid->parentWidget());
    name->setFont(t.uiFont(t.sizeSmall()));
    name->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    name->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    if (nameOut)
        *nameOut = name;
    return row;
}

// Adds a row with a text value.
QLabel* addValue(QGridLayout* grid, const QString& text, const QString& tip, std::vector<QWidget*>& rows, bool mono = true)
{
    const Theme& t = Theme::instance();
    QWidget* name = nullptr;
    const int row = addName(grid, text, tip, &name);
    auto* value = new QLabel(grid->parentWidget());
    value->setTextFormat(Qt::PlainText);
    value->setFont(mono ? t.monoFont(t.sizeNormal()) : t.uiFont(t.sizeNormal()));
    value->setWordWrap(true);
    value->setToolTip(tip);
    grid->addWidget(value, row, 1, Qt::AlignTop);
    rows.push_back(name);
    rows.push_back(value);
    return value;
}

// Adds a row with a metre spin box that sends its value only when an edit is finished.
QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& text, double min, double max, const QString& tip,
                        std::vector<QWidget*>& rows)
{
    const Theme& t = Theme::instance();
    QWidget* name = nullptr;
    const int row = addName(grid, text, tip, &name);
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setDecimals(3);
    spin->setRange(min, max);
    spin->setSingleStep(0.05);
    spin->setSuffix(QObject::tr(" m"));
    spin->setFont(t.monoFont(t.sizeNormal()));
    spin->setKeyboardTracking(false);
    spin->setStyle(t.controlStyle());
    spin->setToolTip(tip);
    grid->addWidget(spin, row, 1);
    rows.push_back(name);
    rows.push_back(spin);
    return spin;
}

// Adds a row with a drop down list.
QComboBox* addCombo(QGridLayout* grid, const QString& text, const QString& tip, std::vector<QWidget*>& rows)
{
    const Theme& t = Theme::instance();
    QWidget* name = nullptr;
    const int row = addName(grid, text, tip, &name);
    auto* combo = new QComboBox(grid->parentWidget());
    combo->setFont(t.uiFont(t.sizeNormal()));
    combo->setStyle(t.controlStyle());
    combo->setToolTip(tip);
    grid->addWidget(combo, row, 1);
    rows.push_back(name);
    rows.push_back(combo);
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

// The corner and size of an outline that is an upright rectangle. False for any other outline.
bool asRectangle(const std::vector<plynth::PlanXY>& outline, double& x, double& y, double& width, double& depth)
{
    if (outline.size() != 4)
        return false;
    double lowX = std::numeric_limits<double>::max(), lowY = lowX, highX = -lowX, highY = -lowX;
    for (const plynth::PlanXY& p : outline) {
        lowX = std::min(lowX, p.x);
        highX = std::max(highX, p.x);
        lowY = std::min(lowY, p.y);
        highY = std::max(highY, p.y);
    }
    for (const plynth::PlanXY& p : outline) {
        if ((std::abs(p.x - lowX) > 1e-9 && std::abs(p.x - highX) > 1e-9) || (std::abs(p.y - lowY) > 1e-9 && std::abs(p.y - highY) > 1e-9))
            return false;
    }
    x = lowX;
    y = lowY;
    width = highX - lowX;
    depth = highY - lowY;
    return width > 1e-9 && depth > 1e-9;
}

}

// Adds the rows of the group and connects each one to a command.
StairCoreGroup::StairCoreGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid, QObject* parent)
    : QObject(parent), document_(document), controller_(controller)
{
    const Theme& t = Theme::instance();
    std::vector<QWidget*> heading;
    addTitle(grid, tr("Stair cores"));
    core_ = addCombo(grid, tr("Core"),
                     tr("Walls round a stair through several floors, with a door on each floor and one shaft cut through "
                        "every slab."),
                     heading);
    add_ = new QPushButton(tr("Add core"), grid->parentWidget());
    add_->setFont(t.uiFont(t.sizeNormal()));
    add_->setToolTip(tr("Add a 3 by 3 metre core in the middle of the shown floor, from this floor to the top floor."));
    remove_ = new QPushButton(tr("Remove core"), grid->parentWidget());
    remove_->setFont(t.uiFont(t.sizeNormal()));
    const int buttons = grid->rowCount();
    grid->addWidget(add_, buttons, 0);
    grid->addWidget(remove_, buttons, 1);

    from_ = addCombo(grid, tr("Lowest floor"), tr("The lowest floor the core runs through."), valueRows_);
    to_ = addCombo(grid, tr("Highest floor"), tr("The highest floor the core runs through. Every slab below it gets the shaft."),
                   valueRows_);
    x_ = addSpin(grid, tr("Left"), -1000.0, 1000.0, tr("Where the left edge of the walls' centre line is."), valueRows_);
    y_ = addSpin(grid, tr("Top"), -1000.0, 1000.0, tr("Where the top edge of the walls' centre line is."), valueRows_);
    width_ = addSpin(grid, tr("Width"), 0.3, 1000.0, tr("The width across the centre line of the walls."), valueRows_);
    depth_ = addSpin(grid, tr("Depth"), 0.3, 1000.0, tr("The depth across the centre line of the walls."), valueRows_);
    door_ = addCombo(grid, tr("Door side"), tr("The side that has the door on every floor."), valueRows_);
    door_->addItem(tr("North"), QStringLiteral("north"));
    door_->addItem(tr("East"), QStringLiteral("east"));
    door_->addItem(tr("South"), QStringLiteral("south"));
    door_->addItem(tr("West"), QStringLiteral("west"));
    doorWidth_ = addSpin(grid, tr("Door width"), plynth::kMinCoreDoorWidth, plynth::kMaxCoreDoorWidth,
                         tr("The width of the door."), valueRows_);
    thickness_ = addSpin(grid, tr("Wall thickness"), plynth::kMinCoreThickness, plynth::kMaxCoreThickness,
                         tr("The thickness of the core walls."), valueRows_);
    material_ = addValue(grid, tr("Material"),
                         tr("The material of the wall faces. Without one, the project default for walls shows. Set it with "
                            "plynth stair-core set."),
                         valueRows_, false);
    shaft_ = addValue(grid, tr("Shaft"), tr("The clear area inside the walls that is cut through the slabs."), valueRows_);
    kind_ = addCombo(grid, tr("Kind"),
                     tr("Stair: walls round a stair. Lift: a lift shaft with a pit, an overrun through the roof, a car and a "
                        "lift door on each floor."),
                     valueRows_);
    kind_->addItem(tr("Stair"), QStringLiteral("stair"));
    kind_->addItem(tr("Lift"), QStringLiteral("lift"));
    pit_ = addSpin(grid, tr("Pit depth"), 0.0, plynth::kMaxPitDepth, tr("How deep the lift pit goes below the lowest floor."),
                   liftRows_);
    overrun_ = addSpin(grid, tr("Overrun"), 0.0, plynth::kMaxOverrun,
                       tr("How far the shaft rises above the highest floor's ceiling, through the roof."), liftRows_);
    car_ = addCombo(grid, tr("Car"), tr("A lift car standing at the lowest floor."), liftRows_);
    car_->addItem(tr("Yes"), true);
    car_->addItem(tr("No"), false);

    problems_ = new QLabel(grid->parentWidget());
    problems_->setTextFormat(Qt::PlainText);
    problems_->setFont(t.uiFont(t.sizeSmall()));
    problems_->setWordWrap(true);
    problems_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    grid->addWidget(problems_, grid->rowCount(), 0, 1, 2);
    valueRows_.push_back(problems_);

    editors_ = {add_, remove_, from_, to_, x_, y_, width_, depth_, door_, doorWidth_, thickness_, kind_, pit_, overrun_, car_};

    connect(core_, &QComboBox::activated, this, [this](int index) {
        current_ = core_->itemData(index).toString().toStdString();
        refresh();
    });
    connect(add_, &QPushButton::clicked, this, [this]() { add(); });
    connect(remove_, &QPushButton::clicked, this, [this]() { remove(); });
    connect(from_, &QComboBox::activated, this, [this](int index) {
        const std::string id = from_->itemData(index).toString().toStdString();
        edit([id](plynth::StairCore& c) { c.fromFloor = id; });
    });
    connect(to_, &QComboBox::activated, this, [this](int index) {
        const std::string id = to_->itemData(index).toString().toStdString();
        edit([id](plynth::StairCore& c) { c.toFloor = id; });
    });
    connect(door_, &QComboBox::activated, this, [this](int index) {
        const std::string side = door_->itemData(index).toString().toStdString();
        edit([side](plynth::StairCore& c) {
            if (const std::optional<int> edge = plynth::doorEdgeForSide(c.outline, side))
                c.doorEdge = *edge;
        });
    });
    for (QDoubleSpinBox* spin : {x_, y_, width_, depth_}) {
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this](double) {
            if (!refreshing_)
                setRectangle(x_->value(), y_->value(), width_->value(), depth_->value());
        });
    }
    connect(doorWidth_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::StairCore& c) { c.doorWidth = v; }); });
    connect(kind_, &QComboBox::activated, this, [this](int index) {
        const bool lift = kind_->itemData(index).toString() == QLatin1String("lift");
        edit([lift](plynth::StairCore& c) {
            c.kind = lift ? plynth::CoreKind::Lift : plynth::CoreKind::Stair;
            if (!lift) {
                c.liftDoorAsset.reset();
                c.carAsset.reset();
            }
        });
    });
    connect(pit_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::StairCore& c) { c.pitDepth = v; }); });
    connect(overrun_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::StairCore& c) { c.overrun = v; }); });
    connect(car_, &QComboBox::activated, this, [this](int index) {
        const bool car = car_->itemData(index).toBool();
        edit([car](plynth::StairCore& c) { c.car = car; });
    });
    connect(thickness_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::StairCore& c) { c.thickness = v; }); });
}

// The core the group shows, or null.
const plynth::StairCore* StairCoreGroup::selected() const
{
    return plynth::findStairCore(document_.plan(), current_);
}

// Runs SetStairCoreCommand after a change. The rows go back to the real values on a refusal.
void StairCoreGroup::edit(const std::function<void(plynth::StairCore&)>& change)
{
    if (refreshing_)
        return;
    const plynth::StairCore* core = selected();
    if (core == nullptr)
        return;
    plynth::StairCore values = *core;
    change(values);
    if (values == *core)
        return;
    if (!controller_.run(std::make_unique<plynth::SetStairCoreCommand>(core->id, values)).ok())
        refresh();
}

// Puts a rectangle outline on the core and keeps its door on the same side.
void StairCoreGroup::setRectangle(double x, double y, double width, double depth)
{
    edit([&](plynth::StairCore& c) {
        std::string side = "south";
        for (const char* name : {"north", "east", "south", "west"}) {
            if (plynth::doorEdgeForSide(c.outline, name) == c.doorEdge)
                side = name;
        }
        c.outline = plynth::rectangleOutline(x, y, width, depth);
        c.doorEdge = plynth::doorEdgeForSide(c.outline, side).value_or(0);
    });
}

// Adds a 3 by 3 core in the middle of the shown floor, from that floor to the top floor.
void StairCoreGroup::add()
{
    const plynth::Plan& plan = document_.plan();
    const plynth::Floor* floor = controller_.floor();
    if (floor == nullptr)
        return;
    double lowX = std::numeric_limits<double>::max(), lowY = lowX, highX = -lowX, highY = -lowX;
    for (const plynth::Point& p : floor->points) {
        lowX = std::min(lowX, p.x);
        highX = std::max(highX, p.x);
        lowY = std::min(lowY, p.y);
        highY = std::max(highY, p.y);
    }
    const double centreX = floor->points.empty() ? 0.0 : (lowX + highX) / 2.0;
    const double centreY = floor->points.empty() ? 0.0 : (lowY + highY) / 2.0;
    plynth::StairCore core;
    core.outline = plynth::rectangleOutline(centreX - 1.5, centreY - 1.5, 3.0, 3.0);
    core.fromFloor = floor->id;
    core.toFloor = plan.floors.back().id;
    core.doorEdge = plynth::doorEdgeForSide(core.outline, "south").value_or(2);
    auto command = std::make_unique<plynth::AddStairCoreCommand>(core);
    const plynth::AddStairCoreCommand* raw = command.get();
    if (controller_.run(std::move(command)).ok())
        current_ = raw->newStairCoreId();
    refresh();
}

// Removes the shown core.
void StairCoreGroup::remove()
{
    if (selected() == nullptr)
        return;
    controller_.run(std::make_unique<plynth::RemoveStairCoreCommand>(current_));
    current_.clear();
    refresh();
}

// Fills the rows from the plan.
void StairCoreGroup::refresh()
{
    const plynth::Plan& plan = document_.plan();
    refreshing_ = true;
    if (selected() == nullptr)
        current_ = plan.stairCores.empty() ? plynth::Id() : plan.stairCores.front().id;
    {
        const QSignalBlocker blocker(core_);
        core_->clear();
        for (const plynth::StairCore& c : plan.stairCores)
            core_->addItem(fromCore(c.id), fromCore(c.id));
        core_->setCurrentIndex(std::max(0, core_->findData(fromCore(current_))));
        core_->setEnabled(!plan.stairCores.empty());
    }
    const plynth::StairCore* core = selected();
    remove_->setEnabled(core != nullptr && !document_.isReadOnly());
    for (QWidget* row : valueRows_)
        row->setVisible(core != nullptr);
    for (QWidget* row : liftRows_)
        row->setVisible(core != nullptr && core->kind == plynth::CoreKind::Lift);
    if (core == nullptr) {
        refreshing_ = false;
        return;
    }
    for (QComboBox* combo : {from_, to_}) {
        const QSignalBlocker blocker(combo);
        combo->clear();
        for (const plynth::Floor& f : plan.floors)
            combo->addItem(fromCore(f.name), fromCore(f.id));
    }
    {
        const QSignalBlocker a(from_);
        from_->setCurrentIndex(std::max(0, from_->findData(fromCore(core->fromFloor))));
        const QSignalBlocker b(to_);
        to_->setCurrentIndex(std::max(0, to_->findData(fromCore(core->toFloor))));
    }
    double x = 0.0, y = 0.0, width = 0.0, depth = 0.0;
    const bool rectangle = asRectangle(core->outline, x, y, width, depth);
    setSpin(x_, x);
    setSpin(y_, y);
    setSpin(width_, std::max(width, 0.3));
    setSpin(depth_, std::max(depth, 0.3));
    for (QWidget* box : {static_cast<QWidget*>(x_), static_cast<QWidget*>(y_), static_cast<QWidget*>(width_), static_cast<QWidget*>(depth_)})
        box->setEnabled(rectangle && !document_.isReadOnly());
    {
        const QSignalBlocker blocker(door_);
        int found = -1;
        for (int i = 0; i < door_->count(); ++i) {
            if (plynth::doorEdgeForSide(core->outline, door_->itemData(i).toString().toStdString()) == core->doorEdge)
                found = i;
        }
        door_->setCurrentIndex(found);
    }
    setSpin(doorWidth_, core->doorWidth);
    setSpin(thickness_, core->thickness);
    {
        const QSignalBlocker a(kind_);
        kind_->setCurrentIndex(core->kind == plynth::CoreKind::Lift ? 1 : 0);
        const QSignalBlocker b(car_);
        car_->setCurrentIndex(core->car ? 0 : 1);
    }
    setSpin(pit_, core->pitDepth);
    setSpin(overrun_, core->overrun);
    material_->setText(core->material ? fromCore(*core->material) : tr("Project default"));
    const std::vector<plynth::Vec2> shaft = plynth::stairCoreShaft(*core);
    shaft_->setText(shaft.size() >= 3 ? tr("%1 m2").arg(std::abs(plynth::signedArea(shaft)), 0, 'f', 2) : tr("None"));
    QStringList lines;
    for (const plynth::StairCoreProblem& p : plynth::stairCoreProblems(plan)) {
        if (p.core == core->id)
            lines << fromCore(p.message);
    }
    problems_->setText(lines.join(QLatin1Char('\n')));
    problems_->setVisible(!lines.isEmpty());
    refreshing_ = false;
}

}
