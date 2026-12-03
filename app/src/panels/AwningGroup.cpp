#include "AwningGroup.h"

#include "canvas/OverlayBuilder.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/Awnings.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/commands/AwningCommands.h>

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
QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& text, double min, double max, const QString& tip,
                        const QString& suffix = QObject::tr(" m"))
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

// Adds the rows of the group and connects each one to an edit of the selected awning.
AwningGroup::AwningGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                         QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection)
{
    const Theme& t = Theme::instance();
    addTitle(grid, tr("Awning"));
    id_ = addValue(grid, tr("Id"), tr("The id of this awning. The build names its part after it."));
    wall_ = addValue(grid, tr("Wall"), tr("The wall the awning is fixed to."));
    side_ = addCombo(grid, tr("Side"),
                     tr("The face of the wall the awning stands on, seen from the wall's first point toward its second."));
    side_->addItem(tr("Left"), QStringLiteral("left"));
    side_->addItem(tr("Right"), QStringLiteral("right"));
    wholeLength_ = addCheck(grid, tr("Whole wall"), tr("Cover the wall from its start to its end."));
    start_ = addSpin(grid, tr("Start"), 0.0, 1000.0, tr("Where the awning starts along the wall."));
    end_ = addSpin(grid, tr("End"), 0.0, 1000.0, tr("Where the awning ends along the wall."));

    addTitle(grid, tr("Shape"));
    style_ = addCombo(grid, tr("Style"), tr("The kind of awning."));
    for (const plynth::AwningStyle* style : plynth::allAwningStyles())
        style_->addItem(fromCore(std::string(style->name())), fromCore(std::string(style->id())));
    height_ = addSpin(grid, tr("Height"), plynth::kMinAwningHeight, plynth::kMaxAwningHeight,
                      tr("Where the awning meets the wall, above the floor."));
    projection_ = addSpin(grid, tr("Projection"), plynth::kMinAwningProjection, plynth::kMaxAwningProjection,
                          tr("How far the awning stands out from the wall."));
    pitch_ = addSpin(grid, tr("Pitch"), 0.0, plynth::kMaxAwningPitch, tr("How steeply the awning falls toward the front."),
                     QObject::tr(" deg"));
    valance_ = addSpin(grid, tr("Valance"), 0.0, plynth::kMaxAwningValance,
                       tr("The depth of the strip that hangs from the front edge. Zero for none."));

    addTitle(grid, tr("Materials"));
    material_ = addValue(grid, tr("Cloth"), tr("The material of the cloth. Without one, a neutral red shows."), false);
    frameMaterial_ = addValue(grid, tr("Frame"), tr("The material of the frame. Without one, the project's frame default shows."), false);

    problems_ = new QLabel(grid->parentWidget());
    problems_->setTextFormat(Qt::PlainText);
    problems_->setFont(t.uiFont(t.sizeSmall()));
    problems_->setWordWrap(true);
    problems_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    grid->addWidget(problems_, grid->rowCount(), 0, 1, 2);

    editors_ = {side_, wholeLength_, start_, end_, style_, height_, projection_, pitch_, valance_};
    for (QDoubleSpinBox* spin : {start_, end_, height_, projection_, pitch_, valance_}) {
        spin->installEventFilter(this);
        if (auto* text = spin->findChild<QLineEdit*>())
            text->installEventFilter(this);
    }

    connect(side_, &QComboBox::activated, this, [this](int index) {
        const auto side = plynth::wallSideFromName(side_->itemData(index).toString().toStdString());
        edit([side](plynth::Awning& a) { a.side = side.value_or(a.side); }, false);
    });
    connect(style_, &QComboBox::activated, this, [this](int index) {
        const std::string value = style_->itemData(index).toString().toStdString();
        edit([value](plynth::Awning& a) { a.style = value; }, false);
    });
    connect(wholeLength_, &QCheckBox::clicked, this, [this](bool on) {
        edit(
            [on](plynth::Awning& a) {
                if (on) {
                    a.start.reset();
                    a.end.reset();
                } else {
                    a.start = 0.0;
                }
            },
            false);
    });
    connect(start_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Awning& a) { a.start = v; }, true); });
    connect(end_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Awning& a) { a.end = v; }, true); });
    connect(height_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Awning& a) { a.height = v; }, true); });
    connect(projection_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { edit([v](plynth::Awning& a) { a.projection = v; }, true); });
    connect(pitch_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Awning& a) { a.pitch = v; }, true); });
    connect(valance_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Awning& a) { a.valance = v; }, true); });
}

// A new visit to a box starts a new undo step.
bool AwningGroup::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::FocusIn)
        key_ = controller_.nextMergeKey();
    return QObject::eventFilter(watched, event);
}

// The awning the selection names on the shown floor, or null.
const plynth::Awning* AwningGroup::selected() const
{
    if (selection_.kind() != SelectionKind::Awning)
        return nullptr;
    const plynth::Floor* floor = controller_.floor();
    return floor ? plynth::findAwning(*floor, selection_.id().toStdString()) : nullptr;
}

// Runs SetAwningCommand with the selected awning after a change. Edits from one visit to a box merge into one undo
// step. The rows go back to the real values on a refusal.
void AwningGroup::edit(const std::function<void(plynth::Awning&)>& change, bool merge)
{
    if (refreshing_)
        return;
    const plynth::Awning* awning = selected();
    if (awning == nullptr)
        return;
    plynth::Awning values = *awning;
    change(values);
    if (values == *awning)
        return;
    if (merge && key_ == 0)
        key_ = controller_.nextMergeKey();
    const plynth::Id id = awning->id;
    if (!controller_.run(std::make_unique<plynth::SetAwningCommand>(id, values, merge ? key_ : 0)).ok())
        refresh();
}

// Fills the rows from the selected awning.
void AwningGroup::refresh()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Awning* awning = selected();
    if (floor == nullptr || awning == nullptr)
        return;
    refreshing_ = true;
    id_->setText(fromCore(awning->id));
    wall_->setText(fromCore(awning->wall));
    {
        const QSignalBlocker blocker(side_);
        side_->setCurrentIndex(std::max(0, side_->findData(fromCore(std::string(plynth::wallSideName(awning->side))))));
    }
    {
        const QSignalBlocker blocker(style_);
        style_->setCurrentIndex(std::max(0, style_->findData(fromCore(awning->style))));
    }
    const plynth::Wall* wall = plynth::findWall(*floor, awning->wall);
    const double length = wall ? plynth::wallLength(*floor, *wall) : 0.0;
    const bool whole = !awning->start && !awning->end;
    {
        const QSignalBlocker a(wholeLength_);
        wholeLength_->setChecked(whole);
    }
    setSpin(start_, awning->start.value_or(0.0));
    setSpin(end_, awning->end.value_or(length));
    start_->setEnabled(!whole);
    end_->setEnabled(!whole);
    setSpin(height_, awning->height);
    setSpin(projection_, awning->projection);
    setSpin(pitch_, awning->pitch);
    setSpin(valance_, awning->valance);
    material_->setText(awning->material ? fromCore(*awning->material) : tr("Neutral red"));
    frameMaterial_->setText(awning->frameMaterial ? fromCore(*awning->frameMaterial) : tr("Project default"));
    const OverlayAwning shown = makeOverlayAwning(*floor, *awning, 1.0);
    const QStringList lines = shown.tip.split(QLatin1Char('\n')).mid(1);
    problems_->setText(lines.join(QLatin1Char('\n')));
    problems_->setVisible(!lines.isEmpty());
    refreshing_ = false;
}

}
