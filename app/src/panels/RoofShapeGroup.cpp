#include "RoofShapeGroup.h"

#include "materials/MaterialRow.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/Document.h>
#include <plynth/core/MaterialDefaults.h>
#include <plynth/core/RoofCoverings.h>
#include <plynth/core/commands/RoofCommands.h>
#include <plynth/core/commands/RoofCoveringCommands.h>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QSignalBlocker>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString coveringText(const std::string& text)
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

// Shows a value in a spin box without running its edit.
void setCoveringSpin(QDoubleSpinBox* spin, double value)
{
    if (std::abs(spin->value() - value) < 1e-9)
        return;
    const QSignalBlocker blocker(spin);
    spin->setValue(value);
}

}

// Builds the rows of the group.
RoofShapeGroup::RoofShapeGroup(plynth::Document& document, ToolController& controller, QGridLayout* grid,
                               MaterialHooks materials, SectionSource section, QObject* parent)
    : QObject(parent), document_(document), controller_(controller), materials_(std::move(materials)),
      section_(std::move(section))
{
    buildCoveringRows(grid);
}

// The roof default's settings, or the selected section's.
std::optional<plynth::RoofSettings> RoofShapeGroup::shownSettings() const
{
    if (!section_)
        return document_.plan().roof;
    const std::optional<plynth::RoofArea> area = section_();
    if (!area)
        return std::nullopt;
    return area->settings;
}

// Fills every row from the settings shown.
void RoofShapeGroup::refresh()
{
    const std::optional<plynth::RoofSettings> settings = shownSettings();
    if (!settings)
        return;
    refreshing_ = true;
    refreshCovering(*settings);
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
        coveringType_->addItem(coveringText(std::string(type->name())), coveringText(std::string(type->id())));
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

    coveringNote_ = new QLabel(page);
    coveringNote_->setTextFormat(Qt::PlainText);
    coveringNote_->setFont(t.uiFont(t.sizeSmall()));
    coveringNote_->setWordWrap(true);
    coveringNote_->setStyleSheet(QStringLiteral("color: %1;").arg(t.signalAmber().name()));
    coveringNote_->setToolTip(tr("Why the covering cannot be set to these values"));
    coveringNote_->setVisible(false);
    grid->addWidget(coveringNote_, grid->rowCount(), 0, 1, 2);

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
    const std::optional<plynth::RoofCovering>& covering = settings.covering;
    if (covering)
        lastCovering_ = *covering;
    const QString id = covering ? coveringText(covering->type) : QString();
    int index = coveringType_->findData(id);
    if (index < 0) {
        coveringType_->addItem(id, id);
        index = coveringType_->count() - 1;
    }
    {
        const QSignalBlocker blocker(coveringType_);
        coveringType_->setCurrentIndex(index);
    }
    setCoveringSpin(coveringThickness_, lastCovering_.thickness);
    setCoveringSpin(coveringRounding_, lastCovering_.rounding);
    if (materials_.show)
        materials_.show(coveringMaterial_, covering ? covering->material : std::nullopt, plynth::Surface::Roof);
    for (QWidget* row : coveringRows_)
        row->setVisible(covering.has_value());
    if (coveringNote_->text().isEmpty())
        coveringNote_->setVisible(false);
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
    const std::optional<plynth::RoofSettings> settings = shownSettings();
    if (!settings || !settings->covering)
        return;
    materials_.pick(coveringMaterial_, settings->covering->material, [this](const std::optional<std::string>& chosen) {
        editCovering([chosen](std::optional<plynth::RoofCovering>& c) {
            if (c)
                c->material = chosen;
        });
    });
}

// Runs SetRoofCoveringCommand after a change, or adds an entry with the covering for a section on the default. The
// rows go back to the real values on a refusal.
void RoofShapeGroup::editCovering(const std::function<void(std::optional<plynth::RoofCovering>&)>& change)
{
    if (refreshing_)
        return;
    std::unique_ptr<plynth::Command> command;
    plynth::Status status;
    if (!section_) {
        std::optional<plynth::RoofCovering> wanted = document_.plan().roof.covering;
        change(wanted);
        if (wanted == document_.plan().roof.covering)
            return;
        command = std::make_unique<plynth::SetRoofCoveringCommand>("default", wanted);
    } else {
        const std::optional<plynth::RoofArea> area = section_();
        if (!area)
            return;
        std::optional<plynth::RoofCovering> wanted = area->settings.covering;
        change(wanted);
        if (wanted == area->settings.covering)
            return;
        if (!area->section.empty()) {
            command = std::make_unique<plynth::SetRoofCoveringCommand>(area->section, wanted);
        } else {
            if (wanted)
                status = plynth::checkRoofCoveringChoice(*wanted);
            plynth::RoofSettings settings = area->settings;
            settings.covering = wanted;
            if (status.ok())
                command = std::make_unique<plynth::AddRoofSectionCommand>(area->floor, area->labelPoint.x,
                                                                         area->labelPoint.y, settings, area->material);
        }
    }
    if (command)
        status = controller_.run(std::move(command));
    coveringNote_->setText(status.ok() ? QString() : coveringText(status.message));
    coveringNote_->setVisible(!status.ok());
    if (!status.ok())
        refresh();
}

}
