#include "WallView.h"

#include "catalog/LibraryHost.h"
#include "document/Selection.h"
#include "theme/ElideLabel.h"
#include "theme/Icons.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"
#include "wallview/WallFaceView.h"
#include "wallview/WallViewData.h"
#include "widgets/EmptyState.h"

#include <plynth/core/Document.h>
#include <plynth/core/Items.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/commands/FacadeCommands.h>

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QStackedLayout>
#include <QVBoxLayout>

#include <memory>
#include <optional>
#include <string>

namespace plynth::app {

namespace {

// A plain label in a text role, optionally in the quiet hint colour.
QLabel* headerLabel(QWidget* parent, TextRole role, bool quiet)
{
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    Theme::instance().setText(label, role);
    if (quiet)
        Theme::setRole(label, Role::Hint);
    return label;
}

// A measure in mono with its word after it in the quiet colour, such as "4.20 m" and "long".
QHBoxLayout* measure(QWidget* parent, QLabel*& value, const QString& word, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* pair = new QHBoxLayout();
    pair->setSpacing(t.unit());
    value = headerLabel(parent, TextRole::Mono, false);
    value->setToolTip(tip);
    QLabel* words = headerLabel(parent, TextRole::Small, true);
    words->setText(word);
    words->setToolTip(tip);
    pair->addWidget(value);
    pair->addWidget(words);
    return pair;
}

}

// Builds the toolbar with the wall's name, size and side, Add cladding and Flip, then the face, or the empty
// state when nothing on the plan has a face to show.
WallView::WallView(plynth::Document& document, Selection& selection, ToolController& controller, QWidget* parent)
    : QWidget(parent), document_(document), selection_(selection), controller_(controller)
{
    const Theme& t = Theme::instance();
    setMinimumHeight(t.wallViewMinHeight());

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    header_ = new QWidget(this);
    header_->setAttribute(Qt::WA_StyledBackground);
    Theme::setRole(header_, Role::Toolbar);
    header_->setFixedHeight(t.rowHeight() + 2 * t.unit());
    auto* row = new QHBoxLayout(header_);
    row->setContentsMargins(t.panelPadding(), 0, t.gapTight(), 0);
    row->setSpacing(t.gapWide());

    title_ = new ElideLabel(header_);
    t.setText(title_, TextRole::Label);
    title_->setToolTip(tr("The wall shown"));
    row->addWidget(title_);
    row->addLayout(measure(header_, length_, tr("long"), tr("Length of the wall along its centre line")));
    row->addLayout(measure(header_, height_, tr("high"), tr("Height of the wall")));
    sideLabel_ = new ElideLabel(header_);
    t.setText(sideLabel_, TextRole::Small);
    Theme::setRole(sideLabel_, Role::Hint);
    sideLabel_->setToolTip(tr("Which side of the wall the picture shows"));
    row->addWidget(sideLabel_, 1);

    claddingButton_ = new QPushButton(tr("Add cladding"), header_);
    claddingButton_->setIcon(icon("plus"));
    claddingButton_->setToolTip(tr("Cover the widest free stretch of this face with cladding, such as wood battens or "
                                   "metal panels. Drag a zone to move it and drag its edges to resize it."));
    Theme::setRole(claddingButton_, Role::Secondary);
    // Tab reaches the toolbar, but a click leaves the keyboard with the plan, where F flips.
    claddingButton_->setFocusPolicy(Qt::TabFocus);
    flipButton_ = new QPushButton(tr("Flip"), header_);
    flipButton_->setToolTip(tr("See the other side of the wall (F)"));
    Theme::setRole(flipButton_, Role::Ghost);
    flipButton_->setFocusPolicy(Qt::TabFocus);
    row->addWidget(claddingButton_);
    row->addWidget(flipButton_);
    column->addWidget(header_);

    auto* rule = new QFrame(this);
    rule->setFixedHeight(1);
    Theme::setRole(rule, Role::Divider);
    column->addWidget(rule);

    auto* body = new QWidget(this);
    stack_ = new QStackedLayout(body);
    face_ = new WallFaceView(&controller_, body);
    stack_->addWidget(face_);
    empty_ = new EmptyState("wall", tr("Select a wall, an opening or a wall item to see its face here."), body);
    stack_->addWidget(empty_);
    column->addWidget(body, 1);

    connect(flipButton_, &QPushButton::clicked, this, &WallView::flip);
    connect(claddingButton_, &QPushButton::clicked, this, &WallView::addCladding);
    connect(&selection_, &Selection::changed, this, &WallView::refresh);
    if (LibraryHost* library = controller_.library()) {
        connect(library, &LibraryHost::generatorsChanged, this, &WallView::refresh);
        connect(library, &LibraryHost::materialsChanged, this, &WallView::refresh);
    }
    refresh();
}

// Paints the Panel background behind the header.
void WallView::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), Theme::instance().panel());
}

// Chooses the side the face is seen from and redraws.
void WallView::setSide(plynth::WallSide side)
{
    side_ = side;
    refresh();
}

// Shows the other side of the wall.
void WallView::flip()
{
    side_ = plynth::otherSide(side_);
    refresh();
}

// Adds a zone over the widest free stretch of the face shown, with the outside material or the library's first.
void WallView::addCladding()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Wall* wall = floor ? plynth::findWall(*floor, face_->data().wallId.toStdString()) : nullptr;
    if (wall == nullptr || document_.isReadOnly())
        return;
    const LibraryHost* library = controller_.library();
    const std::optional<std::string> material = startingCladdingMaterial(
        document_.project(), *wall, library != nullptr ? library->materialCatalog() : nullptr);
    if (!material.has_value()) {
        controller_.showMessage(tr("Cladding needs a material. Open the setup check to choose a library with materials."));
        return;
    }
    const std::optional<plynth::CladdingZone> zone = freeCladdingZone(*floor, *wall, side_, *material);
    if (!zone.has_value()) {
        controller_.showMessage(tr("This face has no free stretch left for another cladding zone."));
        return;
    }
    auto command = std::make_unique<plynth::AddCladdingCommand>(wall->id, *zone);
    const plynth::AddCladdingCommand* raw = command.get();
    if (controller_.run(std::move(command)).ok())
        selection_.set(SelectionKind::Cladding, QString::fromStdString(raw->newCladdingId()));
}

// Finds the wall to show from the selection, works out the side, and redraws the header and the face.
void WallView::refresh()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Wall* wall = nullptr;
    QString selectedOpening;
    QString selectedItem;
    QString selectedCladding;
    if (floor != nullptr) {
        const std::string id = selection_.id().toStdString();
        if (selection_.kind() == SelectionKind::Wall) {
            wall = plynth::findWall(*floor, id);
        } else if (selection_.kind() == SelectionKind::Cladding) {
            const plynth::Wall* holder = nullptr;
            if (const plynth::CladdingZone* zone = plynth::findCladding(*floor, id, &holder)) {
                wall = holder;
                selectedCladding = selection_.id();
                // A newly selected zone shows its own face. Flip still works while it stays selected.
                if (sideZone_ != selectedCladding || zoneSide_ != zone->side) {
                    sideZone_ = selectedCladding;
                    zoneSide_ = zone->side;
                    sideWall_ = wall->id;
                    side_ = zone->side;
                }
            }
        } else if (selection_.kind() == SelectionKind::Opening) {
            if (const plynth::Opening* opening = plynth::findOpening(*floor, id)) {
                wall = plynth::findWall(*floor, opening->wall);
                selectedOpening = selection_.id();
            }
        } else if (selection_.kind() == SelectionKind::Item) {
            if (const plynth::Item* item = plynth::findItem(*floor, id)) {
                if (item->wall)
                    wall = plynth::findWall(*floor, *item->wall);
                selectedItem = selection_.id();
                if (wall != nullptr && wall->id != sideWall_) {
                    const plynth::WallItemSpot spot = plynth::wallItemSpot(*floor, *item);
                    if (spot.valid) {
                        sideWall_ = wall->id;
                        side_ = spot.side;
                    }
                }
            }
        }
    }

    if (selectedCladding.isEmpty())
        sideZone_.clear();
    const bool had = hasTarget_;
    hasTarget_ = wall != nullptr;
    header_->setVisible(hasTarget_);
    stack_->setCurrentWidget(hasTarget_ ? static_cast<QWidget*>(face_) : static_cast<QWidget*>(empty_));
    if (!hasTarget_) {
        face_->setData(WallViewData{});
        if (had)
            emit targetChanged(false);
        return;
    }

    if (wall->id != sideWall_) {
        sideWall_ = wall->id;
        side_ = plynth::WallSide::Right;
        if (selection_.clickAt().has_value())
            side_ = plynth::wallSideOf(*floor, *wall,
                                       plynth::Vec2{selection_.clickAt()->x(), selection_.clickAt()->y()});
    }

    const LibraryHost* library = controller_.library();
    const WallViewData view =
        buildWallViewData(*floor, *wall, side_, selectedOpening, selectedItem, controller_.catalog(),
                          library != nullptr ? &library->generators() : nullptr,
                          library != nullptr ? library->addonCache() : std::optional<plynth::AddonCache>{},
                          selectedCladding, library != nullptr ? library->materialCatalog() : nullptr);
    claddingButton_->setEnabled(!document_.isReadOnly());
    face_->setData(view);
    QString titleText = tr("Wall %1").arg(view.wallId);
    if (wall->lean != 0.0 && wall->batter != 0.0)
        titleText += tr(" (leans %1 deg, batter %2 m)").arg(wall->lean, 0, 'f', 1).arg(wall->batter, 0, 'f', 2);
    else if (wall->lean != 0.0)
        titleText += tr(" (leans %1 deg)").arg(wall->lean, 0, 'f', 1);
    else if (wall->batter != 0.0)
        titleText += tr(" (batter %1 m)").arg(wall->batter, 0, 'f', 2);
    title_->setText(titleText);
    length_->setText(tr("%1 m").arg(view.length, 0, 'f', 2));
    height_->setText(tr("%1 m").arg(view.height, 0, 'f', 2));
    sideLabel_->setText(side_ == plynth::WallSide::Right ? tr("seen from the right") : tr("seen from the left"));
    if (!had)
        emit targetChanged(true);
}

}
