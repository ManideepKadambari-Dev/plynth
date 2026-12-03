#include "LookGroup.h"

#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/commands/LookSettingsCommands.h>

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QSpinBox>

#include <cmath>
#include <memory>

namespace plynth::app {

namespace {

// Sets a spin box without sending its signals.
void setSpin(QDoubleSpinBox* spin, double value)
{
    if (std::abs(spin->value() - value) < 1e-9)
        return;
    const QSignalBlocker blocker(spin);
    spin->setValue(value);
}

// Sets a check box without sending its signals.
void setCheck(QCheckBox* box, bool on)
{
    const QSignalBlocker blocker(box);
    box->setChecked(on);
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

// Adds a muted name in the left column of a row.
QLabel* addName(QGridLayout* grid, const QString& text, const QString& tip, int row)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(text, grid->parentWidget());
    name->setFont(t.uiFont(t.sizeSmall()));
    name->setStyleSheet(QStringLiteral("color: %1;").arg(t.muted().name()));
    name->setToolTip(tip);
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    return name;
}

}

// Adds one spin box row and returns the spin box. The name label goes to nameOut.
QDoubleSpinBox* LookGroup::addSpin(QGridLayout* grid, const QString& text, double min, double max, double step,
                                   int decimals, const QString& suffix, const QString& tip, QWidget** nameOut)
{
    const Theme& t = Theme::instance();
    const int row = grid->rowCount();
    QLabel* name = addName(grid, text, tip, row);
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setDecimals(decimals);
    spin->setRange(min, max);
    spin->setSingleStep(step);
    spin->setSuffix(suffix);
    spin->setFont(t.monoFont(t.sizeNormal()));
    spin->setKeyboardTracking(false);
    spin->setStyle(t.controlStyle());
    spin->setToolTip(tip);
    grid->addWidget(spin, row, 1);
    editors_.push_back(spin);
    *nameOut = name;
    connect(spin, &QDoubleSpinBox::editingFinished, this, [this]() { key_ = 0; });
    return spin;
}

// Adds a check box in the right column.
QCheckBox* LookGroup::addCheck(QGridLayout* grid, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* box = new QCheckBox(text, grid->parentWidget());
    box->setFont(t.uiFont(t.sizeNormal()));
    box->setStyle(t.controlStyle());
    box->setToolTip(tip);
    grid->addWidget(box, grid->rowCount(), 1);
    editors_.push_back(box);
    return box;
}

// Adds the rows of the group and connects each one to an edit of the project's look.
LookGroup::LookGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid, QObject* parent)
    : QObject(parent), document_(document), controller_(controller)
{
    const Theme& t = Theme::instance();
    title_ = addTitle(grid, tr("Look"));
    title_->setToolTip(tr("Finishing touches of the build and the game export. Everything is off at first, so the "
                          "building keeps its look until you turn something on."));

    weathering_ = addCheck(grid, tr("Weathering"),
                           tr("Paint dirt, streaks and worn corners into the vertex colours of the build. Game engine "
                              "materials blend them; no extra textures. Takes effect at the next build."));
    QWidget* amountName = nullptr;
    amount_ = addSpin(grid, tr("Amount"), plynth::kMinWeatheringAmount, plynth::kMaxWeatheringAmount, 0.05, 2, QString(),
                      tr("How strong the weathering is, from 0.05 to 1."), &amountName);
    QWidget* dirtName = nullptr;
    dirtHeight_ = addSpin(grid, tr("Dirt height"), 0.0, plynth::kMaxDirtHeight, 0.1, 2, QStringLiteral(" m"),
                          tr("How far dirt climbs up from the foot of outside walls."), &dirtName);
    streaks_ = addCheck(grid, tr("Streaks under sills"), tr("Rain streaks running down the wall under windows."));
    edgeWear_ = addCheck(grid, tr("Edge wear"), tr("Worn paint and chipped edges on outside corners."));

    const QString seedTip = tr("Pick another number for another pattern. The same number always gives the same one.");
    const int seedRow = grid->rowCount();
    QLabel* seedName = addName(grid, tr("Seed"), seedTip, seedRow);
    seed_ = new QSpinBox(grid->parentWidget());
    seed_->setRange(0, plynth::kMaxWeatheringSeed);
    seed_->setFont(t.monoFont(t.sizeNormal()));
    seed_->setKeyboardTracking(false);
    seed_->setStyle(t.controlStyle());
    seed_->setToolTip(seedTip);
    grid->addWidget(seed_, seedRow, 1);
    editors_.push_back(seed_);
    weatheringRows_ = {amountName, amount_, dirtName, dirtHeight_, streaks_, edgeWear_, seedName, seed_};
    connect(seed_, &QSpinBox::editingFinished, this, [this]() { key_ = 0; });

    bevel_ = addCheck(grid, tr("Bevel width"),
                      tr("Round wall corners, slab edges, sills and frames by your own width instead of the build's. "
                         "Adds a few triangles; closed meshes and collision stay as they are."));
    bevelWidth_ = addSpin(grid, tr("Width"), plynth::kMinLookBevel, plynth::kMaxLookBevel, 0.001, 3, QStringLiteral(" m"),
                          tr("Bevel width from 0.002 to 0.05 metres."), &bevelWidthName_);
    bevelWidth_->setValue(0.01);
    weightedNormals_ = addCheck(grid, tr("Weighted normals"),
                                tr("Shade hard edges with weighted normals, so flat faces stay flat and bevels catch the "
                                   "light. Takes effect at the next build."));
    tilingBreakup_ = addCheck(grid, tr("Tiling breakup"),
                              tr("Vary the colour of large tiled surfaces and add a fine detail normal in the game engine "
                                 "materials, so repeating tiles do not show. Takes effect at the next export."));

    problems_ = new QLabel(grid->parentWidget());
    problems_->setTextFormat(Qt::PlainText);
    problems_->setFont(t.uiFont(t.sizeSmall()));
    problems_->setWordWrap(true);
    problems_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    problems_->setVisible(false);
    grid->addWidget(problems_, grid->rowCount(), 0, 1, 2);

    connect(weathering_, &QCheckBox::clicked, this, [this](bool on) {
        edit([on](plynth::LookSettings& l) {
            if (on)
                l.weathering = l.weathering.value_or(plynth::Weathering{});
            else
                l.weathering.reset();
        }, false);
    });
    connect(amount_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        edit([v](plynth::LookSettings& l) { if (l.weathering) l.weathering->amount = v; }, true);
    });
    connect(dirtHeight_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        edit([v](plynth::LookSettings& l) { if (l.weathering) l.weathering->dirtHeight = v; }, true);
    });
    connect(streaks_, &QCheckBox::clicked, this, [this](bool on) {
        edit([on](plynth::LookSettings& l) { if (l.weathering) l.weathering->streaks = on; }, false);
    });
    connect(edgeWear_, &QCheckBox::clicked, this, [this](bool on) {
        edit([on](plynth::LookSettings& l) { if (l.weathering) l.weathering->edgeWear = on; }, false);
    });
    connect(seed_, &QSpinBox::valueChanged, this, [this](int v) {
        edit([v](plynth::LookSettings& l) { if (l.weathering) l.weathering->seed = v; }, true);
    });
    connect(bevel_, &QCheckBox::clicked, this, [this](bool on) {
        const double width = bevelWidth_->value();
        edit([on, width](plynth::LookSettings& l) {
            if (on)
                l.bevel = width;
            else
                l.bevel.reset();
        }, false);
    });
    connect(bevelWidth_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        edit([v](plynth::LookSettings& l) { if (l.bevel) l.bevel = v; }, true);
    });
    connect(weightedNormals_, &QCheckBox::clicked, this, [this](bool on) {
        edit([on](plynth::LookSettings& l) { l.weightedNormals = on; }, false);
    });
    connect(tilingBreakup_, &QCheckBox::clicked, this, [this](bool on) {
        edit([on](plynth::LookSettings& l) { l.tilingBreakup = on; }, false);
    });
    refresh();
}

// Runs SetLookSettingsCommand with the project's look changed as the lambda says. A refused value shows its reason
// and the controls go back to the project.
void LookGroup::edit(const std::function<void(plynth::LookSettings&)>& change, bool merge)
{
    if (refreshing_)
        return;
    plynth::LookSettings values = document_.project().settings.look;
    change(values);
    if (values == document_.project().settings.look)
        return;
    if (merge && key_ == 0)
        key_ = controller_.nextMergeKey();
    const plynth::Status status = controller_.run(std::make_unique<plynth::SetLookSettingsCommand>(values, merge ? key_ : 0));
    if (status.ok()) {
        problems_->setVisible(false);
        refresh();
        return;
    }
    problems_->setText(QString::fromStdString(status.message));
    problems_->setVisible(true);
    refresh();
}

// Fills every row from the project. The weathering rows and the bevel width show only while their switch is on.
void LookGroup::refresh()
{
    refreshing_ = true;
    const plynth::LookSettings& look = document_.project().settings.look;
    const plynth::Weathering shown = look.weathering.value_or(plynth::Weathering{});
    setCheck(weathering_, look.weathering.has_value());
    setSpin(amount_, shown.amount);
    setSpin(dirtHeight_, shown.dirtHeight);
    setCheck(streaks_, shown.streaks);
    setCheck(edgeWear_, shown.edgeWear);
    if (seed_->value() != shown.seed) {
        const QSignalBlocker blocker(seed_);
        seed_->setValue(shown.seed);
    }
    setCheck(bevel_, look.bevel.has_value());
    if (look.bevel)
        setSpin(bevelWidth_, *look.bevel);
    setCheck(weightedNormals_, look.weightedNormals);
    setCheck(tilingBreakup_, look.tilingBreakup);

    const bool editable = !document_.isReadOnly();
    for (QWidget* w : editors_)
        w->setEnabled(editable);
    for (QWidget* w : weatheringRows_)
        w->setVisible(look.weathering.has_value());
    bevelWidth_->setVisible(look.bevel.has_value());
    bevelWidthName_->setVisible(look.bevel.has_value());
    const plynth::Status checked = plynth::checkLookSettings(look, "/look");
    if (!checked.ok()) {
        problems_->setText(QString::fromStdString(checked.message));
        problems_->setVisible(true);
    }
    refreshing_ = false;
}

}
