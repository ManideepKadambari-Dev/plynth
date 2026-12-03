#include "PergolaGroup.h"

#include "canvas/OverlayBuilder.h"
#include "document/Selection.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Columns.h>
#include <plynth/core/Document.h>
#include <plynth/core/Pergolas.h>
#include <plynth/core/commands/PergolaCommands.h>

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

// Adds the rows of the group and connects each one to an edit of the selected pergola.
PergolaGroup::PergolaGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                           QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection)
{
    const Theme& t = Theme::instance();
    const QString metres = tr(" m");
    addTitle(grid, tr("Pergola"));
    id_ = addValue(grid, tr("Id"), tr("The id of this pergola. The build names its part after it."));
    height_ = addSpin(grid, tr("Height"), plynth::kMinPergolaHeight, plynth::kMaxPergolaHeight, metres,
                      tr("Height of the underside of the beams above the floor."));
    autoDirection_ = addCheck(grid, tr("Automatic direction"), tr("Run the rafters across the longest edge, so they span the short way."));
    direction_ = addSpin(grid, tr("Direction"), 0.0, 179.999, tr(" deg"), tr("The way the rafters run on the plan, in degrees."));
    direction_->setSingleStep(1.0);
    counts_ = addValue(grid, tr("Parts"), tr("How many posts, rafters and battens the build makes."));

    addTitle(grid, tr("Posts"));
    postShape_ = addCombo(grid, tr("Shape"), tr("The cross section of the posts, a column shape."));
    for (const plynth::ColumnShape* shape : plynth::allColumnShapes())
        postShape_->addItem(fromCore(std::string(shape->name())), fromCore(std::string(shape->id())));
    postWidth_ = addSpin(grid, tr("Width"), plynth::kMinColumnWidth, plynth::kMaxColumnWidth, metres, tr("Width of a post."));
    postSpacing_ = addSpin(grid, tr("Spacing"), plynth::kMinPergolaPostSpacing, plynth::kMaxPergolaPostSpacing, metres,
                           tr("Most distance between posts along a free edge. An edge against a wall has no posts."));

    addTitle(grid, tr("Beams"));
    beamDepth_ = addSpin(grid, tr("Depth"), plynth::kMinBeamSize, plynth::kMaxBeamSize, metres, tr("Depth of the beams along the outline."));
    beamWidth_ = addSpin(grid, tr("Width"), plynth::kMinBeamSize, plynth::kMaxBeamSize, metres, tr("Width of the beams along the outline."));

    addTitle(grid, tr("Rafters"));
    rafterDepth_ = addSpin(grid, tr("Depth"), plynth::kMinRafterSize, plynth::kMaxRafterSize, metres, tr("Depth of each rafter."));
    rafterWidth_ = addSpin(grid, tr("Width"), plynth::kMinRafterSize, plynth::kMaxRafterSize, metres, tr("Width of each rafter."));
    rafterSpacing_ = addSpin(grid, tr("Spacing"), plynth::kMinRafterSpacing, plynth::kMaxRafterSpacing, metres,
                             tr("Most distance between rafter centres."));
    covering_ = addCombo(grid, tr("Covering"), tr("What lies on top of the rafters: nothing, slats laid across them, or a pane of glass."));
    covering_->addItem(tr("None"), QStringLiteral(""));
    covering_->addItem(tr("Slats"), QStringLiteral("slats"));
    covering_->addItem(tr("Glass"), QStringLiteral("glass"));
    slatSpacing_ = addSpin(grid, tr("Batten gap"), 0.0, plynth::kMaxRafterSpacing, metres,
                           tr("The gap between battens laid across the rafters. 0 for no battens."));

    addTitle(grid, tr("Materials"));
    material_ = addValue(grid, tr("Frame"), tr("The material of the beams, rafters and battens. Without one, the project default for decks shows."), false);
    postMaterial_ = addValue(grid, tr("Posts"), tr("The material of the posts. Without one, they match the frame."), false);

    problems_ = new QLabel(grid->parentWidget());
    problems_->setTextFormat(Qt::PlainText);
    problems_->setFont(t.uiFont(t.sizeSmall()));
    problems_->setWordWrap(true);
    problems_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    grid->addWidget(problems_, grid->rowCount(), 0, 1, 2);

    editors_ = {height_,     autoDirection_, direction_,   postShape_,    postWidth_,   postSpacing_,
                beamDepth_,  beamWidth_,     rafterDepth_, rafterWidth_,  rafterSpacing_, covering_, slatSpacing_};
    for (QDoubleSpinBox* spin : {height_, direction_, postWidth_, postSpacing_, beamDepth_, beamWidth_, rafterDepth_,
                                 rafterWidth_, rafterSpacing_, slatSpacing_}) {
        spin->installEventFilter(this);
        if (auto* text = spin->findChild<QLineEdit*>())
            text->installEventFilter(this);
    }

    connect(postShape_, &QComboBox::activated, this, [this](int index) {
        const std::string value = postShape_->itemData(index).toString().toStdString();
        edit([value](plynth::Pergola& p) { p.postShape = value; }, false);
    });
    connect(covering_, &QComboBox::activated, this, [this](int index) {
        const std::string value = covering_->itemData(index).toString().toStdString();
        edit(
            [value](plynth::Pergola& p) {
                if (value.empty())
                    p.covering.reset();
                else
                    p.covering = value;
            },
            false);
    });
    connect(autoDirection_, &QCheckBox::clicked, this, [this](bool on) {
        edit(
            [on](plynth::Pergola& p) {
                if (on)
                    p.direction.reset();
                else
                    p.direction = plynth::pergolaDirection(p);
            },
            false);
    });
    connect(height_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Pergola& p) { p.height = v; }, true); });
    connect(direction_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Pergola& p) { p.direction = v; }, true); });
    connect(postWidth_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Pergola& p) { p.postWidth = v; }, true); });
    connect(postSpacing_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Pergola& p) { p.postSpacing = v; }, true); });
    connect(beamDepth_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Pergola& p) { p.beamDepth = v; }, true); });
    connect(beamWidth_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Pergola& p) { p.beamWidth = v; }, true); });
    connect(rafterDepth_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Pergola& p) { p.rafterDepth = v; }, true); });
    connect(rafterWidth_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Pergola& p) { p.rafterWidth = v; }, true); });
    connect(rafterSpacing_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Pergola& p) { p.rafterSpacing = v; }, true); });
    connect(slatSpacing_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Pergola& p) { p.slatSpacing = v; }, true); });
}

// A new visit to a box starts a new undo step.
bool PergolaGroup::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::FocusIn)
        key_ = controller_.nextMergeKey();
    return QObject::eventFilter(watched, event);
}

// The pergola the selection names on the shown floor, or null.
const plynth::Pergola* PergolaGroup::selected() const
{
    if (selection_.kind() != SelectionKind::Pergola)
        return nullptr;
    const plynth::Floor* floor = controller_.floor();
    return floor ? plynth::findPergola(*floor, selection_.id().toStdString()) : nullptr;
}

// Runs SetPergolaCommand with the selected pergola after a change. Edits from one visit to a box merge into one undo
// step. The rows go back to the real values on a refusal.
void PergolaGroup::edit(const std::function<void(plynth::Pergola&)>& change, bool merge)
{
    if (refreshing_)
        return;
    const plynth::Pergola* pergola = selected();
    if (pergola == nullptr)
        return;
    plynth::Pergola values = *pergola;
    change(values);
    if (values == *pergola)
        return;
    if (merge && key_ == 0)
        key_ = controller_.nextMergeKey();
    const plynth::Id id = pergola->id;
    if (!controller_.run(std::make_unique<plynth::SetPergolaCommand>(id, values, merge ? key_ : 0)).ok())
        refresh();
}

// Fills the rows from the selected pergola.
void PergolaGroup::refresh()
{
    const plynth::Floor* floor = controller_.floor();
    const plynth::Pergola* pergola = selected();
    if (floor == nullptr || pergola == nullptr)
        return;
    refreshing_ = true;
    id_->setText(fromCore(pergola->id));
    setSpin(height_, pergola->height);
    {
        const QSignalBlocker blocker(autoDirection_);
        autoDirection_->setChecked(!pergola->direction);
    }
    setSpin(direction_, plynth::pergolaDirection(*pergola));
    direction_->setEnabled(pergola->direction.has_value());
    {
        const QSignalBlocker blocker(postShape_);
        postShape_->setCurrentIndex(std::max(0, postShape_->findData(fromCore(pergola->postShape))));
    }
    setSpin(postWidth_, pergola->postWidth);
    setSpin(postSpacing_, pergola->postSpacing);
    setSpin(beamDepth_, pergola->beamDepth);
    setSpin(beamWidth_, pergola->beamWidth);
    setSpin(rafterDepth_, pergola->rafterDepth);
    setSpin(rafterWidth_, pergola->rafterWidth);
    setSpin(rafterSpacing_, pergola->rafterSpacing);
    setSpin(slatSpacing_, pergola->slatSpacing);
    {
        const QSignalBlocker blocker(covering_);
        covering_->setCurrentIndex(std::max(0, covering_->findData(pergola->covering ? fromCore(*pergola->covering) : QStringLiteral(""))));
    }
    const OverlayPergola shown = makeOverlayPergola(document_.plan(), *floor, *pergola, 1.0);
    counts_->setText(tr("%1 posts, %2 rafters, %3 battens")
                         .arg(shown.posts.size())
                         .arg(shown.rafters.size())
                         .arg(plynth::pergolaBattens(*pergola).size()));
    material_->setText(pergola->material ? fromCore(*pergola->material) : tr("Project default"));
    postMaterial_->setText(pergola->postMaterial ? fromCore(*pergola->postMaterial) : tr("Same as the frame"));
    const QStringList lines = shown.tip.split(QLatin1Char('\n')).mid(1);
    problems_->setText(lines.join(QLatin1Char('\n')));
    problems_->setVisible(!lines.isEmpty());
    refreshing_ = false;
}

}
