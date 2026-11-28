#include "SlatScreenGroup.h"

#include "canvas/OverlayBuilder.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/SlatScreens.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/commands/SlatScreenCommands.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>

#include <algorithm>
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

// Adds a row with a metre spin box that sends its value only when an edit is finished.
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

// Adds a check box in the right column.
QCheckBox* addCheck(QGridLayout* grid, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* box = new QCheckBox(text, grid->parentWidget());
    box->setFont(t.uiFont(t.sizeNormal()));
    box->setStyle(t.controlStyle());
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

}

// Adds the rows of the group and connects each one to an edit of the selected screen.
SlatScreenGroup::SlatScreenGroup(plynth::Document& document, ToolController& controller, Selection& selection,
                                 QGridLayout* grid, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection)
{
    const Theme& t = Theme::instance();
    addTitle(grid, tr("Slat screen"));
    id_ = addValue(grid, tr("Id"), tr("The id of this screen. The build names its part after it."));
    wall_ = addValue(grid, tr("Wall"), tr("The wall the screen stands in front of."));
    side_ = addCombo(grid, tr("Side"),
                     tr("The face of the wall the screen stands on, seen from the wall's first point toward its second."));
    side_->addItem(tr("Left"), QStringLiteral("left"));
    side_->addItem(tr("Right"), QStringLiteral("right"));
    wholeLength_ = addCheck(grid, tr("Whole wall"), tr("Cover the wall from its start to its end."));
    start_ = addSpin(grid, tr("Start"), 0.0, 1000.0, tr("Where the screen starts along the wall."));
    end_ = addSpin(grid, tr("End"), 0.0, 1000.0, tr("Where the screen ends along the wall."));
    offset_ = addSpin(grid, tr("Offset"), 0.0, plynth::kMaxSlatOffset,
                      tr("The gap between the wall face and the back of the slats."));
    bottom_ = addSpin(grid, tr("Bottom"), 0.0, 20.0, tr("Height of the bottom of the slats above the floor."));
    wallHeight_ = addCheck(grid, tr("Up to wall height"), tr("Run the slats up to the top of the wall."));
    top_ = addSpin(grid, tr("Top"), 0.0, 20.0, tr("Height of the top of the slats above the floor."));

    addTitle(grid, tr("Slats"));
    direction_ = addCombo(grid, tr("Direction"), tr("Slats stand upright or lie level."));
    direction_->addItem(tr("Vertical"), QStringLiteral("vertical"));
    direction_->addItem(tr("Horizontal"), QStringLiteral("horizontal"));
    slatWidth_ = addSpin(grid, tr("Slat width"), 0.01, 0.5, tr("Width of each slat across the screen."));
    slatDepth_ = addSpin(grid, tr("Slat depth"), 0.01, 0.5, tr("How far each slat stands out from the wall."));
    gap_ = addSpin(grid, tr("Gap"), 0.005, 1.0, tr("The space between slats."));
    count_ = addValue(grid, tr("Slats"), tr("How many slats fit. They are centred in the range."));

    addTitle(grid, tr("Materials"));
    material_ = addValue(grid, tr("Slats"),
                         tr("The material of the slats. Without one, the project default for decks shows, a timber look."),
                         false);

    problems_ = new QLabel(grid->parentWidget());
    problems_->setTextFormat(Qt::PlainText);
    problems_->setFont(t.uiFont(t.sizeSmall()));
    problems_->setWordWrap(true);
    problems_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    grid->addWidget(problems_, grid->rowCount(), 0, 1, 2);

    editors_ = {side_, wholeLength_, start_, end_, offset_, bottom_, wallHeight_, top_, direction_, slatWidth_, slatDepth_, gap_};
    for (QDoubleSpinBox* spin : {start_, end_, offset_, bottom_, top_, slatWidth_, slatDepth_, gap_}) {
        spin->installEventFilter(this);
        if (auto* text = spin->findChild<QLineEdit*>())
            text->installEventFilter(this);
    }

    connect(side_, &QComboBox::activated, this, [this](int index) {
        const auto side = plynth::wallSideFromName(side_->itemData(index).toString().toStdString());
        edit([side](plynth::SlatScreen& s) { s.side = side.value_or(s.side); }, false);
    });
    connect(direction_, &QComboBox::activated, this, [this](int index) {
        const std::string value = direction_->itemData(index).toString().toStdString();
        edit([value](plynth::SlatScreen& s) { s.direction = value; }, false);
    });
    connect(wholeLength_, &QCheckBox::clicked, this, [this](bool on) {
        edit(
            [on](plynth::SlatScreen& s) {
                if (on) {
                    s.start.reset();
                    s.end.reset();
                } else {
                    s.start = 0.0;
                }
            },
            false);
    });
    connect(wallHeight_, &QCheckBox::clicked, this, [this](bool on) {
        edit(
            [on, this](plynth::SlatScreen& s) {
                if (on)
                    s.top.reset();
                else
                    s.top = std::max(top_->value(), s.bottom + 0.05);
            },
            false);
    });
    connect(start_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::SlatScreen& s) { s.start = v; }, true); });
    connect(end_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::SlatScreen& s) { s.end = v; }, true); });
    connect(offset_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::SlatScreen& s) { s.offset = v; }, true); });
    connect(bottom_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::SlatScreen& s) { s.bottom = v; }, true); });
    connect(top_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::SlatScreen& s) { s.top = v; }, true); });
    connect(slatWidth_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::SlatScreen& s) { s.slatWidth = v; }, true); });
    connect(slatDepth_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::SlatScreen& s) { s.slatDepth = v; }, true); });
    connect(gap_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::SlatScreen& s) { s.gap = v; }, true); });
}

// A new visit to a box starts a new undo step.
bool SlatScreenGroup::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::FocusIn)
        key_ = controller_.nextMergeKey();
    return QObject::eventFilter(watched, event);
}

// The screen the selection names on the shown floor, or null.
const plynth::SlatScreen* SlatScreenGroup::selected() const
{
    if (selection_.kind() != SelectionKind::SlatScreen)
        return nullptr;
    const plynth::Floor* floor = controller_.floor();
    return floor ? plynth::findSlatScreen(*floor, selection_.id().toStdString()) : nullptr;
}

// Runs SetSlatScreenCommand with the selected screen after a change. Edits from one visit to a box merge into one
// undo step. The rows go back to the real values on a refusal.
void SlatScreenGroup::edit(const std::function<void(plynth::SlatScreen&)>& change, bool merge)
{
    if (refreshing_)
        return;
    const plynth::SlatScreen* screen = selected();
    if (screen == nullptr)
        return;
    plynth::SlatScreen values = *screen;
    change(values);
    if (values == *screen)
        return;
    if (merge && key_ == 0)
        key_ = controller_.nextMergeKey();
    const plynth::Id id = screen->id;
    if (!controller_.run(std::make_unique<plynth::SetSlatScreenCommand>(id, values, merge ? key_ : 0)).ok())
        refresh();
}

// Fills the rows from the selected screen.
void SlatScreenGroup::refresh()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::SlatScreen* screen = selected();
    if (floor == nullptr || screen == nullptr)
        return;
    refreshing_ = true;
    id_->setText(fromCore(screen->id));
    wall_->setText(fromCore(screen->wall));
    {
        const QSignalBlocker blocker(side_);
        side_->setCurrentIndex(std::max(0, side_->findData(fromCore(std::string(plynth::wallSideName(screen->side))))));
    }
    {
        const QSignalBlocker blocker(direction_);
        direction_->setCurrentIndex(std::max(0, direction_->findData(fromCore(screen->direction))));
    }
    const plynth::Wall* wall = plynth::findWall(*floor, screen->wall);
    const double length = wall ? plynth::wallLength(*floor, *wall) : 0.0;
    const double height = wall ? plynth::wallHeight(*floor, *wall) : 0.0;
    const bool whole = !screen->start && !screen->end;
    {
        const QSignalBlocker a(wholeLength_);
        wholeLength_->setChecked(whole);
        const QSignalBlocker b(wallHeight_);
        wallHeight_->setChecked(!screen->top);
    }
    setSpin(start_, screen->start.value_or(0.0));
    setSpin(end_, screen->end.value_or(length));
    start_->setEnabled(!whole);
    end_->setEnabled(!whole);
    setSpin(offset_, screen->offset);
    setSpin(bottom_, screen->bottom);
    setSpin(top_, screen->top.value_or(height));
    top_->setEnabled(screen->top.has_value());
    setSpin(slatWidth_, screen->slatWidth);
    setSpin(slatDepth_, screen->slatDepth);
    setSpin(gap_, screen->gap);
    const plynth::SlatLayout layout = plynth::layoutSlats(*screen, length, height);
    count_->setText(QString::number(layout.slats.size()));
    material_->setText(screen->material ? fromCore(*screen->material) : tr("Project default"));
    const OverlaySlatScreen shown = makeOverlaySlatScreen(*floor, *screen, 1.0);
    const QStringList lines = shown.tip.split(QLatin1Char('\n')).mid(1);
    problems_->setText(lines.join(QLatin1Char('\n')));
    problems_->setVisible(!lines.isEmpty());
    refreshing_ = false;
}

}
