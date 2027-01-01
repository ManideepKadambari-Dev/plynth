#include "ExportChoicesGroup.h"

#include "theme/Theme.h"
#include "widgets/InspectorSection.h"

#include <plynth/core/BudgetChoices.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Fills a combo box with "Full size" (data 0) and the texture sizes from min to max, doubling.
void fillSizes(QComboBox* box, int low, int high, const QString& fullText)
{
    if (!fullText.isEmpty())
        box->addItem(fullText, 0);
    for (int size = low; size <= high; size *= 2)
        box->addItem(QStringLiteral("%1 px").arg(size), size);
}

// The name of a kind of part as the user knows it.
QString kindName(const std::string& kind)
{
    if (kind == "item")
        return QObject::tr("Furniture and items");
    if (kind == "door")
        return QObject::tr("Doors");
    if (kind == "window")
        return QObject::tr("Windows");
    if (kind == "railing")
        return QObject::tr("Railings");
    if (kind == "stair")
        return QObject::tr("Stairs");
    return QObject::tr("Other parts");
}

// The name of a size class of props, with the sizes it holds.
QString className(const std::string& name)
{
    if (name == "tiny")
        return QObject::tr("Tiny props");
    if (name == "small")
        return QObject::tr("Small props");
    return QObject::tr("Medium props");
}

// A small hint line under a group of fields.
QLabel* hintLabel(const QString& text, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    Theme::instance().setText(label, TextRole::Small);
    return label;
}

// A heading line between the four choices.
QLabel* headingLabel(const QString& text, QWidget* parent)
{
    const Theme& t = Theme::instance();
    auto* label = new QLabel(text, parent);
    t.setText(label, TextRole::Caption);
    label->setContentsMargins(0, t.gap(), 0, 0);
    return label;
}

// Prepares a decimal box for metres.
void prepareMetres(QDoubleSpinBox* box, double low, double high, double step, const QString& tip)
{
    box->setRange(low, high);
    box->setSingleStep(step);
    box->setDecimals(1);
    box->setKeyboardTracking(false);
    box->setSuffix(QObject::tr(" m"));
    Theme::instance().setText(box, TextRole::Mono);
    box->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    box->setToolTip(tip);
}

}

// Builds the section: four choices, each with a switch or a "full size" start, and the line that says why a change
// was not saved.
ExportChoicesGroup::ExportChoicesGroup(QWidget* parent) : QWidget(parent)
{
    const Theme& t = Theme::instance();
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    auto* section = new InspectorSection(tr("Lighter exports"), this);
    section->setToolTip(tr("Choices that keep an export cheap for a game engine. All of them are off until you turn "
                           "them on"));
    section->setAdvanced(true);
    column->addWidget(section);

    section->addWide(hintLabel(tr("Nothing here lowers a texture, a light or a mesh unless you turn it on. Every choice "
                                  "starts off, and the Game budget above keeps your textures at full size."),
                               section));

    section->addWide(headingLabel(tr("Texture size for small parts"), section));
    section->addWide(hintLabel(tr("A largest texture side for the textures only one kind of part uses. A texture that "
                                  "a wall or another kind also shows keeps its size."),
                               section));
    for (const std::string_view kindView : plynth::kPartTextureKinds) {
        const std::string kind(kindView);
        auto* box = new QComboBox(section);
        fillSizes(box, plynth::kMinBudgetTextureSize, plynth::kMaxBudgetTextureSize, tr("Full size"));
        box->setToolTip(tr("The largest texture side for this kind of part. Full size keeps every texture as it is"));
        section->addRow(kindName(kind), box);
        partSizes_[kind] = box;
        connect(box, &QComboBox::activated, this, &ExportChoicesGroup::readControls);
    }
    streaming_ = new QCheckBox(tr("Import with mipmaps and streaming"), section);
    streaming_->setToolTip(tr("In the engine, the capped textures are imported with mipmaps and texture streaming on"));
    section->addWide(streaming_);
    heroId_ = new QLineEdit(section);
    heroId_->setPlaceholderText(tr("Material id"));
    t.setText(heroId_, TextRole::Mono);
    heroId_->setToolTip(tr("The id of a catalog material that is a hero surface. Hero surfaces always keep full size "
                           "textures. The id is not checked against the catalog here"));
    section->addRow(tr("Hero material"), heroId_);
    auto* heroRow = new QWidget(section);
    auto* heroLayout = new QHBoxLayout(heroRow);
    heroLayout->setContentsMargins(0, 0, 0, 0);
    heroAdd_ = new QPushButton(tr("Add hero material"), heroRow);
    heroRemove_ = new QPushButton(tr("Remove"), heroRow);
    Theme::setRole(heroAdd_, Role::Secondary);
    Theme::setRole(heroRemove_, Role::Secondary);
    heroLayout->addWidget(heroAdd_);
    heroLayout->addWidget(heroRemove_);
    heroLayout->addStretch(1);
    section->addWide(heroRow);
    heroList_ = hintLabel({}, section);
    heroList_->setTextFormat(Qt::PlainText);
    section->addWide(heroList_);

    section->addWide(headingLabel(tr("Light budget"), section));
    lightsOn_ = new QCheckBox(tr("Use the light budget"), section);
    lightsOn_->setToolTip(tr("Off keeps every light as it is. On, lights follow the choices below"));
    section->addWide(lightsOn_);
    lightShadows_ = new QCheckBox(tr("Lights cast shadows by default"), section);
    lightShadows_->setToolTip(tr("Off: a light sends without shadows unless its own choice says otherwise"));
    section->addWide(lightShadows_);
    lightFit_ = new QCheckBox(tr("Fit each light's range to its room"), section);
    lightFit_->setToolTip(tr("A light without its own range reaches as far as the far corner of its room"));
    section->addWide(lightFit_);
    roomShadowLimit_ = new QSpinBox(section);
    roomShadowLimit_->setRange(-1, 1000);
    roomShadowLimit_->setSpecialValueText(tr("No limit"));
    roomShadowLimit_->setKeyboardTracking(false);
    t.setText(roomShadowLimit_, TextRole::Mono);
    roomShadowLimit_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    roomShadowLimit_->setToolTip(tr("The most lights in one room that cast shadows. The others send without shadows "
                                    "and are listed after the export"));
    section->addRow(tr("Shadow lights per room"), roomShadowLimit_);
    lightId_ = new QLineEdit(section);
    lightId_->setPlaceholderText(tr("Light id"));
    t.setText(lightId_, TextRole::Mono);
    lightId_->setToolTip(tr("The plan id of a light marker, light strip, fixture set or lamp item. Select it on the plan "
                            "to see its id"));
    section->addRow(tr("Light"), lightId_);
    lightShadow_ = new QComboBox(section);
    lightShadow_->addItem(tr("Project default"), 0);
    lightShadow_->addItem(tr("Shadows on"), 1);
    lightShadow_->addItem(tr("Shadows off"), 2);
    section->addRow(tr("Its shadows"), lightShadow_);
    lightRange_ = new QDoubleSpinBox(section);
    prepareMetres(lightRange_, 0.0, plynth::kMaxLightRange, 0.5, tr("The light's own range. Fitted to the room when not set"));
    lightRange_->setSpecialValueText(tr("Fitted to room"));
    section->addRow(tr("Its range"), lightRange_);
    lightRole_ = new QComboBox(section);
    lightRole_->addItem(tr("By its kind"), -1);
    lightRole_->addItem(tr("Main"), static_cast<int>(plynth::LightRole::Main));
    lightRole_->addItem(tr("Task"), static_cast<int>(plynth::LightRole::Task));
    lightRole_->addItem(tr("Accent"), static_cast<int>(plynth::LightRole::Accent));
    lightRole_->setToolTip(tr("What the light is for. Main lights the room, task lights a place, accent only shows. By "
                              "its kind: strips are accents, ceiling lights and downlights main, the rest task. Counts "
                              "whether the budget is on or not"));
    section->addRow(tr("Its role"), lightRole_);
    lightReal_ = new QComboBox(section);
    lightReal_->addItem(tr("By its role"), 0);
    lightReal_->addItem(tr("Real light"), 1);
    lightReal_->addItem(tr("Glow only"), 2);
    lightReal_->setToolTip(tr("Whether Unreal Engine gets a real light for it or only its glowing strip. By its role: a "
                              "real light for main and task, glow only for accent"));
    section->addRow(tr("In Unreal"), lightReal_);
    auto* lightRow = new QWidget(section);
    auto* lightLayout = new QHBoxLayout(lightRow);
    lightLayout->setContentsMargins(0, 0, 0, 0);
    lightSet_ = new QPushButton(tr("Set for this light"), lightRow);
    lightRemove_ = new QPushButton(tr("Remove"), lightRow);
    Theme::setRole(lightSet_, Role::Secondary);
    Theme::setRole(lightRemove_, Role::Secondary);
    lightLayout->addWidget(lightSet_);
    lightLayout->addWidget(lightRemove_);
    lightLayout->addStretch(1);
    section->addWide(lightRow);
    lightList_ = hintLabel({}, section);
    lightList_->setTextFormat(Qt::PlainText);
    section->addWide(lightList_);

    section->addWide(headingLabel(tr("Cull distance for small props"), section));
    cullOn_ = new QCheckBox(tr("Stop drawing small props at a distance"), section);
    cullOn_->setToolTip(tr("Off keeps every prop drawn at any distance"));
    section->addWide(cullOn_);
    const plynth::CullBudget defaults{true, {}};
    for (const plynth::CullClass& cls : plynth::cullClasses(defaults)) {
        auto* box = new QDoubleSpinBox(section);
        prepareMetres(box, 0.0, plynth::kMaxCullDistance, 5.0,
                      tr("Beyond this distance props of this size are not drawn. Never keeps them drawn"));
        box->setSpecialValueText(tr("Never"));
        section->addRow(tr("%1, up to %2 m").arg(className(cls.name)).arg(cls.maxSide), box);
        cullDistances_[cls.name] = box;
        connect(box, &QDoubleSpinBox::valueChanged, this, &ExportChoicesGroup::readControls);
    }

    section->addWide(headingLabel(tr("Far version of the building"), section));
    farMode_ = new QComboBox(section);
    farMode_->addItem(tr("Unreal sends only"), 0);
    farMode_->addItem(tr("Every export"), 1);
    farMode_->addItem(tr("Never"), 2);
    farMode_->setToolTip(tr("One small merged mesh with one baked texture, made next to the full building. The full "
                            "building is not changed. Sends to Unreal Engine make it unless this is Never, and the "
                            "build takes longer because it bakes it. Plain exports keep the full building only, unless "
                            "this is Every export"));
    section->addRow(tr("Make a far version"), farMode_);
    farTextureSize_ = new QComboBox(section);
    fillSizes(farTextureSize_, plynth::kMinFarTextureSize, plynth::kMaxFarTextureSize, {});
    section->addRow(tr("Far texture"), farTextureSize_);
    farTriangles_ = new QSpinBox(section);
    farTriangles_->setRange(plynth::kMinFarTriangles, plynth::kMaxFarTriangles);
    farTriangles_->setSingleStep(500);
    farTriangles_->setKeyboardTracking(false);
    farTriangles_->setGroupSeparatorShown(true);
    t.setText(farTriangles_, TextRole::Mono);
    farTriangles_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    section->addRow(tr("Far triangles"), farTriangles_);
    farDistance_ = new QDoubleSpinBox(section);
    prepareMetres(farDistance_, plynth::kMinFarDistance, plynth::kMaxFarDistance, 25.0,
                  tr("The distance from where the engine swaps to the far version"));
    section->addRow(tr("Swap distance"), farDistance_);

    problem_ = new QLabel(section);
    problem_->setTextFormat(Qt::PlainText);
    problem_->setWordWrap(true);
    t.setText(problem_, TextRole::Small);
    Theme::setTone(problem_, Tone::Danger);
    problem_->setToolTip(tr("Why the last change was not saved"));
    problem_->hide();
    section->addWide(problem_);

    result_ = new QLabel(section);
    result_->setTextFormat(Qt::PlainText);
    result_->setWordWrap(true);
    t.setText(result_, TextRole::Small);
    result_->setToolTip(tr("What the last export did with these choices"));
    result_->hide();
    section->addWide(result_);

    auto* row = new QWidget(section);
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, t.unit(), 0, 0);
    reset_ = new QPushButton(tr("Turn all off"), row);
    Theme::setRole(reset_, Role::Secondary);
    reset_->setToolTip(tr("Switch every choice off and put its numbers back to the defaults"));
    rowLayout->addWidget(reset_);
    rowLayout->addStretch(1);
    section->addWide(row);

    fillControls(shown_);
    for (QCheckBox* box : {streaming_, lightsOn_, lightShadows_, lightFit_, cullOn_})
        connect(box, &QCheckBox::toggled, this, &ExportChoicesGroup::readControls);
    connect(roomShadowLimit_, &QSpinBox::valueChanged, this, &ExportChoicesGroup::readControls);
    connect(farMode_, &QComboBox::activated, this, &ExportChoicesGroup::readControls);
    connect(farTextureSize_, &QComboBox::activated, this, &ExportChoicesGroup::readControls);
    connect(farTriangles_, &QSpinBox::valueChanged, this, &ExportChoicesGroup::readControls);
    connect(farDistance_, &QDoubleSpinBox::valueChanged, this, &ExportChoicesGroup::readControls);
    connect(heroAdd_, &QPushButton::clicked, this, &ExportChoicesGroup::addHero);
    connect(heroRemove_, &QPushButton::clicked, this, &ExportChoicesGroup::removeHero);
    connect(lightSet_, &QPushButton::clicked, this, &ExportChoicesGroup::setLightChoice);
    connect(lightRemove_, &QPushButton::clicked, this, &ExportChoicesGroup::removeLightChoice);
    connect(reset_, &QPushButton::clicked, this, [this]() {
        plynth::ExportBudget budget = shown_;
        budget.partTextures = {};
        budget.lightBudget = {};
        budget.cull = {};
        budget.farProxy = {};
        fillControls(budget);
        commit(budget);
    });
}

// Shows the project's choices without announcing them as an edit.
void ExportChoicesGroup::setBudget(const plynth::ExportBudget& budget, bool editable)
{
    shown_ = budget;
    problem_->hide();
    fillControls(budget);
    for (QWidget* control : findChildren<QWidget*>()) {
        if (qobject_cast<QCheckBox*>(control) || qobject_cast<QComboBox*>(control) || qobject_cast<QSpinBox*>(control) ||
            qobject_cast<QDoubleSpinBox*>(control) || qobject_cast<QLineEdit*>(control) || qobject_cast<QPushButton*>(control))
            control->setEnabled(editable);
    }
    reset_->setEnabled(editable && !(budget.partTextures.isDefault() && budget.lightBudget.isDefault() &&
                                     budget.cull.isDefault() && budget.farProxy.isDefault()));
}

// Shows what the last export did with the choices: the lights that lost their shadows with their rooms, the props
// that got a cull distance and the far version.
void ExportChoicesGroup::setReport(const plynth::ExportBudgetReport& report)
{
    QStringList lines;
    const plynth::LightBudgetOutcome& lights = report.lightBudget;
    if (lights.enabled) {
        lines << tr("Lights: %1 handled, %2 cast shadows, %3 got a range fitted to their room.")
                     .arg(lights.lights)
                     .arg(lights.shadowLights)
                     .arg(lights.fittedRanges);
        if (!lights.lost.empty()) {
            QStringList names;
            for (const plynth::LostShadow& lost : lights.lost) {
                names << (lost.room ? tr("%1 (room %2)").arg(fromCore(lost.light), fromCore(*lost.room))
                                    : fromCore(lost.light));
            }
            lines << tr("Sent without shadows because their room was full: %1.").arg(names.join(QStringLiteral(", ")));
        }
    }
    if (report.culledProps > 0)
        lines << tr("%1 props got a cull distance.").arg(report.culledProps);
    if (report.farOutput) {
        lines << tr("Far version: %1 triangles from %2, texture %3 px, swaps at %4 m.")
                     .arg(report.farOutput->triangles)
                     .arg(report.farOutput->sourceTriangles)
                     .arg(report.farOutput->textureSize)
                     .arg(report.farOutput->distance, 0, 'f', 0);
    }
    result_->setText(lines.join(QStringLiteral("\n")));
    result_->setVisible(!lines.isEmpty());
}

// Puts a budget into the controls.
void ExportChoicesGroup::fillControls(const plynth::ExportBudget& budget)
{
    filling_ = true;
    for (const auto& [kind, box] : partSizes_) {
        const auto found = budget.partTextures.sizes.find(kind);
        box->setCurrentIndex(box->findData(found == budget.partTextures.sizes.end() ? 0 : found->second));
    }
    streaming_->setChecked(budget.partTextures.streaming);
    lightsOn_->setChecked(budget.lightBudget.enabled);
    lightShadows_->setChecked(budget.lightBudget.shadows);
    lightFit_->setChecked(budget.lightBudget.fitRange);
    roomShadowLimit_->setValue(budget.lightBudget.shadowLightsPerRoom.value_or(-1));
    plynth::CullBudget withDefaults = budget.cull;
    withDefaults.enabled = true;
    cullOn_->setChecked(budget.cull.enabled);
    for (const plynth::CullClass& cls : plynth::cullClasses(withDefaults))
        cullDistances_[cls.name]->setValue(cls.distance);
    farMode_->setCurrentIndex(!budget.farProxy.chosen ? 0 : (budget.farProxy.enabled ? 1 : 2));
    farTextureSize_->setCurrentIndex(farTextureSize_->findData(budget.farProxy.textureSize));
    farTriangles_->setValue(budget.farProxy.triangles);
    farDistance_->setValue(budget.farProxy.distance);
    updateLists();
    filling_ = false;
}

// Writes the hero material list and the per light choices as text.
void ExportChoicesGroup::updateLists()
{
    QStringList heroes;
    for (const std::string& id : shown_.partTextures.heroMaterials)
        heroes << fromCore(id);
    heroList_->setText(heroes.isEmpty() ? tr("No hero materials.") : tr("Hero materials: %1").arg(heroes.join(QStringLiteral(", "))));
    QStringList lights;
    for (const auto& [id, choice] : shown_.lightBudget.perLight) {
        QStringList parts;
        if (choice.shadow)
            parts << (*choice.shadow ? tr("shadows on") : tr("shadows off"));
        if (choice.range)
            parts << tr("range %1 m").arg(*choice.range, 0, 'f', 1);
        if (choice.role)
            parts << tr("role %1").arg(fromCore(std::string(plynth::lightRoleName(*choice.role))));
        if (choice.realLight)
            parts << (*choice.realLight ? tr("real light") : tr("glow only"));
        lights << QStringLiteral("%1: %2").arg(fromCore(id), parts.join(QStringLiteral(", ")));
    }
    lightList_->setText(lights.isEmpty() ? tr("No light has its own choice.") : lights.join(QStringLiteral("\n")));
}

// Checks a budget with core and announces it when it is accepted; says why when it is not.
void ExportChoicesGroup::commit(const plynth::ExportBudget& budget)
{
    const plynth::Status status = plynth::checkExportBudget(budget);
    if (!status.ok()) {
        problem_->setText(fromCore(status.message));
        problem_->show();
        return;
    }
    problem_->hide();
    if (budget == shown_)
        return;
    shown_ = budget;
    updateLists();
    emit budgetEdited(budget);
}

// Reads the switches and numbers after a change.
void ExportChoicesGroup::readControls()
{
    if (filling_)
        return;
    plynth::ExportBudget budget = shown_;
    budget.partTextures.sizes.clear();
    for (const auto& [kind, box] : partSizes_) {
        const int size = box->currentData().toInt();
        if (size > 0)
            budget.partTextures.sizes[kind] = size;
    }
    budget.partTextures.streaming = streaming_->isChecked();
    budget.lightBudget.enabled = lightsOn_->isChecked();
    budget.lightBudget.shadows = lightShadows_->isChecked();
    budget.lightBudget.fitRange = lightFit_->isChecked();
    budget.lightBudget.shadowLightsPerRoom = roomShadowLimit_->value() >= 0 ? std::optional<int>(roomShadowLimit_->value()) : std::nullopt;
    budget.cull.enabled = cullOn_->isChecked();
    // Only a distance that differs from the default is kept, so an untouched class follows the defaults.
    plynth::CullBudget defaults;
    defaults.enabled = true;
    std::map<std::string, double> distances;
    for (const plynth::CullClass& cls : plynth::cullClasses(defaults)) {
        const double value = cullDistances_[cls.name]->value();
        if (value != cls.distance)
            distances[cls.name] = value;
    }
    budget.cull.distances = distances;
    const int farChoice = farMode_->currentData().toInt();
    budget.farProxy.chosen = farChoice != 0;
    budget.farProxy.enabled = farChoice == 1;
    budget.farProxy.textureSize = farTextureSize_->currentData().toInt();
    budget.farProxy.triangles = farTriangles_->value();
    budget.farProxy.distance = farDistance_->value();
    commit(budget);
}

// Adds the typed material id to the hero materials.
void ExportChoicesGroup::addHero()
{
    const std::string id = heroId_->text().trimmed().toStdString();
    if (id.empty())
        return;
    plynth::ExportBudget budget = shown_;
    auto& heroes = budget.partTextures.heroMaterials;
    if (std::find(heroes.begin(), heroes.end(), id) == heroes.end())
        heroes.push_back(id);
    commit(budget);
}

// Takes the typed material id out of the hero materials.
void ExportChoicesGroup::removeHero()
{
    const std::string id = heroId_->text().trimmed().toStdString();
    plynth::ExportBudget budget = shown_;
    auto& heroes = budget.partTextures.heroMaterials;
    heroes.erase(std::remove(heroes.begin(), heroes.end(), id), heroes.end());
    commit(budget);
}

// Gives the typed light its own shadow, range, role and real light choice; a choice with nothing set takes the entry
// away.
void ExportChoicesGroup::setLightChoice()
{
    const std::string id = lightId_->text().trimmed().toStdString();
    if (id.empty())
        return;
    plynth::LightChoice choice;
    const int shadow = lightShadow_->currentData().toInt();
    if (shadow == 1)
        choice.shadow = true;
    else if (shadow == 2)
        choice.shadow = false;
    if (lightRange_->value() > 0.0)
        choice.range = lightRange_->value();
    const int role = lightRole_->currentData().toInt();
    if (role >= 0)
        choice.role = static_cast<plynth::LightRole>(role);
    const int real = lightReal_->currentData().toInt();
    if (real == 1)
        choice.realLight = true;
    else if (real == 2)
        choice.realLight = false;
    plynth::ExportBudget budget = shown_;
    if (choice.isDefault())
        budget.lightBudget.perLight.erase(id);
    else
        budget.lightBudget.perLight[id] = choice;
    commit(budget);
}

// Takes the typed light's own choice away.
void ExportChoicesGroup::removeLightChoice()
{
    const std::string id = lightId_->text().trimmed().toStdString();
    plynth::ExportBudget budget = shown_;
    budget.lightBudget.perLight.erase(id);
    commit(budget);
}

}
