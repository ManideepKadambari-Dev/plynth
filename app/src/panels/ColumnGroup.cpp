#include "ColumnGroup.h"

#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Columns.h>
#include <plynth/core/Document.h>
#include <plynth/core/commands/ColumnCommands.h>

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

// Adds a row with a spin box that sends its value only when an edit is finished.
QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& text, double min, double max, const QString& suffix,
                        const QString& tip)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip);
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setDecimals(3);
    spin->setRange(min, max);
    spin->setSingleStep(0.01);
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

// Adds the rows of the group and connects each one to an edit of the selected column.
ColumnGroup::ColumnGroup(plynth::Document& document, ToolController& controller, Selection& selection,
                         QGridLayout* grid, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection)
{
    const Theme& t = Theme::instance();
    const QString metres = tr(" m");
    addTitle(grid, tr("Column"));
    id_ = addValue(grid, tr("Id"), tr("The id of this column. The build names its part after it."));
    x_ = addSpin(grid, tr("X"), -10000.0, 10000.0, metres, tr("Place of the column across the plan."));
    y_ = addSpin(grid, tr("Y"), -10000.0, 10000.0, metres, tr("Place of the column down the plan."));
    shape_ = addCombo(grid, tr("Shape"), tr("The cross section of the shaft."));
    for (const plynth::ColumnShape* shape : plynth::allColumnShapes())
        shape_->addItem(fromCore(std::string(shape->name())), fromCore(std::string(shape->id())));
    width_ = addSpin(grid, tr("Width"), plynth::kMinColumnWidth, plynth::kMaxColumnWidth, metres,
                     tr("Diameter or side of the shaft at the foot."));
    narrows_ = addCheck(grid, tr("Own top width"), tr("Give the top a width of its own, so the column narrows or widens."));
    topWidth_ = addSpin(grid, tr("Top width"), plynth::kMinColumnWidth, plynth::kMaxColumnWidth, metres,
                        tr("Diameter or side of the shaft at the top."));
    ceilingHeight_ = addCheck(grid, tr("Up to ceiling height"), tr("Run the column up to the ceiling height of the floor."));
    height_ = addSpin(grid, tr("Height"), 0.1, plynth::kMaxColumnHeight, metres, tr("Height of the column above the floor."));
    base_ = addSpin(grid, tr("Base"), 0.0, plynth::kMaxColumnBlock, metres,
                    tr("Height of a square plinth block at the foot. 0 for none."));
    capital_ = addSpin(grid, tr("Capital"), 0.0, plynth::kMaxColumnBlock, metres,
                       tr("Height of a square capital block at the top. 0 for none."));
    rotation_ = addSpin(grid, tr("Turn"), -360.0, 360.0, tr(" deg"), tr("Turn of the column, in degrees."));
    rotation_->setSingleStep(5.0);

    addTitle(grid, tr("Materials"));
    material_ = addValue(grid, tr("Column"),
                         tr("The material of the column. Without one, the project default for outside walls shows."), false);

    problems_ = new QLabel(grid->parentWidget());
    problems_->setTextFormat(Qt::PlainText);
    problems_->setFont(t.uiFont(t.sizeSmall()));
    problems_->setWordWrap(true);
    problems_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    grid->addWidget(problems_, grid->rowCount(), 0, 1, 2);

    editors_ = {x_, y_, shape_, width_, narrows_, topWidth_, ceilingHeight_, height_, base_, capital_, rotation_};
    for (QDoubleSpinBox* spin : {x_, y_, width_, topWidth_, height_, base_, capital_, rotation_}) {
        spin->installEventFilter(this);
        if (auto* text = spin->findChild<QLineEdit*>())
            text->installEventFilter(this);
    }

    connect(shape_, &QComboBox::activated, this, [this](int index) {
        const std::string value = shape_->itemData(index).toString().toStdString();
        edit([value](plynth::Column& c) { c.shape = value; }, false);
    });
    connect(narrows_, &QCheckBox::clicked, this, [this](bool on) {
        edit(
            [on, this](plynth::Column& c) {
                if (on)
                    c.topWidth = topWidth_->value();
                else
                    c.topWidth.reset();
            },
            false);
    });
    connect(ceilingHeight_, &QCheckBox::clicked, this, [this](bool on) {
        edit(
            [on, this](plynth::Column& c) {
                if (on)
                    c.height.reset();
                else
                    c.height = height_->value();
            },
            false);
    });
    connect(x_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Column& c) { c.x = v; }, true); });
    connect(y_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Column& c) { c.y = v; }, true); });
    connect(width_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Column& c) { c.width = v; }, true); });
    connect(topWidth_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Column& c) { c.topWidth = v; }, true); });
    connect(height_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Column& c) { c.height = v; }, true); });
    connect(base_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Column& c) { c.base = v; }, true); });
    connect(capital_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Column& c) { c.capital = v; }, true); });
    connect(rotation_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Column& c) { c.rotation = v; }, true); });
}

// A new visit to a box starts a new undo step.
bool ColumnGroup::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::FocusIn)
        key_ = controller_.nextMergeKey();
    return QObject::eventFilter(watched, event);
}

// The column the selection names on the shown floor, or null.
const plynth::Column* ColumnGroup::selected() const
{
    if (selection_.kind() != SelectionKind::Column)
        return nullptr;
    const plynth::Floor* floor = controller_.floor();
    return floor ? plynth::findColumn(*floor, selection_.id().toStdString()) : nullptr;
}

// Runs SetColumnCommand with the selected column after a change. Edits from one visit to a box merge into one undo
// step. The rows go back to the real values on a refusal.
void ColumnGroup::edit(const std::function<void(plynth::Column&)>& change, bool merge)
{
    if (refreshing_)
        return;
    const plynth::Column* column = selected();
    if (column == nullptr)
        return;
    plynth::Column values = *column;
    change(values);
    if (values == *column)
        return;
    if (merge && key_ == 0)
        key_ = controller_.nextMergeKey();
    const plynth::Id id = column->id;
    if (!controller_.run(std::make_unique<plynth::SetColumnCommand>(id, values, merge ? key_ : 0)).ok())
        refresh();
}

// Fills the rows from the selected column.
void ColumnGroup::refresh()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Column* column = selected();
    if (floor == nullptr || column == nullptr)
        return;
    refreshing_ = true;
    id_->setText(fromCore(column->id));
    setSpin(x_, column->x);
    setSpin(y_, column->y);
    {
        const QSignalBlocker blocker(shape_);
        shape_->setCurrentIndex(std::max(0, shape_->findData(fromCore(column->shape))));
    }
    setSpin(width_, column->width);
    {
        const QSignalBlocker a(narrows_);
        narrows_->setChecked(column->topWidth.has_value());
        const QSignalBlocker b(ceilingHeight_);
        ceilingHeight_->setChecked(!column->height);
    }
    setSpin(topWidth_, column->topWidth.value_or(column->width));
    topWidth_->setEnabled(column->topWidth.has_value());
    setSpin(height_, plynth::columnHeight(*floor, *column));
    height_->setEnabled(column->height.has_value());
    setSpin(base_, column->base);
    setSpin(capital_, column->capital);
    setSpin(rotation_, column->rotation);
    material_->setText(column->material ? fromCore(*column->material) : tr("Project default"));
    QStringList lines;
    for (const plynth::BuildProblem& problem : plynth::columnProblems(*floor))
        if (problem.object == column->id)
            lines << fromCore(problem.message);
    problems_->setText(lines.join(QLatin1Char('\n')));
    problems_->setVisible(!lines.isEmpty());
    refreshing_ = false;
}

}
