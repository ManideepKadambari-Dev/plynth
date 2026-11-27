#include "SiteGroup.h"

#include "canvas/SitePaint.h"
#include "document/Selection.h"
#include "materials/MaterialRow.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/Railings.h>
#include <plynth/core/Site.h>
#include <plynth/core/commands/SiteCommands.h>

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

// The ranges checkSiteBoundary, checkSiteSurface, checkSiteGround and checkFoundation allow, in metres.
constexpr double kMinBoundaryHeight = 0.3;
constexpr double kMaxBoundaryHeight = 4.0;
constexpr double kMinBoundaryThickness = 0.02;
constexpr double kMaxBoundaryThickness = 1.0;
constexpr double kMaxSurfaceThickness = 0.5;
constexpr double kMinGateWidth = 0.5;
constexpr double kMaxGateWidth = 6.0;
constexpr double kMaxGroundMargin = 500.0;
constexpr double kMinFoundationHeight = 0.05;
constexpr double kMaxFoundationHeight = 2.0;
constexpr double kMaxFoundationStepOut = 0.3;

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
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

// A label for a value in JetBrains Mono.
QLabel* makeValue(QWidget* parent, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* value = new QLabel(parent);
    value->setTextFormat(Qt::PlainText);
    value->setFont(t.monoFont(t.sizeNormal()));
    value->setWordWrap(true);
    value->setToolTip(tip);
    return value;
}

// A drop down list in the theme.
QComboBox* makeCombo(QWidget* parent)
{
    const Theme& t = Theme::instance();
    auto* combo = new QComboBox(parent);
    combo->setFont(t.uiFont(t.sizeNormal()));
    combo->setStyle(t.controlStyle());
    return combo;
}

// A check box in the theme, placed in the right column of a new row.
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

// A metre spin box in JetBrains Mono that sends its value only when an edit is finished.
QDoubleSpinBox* metreSpin(QWidget* parent, double min, double max, double step)
{
    const Theme& t = Theme::instance();
    auto* spin = new QDoubleSpinBox(parent);
    spin->setDecimals(3);
    spin->setRange(min, max);
    spin->setSingleStep(step);
    spin->setSuffix(QObject::tr(" m"));
    spin->setFont(t.monoFont(t.sizeNormal()));
    spin->setKeyboardTracking(false);
    spin->setStyle(t.controlStyle());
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

// Adds a problems label in amber that spans the page.
QLabel* addProblems(QGridLayout* grid, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* label = new QLabel(grid->parentWidget());
    label->setTextFormat(Qt::PlainText);
    label->setFont(t.uiFont(t.sizeSmall()));
    label->setWordWrap(true);
    label->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    label->setToolTip(tip);
    grid->addWidget(label, grid->rowCount(), 0, 1, 2);
    return label;
}

// The project default a site element falls back to when it names no material.
plynth::Surface fallbackSurface(const plynth::Plan& plan, const std::string& id)
{
    if (id == kGroundSelection)
        return plynth::Surface::Ground;
    const plynth::SiteBoundary* owner = nullptr;
    if (plynth::findGate(plan, id, &owner) != nullptr)
        return plynth::Surface::Fence;
    if (const plynth::SiteBoundary* boundary = plynth::findBoundary(plan, id))
        return boundary->kind == plynth::BoundaryKind::Wall ? plynth::Surface::BoundaryWall : plynth::Surface::Fence;
    if (const plynth::SiteSurface* surface = plynth::findSiteSurface(plan, id))
        return surface->kind == plynth::SiteSurfaceKind::Lawn ? plynth::Surface::Ground : plynth::Surface::Paving;
    return plynth::Surface::Paving;
}

}

// Shows or hides both halves of a row.
void SiteGroup::Row::setVisible(bool visible) const
{
    if (name != nullptr)
        name->setVisible(visible);
    if (editor != nullptr)
        editor->setVisible(visible);
}

// Adds a muted name and an editor in a new row of the grid.
SiteGroup::Row SiteGroup::addRow(QGridLayout* grid, const QString& text, QWidget* editor, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(text, grid->parentWidget());
    name->setFont(t.uiFont(t.sizeSmall()));
    name->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    name->setToolTip(tip);
    editor->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    grid->addWidget(editor, row, 1);
    return Row{name, editor};
}

// A metre spin box whose visits each start a new undo step.
QDoubleSpinBox* SiteGroup::makeSpin(QGridLayout* grid, double min, double max, double step)
{
    QDoubleSpinBox* spin = metreSpin(grid->parentWidget(), min, max, step);
    spin->installEventFilter(this);
    if (auto* text = spin->findChild<QLineEdit*>())
        text->installEventFilter(this);
    return spin;
}

// Adds every row of the page and connects each one to an edit of the selected element.
SiteGroup::SiteGroup(plynth::Document& document, ToolController& controller, Selection& selection, QGridLayout* grid,
                     MaterialHooks materials, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection),
      materials_(std::move(materials))
{
    QWidget* page = grid->parentWidget();
    title_ = addTitle(grid, tr("Site"));
    id_ = makeValue(page, QString());
    addRow(grid, tr("Id"), id_, tr("The id of this site element. The build names its part after it."));

    kind_ = makeCombo(page);
    kindRow_ = addRow(grid, tr("Kind"), kind_, tr("What this is. A fence can become a boundary wall, a path a driveway, paving or a lawn."));
    style_ = makeCombo(page);
    for (const plynth::RailingStyle* style : plynth::allRailingStyles()) {
        style_->addItem(fromCore(style->name()), fromCore(style->id()));
        style_->setItemData(style_->count() - 1,
                            tr("%1, from %2 m to %3 m tall")
                                .arg(fromCore(style->name()))
                                .arg(style->minHeight(), 0, 'f', 2)
                                .arg(style->maxHeight(), 0, 'f', 2),
                            Qt::ToolTipRole);
    }
    styleRow_ = addRow(grid, tr("Style"), style_,
                       tr("How the fence is made, from the railing styles. The height must suit the style."));
    height_ = makeSpin(grid, kMinBoundaryHeight, kMaxBoundaryHeight, 0.05);
    heightRow_ = addRow(grid, tr("Height"), height_, tr("Height of the top of the fence or wall above the ground"));
    thickness_ = makeSpin(grid, 0.0, kMaxBoundaryThickness, 0.01);
    thicknessRow_ = addRow(grid, tr("Thickness"), thickness_,
                           tr("How thick the wall is, or how far the surface stands above the ground"));
    closed_ = addCheck(grid, tr("Closed loop"),
                       tr("Join the last point back to the first, round a whole plot. Needs at least three points."));
    line_ = makeValue(page, QString());
    lineRow_ = addRow(grid, tr("Line"), line_,
                      tr("How many points it has and how long it is. Drag a point on the plan to move it, or the "
                         "line to move all of it."));
    gates_ = makeValue(page, QString());
    gatesRow_ = addRow(grid, tr("Gates"), gates_, tr("The gates in this line. Add one with the Gate mode of the Site tool."));

    owner_ = makeValue(page, QString());
    ownerRow_ = addRow(grid, tr("In"), owner_, tr("The fence or boundary wall this gate is in"));
    width_ = makeSpin(grid, kMinGateWidth, kMaxGateWidth, 0.1);
    widthRow_ = addRow(grid, tr("Width"), width_, tr("How wide the gate opening is along its line"));
    offset_ = makeSpin(grid, 0.0, 1000.0, 0.1);
    offsetRow_ = addRow(grid, tr("Place"), offset_,
                        tr("Distance along the line from its first point to the middle of the gate. The gate must lie "
                           "on one straight piece of the line."));
    opens_ = makeCombo(page);
    opens_->addItem(tr("Swinging"), false);
    opens_->setItemData(0, tr("A leaf hung on one side that swings open"), Qt::ToolTipRole);
    opens_->addItem(tr("Sliding"), true);
    opens_->setItemData(1, tr("A leaf that slides along a track beside the line"), Qt::ToolTipRole);
    opensRow_ = addRow(grid, tr("Opens"), opens_, tr("Whether the gate swings open or slides"));

    groundOn_ = addCheck(grid, tr("Ground plane"),
                         tr("Build a ground plane round the building, cut where the building, decks and paths stand"));
    margin_ = makeSpin(grid, 0.0, kMaxGroundMargin, 1.0);
    marginRow_ = addRow(grid, tr("Margin"), margin_, tr("How far the ground reaches past everything built"));

    material_ = new MaterialRow(page);
    addRow(grid, tr("Material"), material_,
           tr("The material of this element. Without one, the project default for its kind shows, set on the project page."));
    problems_ = addProblems(grid, tr("What is wrong with this element now"));

    editors_ = {kind_, style_, height_, thickness_, closed_, width_, offset_, opens_, groundOn_, margin_, material_};

    connect(kind_, &QComboBox::activated, this, [this](int index) {
        const QString value = kind_->itemData(index).toString();
        if (value == QStringLiteral("fence") || value == QStringLiteral("wall"))
            editBoundary(
                [value](plynth::SiteBoundary& boundary) {
                    boundary.kind = value == QStringLiteral("wall") ? plynth::BoundaryKind::Wall : plynth::BoundaryKind::Fence;
                    if (boundary.kind == plynth::BoundaryKind::Fence)
                        if (const plynth::RailingStyle* style = plynth::findRailingStyle(boundary.style))
                            boundary.height = std::clamp(boundary.height, style->minHeight(), style->maxHeight());
                },
                false);
        else if (const std::optional<plynth::SiteSurfaceKind> kind = plynth::siteSurfaceKindFromName(value.toStdString()))
            editSurface([kind](plynth::SiteSurface& surface) { surface.kind = *kind; }, false);
    });
    connect(style_, &QComboBox::activated, this, [this](int index) {
        const std::string id = style_->itemData(index).toString().toStdString();
        editBoundary(
            [id](plynth::SiteBoundary& boundary) {
                boundary.style = id;
                if (const plynth::RailingStyle* style = plynth::findRailingStyle(id))
                    boundary.height = std::clamp(boundary.height, style->minHeight(), style->maxHeight());
            },
            false);
    });
    connect(height_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        editBoundary([value](plynth::SiteBoundary& boundary) { boundary.height = value; }, true);
    });
    connect(thickness_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        editBoundary([value](plynth::SiteBoundary& boundary) { boundary.thickness = value; }, true);
        editSurface([value](plynth::SiteSurface& surface) { surface.thickness = value; }, true);
    });
    connect(closed_, &QCheckBox::clicked, this, [this](bool on) {
        editBoundary([on](plynth::SiteBoundary& boundary) { boundary.closed = on; }, false);
    });
    connect(width_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        editGate([value](plynth::Gate& gate) { gate.width = value; }, true);
    });
    connect(offset_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        editGate([value](plynth::Gate& gate) { gate.offset = value; }, true);
    });
    connect(opens_, &QComboBox::activated, this, [this](int index) {
        const bool sliding = opens_->itemData(index).toBool();
        editGate([sliding](plynth::Gate& gate) { gate.sliding = sliding; }, false);
    });
    connect(groundOn_, &QCheckBox::clicked, this, [this](bool on) {
        editGround([on](plynth::SiteGround& ground) { ground.enabled = on; });
    });
    connect(margin_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        editGround([value](plynth::SiteGround& ground) { ground.margin = value; });
    });
    connect(material_, &QAbstractButton::clicked, this, &SiteGroup::pickMaterial);
}

// A new visit to a box starts a new undo step.
bool SiteGroup::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::FocusIn)
        key_ = controller_.nextMergeKey();
    return QObject::eventFilter(watched, event);
}

// The merge key for an edit: the key of this visit to a box, or none.
int SiteGroup::mergeKey(bool merge)
{
    if (!merge)
        return 0;
    if (key_ == 0)
        key_ = controller_.nextMergeKey();
    return key_;
}

// Runs SetBoundaryCommand with the selected fence or wall after a change. Nothing when a boundary is not selected.
void SiteGroup::editBoundary(const std::function<void(plynth::SiteBoundary&)>& change, bool merge)
{
    if (refreshing_ || selection_.kind() != SelectionKind::Site)
        return;
    const plynth::SiteBoundary* boundary = plynth::findBoundary(document_.plan(), selection_.id().toStdString());
    if (boundary == nullptr)
        return;
    plynth::SiteBoundary values = *boundary;
    change(values);
    if (values == *boundary)
        return;
    const plynth::Id id = boundary->id;
    if (!controller_.run(std::make_unique<plynth::SetBoundaryCommand>(id, values, mergeKey(merge))).ok())
        refresh();
}

// Runs SetBoundaryCommand on the gate's line after a change to the selected gate.
void SiteGroup::editGate(const std::function<void(plynth::Gate&)>& change, bool merge)
{
    if (refreshing_ || selection_.kind() != SelectionKind::Site)
        return;
    const std::string id = selection_.id().toStdString();
    const plynth::SiteBoundary* owner = nullptr;
    if (plynth::findGate(document_.plan(), id, &owner) == nullptr || owner == nullptr)
        return;
    plynth::SiteBoundary values = *owner;
    for (plynth::Gate& gate : values.gates)
        if (gate.id == id)
            change(gate);
    if (values == *owner)
        return;
    const plynth::Id boundaryId = owner->id;
    if (!controller_.run(std::make_unique<plynth::SetBoundaryCommand>(boundaryId, values, mergeKey(merge))).ok())
        refresh();
}

// Runs SetSiteSurfaceCommand with the selected surface after a change.
void SiteGroup::editSurface(const std::function<void(plynth::SiteSurface&)>& change, bool merge)
{
    if (refreshing_ || selection_.kind() != SelectionKind::Site)
        return;
    const plynth::SiteSurface* surface = plynth::findSiteSurface(document_.plan(), selection_.id().toStdString());
    if (surface == nullptr)
        return;
    plynth::SiteSurface values = *surface;
    change(values);
    if (values == *surface)
        return;
    const plynth::Id id = surface->id;
    if (!controller_.run(std::make_unique<plynth::SetSiteSurfaceCommand>(id, values, mergeKey(merge))).ok())
        refresh();
}

// Runs SetSiteGroundCommand after a change to the ground.
void SiteGroup::editGround(const std::function<void(plynth::SiteGround&)>& change)
{
    if (refreshing_)
        return;
    plynth::SiteGround values = document_.plan().site.ground;
    change(values);
    if (values == document_.plan().site.ground)
        return;
    if (!controller_.run(std::make_unique<plynth::SetSiteGroundCommand>(values)).ok())
        refresh();
}

// Opens the material picker for the selected element and sets its own material with its command.
void SiteGroup::pickMaterial()
{
    if (!materials_.pick || selection_.kind() != SelectionKind::Site)
        return;
    const plynth::Plan& plan = document_.plan();
    const std::string id = selection_.id().toStdString();
    std::optional<std::string> current;
    const plynth::SiteBoundary* owner = nullptr;
    if (id == kGroundSelection)
        current = plan.site.ground.material;
    else if (const plynth::Gate* gate = plynth::findGate(plan, id, &owner))
        current = gate->material;
    else if (const plynth::SiteBoundary* boundary = plynth::findBoundary(plan, id))
        current = boundary->material;
    else if (const plynth::SiteSurface* surface = plynth::findSiteSurface(plan, id))
        current = surface->material;
    materials_.pick(material_, current, [this, id](const std::optional<std::string>& chosen) {
        if (selection_.kind() != SelectionKind::Site || selection_.id().toStdString() != id)
            return;
        if (id == kGroundSelection) {
            editGround([chosen](plynth::SiteGround& ground) { ground.material = chosen; });
            return;
        }
        editGate([chosen](plynth::Gate& gate) { gate.material = chosen; }, false);
        editBoundary([chosen](plynth::SiteBoundary& boundary) { boundary.material = chosen; }, false);
        editSurface([chosen](plynth::SiteSurface& surface) { surface.material = chosen; }, false);
    });
}

// Fills the rows for the selected fence, wall, gate, surface or the ground, and hides the rest.
void SiteGroup::refresh()
{
    if (selection_.kind() != SelectionKind::Site)
        return;
    refreshing_ = true;
    const plynth::Plan& plan = document_.plan();
    const std::string id = selection_.id().toStdString();
    const plynth::SiteBoundary* owner = nullptr;
    const plynth::Gate* gate = plynth::findGate(plan, id, &owner);
    const plynth::SiteBoundary* boundary = gate == nullptr ? plynth::findBoundary(plan, id) : nullptr;
    const plynth::SiteSurface* surface = plynth::findSiteSurface(plan, id);
    const bool ground = id == kGroundSelection;

    id_->setText(ground ? tr("ground") : fromCore(id));
    kindRow_.setVisible(boundary != nullptr || surface != nullptr);
    styleRow_.setVisible(boundary != nullptr && boundary->kind == plynth::BoundaryKind::Fence);
    heightRow_.setVisible(boundary != nullptr);
    thicknessRow_.setVisible((boundary != nullptr && boundary->kind == plynth::BoundaryKind::Wall) || surface != nullptr);
    closed_->setVisible(boundary != nullptr);
    lineRow_.setVisible(boundary != nullptr || surface != nullptr);
    gatesRow_.setVisible(boundary != nullptr);
    ownerRow_.setVisible(gate != nullptr);
    widthRow_.setVisible(gate != nullptr);
    offsetRow_.setVisible(gate != nullptr);
    opensRow_.setVisible(gate != nullptr);
    groundOn_->setVisible(ground);
    marginRow_.setVisible(ground);

    QStringList problems;
    std::optional<std::string> own;
    {
        const QSignalBlocker blocker(kind_);
        kind_->clear();
        if (boundary != nullptr) {
            kind_->addItem(tr("Fence"), QStringLiteral("fence"));
            kind_->addItem(tr("Boundary wall"), QStringLiteral("wall"));
            kind_->setCurrentIndex(boundary->kind == plynth::BoundaryKind::Wall ? 1 : 0);
        } else if (surface != nullptr) {
            for (plynth::SiteSurfaceKind kind : {plynth::SiteSurfaceKind::Path, plynth::SiteSurfaceKind::Driveway,
                                                 plynth::SiteSurfaceKind::Paving, plynth::SiteSurfaceKind::Lawn}) {
                kind_->addItem(siteSurfaceKindText(kind), fromCore(plynth::siteSurfaceKindName(kind)));
                if (kind == surface->kind)
                    kind_->setCurrentIndex(kind_->count() - 1);
            }
        }
    }

    if (boundary != nullptr) {
        title_->setText(boundaryKindText(boundary->kind));
        {
            const QSignalBlocker blocker(style_);
            for (int i = style_->count() - 1; i >= 0; --i)
                if (plynth::findRailingStyle(style_->itemData(i).toString().toStdString()) == nullptr)
                    style_->removeItem(i);
            int index = style_->findData(fromCore(boundary->style));
            if (index < 0) {
                style_->addItem(tr("%1, not installed").arg(fromCore(boundary->style)), fromCore(boundary->style));
                index = style_->count() - 1;
            }
            style_->setCurrentIndex(index);
        }
        const plynth::RailingStyle* style = plynth::findRailingStyle(boundary->style);
        const bool fence = boundary->kind == plynth::BoundaryKind::Fence;
        {
            const QSignalBlocker blocker(height_);
            height_->setRange(fence && style ? style->minHeight() : kMinBoundaryHeight,
                              fence && style ? style->maxHeight() : kMaxBoundaryHeight);
        }
        setSpin(height_, boundary->height);
        {
            const QSignalBlocker blocker(thickness_);
            thickness_->setRange(kMinBoundaryThickness, kMaxBoundaryThickness);
        }
        setSpin(thickness_, boundary->thickness);
        {
            const QSignalBlocker blocker(closed_);
            closed_->setChecked(boundary->closed);
        }
        line_->setText(tr("%1 points, %2 m").arg(boundary->points.size()).arg(plynth::boundaryLength(*boundary), 0, 'f', 2));
        QStringList ids;
        for (const plynth::Gate& entry : boundary->gates)
            ids << fromCore(entry.id);
        gates_->setText(ids.isEmpty() ? tr("None") : ids.join(QStringLiteral(", ")));
        problems = siteProblemTexts(*boundary) + siteBuildProblemTexts(plan, boundary->id);
        own = boundary->material;
    } else if (gate != nullptr) {
        title_->setText(gate->sliding ? tr("Sliding gate") : tr("Gate"));
        owner_->setText(tr("%1 %2").arg(boundaryKindText(owner->kind), fromCore(owner->id)));
        setSpin(width_, gate->width);
        {
            const QSignalBlocker blocker(offset_);
            offset_->setRange(0.0, std::max(0.0, plynth::boundaryLength(*owner)));
        }
        setSpin(offset_, gate->offset);
        {
            const QSignalBlocker blocker(opens_);
            opens_->setCurrentIndex(gate->sliding ? 1 : 0);
        }
        problems = siteProblemTexts(*owner) + siteBuildProblemTexts(plan, gate->id);
        own = gate->material;
    } else if (surface != nullptr) {
        title_->setText(siteSurfaceKindText(surface->kind));
        {
            const QSignalBlocker blocker(thickness_);
            thickness_->setRange(0.0, kMaxSurfaceThickness);
        }
        setSpin(thickness_, surface->thickness);
        line_->setText(tr("%1 corners").arg(surface->outline.size()));
        problems = siteProblemTexts(*surface) + siteBuildProblemTexts(plan, surface->id);
        own = surface->material;
    } else if (ground) {
        title_->setText(tr("Ground"));
        {
            const QSignalBlocker blocker(groundOn_);
            groundOn_->setChecked(plan.site.ground.enabled);
        }
        setSpin(margin_, plan.site.ground.margin);
        own = plan.site.ground.material;
    }
    if (materials_.show)
        materials_.show(material_, own, fallbackSurface(plan, id));
    problems_->setText(problems.join(QLatin1Char('\n')));
    problems_->setVisible(!problems.isEmpty());
    refreshing_ = false;
}

// Adds the rows of the group and connects each one to SetFoundationCommand.
FoundationGroup::FoundationGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid,
                                 MaterialHooks materials, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), materials_(std::move(materials))
{
    const Theme& t = Theme::instance();
    QWidget* page = grid->parentWidget();
    title_ = addTitle(grid, tr("Foundation band"));
    on_ = addCheck(grid, tr("Foundation band"),
                   tr("Build a plinth round the bottom of the outer walls of the ground floor. It stops at doorways."));
    const auto addSpinRow = [&](const QString& text, double min, double max, double step, const QString& tip) {
        auto* name = new QLabel(text, page);
        name->setFont(t.uiFont(t.sizeSmall()));
        name->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
        name->setToolTip(tip);
        QDoubleSpinBox* spin = metreSpin(page, min, max, step);
        spin->setToolTip(tip);
        const int row = grid->rowCount();
        grid->addWidget(name, row, 0, Qt::AlignVCenter);
        grid->addWidget(spin, row, 1);
        return spin;
    };
    height_ = addSpinRow(tr("Height"), kMinFoundationHeight, kMaxFoundationHeight, 0.05,
                         tr("Height of the top of the band above the ground"));
    stepOut_ = addSpinRow(tr("Step out"), 0.0, kMaxFoundationStepOut, 0.01,
                          tr("How far the band stands out from the outer wall faces. It is at least 5 mm, so its faces "
                             "never lie on a wall face."));
    auto* name = new QLabel(tr("Material"), page);
    name->setFont(t.uiFont(t.sizeSmall()));
    name->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    const QString tip = tr("The material of the band: stone, brick or render. Without one, the project default for "
                           "the foundation shows.");
    name->setToolTip(tip);
    material_ = new MaterialRow(page);
    material_->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    grid->addWidget(material_, row, 1);
    note_ = addProblems(grid, tr("Why the band cannot be set to these values"));

    editors_ = {on_, height_, stepOut_, material_};
    connect(on_, &QCheckBox::clicked, this, [this](bool on) { edit([on](plynth::Foundation& band) { band.enabled = on; }); });
    connect(height_, &QDoubleSpinBox::valueChanged, this,
            [this](double value) { edit([value](plynth::Foundation& band) { band.height = value; }); });
    connect(stepOut_, &QDoubleSpinBox::valueChanged, this,
            [this](double value) { edit([value](plynth::Foundation& band) { band.stepOut = value; }); });
    connect(material_, &QAbstractButton::clicked, this, [this]() {
        if (!materials_.pick)
            return;
        materials_.pick(material_, document_.plan().foundation.material, [this](const std::optional<std::string>& chosen) {
            edit([chosen](plynth::Foundation& band) { band.material = chosen; });
        });
    });
}

// Runs SetFoundationCommand after a change. The rows go back to the real values on a refusal.
void FoundationGroup::edit(const std::function<void(plynth::Foundation&)>& change)
{
    if (refreshing_)
        return;
    plynth::Foundation values = document_.plan().foundation;
    change(values);
    if (values == document_.plan().foundation)
        return;
    const plynth::Status status = controller_.run(std::make_unique<plynth::SetFoundationCommand>(values));
    note_->setText(status.ok() ? QString() : fromCore(status.message));
    note_->setVisible(!status.ok());
    if (!status.ok())
        refresh();
}

// Fills the rows from the plan's foundation band.
void FoundationGroup::refresh()
{
    refreshing_ = true;
    const plynth::Foundation& band = document_.plan().foundation;
    {
        const QSignalBlocker blocker(on_);
        on_->setChecked(band.enabled);
    }
    setSpin(height_, band.height);
    setSpin(stepOut_, band.stepOut);
    if (materials_.show)
        materials_.show(material_, band.material, plynth::Surface::Foundation);
    if (note_->text().isEmpty())
        note_->setVisible(false);
    refreshing_ = false;
}

}
