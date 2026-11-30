#include "LightingGroup.h"

#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/commands/LightingCommands.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QSlider>

#include <algorithm>
#include <cmath>
#include <memory>

namespace plynth::app {

namespace {

constexpr int kMinutesInDay = 24 * 60;

// Sets a spin box without sending its signals.
void setSpin(QDoubleSpinBox* spin, double value)
{
    if (std::abs(spin->value() - value) < 1e-9)
        return;
    const QSignalBlocker blocker(spin);
    spin->setValue(value);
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

// The text of an hour of the day, such as 15:30.
QString clockText(double hours)
{
    const int minutes = std::clamp(static_cast<int>(std::lround(hours * 60.0)), 0, kMinutesInDay - 1);
    return QStringLiteral("%1:%2").arg(minutes / 60, 2, 10, QLatin1Char('0')).arg(minutes % 60, 2, 10, QLatin1Char('0'));
}

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

}

// Adds one spin box row and returns the spin box. The name label goes to nameOut when it is not null.
QDoubleSpinBox* LightingGroup::addSpin(QGridLayout* grid, const QString& text, double min, double max, double step,
                                       const QString& suffix, const QString& tip, QWidget** nameOut)
{
    const Theme& t = Theme::instance();
    const int row = grid->rowCount();
    QWidget* name = addName(grid, text, tip, row);
    if (nameOut != nullptr)
        *nameOut = name;
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setDecimals(2);
    spin->setRange(min, max);
    spin->setSingleStep(step);
    spin->setSuffix(suffix);
    spin->setFont(t.monoFont(t.sizeNormal()));
    spin->setKeyboardTracking(false);
    spin->setStyle(t.controlStyle());
    spin->setToolTip(tip);
    grid->addWidget(spin, row, 1);
    editors_.push_back(spin);
    connect(spin, &QDoubleSpinBox::editingFinished, this, [this]() { key_ = 0; });
    return spin;
}

// Adds the rows of the group and connects each one to an edit of the project's lighting.
LightingGroup::LightingGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid, QObject* parent)
    : QObject(parent), document_(document), controller_(controller)
{
    const Theme& t = Theme::instance();
    title_ = addTitle(grid, tr("Sun and sky"));
    title_->setToolTip(tr("The sun and the sky light of the 3D view, the build and the renders. Game exports carry neither."));

    sun_ = addCheck(grid, tr("Sun"), tr("Turn the sun on or off. Without it only the sky lights the building."));
    const QString modeTip = tr("Time of day works the sun's place out from the time, the latitude and north. Direction "
                               "sets the azimuth and the elevation yourself.");
    const int modeRow = grid->rowCount();
    addName(grid, tr("Sun place"), modeTip, modeRow);
    mode_ = new QComboBox(grid->parentWidget());
    mode_->setFont(t.uiFont(t.sizeNormal()));
    mode_->setStyle(t.controlStyle());
    mode_->setToolTip(modeTip);
    mode_->addItem(tr("Time of day"), QStringLiteral("time"));
    mode_->addItem(tr("Direction"), QStringLiteral("direction"));
    grid->addWidget(mode_, modeRow, 1);

    const QString timeTip =
        tr("The time of day in solar time. Drag the slider to see the shadows turn. One drag is one undo step.");
    const int timeRowIndex = grid->rowCount();
    timeName_ = addName(grid, tr("Time"), timeTip, timeRowIndex);
    timeRow_ = new QWidget(grid->parentWidget());
    auto* timeLayout = new QHBoxLayout(timeRow_);
    timeLayout->setContentsMargins(0, 0, 0, 0);
    timeLayout->setSpacing(t.unit() * 2);
    time_ = new QSlider(Qt::Horizontal, timeRow_);
    time_->setRange(0, kMinutesInDay - 1);
    time_->setPageStep(60);
    time_->setSingleStep(5);
    time_->setStyle(t.controlStyle());
    time_->setToolTip(timeTip);
    timeText_ = new QLabel(timeRow_);
    timeText_->setFont(t.monoFont(t.sizeNormal()));
    timeText_->setMinimumWidth(t.unit() * 12);
    timeText_->setToolTip(timeTip);
    timeLayout->addWidget(time_, 1);
    timeLayout->addWidget(timeText_);
    grid->addWidget(timeRow_, timeRowIndex, 1);

    const QString degrees = QStringLiteral(" °");
    latitude_ = addSpin(grid, tr("Latitude"), -plynth::kMaxLatitude, plynth::kMaxLatitude, 1.0, degrees,
                        tr("Degrees north of the equator, negative in the south. It sets how high the sun climbs."),
                        &latitudeName_);
    north_ = addSpin(grid, tr("North"), 0.0, 359.99, 5.0, degrees,
                     tr("The direction of north on the plan, in degrees clockwise from the top of the plan image. "
                        "The compass in the corner of the plan shows it."),
                     nullptr);
    north_->setWrapping(true);
    azimuth_ = addSpin(grid, tr("Azimuth"), 0.0, 359.99, 5.0, degrees,
                       tr("Where the sun is, in degrees clockwise from north. 90 is east, 180 south."), &azimuthName_);
    azimuth_->setWrapping(true);
    elevation_ = addSpin(grid, tr("Elevation"), plynth::kMinSunElevation, 90.0, 5.0, degrees,
                         tr("How high the sun stands above the horizon. 90 is straight overhead."), &elevationName_);
    sunStrength_ = addSpin(grid, tr("Sun strength"), 0.0, plynth::kMaxSunStrength, 0.1, QString(),
                           tr("How bright the sun is. 1 is normal daylight, 0 puts the sun out."), nullptr);

    sky_ = addCheck(grid, tr("Sky light"), tr("Turn the even light from the sky on or off. It lights the shadows."));
    skyStrength_ = addSpin(grid, tr("Sky strength"), 0.0, plynth::kMaxSkyStrength, 0.1, QString(),
                           tr("How bright the sky light is. 1 is the normal level."), nullptr);

    problems_ = new QLabel(grid->parentWidget());
    problems_->setTextFormat(Qt::PlainText);
    problems_->setFont(t.uiFont(t.sizeSmall()));
    problems_->setWordWrap(true);
    problems_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    problems_->setVisible(false);
    grid->addWidget(problems_, grid->rowCount(), 0, 1, 2);

    editors_.insert(editors_.end(), {sun_, mode_, time_, sky_});

    connect(sun_, &QCheckBox::clicked, this, [this](bool on) { edit([on](plynth::Lighting& l) { l.sun.enabled = on; }, false); });
    connect(sky_, &QCheckBox::clicked, this, [this](bool on) { edit([on](plynth::Lighting& l) { l.sky.enabled = on; }, false); });
    connect(mode_, &QComboBox::activated, this, [this](int index) {
        const auto mode = plynth::sunModeFromName(mode_->itemData(index).toString().toStdString());
        edit([mode](plynth::Lighting& l) { l.sun.mode = mode.value_or(l.sun.mode); }, false);
    });
    connect(time_, &QSlider::sliderPressed, this, [this]() { key_ = controller_.nextMergeKey(); });
    connect(time_, &QSlider::sliderReleased, this, [this]() {
        key_ = 0;
        refresh();
    });
    connect(time_, &QSlider::valueChanged, this, [this](int minutes) {
        if (refreshing_)
            return;
        const double hours = minutes / 60.0;
        showTime(hours);
        edit([hours](plynth::Lighting& l) { l.sun.time = hours; }, time_->isSliderDown());
    });
    connect(latitude_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Lighting& l) { l.sun.latitude = v; }, true); });
    connect(north_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Lighting& l) { l.sun.north = v; }, true); });
    connect(azimuth_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Lighting& l) { l.sun.azimuth = v; }, true); });
    connect(elevation_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Lighting& l) { l.sun.elevation = v; }, true); });
    connect(sunStrength_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Lighting& l) { l.sun.strength = v; }, true); });
    connect(skyStrength_, &QDoubleSpinBox::valueChanged, this, [this](double v) { edit([v](plynth::Lighting& l) { l.sky.strength = v; }, true); });
    refresh();
}

// Shows the time next to the slider.
void LightingGroup::showTime(double hours)
{
    timeText_->setText(clockText(hours));
}

// Runs SetLightingCommand with the project's lighting changed as the lambda says. A refused value shows its reason
// and the controls go back to the project, except while the slider is held, so the drag is not broken.
void LightingGroup::edit(const std::function<void(plynth::Lighting&)>& change, bool merge)
{
    if (refreshing_)
        return;
    plynth::Lighting values = document_.project().settings.lighting;
    change(values);
    if (values == document_.project().settings.lighting)
        return;
    if (merge && key_ == 0)
        key_ = controller_.nextMergeKey();
    const plynth::Status status = controller_.run(std::make_unique<plynth::SetLightingCommand>(values, merge ? key_ : 0));
    if (status.ok()) {
        problems_->setVisible(false);
        return;
    }
    problems_->setText(QString::fromStdString(status.message));
    problems_->setVisible(true);
    if (!time_->isSliderDown())
        refresh();
}

// Fills every row from the project and shows the rows of the chosen mode.
void LightingGroup::refresh()
{
    if (time_->isSliderDown())
        return;
    refreshing_ = true;
    const plynth::Lighting& lighting = document_.project().settings.lighting;
    const plynth::SunSettings& sun = lighting.sun;
    const bool direction = sun.mode == plynth::SunMode::Direction;
    {
        const QSignalBlocker a(sun_);
        sun_->setChecked(sun.enabled);
        const QSignalBlocker b(sky_);
        sky_->setChecked(lighting.sky.enabled);
        const QSignalBlocker c(mode_);
        mode_->setCurrentIndex(std::max(0, mode_->findData(fromCore(plynth::sunModeName(sun.mode)))));
        const QSignalBlocker d(time_);
        time_->setValue(static_cast<int>(std::lround(sun.time * 60.0)));
    }
    showTime(sun.time);
    setSpin(latitude_, sun.latitude);
    setSpin(north_, sun.north);
    setSpin(azimuth_, sun.azimuth);
    setSpin(elevation_, sun.elevation);
    setSpin(sunStrength_, sun.strength);
    setSpin(skyStrength_, lighting.sky.strength);
    for (QWidget* w : {timeName_, timeRow_, latitudeName_, static_cast<QWidget*>(latitude_)})
        w->setVisible(!direction);
    for (QWidget* w : {azimuthName_, static_cast<QWidget*>(azimuth_), elevationName_, static_cast<QWidget*>(elevation_)})
        w->setVisible(direction);
    const bool editable = !document_.isReadOnly();
    for (QWidget* w : editors_)
        w->setEnabled(editable);
    const plynth::Status checked = plynth::checkLighting(lighting);
    if (!checked.ok()) {
        problems_->setText(QString::fromStdString(checked.message));
        problems_->setVisible(true);
    } else {
        problems_->setVisible(false);
    }
    refreshing_ = false;
}

}
