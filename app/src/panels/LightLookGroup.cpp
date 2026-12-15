#include "LightLookGroup.h"

#include "catalog/LibraryHost.h"
#include "document/Selection.h"
#include "inspector/Sections.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/IesProfiles.h>
#include <plynth/core/LightFixtures.h>
#include <plynth/core/LightPlan.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/commands/LightPlanCommands.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Adds a muted name in the left column of a new row and returns the row.
int addName(QGridLayout* grid, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    auto* name = new QLabel(text, grid->parentWidget());
    t.setText(name, TextRole::Label);
    t.setRole(name, Role::Hint);
    name->setToolTip(tip);
    const int row = grid->rowCount();
    grid->addWidget(name, row, 0, Qt::AlignVCenter);
    return row;
}

// Adds a box on a new row.
QComboBox* addCombo(QGridLayout* grid, const QString& text, const QString& tip)
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip);
    auto* box = new QComboBox(grid->parentWidget());
    t.setText(box, TextRole::Body);
    box->setStyle(t.controlStyle());
    box->setToolTip(tip);
    grid->addWidget(box, row, 1);
    return box;
}

// Adds a number box on a new row. Its lowest value can stand for "default" through its special text.
QDoubleSpinBox* addSpin(QGridLayout* grid, const QString& text, const QString& tip, double min, double max, double step,
                        int decimals, const QString& suffix, const QString& special = QString())
{
    const Theme& t = Theme::instance();
    const int row = addName(grid, text, tip);
    auto* spin = new QDoubleSpinBox(grid->parentWidget());
    spin->setRange(min, max);
    spin->setSingleStep(step);
    spin->setDecimals(decimals);
    spin->setSuffix(suffix);
    if (!special.isEmpty())
        spin->setSpecialValueText(special);
    spin->setKeyboardTracking(false);
    t.setText(spin, TextRole::Mono);
    spin->setStyle(t.controlStyle());
    spin->setToolTip(tip);
    grid->addWidget(spin, row, 1);
    return spin;
}

}

// Adds the rows of the group and runs SetLightLookCommand on each change.
LightLookGroup::LightLookGroup(ToolController& controller, Selection& selection, QGridLayout* grid, QObject* parent)
    : QObject(parent), controller_(controller), selection_(selection)
{
    grid = openSection(grid, tr("Fixture and beam"));

    fixture_ = addCombo(grid, tr("Fixture"),
                        tr("The fitting Plynth builds round the light, which also shapes how it shines. A lamp asset "
                           "swapped in takes its place"));
    fixture_->addItem(tr("None (a plain light)"), QString());
    for (const plynth::LightFixtureType* type : plynth::allLightFixtures())
        fixture_->addItem(fromCore(type->name()), fromCore(type->id()));

    role_ = addCombo(grid, tr("Role"),
                     tr("The light's layer: main lights the room, task lights a place where something is done, accent "
                        "picks out walls and paths and stays on low at night"));
    role_->addItem(tr("None"), QString());
    role_->addItem(tr("Main"), QStringLiteral("main"));
    role_->addItem(tr("Task"), QStringLiteral("task"));
    role_->addItem(tr("Accent"), QStringLiteral("accent"));

    rotation_ = addSpin(grid, tr("Facing"), tr("Degrees clockwise on the plan, the way a wall fixture faces"), 0.0, 359.9, 5.0, 1,
                        tr(" deg"));
    lumens_ = addSpin(grid, tr("Output"), tr("The light's output in lumens. Default takes the usual output of its kind and room"),
                      0.0, plynth::kMaxPlannedLumens, 50.0, 0, tr(" lm"), tr("Default"));
    kelvin_ = addSpin(grid, tr("Colour temperature"),
                      tr("Warm light is about 2700 K, neutral 4000 K. Default is Plynth's warm white"), plynth::kMinKelvin - 1.0,
                      plynth::kMaxKelvin, 100.0, 0, tr(" K"), tr("Default"));

    ies_ = addCombo(grid, tr("IES profile"),
                    tr("The shape of the beam in Unreal. Plynth's own profiles are made for Plynth; import your own .ies "
                       "files with plynth ies import"));
    iesBrightness_ = new QCheckBox(tr("Brightness from the profile"), grid->parentWidget());
    iesBrightness_->setToolTip(tr("Take the brightness from the IES profile instead of the output in lumens"));
    grid->addWidget(iesBrightness_, grid->rowCount(), 0, 1, 2);
    importIes_ = new QPushButton(tr("Import IES file..."), grid->parentWidget());
    importIes_->setToolTip(tr("Add an .ies light profile to the library, then give it to this light"));
    grid->addWidget(importIes_, grid->rowCount(), 0, 1, 2);

    const QString sceneTip = tr("The light's level in this light scene, from 0 (off) to 1 (full)");
    scenes_[0] = addSpin(grid, tr("Day level"), sceneTip, 0.0, 1.0, 0.1, 2, QString());
    scenes_[1] = addSpin(grid, tr("Evening level"), sceneTip, 0.0, 1.0, 0.1, 2, QString());
    scenes_[2] = addSpin(grid, tr("Night level"), sceneTip, 0.0, 1.0, 0.1, 2, QString());

    editors_ = {fixture_, role_, rotation_, lumens_, kelvin_, ies_, iesBrightness_, importIes_, scenes_[0], scenes_[1], scenes_[2]};
    connect(importIes_, &QPushButton::clicked, this, [this]() { importProfile(); });
    connect(fixture_, &QComboBox::activated, this, [this]() { edit(); });
    connect(role_, &QComboBox::activated, this, [this]() { edit(); });
    connect(ies_, &QComboBox::activated, this, [this]() { edit(); });
    connect(iesBrightness_, &QCheckBox::clicked, this, [this]() { edit(); });
    for (QDoubleSpinBox* spin : {rotation_, lumens_, kelvin_, scenes_[0], scenes_[1], scenes_[2]})
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this]() { edit(); });
}

// Reads the boxes into a look and runs the command; the boxes go back to the light's values on a refusal.
void LightLookGroup::edit()
{
    if (refreshing_ || selection_.kind() != SelectionKind::Light)
        return;
    const plynth::Floor* floor = controller_.floor();
    const plynth::LightMarker* light = floor ? plynth::findLight(*floor, selection_.id().toStdString()) : nullptr;
    if (light == nullptr)
        return;
    plynth::LightLook look = plynth::lightLookOf(*light);
    const QString fixture = fixture_->currentData().toString();
    look.fixture.reset();
    if (!fixture.isEmpty())
        look.fixture = fixture.toStdString();
    look.role = plynth::lightRoleFromName(role_->currentData().toString().toStdString());
    look.rotation = rotation_->value();
    look.lumens.reset();
    if (lumens_->value() > lumens_->minimum())
        look.lumens = lumens_->value();
    look.kelvin.reset();
    if (kelvin_->value() > kelvin_->minimum())
        look.kelvin = kelvin_->value();
    const QString ies = ies_->currentData().toString();
    look.ies.reset();
    if (!ies.isEmpty())
        look.ies = ies.toStdString();
    look.iesBrightness = iesBrightness_->isChecked();
    look.scenes.clear();
    for (std::size_t i = 0; i < plynth::kLightScenes.size(); ++i)
        look.scenes.push_back({std::string(plynth::kLightScenes[i]), scenes_[i]->value()});
    if (look == plynth::lightLookOf(*light))
        return;
    if (!controller_.run(std::make_unique<plynth::SetLightLookCommand>(light->id, look)).ok())
        refresh();
}

// Asks for an .ies file, copies it into the library's ies folder after reading it (a profile of the same name is
// replaced) and gives it to the selected light.
void LightLookGroup::importProfile()
{
    if (controller_.library() == nullptr || controller_.catalog() == nullptr) {
        controller_.showMessage(tr("Open a library first. Imported IES profiles are kept in it."));
        return;
    }
    const QString file = QFileDialog::getOpenFileName(controller_.dialogParent(), tr("Pick an IES light profile"), QString(),
                                                      tr("IES light profiles (*.ies *.IES)"));
    if (file.isEmpty())
        return;
    plynth::IesProfileInfo imported;
    const plynth::Status status = plynth::importIesFile(controller_.library()->paths().root,
                                                        plynth::pathFromUtf8(file.toStdString()), std::string(), true, imported);
    if (!status.ok()) {
        controller_.showMessage(fromCore(status.message));
        return;
    }
    refresh();
    ies_->setCurrentIndex(std::max(0, ies_->findData(fromCore(imported.name))));
    edit();
    controller_.showNotice(tr("Imported the IES profile %1.").arg(fromCore(imported.name)));
}

// Fills the boxes from the selected light, with the library's IES profiles in the profile list.
void LightLookGroup::refresh()
{
    if (selection_.kind() != SelectionKind::Light)
        return;
    const plynth::Floor* floor = controller_.floor();
    const plynth::LightMarker* light = floor ? plynth::findLight(*floor, selection_.id().toStdString()) : nullptr;
    if (light == nullptr)
        return;
    refreshing_ = true;
    std::vector<QSignalBlocker> blockers;
    for (QWidget* editor : editors_)
        blockers.emplace_back(editor);
    fixture_->setCurrentIndex(std::max(0, fixture_->findData(light->fixture ? fromCore(*light->fixture) : QString())));
    role_->setCurrentIndex(std::max(0, role_->findData(light->role ? fromCore(plynth::lightRoleName(*light->role)) : QString())));
    rotation_->setValue(light->rotation);
    lumens_->setValue(light->lumens ? *light->lumens : lumens_->minimum());
    kelvin_->setValue(light->kelvin ? *light->kelvin : kelvin_->minimum());
    const std::filesystem::path root = controller_.library() ? controller_.library()->paths().root : std::filesystem::path();
    ies_->clear();
    ies_->addItem(tr("None"), QString());
    for (const plynth::IesProfileInfo& profile : plynth::listIesProfiles(root))
        ies_->addItem(profile.builtIn ? fromCore(profile.name) : tr("%1 (library)").arg(fromCore(profile.name)), fromCore(profile.name));
    if (light->ies && ies_->findData(fromCore(*light->ies)) < 0)
        ies_->addItem(tr("%1 (missing)").arg(fromCore(*light->ies)), fromCore(*light->ies));
    ies_->setCurrentIndex(std::max(0, ies_->findData(light->ies ? fromCore(*light->ies) : QString())));
    iesBrightness_->setChecked(light->iesBrightness);
    for (std::size_t i = 0; i < plynth::kLightScenes.size(); ++i)
        scenes_[i]->setValue(plynth::sceneLevelIn(std::string(plynth::kLightScenes[i]), *light));
    refreshing_ = false;
}

}
