#include "RoofShapeGroup.h"

#include "theme/Theme.h"

#include <plynth/core/EaveLift.h>
#include <plynth/core/Rafters.h>
#include <plynth/core/Roofs.h>

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QSignalBlocker>

#include <cmath>
#include <utility>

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
RoofShapeGroup::RoofShapeGroup(QGridLayout* grid, CurrentSettings current, EditSettings edit, QObject* parent,
                               bool eaves)
    : QObject(parent), current_(std::move(current)), edit_(std::move(edit))
{
    if (eaves)
        buildEaveRows(grid);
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

// Fills the rows from the settings shown now.
void RoofShapeGroup::refresh()
{
    const std::optional<plynth::RoofSettings> settings = current_();
    if (!settings)
        return;
    refreshing_ = true;
    refreshEaves(*settings);
    refreshRafters(*settings);
    refreshing_ = false;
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
