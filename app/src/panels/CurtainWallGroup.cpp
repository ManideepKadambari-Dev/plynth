#include "CurtainWallGroup.h"

#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/CurtainWalls.h>
#include <plynth/core/Document.h>
#include <plynth/core/commands/WallCommands.h>

#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QSignalBlocker>

#include <cmath>
#include <memory>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Adds a muted title that spans the page, above a group of rows.
QLabel* addTitle(QGridLayout* grid, const QString& title)
{
    const Theme& t = Theme::instance();
    auto* label = new QLabel(title, grid->parentWidget());
    label->setFont(t.uiFont(t.sizeSmall(), QFont::DemiBold));
    label->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    const int row = grid->rowCount();
    grid->addWidget(label, row, 0, 1, 2, Qt::AlignBottom);
    grid->setRowMinimumHeight(row, t.unit() * 6);
    return label;
}

// Adds a muted name in the left column of a new row and returns the row.
int addName(QGridLayout* grid, const QString& text, const QString& tip, std::vector<QWidget*>& rows)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(text, grid->parentWidget());
    name->setFont(t.uiFont(t.sizeSmall()));
    name->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    name->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    rows.push_back(name);
    return row;
}

// Adds a row with a text value.
QLabel* addValue(QGridLayout* grid, const QString& text, const QString& tip, std::vector<QWidget*>& rows)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip, rows);
    auto* value = new QLabel(grid->parentWidget());
    value->setTextFormat(Qt::PlainText);
    value->setFont(t.uiFont(t.sizeNormal()));
    value->setWordWrap(true);
    value->setToolTip(tip);
    grid->addWidget(value, row, 1, Qt::AlignTop);
    rows.push_back(value);
    return value;
}

// Adds a row with a metre spin box that sends its value only when an edit is finished.
QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& text, double min, double max, const QString& tip,
                        std::vector<QWidget*>& rows)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip, rows);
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

// Adds the rows of the group and connects each one to an edit of the selected wall's grid.
CurtainWallGroup::CurtainWallGroup(plynth::Document& document, ToolController& controller, Selection& selection,
                                   QGridLayout* grid, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection)
{
    rows_.push_back(addTitle(grid, tr("Curtain wall")));
    mullionSpacing_ = addSpin(grid, tr("Mullion spacing"), plynth::kMinMullionSpacing, plynth::kMaxMullionSpacing,
                              tr("The distance between mullions, centre to centre. The grid spreads them evenly along the wall."),
                              rows_);
    transomSpacing_ = addSpin(grid, tr("Transom spacing"), 0.0, plynth::kMaxTransomSpacing,
                              tr("The distance between transoms, from 0.3 metres up. None for glass from sill to head."), rows_);
    transomSpacing_->setSpecialValueText(tr("None"));
    mullionWidth_ = addSpin(grid, tr("Mullion width"), plynth::kMinMullionWidth, plynth::kMaxMullionWidth,
                            tr("The width of mullions, transoms, sill and head seen from the front."), rows_);
    mullionWidth_->setSingleStep(0.01);
    mullionDepth_ = addSpin(grid, tr("Mullion depth"), plynth::kMinMullionDepth, plynth::kMaxMullionDepth,
                            tr("The depth of mullions and transoms across the wall."), rows_);
    mullionDepth_->setSingleStep(0.01);
    frameMaterial_ = addValue(grid, tr("Frame"),
                              tr("The material of the mullions, sill, head and spandrels. Without one, the project default "
                                 "for frames shows. Set it with plynth wall set --frame-material."),
                              rows_);
    glassMaterial_ = addValue(grid, tr("Glass"),
                              tr("The material of the glass. Without one, the project default for glass shows. Set it with "
                                 "plynth wall set --glass-material."),
                              rows_);

    editors_ = {mullionSpacing_, transomSpacing_, mullionWidth_, mullionDepth_};

    connect(mullionSpacing_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { edit([v](plynth::CurtainGrid& g) { g.mullionSpacing = v; }); });
    connect(transomSpacing_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        // Below the least spacing reads as none, so the box can step down to it.
        const double spacing = v < plynth::kMinTransomSpacing ? 0.0 : v;
        edit([spacing](plynth::CurtainGrid& g) { g.transomSpacing = spacing; });
    });
    connect(mullionWidth_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { edit([v](plynth::CurtainGrid& g) { g.mullionWidth = v; }); });
    connect(mullionDepth_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { edit([v](plynth::CurtainGrid& g) { g.mullionDepth = v; }); });
}

// The selected wall when it is a curtain wall, or null.
const plynth::Wall* CurtainWallGroup::selected() const
{
    if (selection_.kind() != SelectionKind::Wall)
        return nullptr;
    const std::string id = selection_.id().toStdString();
    const plynth::Floor* floor = plynth::findFloorContaining(document_.plan(), id);
    if (floor == nullptr)
        return nullptr;
    const plynth::Wall* wall = plynth::findWall(*floor, id);
    return wall != nullptr && wall->kind == plynth::WallKind::Curtain ? wall : nullptr;
}

// Runs SetWallKindCommand with the grid changed. The rows go back to the real values on a refusal.
void CurtainWallGroup::edit(const std::function<void(plynth::CurtainGrid&)>& change)
{
    if (refreshing_)
        return;
    const plynth::Wall* wall = selected();
    if (wall == nullptr)
        return;
    plynth::CurtainGrid grid = plynth::curtainGridOf(*wall);
    change(grid);
    if (wall->curtain && grid == *wall->curtain)
        return;
    if (!controller_.run(std::make_unique<plynth::SetWallKindCommand>(wall->id, plynth::WallKind::Curtain, std::nullopt, grid)).ok())
        refresh();
}

// Fills the rows from the selected wall.
void CurtainWallGroup::refresh()
{
    const plynth::Wall* wall = selected();
    for (QWidget* row : rows_)
        row->setVisible(wall != nullptr);
    if (wall == nullptr)
        return;
    refreshing_ = true;
    const plynth::CurtainGrid grid = plynth::curtainGridOf(*wall);
    setSpin(mullionSpacing_, grid.mullionSpacing);
    setSpin(transomSpacing_, grid.transomSpacing);
    setSpin(mullionWidth_, grid.mullionWidth);
    setSpin(mullionDepth_, grid.mullionDepth);
    frameMaterial_->setText(grid.frameMaterial ? fromCore(*grid.frameMaterial) : tr("Project default"));
    glassMaterial_->setText(grid.glassMaterial ? fromCore(*grid.glassMaterial) : tr("Project default"));
    refreshing_ = false;
}

}
