#include "BelowGroundGroup.h"

#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/BelowGround.h>
#include <plynth/core/Document.h>
#include <plynth/core/commands/LightWellCommands.h>

#include <QCheckBox>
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

// The outline of an upright rectangle.
std::vector<plynth::PlanXY> rectangleOf(double x, double y, double width, double depth)
{
    return {{x, y}, {x + width, y}, {x + width, y + depth}, {x, y + depth}};
}

}

// Adds the rows of the group and connects each one to a command.
BelowGroundGroup::BelowGroundGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid, QObject* parent)
    : QObject(parent), document_(document), controller_(controller)
{
    const Theme& t = Theme::instance();
    addTitle(grid, tr("Light wells"));
    QWidget* name = nullptr;
    const int pick = addName(grid, tr("Light well"),
                             tr("An area beside a floor below ground, dug from ground level down to that floor, with retaining "
                                "walls round it."),
                             &name);
    well_ = new QComboBox(grid->parentWidget());
    well_->setFont(t.uiFont(t.sizeNormal()));
    well_->setStyle(t.controlStyle());
    grid->addWidget(well_, pick, 1);
    add_ = new QPushButton(tr("Add light well"), grid->parentWidget());
    add_->setFont(t.uiFont(t.sizeNormal()));
    add_->setToolTip(tr("Add a 2 by 2 metre light well to the right of the shown floor. The shown floor must be below ground."));
    remove_ = new QPushButton(tr("Remove light well"), grid->parentWidget());
    remove_->setFont(t.uiFont(t.sizeNormal()));
    const int buttons = grid->rowCount();
    grid->addWidget(add_, buttons, 0);
    grid->addWidget(remove_, buttons, 1);

    x_ = addSpin(grid, tr("Left"), -1000.0, 1000.0, tr("Where the left edge of the inside of the well is."), valueRows_);
    y_ = addSpin(grid, tr("Top"), -1000.0, 1000.0, tr("Where the top edge of the inside of the well is."), valueRows_);
    width_ = addSpin(grid, tr("Width"), 0.3, 1000.0, tr("The width across the inside of the well."), valueRows_);
    depth_ = addSpin(grid, tr("Depth"), 0.3, 1000.0, tr("The depth across the inside of the well."), valueRows_);
    pitDepth_ = addSpin(grid, tr("Pit floor"), 0.0, plynth::kMaxLightWellDepth,
                        tr("How far below ground the floor of the well is. None puts it at the level of the floor."), valueRows_);
    pitDepth_->setSpecialValueText(tr("floor level"));
    thickness_ = addSpin(grid, tr("Wall thickness"), plynth::kMinLightWellWall, plynth::kMaxLightWellWall,
                         tr("The thickness of the retaining walls round the well."), valueRows_);
    grating_ = new QCheckBox(tr("Grating"), grid->parentWidget());
    grating_->setFont(t.uiFont(t.sizeNormal()));
    grating_->setStyle(t.controlStyle());
    grating_->setToolTip(tr("Bars across the top of the well, so it can be walked on."));
    grid->addWidget(grating_, grid->rowCount(), 1);
    valueRows_.push_back(grating_);

    problems_ = new QLabel(grid->parentWidget());
    problems_->setTextFormat(Qt::PlainText);
    problems_->setFont(t.uiFont(t.sizeSmall()));
    problems_->setWordWrap(true);
    problems_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    grid->addWidget(problems_, grid->rowCount(), 0, 1, 2);
    valueRows_.push_back(problems_);

    editors_ = {add_, remove_, x_, y_, width_, depth_, pitDepth_, thickness_, grating_};

    connect(well_, &QComboBox::activated, this, [this](int index) {
        current_ = well_->itemData(index).toString().toStdString();
        refresh();
        emit picked();
    });
    connect(add_, &QPushButton::clicked, this, [this]() { add(); });
    connect(remove_, &QPushButton::clicked, this, [this]() { remove(); });
    for (QDoubleSpinBox* spin : {x_, y_, width_, depth_}) {
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this](double) {
            if (!refreshing_)
                setRectangle(x_->value(), y_->value(), width_->value(), depth_->value());
        });
    }
    connect(pitDepth_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        edit([v](plynth::LightWell& w) {
            if (v > 0.0)
                w.depth = std::max(v, plynth::kMinLightWellDepth);
            else
                w.depth.reset();
        });
        if (v > 0.0 && v < plynth::kMinLightWellDepth)
            setSpin(pitDepth_, plynth::kMinLightWellDepth);
    });
    connect(thickness_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::LightWell& w) { w.wallThickness = v; }); });
    connect(grating_, &QCheckBox::clicked, this, [this](bool on) { edit([on](plynth::LightWell& w) { w.grating = on; }); });
}

// The light well the group shows, or null.
const plynth::LightWell* BelowGroundGroup::selected() const
{
    const plynth::Floor* floor = floorOfSelected();
    return floor == nullptr ? nullptr : plynth::findLightWell(*floor, current_);
}

// The floor that holds the light well the group shows, or null.
const plynth::Floor* BelowGroundGroup::floorOfSelected() const
{
    for (const plynth::Floor& floor : document_.plan().floors) {
        if (plynth::findLightWell(floor, current_) != nullptr)
            return &floor;
    }
    return nullptr;
}

// Runs SetLightWellCommand after a change. The rows go back to the real values on a refusal.
void BelowGroundGroup::edit(const std::function<void(plynth::LightWell&)>& change)
{
    if (refreshing_)
        return;
    const plynth::LightWell* well = selected();
    if (well == nullptr)
        return;
    plynth::LightWell values = *well;
    change(values);
    if (values == *well)
        return;
    if (!controller_.run(std::make_unique<plynth::SetLightWellCommand>(well->id, values)).ok())
        refresh();
}

// Puts a rectangle outline on the light well.
void BelowGroundGroup::setRectangle(double x, double y, double width, double depth)
{
    edit([&](plynth::LightWell& w) { w.outline = rectangleOf(x, y, width, depth); });
}

// Adds a 2 by 2 light well to the right of the shown floor.
void BelowGroundGroup::add()
{
    const plynth::Floor* floor = controller_.floor();
    if (floor == nullptr)
        return;
    double highX = -std::numeric_limits<double>::max(), lowY = std::numeric_limits<double>::max(), highY = -highX;
    for (const plynth::Point& p : floor->points) {
        highX = std::max(highX, p.x);
        lowY = std::min(lowY, p.y);
        highY = std::max(highY, p.y);
    }
    const double left = floor->points.empty() ? 0.0 : highX + 0.5;
    const double top = floor->points.empty() ? 0.0 : (lowY + highY) / 2.0 - 1.0;
    plynth::LightWell well;
    well.outline = rectangleOf(left, top, 2.0, 2.0);
    auto command = std::make_unique<plynth::AddLightWellCommand>(floor->id, well);
    const plynth::AddLightWellCommand* raw = command.get();
    if (controller_.run(std::move(command)).ok())
        current_ = raw->newLightWellId();
    refresh();
}

// Removes the shown light well.
void BelowGroundGroup::remove()
{
    if (selected() == nullptr)
        return;
    controller_.run(std::make_unique<plynth::RemoveLightWellCommand>(current_));
    current_.clear();
    refresh();
}

// Fills the rows from the plan.
void BelowGroundGroup::refresh()
{
    const plynth::Plan& plan = document_.plan();
    refreshing_ = true;
    plynth::Id first;
    for (const plynth::Floor& floor : plan.floors) {
        if (first.empty() && !floor.lightWells.empty())
            first = floor.lightWells.front().id;
    }
    if (selected() == nullptr)
        current_ = first;
    {
        const QSignalBlocker blocker(well_);
        well_->clear();
        for (const plynth::Floor& floor : plan.floors) {
            for (const plynth::LightWell& w : floor.lightWells)
                well_->addItem(tr("%1 on %2").arg(fromCore(w.id), fromCore(floor.name)), fromCore(w.id));
        }
        well_->setCurrentIndex(std::max(0, well_->findData(fromCore(current_))));
        well_->setEnabled(well_->count() > 0);
    }
    const plynth::Floor* floor = floorOfSelected();
    const plynth::LightWell* well = selected();
    remove_->setEnabled(well != nullptr && !document_.isReadOnly());
    for (QWidget* row : valueRows_)
        row->setVisible(well != nullptr);
    if (well == nullptr || floor == nullptr) {
        refreshing_ = false;
        return;
    }
    double x = 0.0, y = 0.0, width = 0.0, depth = 0.0;
    const bool rectangle = asRectangle(well->outline, x, y, width, depth);
    setSpin(x_, x);
    setSpin(y_, y);
    setSpin(width_, std::max(width, 0.3));
    setSpin(depth_, std::max(depth, 0.3));
    for (QWidget* box : {static_cast<QWidget*>(x_), static_cast<QWidget*>(y_), static_cast<QWidget*>(width_), static_cast<QWidget*>(depth_)})
        box->setEnabled(rectangle && !document_.isReadOnly());
    setSpin(pitDepth_, well->depth.value_or(0.0));
    setSpin(thickness_, well->wallThickness);
    {
        const QSignalBlocker blocker(grating_);
        grating_->setChecked(well->grating);
    }
    QStringList lines;
    for (const plynth::BelowGroundProblem& p : plynth::lightWellProblems(plan, *floor)) {
        if (p.object == well->id)
            lines << fromCore(p.message);
    }
    problems_->setText(lines.join(QLatin1Char('\n')));
    problems_->setVisible(!lines.isEmpty());
    refreshing_ = false;
}

}
