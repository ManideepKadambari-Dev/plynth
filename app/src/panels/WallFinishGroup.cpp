#include "WallFinishGroup.h"

#include "document/Selection.h"
#include "materials/MaterialRow.h"
#include "panels/PartAssetGroup.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/HalfTimber.h>
#include <plynth/core/LogWalls.h>
#include <plynth/core/commands/WallCommands.h>
#include <plynth/core/commands/WallFinishCommands.h>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QPixmap>
#include <QSignalBlocker>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace plynth::app {

namespace {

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

// Adds a row with a material that opens the material picker when clicked.
MaterialRow* addMaterial(QGridLayout* grid, const QString& text, const QString& tip, std::vector<QWidget*>& rows)
{
    const int row = addName(grid, text, tip, rows);
    auto* material = new MaterialRow(grid->parentWidget());
    material->setToolTip(tip);
    grid->addWidget(material, row, 1);
    rows.push_back(material);
    return material;
}

// Adds a row with a drop down list.
QComboBox* addCombo(QGridLayout* grid, const QString& text, const QString& tip, std::vector<QWidget*>& rows)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip, rows);
    auto* combo = new QComboBox(grid->parentWidget());
    combo->setFont(t.uiFont(t.sizeNormal()));
    combo->setStyle(t.controlStyle());
    combo->setToolTip(tip);
    grid->addWidget(combo, row, 1);
    rows.push_back(combo);
    return combo;
}

// Adds a row with a metre spin box that sends its value only when an edit is finished.
QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& text, double min, double max, double step, const QString& tip,
                        std::vector<QWidget*>& rows)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip, rows);
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setDecimals(3);
    spin->setRange(min, max);
    spin->setSingleStep(step);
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

// Shows the entry with this data in a combo box without sending its signals.
void setCombo(QComboBox* combo, const QString& data)
{
    const QSignalBlocker blocker(combo);
    combo->setCurrentIndex(std::max(0, combo->findData(data)));
}

}

// Adds the rows of the group and connects each one to an edit of the selected wall.
WallFinishGroup::WallFinishGroup(plynth::Document& document, ToolController& controller, Selection& selection,
                                 QGridLayout* grid, MaterialHooks materials, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), selection_(selection), materials_(materials)
{
    timberTitleRows_.push_back(addTitle(grid, tr("Half-timber")));
    pattern_ = addCombo(grid, tr("Framing"),
                        tr("Timber posts, rails and braces on one face of the wall, in a pattern. They stop round every "
                           "door and window."),
                        timberTitleRows_);
    pattern_->addItem(tr("None"), QString());
    for (const plynth::HalfTimberPattern* p : plynth::allHalfTimberPatterns())
        pattern_->addItem(fromCore(p->name()), fromCore(p->id()));
    side_ = addCombo(grid, tr("Face"), tr("The face the framing is on. Outside is the face that looks into no room."), timberRows_);
    side_->addItem(tr("Outside"), QStringLiteral("outside"));
    side_->addItem(tr("Left"), QStringLiteral("left"));
    side_->addItem(tr("Right"), QStringLiteral("right"));
    spacing_ = addSpin(grid, tr("Post spacing"), 0.3, 6.0, 0.1,
                       tr("The most distance between posts, centre to centre. Posts also stand at every door and window side."),
                       timberRows_);
    memberWidth_ = addSpin(grid, tr("Member width"), 0.05, 0.5, 0.01,
                           tr("The width of posts, rails and braces seen from the front, at most half the post spacing."),
                           timberRows_);
    depth_ = addSpin(grid, tr("Depth"), 0.0, 0.2, 0.01, tr("How far the members stand out from the wall face. 0 is flush."),
                     timberRows_);
    timberMaterial_ = addMaterial(grid, tr("Timber"),
                                  tr("The material of the members. Click to choose one from the library. Without one, a "
                                     "neutral dark timber look shows."),
                                  timberRows_);

    logRows_.push_back(addTitle(grid, tr("Log wall")));
    profile_ = addCombo(grid, tr("Logs"), tr("The section of the logs."), logRows_);
    for (const plynth::LogProfile* p : plynth::allLogProfiles())
        profile_->addItem(fromCore(p->name()), fromCore(p->id()));
    notch_ = addCombo(grid, tr("Corners"), tr("How the logs meet at a corner: crossing and sticking out, or ending flush."), logRows_);
    for (const plynth::LogNotch* n : plynth::allLogNotches())
        notch_->addItem(fromCore(n->name()), fromCore(n->id()));
    logSize_ = addSpin(grid, tr("Log size"), 0.1, 0.6, 0.01, tr("The log diameter or side. It is also the wall's thickness."),
                       logRows_);
    overhang_ = addSpin(grid, tr("Overhang"), 0.0, 1.0, 0.05, tr("How far the logs stick out past a corner where they cross."),
                        logRows_);
    logMaterial_ = addMaterial(grid, tr("Wood"),
                               tr("The material of the logs. Click to choose one from the library. Without one, a neutral "
                                  "wood look shows."),
                               logRows_);

    assets_ = new PartAssetGroup(document_, controller_, grid, std::move(materials), [this]() { return assetPart(); }, this);

    editors_ = {pattern_, side_, spacing_, memberWidth_, depth_, timberMaterial_, profile_, notch_, logSize_, overhang_,
                logMaterial_};
    connect(timberMaterial_, &QAbstractButton::clicked, this, &WallFinishGroup::pickTimberMaterial);
    connect(logMaterial_, &QAbstractButton::clicked, this, &WallFinishGroup::pickLogMaterial);

    connect(pattern_, &QComboBox::activated, this, [this](int index) {
        if (refreshing_)
            return;
        const plynth::Wall* wall = selected();
        if (wall == nullptr)
            return;
        const std::string id = pattern_->itemData(index).toString().toStdString();
        std::optional<plynth::HalfTimber> timber;
        if (!id.empty()) {
            timber = wall->halfTimber.value_or(plynth::HalfTimber{});
            timber->pattern = id;
        }
        if (timber == wall->halfTimber)
            return;
        if (!controller_.run(std::make_unique<plynth::SetWallHalfTimberCommand>(wall->id, timber)).ok())
            refresh();
    });
    connect(side_, &QComboBox::activated, this, [this](int index) {
        const QString side = side_->itemData(index).toString();
        editTimber([side](plynth::HalfTimber& t) {
            if (side == QLatin1String("left"))
                t.side = plynth::WallSide::Left;
            else if (side == QLatin1String("right"))
                t.side = plynth::WallSide::Right;
            else
                t.side.reset();
        });
    });
    connect(spacing_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editTimber([v](plynth::HalfTimber& t) { t.spacing = v; }); });
    connect(memberWidth_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editTimber([v](plynth::HalfTimber& t) { t.memberWidth = v; }); });
    connect(depth_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editTimber([v](plynth::HalfTimber& t) { t.depth = v; }); });
    connect(profile_, &QComboBox::activated, this, [this](int index) {
        const std::string id = profile_->itemData(index).toString().toStdString();
        editLog([id](plynth::LogWall& l) { l.profile = id; });
    });
    connect(notch_, &QComboBox::activated, this, [this](int index) {
        const std::string id = notch_->itemData(index).toString().toStdString();
        editLog([id](plynth::LogWall& l) { l.notch = id; });
    });
    connect(logSize_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editLog([v](plynth::LogWall& l) { l.size = v; }); });
    connect(overhang_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editLog([v](plynth::LogWall& l) { l.overhang = v; }); });
}

// The selected wall, or null.
const plynth::Wall* WallFinishGroup::selected() const
{
    if (selection_.kind() != SelectionKind::Wall)
        return nullptr;
    const std::string id = selection_.id().toStdString();
    const plynth::Floor* floor = plynth::findFloorContaining(document_.plan(), id);
    if (floor == nullptr)
        return nullptr;
    return plynth::findWall(*floor, id);
}

// The wall whose bay or corner assets the asset group shows: the selected wall when it has framing or is a log wall.
plynth::Id WallFinishGroup::assetPart() const
{
    const plynth::Wall* wall = selected();
    if (wall == nullptr || (!wall->halfTimber && wall->kind != plynth::WallKind::Log))
        return {};
    return wall->id;
}

// Runs SetWallHalfTimberCommand with the framing changed. The rows go back to the real values on a refusal.
void WallFinishGroup::editTimber(const std::function<void(plynth::HalfTimber&)>& change)
{
    if (refreshing_)
        return;
    const plynth::Wall* wall = selected();
    if (wall == nullptr || !wall->halfTimber)
        return;
    plynth::HalfTimber timber = *wall->halfTimber;
    change(timber);
    if (timber == *wall->halfTimber)
        return;
    if (!controller_.run(std::make_unique<plynth::SetWallHalfTimberCommand>(wall->id, timber)).ok())
        refresh();
}

// Runs SetWallKindCommand with the logs changed. The rows go back to the real values on a refusal.
void WallFinishGroup::editLog(const std::function<void(plynth::LogWall&)>& change)
{
    if (refreshing_)
        return;
    const plynth::Wall* wall = selected();
    if (wall == nullptr || wall->kind != plynth::WallKind::Log)
        return;
    plynth::LogWall logs = wall->log.value_or(plynth::LogWall{});
    change(logs);
    if (wall->log && logs == *wall->log)
        return;
    if (!controller_.run(std::make_unique<plynth::SetWallKindCommand>(wall->id, plynth::WallKind::Log, std::nullopt, std::nullopt, logs))
             .ok())
        refresh();
}

// Shows a material set on the wall, or the built in neutral look when there is none.
void WallFinishGroup::showMaterial(MaterialRow* row, const std::optional<std::string>& material, const QString& neutral)
{
    if (material.has_value() && materials_.show) {
        materials_.show(row, material, plynth::Surface::WallOutside);
        return;
    }
    row->setContent(QPixmap(), neutral, tr("built in"), QString());
}

// Opens the material picker for the framing and sets the chosen material, or none, with SetWallHalfTimberCommand.
void WallFinishGroup::pickTimberMaterial()
{
    const plynth::Wall* wall = selected();
    if (refreshing_ || !materials_.pick || wall == nullptr || !wall->halfTimber)
        return;
    const std::string id = wall->id;
    materials_.pick(timberMaterial_, wall->halfTimber->material, [this, id](const std::optional<std::string>& chosen) {
        const plynth::Wall* current = selected();
        if (current == nullptr || current->id != id)
            return;
        editTimber([chosen](plynth::HalfTimber& t) { t.material = chosen; });
    });
}

// Opens the material picker for the logs and sets the chosen material, or none, with SetWallKindCommand.
void WallFinishGroup::pickLogMaterial()
{
    const plynth::Wall* wall = selected();
    if (refreshing_ || !materials_.pick || wall == nullptr || wall->kind != plynth::WallKind::Log)
        return;
    const std::string id = wall->id;
    const std::optional<std::string> current = wall->log ? wall->log->material : std::nullopt;
    materials_.pick(logMaterial_, current, [this, id](const std::optional<std::string>& chosen) {
        const plynth::Wall* now = selected();
        if (now == nullptr || now->id != id)
            return;
        editLog([chosen](plynth::LogWall& l) { l.material = chosen; });
    });
}

// Fills the rows from the selected wall.
void WallFinishGroup::refresh()
{
    const plynth::Wall* wall = selected();
    const bool solid = wall != nullptr && wall->kind == plynth::WallKind::Solid;
    const bool framed = solid && wall->halfTimber.has_value();
    const bool log = wall != nullptr && wall->kind == plynth::WallKind::Log;
    for (QWidget* row : timberTitleRows_)
        row->setVisible(solid);
    for (QWidget* row : timberRows_)
        row->setVisible(framed);
    for (QWidget* row : logRows_)
        row->setVisible(log);
    refreshing_ = true;
    if (solid)
        setCombo(pattern_, framed ? fromCore(wall->halfTimber->pattern) : QString());
    if (framed) {
        const plynth::HalfTimber& t = *wall->halfTimber;
        QString side = QStringLiteral("outside");
        if (t.side)
            side = *t.side == plynth::WallSide::Left ? QStringLiteral("left") : QStringLiteral("right");
        setCombo(side_, side);
        setSpin(spacing_, t.spacing);
        setSpin(memberWidth_, t.memberWidth);
        setSpin(depth_, t.depth);
        showMaterial(timberMaterial_, t.material, tr("Neutral timber"));
    }
    if (log) {
        const plynth::LogWall l = wall->log.value_or(plynth::LogWall{});
        setCombo(profile_, fromCore(l.profile));
        setCombo(notch_, fromCore(l.notch));
        setSpin(logSize_, l.size);
        setSpin(overhang_, l.overhang);
        showMaterial(logMaterial_, l.material, tr("Neutral wood"));
    }
    refreshing_ = false;
    assets_->refresh();
}

}
