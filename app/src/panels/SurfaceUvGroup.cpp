#include "SurfaceUvGroup.h"

#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/SurfaceUvs.h>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>

#include <cmath>
#include <memory>
#include <optional>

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

// Adds a row with a spin box that sends its value only when an edit is finished.
QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& text, double min, double max, double step, const QString& suffix,
                        const QString& tip)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip);
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setDecimals(3);
    spin->setRange(min, max);
    spin->setSingleStep(step);
    spin->setSuffix(suffix);
    spin->setFont(t.monoFont(t.sizeNormal()));
    spin->setKeyboardTracking(false);
    spin->setStyle(t.controlStyle());
    spin->setToolTip(tip);
    grid->addWidget(spin, row, 1);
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

// Adds the rows of the group and connects each one to an edit of the chosen surface.
SurfaceUvGroup::SurfaceUvGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                               Part part, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection), part_(part)
{
    const Theme& t = Theme::instance();
    const QString metres = tr(" m");
    addTitle(grid, tr("Texture placement"));

    const int row = addName(grid, tr("Surface"), tr("The surface whose texture these rows move, turn and rescale"));
    surface_ = new QComboBox(grid->parentWidget());
    surface_->setFont(t.uiFont(t.sizeNormal()));
    surface_->setStyle(t.controlStyle());
    if (part_ == Part::Wall) {
        surface_->addItem(tr("Left side"));
        surface_->addItem(tr("Right side"));
        surface_->setToolTip(tr("Left and right as seen walking along the wall from its start point to its end point"));
    } else {
        surface_->addItem(tr("Floor"));
        surface_->addItem(tr("Ceiling"));
        surface_->setToolTip(tr("The floor or the ceiling of this room"));
    }
    grid->addWidget(surface_, row, 1);

    const int slotRow = addName(grid, tr("Part slot"), tr("The name of this surface in the build and the exports"));
    slotName_ = new QLabel(grid->parentWidget());
    slotName_->setTextFormat(Qt::PlainText);
    slotName_->setFont(t.monoFont(t.sizeSmall()));
    grid->addWidget(slotName_, slotRow, 1);

    offsetU_ = addSpin(grid, tr("Offset U"), -plynth::kMaxSurfaceUvOffset, plynth::kMaxSurfaceUvOffset, 0.05, metres,
                       tr("Move the texture along the surface, in metres. Added after the material's own offset"));
    offsetV_ = addSpin(grid, tr("Offset V"), -plynth::kMaxSurfaceUvOffset, plynth::kMaxSurfaceUvOffset, 0.05, metres,
                       tr("Move the texture up the surface, or across a floor, in metres"));
    rotation_ = addSpin(grid, tr("Rotation"), -plynth::kMaxSurfaceUvRotation, plynth::kMaxSurfaceUvRotation, 5.0, tr(" deg"),
                        tr("Turn the texture counter clockwise, in degrees"));
    tileSize_ = addSpin(grid, tr("Tile size"), 0.0, plynth::kMaxSurfaceTileSize, 0.05, metres,
                        tr("Metres per texture repeat on this surface. Material's uses the tile size of the material"));
    tileSize_->setSpecialValueText(tr("Material's"));

    reset_ = new QPushButton(tr("Reset placement"), grid->parentWidget());
    reset_->setFont(t.uiFont(t.sizeNormal()));
    reset_->setToolTip(tr("Take this surface's own placement off, so it shows the material as it is"));
    grid->addWidget(reset_, grid->rowCount(), 0, 1, 2);

    editors_ = {surface_, offsetU_, offsetV_, rotation_, tileSize_, reset_};

    connect(surface_, &QComboBox::activated, this, [this](int) { refresh(); });
    for (QDoubleSpinBox* spin : {offsetU_, offsetV_, rotation_, tileSize_})
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this](double) { edit(); });
    connect(reset_, &QPushButton::clicked, this, [this]() { reset(); });
}

// The part slot of the chosen surface of the selected wall or room, or empty when nothing fitting is selected.
std::string SurfaceUvGroup::slot() const
{
    const bool second = surface_->currentIndex() == 1;
    const std::string id = selection_.id().toStdString();
    if (part_ == Part::Wall) {
        if (selection_.kind() != SelectionKind::Wall)
            return {};
        return plynth::wallSideSlot(id, second ? plynth::WallSide::Right : plynth::WallSide::Left);
    }
    if (selection_.kind() != SelectionKind::Room)
        return {};
    return second ? plynth::roomCeilingSlot(id) : plynth::roomFloorSlot(id);
}

// Runs SetSurfaceUvCommand with the values of the rows. The rows go back to the real values on a refusal.
void SurfaceUvGroup::edit()
{
    if (refreshing_)
        return;
    const std::string name = slot();
    if (name.empty())
        return;
    plynth::SurfaceUv placement;
    placement.slot = name;
    placement.offsetU = offsetU_->value();
    placement.offsetV = offsetV_->value();
    placement.rotation = rotation_->value();
    if (tileSize_->value() >= plynth::kMinSurfaceTileSize)
        placement.tileSize = tileSize_->value();
    const plynth::SurfaceUv* now = plynth::findSurfaceUv(document_.plan(), name);
    if (now != nullptr && *now == placement)
        return;
    if (now == nullptr && plynth::surfaceUvIsEmpty(placement))
        return;
    if (!controller_.run(std::make_unique<plynth::SetSurfaceUvCommand>(name, placement)).ok())
        refresh();
}

// Takes the chosen surface's placement off.
void SurfaceUvGroup::reset()
{
    const std::string name = slot();
    if (name.empty() || plynth::findSurfaceUv(document_.plan(), name) == nullptr)
        return;
    controller_.run(std::make_unique<plynth::SetSurfaceUvCommand>(name, std::nullopt));
    refresh();
}

// Fills the rows from the placement of the chosen surface.
void SurfaceUvGroup::refresh()
{
    const std::string name = slot();
    if (name.empty())
        return;
    refreshing_ = true;
    slotName_->setText(fromCore(name));
    const plynth::SurfaceUv* placement = plynth::findSurfaceUv(document_.plan(), name);
    setSpin(offsetU_, placement ? placement->offsetU : 0.0);
    setSpin(offsetV_, placement ? placement->offsetV : 0.0);
    setSpin(rotation_, placement ? placement->rotation : 0.0);
    setSpin(tileSize_, placement && placement->tileSize ? *placement->tileSize : 0.0);
    refreshing_ = false;
}

}
