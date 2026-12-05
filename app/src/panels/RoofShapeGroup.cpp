#include "RoofShapeGroup.h"

#include "materials/MaterialRow.h"
#include "theme/Theme.h"

#include <plynth/core/EaveLift.h>
#include <plynth/core/MaterialDefaults.h>
#include <plynth/core/Rafters.h>
#include <plynth/core/RoofCoverings.h>
#include <plynth/core/Roofs.h>
#include <plynth/core/commands/RoofCoveringCommands.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QSignalBlocker>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Adds a muted name in the left column of a new row and returns the row.
int addCoveringName(QGridLayout* grid, const QString& text, const QString& tip, std::vector<QWidget*>& rows)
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

// Adds a spin box for metres in the right column of a new row.
QDoubleSpinBox* addCoveringSpin(QGridLayout* grid, const QString& text, double low, double high, const QString& tip,
                                std::vector<QWidget*>& rows)
{
    const Theme& t = Theme::instance();
    const int row = addCoveringName(grid, text, tip, rows);
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setDecimals(2);
    spin->setRange(low, high);
    spin->setSingleStep(0.05);
    spin->setSuffix(QStringLiteral(" m"));
    spin->setFont(t.monoFont(t.sizeNormal()));
    spin->setKeyboardTracking(false);
    spin->setStyle(t.controlStyle());
    spin->setToolTip(tip);
    grid->addWidget(spin, row, 1);
    rows.push_back(spin);
    return spin;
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

// Adds a row with a muted name and a number box from low to high in steps of step, and returns the box.
QDoubleSpinBox* addNumberRow(QGridLayout* grid, const QString& text, const QString& tip, double low, double high,
                             double step, std::vector<QWidget*>& rows)
{
    const Theme& t = Theme::instance();
    QWidget* page = grid->parentWidget();
    auto* name = new QLabel(text, page);
    name->setFont(t.uiFont(t.sizeSmall()));
    name->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    name->setToolTip(tip);
    auto* box = new QDoubleSpinBox(page);
    box->setDecimals(3);
    box->setRange(low, high);
    box->setSingleStep(step);
    box->setFont(t.monoFont(t.sizeNormal()));
    box->setKeyboardTracking(false);
    box->setStyle(t.controlStyle());
    box->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    grid->addWidget(box, row, 1);
    rows.push_back(name);
    rows.push_back(box);
    return box;
}

// Shows a value in a number box without running its edit.
void setNumber(QDoubleSpinBox* box, double value)
{
    if (std::abs(box->value() - value) < 1e-9)
        return;
    const QSignalBlocker blocker(box);
    box->setValue(value);
}

}

// Builds the rows of the group.
RoofShapeGroup::RoofShapeGroup(QGridLayout* grid, CurrentSettings current, EditSettings edit, MaterialHooks materials,
                               QObject* parent, bool buildingRoof)
    : QObject(parent), current_(std::move(current)), edit_(std::move(edit)), materials_(std::move(materials))
{
    if (buildingRoof) {
        buildCoveringRows(grid);
        buildEaveRows(grid);
    }
    buildRafterRows(grid);

    const Theme& t = Theme::instance();
    shapeNote_ = new QLabel(grid->parentWidget());
    shapeNote_->setTextFormat(Qt::PlainText);
    shapeNote_->setFont(t.uiFont(t.sizeSmall()));
    shapeNote_->setWordWrap(true);
    shapeNote_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    shapeNote_->setToolTip(tr("Why the roof cannot take these values"));
    shapeNote_->setVisible(false);
    grid->addWidget(shapeNote_, grid->rowCount(), 0, 1, 2);
}

// Fills the rows from the settings shown now.
void RoofShapeGroup::refresh()
{
    const std::optional<plynth::RoofSettings> settings = current_();
    if (!settings)
        return;
    refreshing_ = true;
    refreshCovering(*settings);
    refreshEaves(*settings);
    refreshRafters(*settings);
    refreshing_ = false;
}

// Adds the covering rows: the type, and under it, while there is a covering, its thickness, rounding and material.
void RoofShapeGroup::buildCoveringRows(QGridLayout* grid)
{
    const Theme& t = Theme::instance();
    QWidget* page = grid->parentWidget();
    std::vector<QWidget*> typeRow;
    const QString typeTip = tr("A covering that replaces the plain covering and fascia of the roof, such as thick "
                               "thatch with rounded eaves, verges and ridge. The underside stays.");
    const int row = addCoveringName(grid, tr("Covering"), typeTip, typeRow);
    coveringType_ = new QComboBox(page);
    coveringType_->setFont(t.uiFont(t.sizeNormal()));
    coveringType_->setStyle(t.controlStyle());
    coveringType_->setToolTip(typeTip);
    coveringType_->addItem(tr("Plain"), QString());
    for (const plynth::RoofCoveringType* type : plynth::allRoofCoveringTypes())
        coveringType_->addItem(fromCore(std::string(type->name())), fromCore(std::string(type->id())));
    grid->addWidget(coveringType_, row, 1);

    coveringThickness_ = addCoveringSpin(grid, tr("Thickness"), 0.05, 1.0,
                                         tr("How thick the covering is, measured square to the roof"), coveringRows_);
    coveringRounding_ = addCoveringSpin(grid, tr("Rounding"), 0.0, 1.0,
                                        tr("The radius of the rounded eaves, verges and ridge, at most the thickness"),
                                        coveringRows_);
    const QString materialTip = tr("The material of the covering. Without one, a roof section's covering material "
                                   "shows, else the neutral roof look.");
    const int materialRow = addCoveringName(grid, tr("Covering material"), materialTip, coveringRows_);
    coveringMaterial_ = new MaterialRow(page);
    coveringMaterial_->setToolTip(materialTip);
    grid->addWidget(coveringMaterial_, materialRow, 1);
    coveringRows_.push_back(coveringMaterial_);

    editors_.insert(editors_.end(), {coveringType_, coveringThickness_, coveringRounding_, coveringMaterial_});
    connect(coveringType_, &QComboBox::activated, this, [this](int index) { chooseCoveringType(index); });
    connect(coveringThickness_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        editCovering([value](std::optional<plynth::RoofCovering>& c) {
            if (!c)
                return;
            c->thickness = value;
            c->rounding = std::min(c->rounding, value);
        });
    });
    connect(coveringRounding_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        editCovering([value](std::optional<plynth::RoofCovering>& c) {
            if (c)
                c->rounding = value;
        });
    });
    connect(coveringMaterial_, &QAbstractButton::clicked, this, [this]() { pickCoveringMaterial(); });
}

// Shows the covering of the settings, hiding its value rows when there is none.
void RoofShapeGroup::refreshCovering(const plynth::RoofSettings& settings)
{
    if (coveringType_ == nullptr)
        return;
    const std::optional<plynth::RoofCovering>& covering = settings.covering;
    if (covering)
        lastCovering_ = *covering;
    const QString id = covering ? fromCore(covering->type) : QString();
    int index = coveringType_->findData(id);
    if (index < 0) {
        coveringType_->addItem(id, id);
        index = coveringType_->count() - 1;
    }
    {
        const QSignalBlocker blocker(coveringType_);
        coveringType_->setCurrentIndex(index);
    }
    setNumber(coveringThickness_, lastCovering_.thickness);
    setNumber(coveringRounding_, lastCovering_.rounding);
    if (materials_.show)
        materials_.show(coveringMaterial_, covering ? covering->material : std::nullopt, plynth::Surface::Roof);
    for (QWidget* row : coveringRows_)
        row->setVisible(covering.has_value());
}

// Puts on the covering picked, with its last values, or takes it off.
void RoofShapeGroup::chooseCoveringType(int index)
{
    const std::string id = coveringType_->itemData(index).toString().toStdString();
    editCovering([this, id](std::optional<plynth::RoofCovering>& c) {
        if (id.empty()) {
            c.reset();
            return;
        }
        plynth::RoofCovering chosen = c.value_or(lastCovering_);
        chosen.type = id;
        c = chosen;
    });
}

// Lets the user pick the covering's own material, or none.
void RoofShapeGroup::pickCoveringMaterial()
{
    if (refreshing_ || !materials_.pick)
        return;
    const std::optional<plynth::RoofSettings> settings = current_();
    if (!settings || !settings->covering)
        return;
    materials_.pick(coveringMaterial_, settings->covering->material, [this](const std::optional<std::string>& chosen) {
        editCovering([chosen](std::optional<plynth::RoofCovering>& c) {
            if (c)
                c->material = chosen;
        });
    });
}

// Runs the change of the covering. A covering the roof cannot take is not run and the rows go back.
void RoofShapeGroup::editCovering(const std::function<void(std::optional<plynth::RoofCovering>&)>& change)
{
    if (refreshing_)
        return;
    const std::optional<plynth::RoofSettings> settings = current_();
    if (!settings)
        return;
    std::optional<plynth::RoofCovering> wanted = settings->covering;
    change(wanted);
    if (wanted == settings->covering)
        return;
    if (wanted) {
        if (const plynth::Status s = plynth::checkRoofCoveringChoice(*wanted); !s.ok()) {
            showNote(fromCore(s.message));
            refresh();
            return;
        }
    }
    showNote(QString());
    if (!edit_([wanted](plynth::RoofSettings& s) { s.covering = wanted; }))
        refresh();
}

// Adds the eave lift rows, shown only for the roof types that lift their eaves.
void RoofShapeGroup::buildEaveRows(QGridLayout* grid)
{
    eaveRows_.push_back(addTitle(grid, tr("Eaves")));
    eaveLift_ = addNumberRow(grid, tr("Eave lift"),
                             tr("How far the eaves rise at the corners, sweeping up as on Chinese and Japanese roofs. "
                                "Zero for straight eaves."),
                             0.0, plynth::kMaxEaveLift, 0.05, eaveRows_);
    eaveCurve_ = addNumberRow(grid, tr("Eave curve"),
                              tr("How much of each eave edge the lift curves over, as a share of its length"),
                              plynth::kMinEaveCurve, plynth::kMaxEaveCurve, 0.05, eaveRows_);
    editors_.push_back(eaveLift_);
    editors_.push_back(eaveCurve_);
    connect(eaveLift_, &QDoubleSpinBox::valueChanged, this, [this](double) { editEaves(); });
    connect(eaveCurve_, &QDoubleSpinBox::valueChanged, this, [this](double) { editEaves(); });
}

// Adds the exposed rafter rows: a switch, then spacing, width, depth and tail while it is on.
void RoofShapeGroup::buildRafterRows(QGridLayout* grid)
{
    const Theme& t = Theme::instance();
    addTitle(grid, tr("Exposed rafters"));
    rafters_ = new QCheckBox(tr("Rafters under the overhang"), grid->parentWidget());
    rafters_->setFont(t.uiFont(t.sizeNormal()));
    rafters_->setStyle(t.controlStyle());
    rafters_->setToolTip(tr("Show timber rafter ends under the roof's overhang, as on tropical and modern houses. "
                            "A library asset can take the place of each rafter in the asset rows."));
    grid->addWidget(rafters_, grid->rowCount(), 1);
    rafterSpacing_ = addNumberRow(grid, tr("Spacing"), tr("Rafter centre to centre, in metres"), 0.2, 3.0, 0.05,
                                  rafterRows_);
    rafterWidth_ = addNumberRow(grid, tr("Width"), tr("How wide each rafter is, in metres. Less than the spacing."),
                                0.02, 0.5, 0.005, rafterRows_);
    rafterDepth_ = addNumberRow(grid, tr("Depth"), tr("How deep each rafter hangs below the roof, in metres"), 0.02,
                                1.0, 0.01, rafterRows_);
    rafterTail_ = addNumberRow(grid, tr("Tail"), tr("How far the rafters reach past the eaves, in metres"), 0.0, 1.0,
                               0.05, rafterRows_);
    editors_.push_back(rafters_);
    for (QDoubleSpinBox* box : {rafterSpacing_, rafterWidth_, rafterDepth_, rafterTail_}) {
        editors_.push_back(box);
        connect(box, &QDoubleSpinBox::valueChanged, this, [this](double) { editRafters(); });
    }
    connect(rafters_, &QCheckBox::clicked, this, [this](bool) { editRafters(); });
}

// Shows the lift and curve, and the rows only for a type that lifts its eaves.
void RoofShapeGroup::refreshEaves(const plynth::RoofSettings& settings)
{
    if (eaveLift_ == nullptr)
        return;
    setNumber(eaveLift_, settings.eaveLift);
    setNumber(eaveCurve_, settings.eaveCurve);
    const plynth::RoofType* type = plynth::findRoofType(settings.type);
    const bool shown = type != nullptr && type->usesEaveLift();
    for (QWidget* row : eaveRows_)
        row->setVisible(shown);
}

// Shows the rafters, with their value rows only while they are on.
void RoofShapeGroup::refreshRafters(const plynth::RoofSettings& settings)
{
    const plynth::ExposedRafters shown = settings.rafters.value_or(plynth::ExposedRafters{});
    {
        const QSignalBlocker blocker(rafters_);
        rafters_->setChecked(settings.rafters.has_value());
    }
    setNumber(rafterSpacing_, shown.spacing);
    setNumber(rafterWidth_, shown.width);
    setNumber(rafterDepth_, shown.depth);
    setNumber(rafterTail_, shown.tail);
    for (QWidget* row : rafterRows_)
        row->setVisible(settings.rafters.has_value());
}

// Runs the change of the lift or curve. Values the roof cannot take are not run and the rows go back.
void RoofShapeGroup::editEaves()
{
    if (refreshing_ || eaveLift_ == nullptr)
        return;
    const std::optional<plynth::RoofSettings> settings = current_();
    if (!settings)
        return;
    plynth::RoofSettings wanted = *settings;
    wanted.eaveLift = eaveLift_->value();
    wanted.eaveCurve = eaveCurve_->value();
    if (const plynth::Status s = plynth::checkEaveLift(wanted, ""); !s.ok()) {
        showNote(fromCore(s.message));
        refresh();
        return;
    }
    showNote(QString());
    const double lift = wanted.eaveLift;
    const double curve = wanted.eaveCurve;
    if (!edit_([lift, curve](plynth::RoofSettings& s) {
            s.eaveLift = lift;
            s.eaveCurve = curve;
        }))
        refresh();
}

// Runs the change of the rafters: on with the values shown, or off. Values the roof cannot take are not run.
void RoofShapeGroup::editRafters()
{
    if (refreshing_)
        return;
    const std::optional<plynth::RoofSettings> settings = current_();
    if (!settings)
        return;
    std::optional<plynth::ExposedRafters> wanted;
    if (rafters_->isChecked()) {
        wanted = settings->rafters.value_or(plynth::ExposedRafters{});
        if (settings->rafters) {
            wanted->spacing = rafterSpacing_->value();
            wanted->width = rafterWidth_->value();
            wanted->depth = rafterDepth_->value();
            wanted->tail = rafterTail_->value();
        }
        if (const plynth::Status s = plynth::checkExposedRaftersValues(*wanted, ""); !s.ok()) {
            showNote(fromCore(s.message));
            refresh();
            return;
        }
    }
    showNote(QString());
    if (!edit_([wanted](plynth::RoofSettings& s) { s.rafters = wanted; }))
        refresh();
}

// Shows why the last values were not taken, or hides the note.
void RoofShapeGroup::showNote(const QString& text)
{
    shapeNote_->setText(text);
    shapeNote_->setVisible(!text.isEmpty());
}

}
