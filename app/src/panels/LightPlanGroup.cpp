#include "LightPlanGroup.h"

#include "document/Selection.h"
#include "inspector/Sections.h"
#include "theme/Theme.h"
#include "tools/ToolController.h"

#include <plynth/core/LightPlan.h>
#include <plynth/core/catalog/BuildChoices.h>
#include <plynth/core/commands/LightPlanCommands.h>

#include <QComboBox>
#include <QGridLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>

#include <map>
#include <memory>
#include <optional>
#include <string>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

}

// Adds the title and rows of the group: the scene box on the building page, then Plan and Clear.
LightPlanGroup::LightPlanGroup(ToolController& controller, Selection& selection, QGridLayout* grid, Target target, QObject* parent)
    : QObject(parent), controller_(controller), selection_(selection), target_(target)
{
    const Theme& t = Theme::instance();
    grid = openSection(grid, tr("Light plan"));

    if (target_ == Target::Building) {
        const QString sceneTip = tr("The light scene the build and the exports use. Each planned light has its own level "
                                    "in each scene: by day only rooms without windows are lit, in the evening every "
                                    "layer is on with the main lights dimmed, at night only low accent lights stay on");
        auto* name = new QLabel(tr("Scene"), grid->parentWidget());
        t.setText(name, TextRole::Label);
        t.setRole(name, Role::Hint);
        name->setToolTip(sceneTip);
        const int row = grid->rowCount();
        grid->addWidget(name, row, 0, Qt::AlignVCenter);
        scene_ = new QComboBox(grid->parentWidget());
        t.setText(scene_, TextRole::Body);
        scene_->setStyle(t.controlStyle());
        scene_->setToolTip(sceneTip);
        scene_->addItem(tr("Every light at full"), QString());
        scene_->addItem(tr("Day"), QStringLiteral("day"));
        scene_->addItem(tr("Evening"), QStringLiteral("evening"));
        scene_->addItem(tr("Night"), QStringLiteral("night"));
        grid->addWidget(scene_, row, 1);
        editors_.push_back(scene_);
        connect(scene_, &QComboBox::activated, this, [this](int index) {
            if (refreshing_)
                return;
            const QString chosen = scene_->itemData(index).toString();
            std::optional<std::string> scene;
            if (!chosen.isEmpty())
                scene = chosen.toStdString();
            if (scene != controller_.document().plan().lightScene)
                controller_.run(std::make_unique<plynth::SetLightSceneCommand>(scene));
            refresh();
        });
    }

    const bool room = target_ == Target::Room;
    plan_ = new QPushButton(room ? tr("Plan lights for this room") : tr("Plan lights for the building"), grid->parentWidget());
    plan_->setToolTip(room ? tr("Place main, task and accent lights by the room's type, its size, its windows and its "
                                "furniture, as one undo step. Planning again replaces the planned lights; lights you "
                                "placed yourself stay")
                           : tr("Place main, task and accent lights in every room by its type, and entrance lights, "
                                "facade uplights and path bollards outside the ground floor, as one undo step"));
    grid->addWidget(plan_, grid->rowCount(), 0, 1, 2);
    editors_.push_back(plan_);

    clear_ = new QPushButton(room ? tr("Clear this room's planned lights") : tr("Clear every planned light"), grid->parentWidget());
    clear_->setToolTip(tr("Take away the lights the light plan placed. Lights you placed yourself stay"));
    Theme::setRole(clear_, Role::Danger);
    grid->addWidget(clear_, grid->rowCount(), 0, 1, 2);
    editors_.push_back(clear_);

    note_ = new QLabel(grid->parentWidget());
    note_->setWordWrap(true);
    t.setText(note_, TextRole::Small);
    t.setRole(note_, Role::Hint);
    grid->addWidget(note_, grid->rowCount(), 0, 1, 2);

    connect(plan_, &QPushButton::clicked, this, [this]() {
        if (!refreshing_)
            plan();
    });
    connect(clear_, &QPushButton::clicked, this, [this]() {
        if (!refreshing_)
            clear();
    });
}

// Plans the room or the building with the library's lamps when a library is open, and says how many lights went in.
void LightPlanGroup::plan()
{
    plynth::LightPlanScope scope;
    if (target_ == Target::Room) {
        if (selection_.kind() != SelectionKind::Room)
            return;
        scope.room = selection_.id().toStdString();
    }
    plynth::LightPlanInputs inputs;
    std::map<std::string, std::vector<std::string>> categories;
    if (plynth::AssetCatalog* assets = controller_.catalog()) {
        const plynth::BuildChoices choices = plynth::buildChoicesFrom(assets, nullptr);
        for (const plynth::AssetChoice& choice : choices.assets)
            categories[choice.id] = choice.categories;
        inputs.lamps = choices.assets;
    }
    inputs.categoriesOf = [&categories](const std::string& asset) {
        const auto it = categories.find(asset);
        return it == categories.end() ? std::vector<std::string>{} : it->second;
    };
    const plynth::LightPlanResult planned = plynth::planLighting(controller_.document().plan(), scope, inputs);
    if (!planned.status.ok()) {
        controller_.showMessage(fromCore(planned.status.message));
        return;
    }
    int count = 0;
    for (const plynth::PlannedRoomLights& r : planned.rooms)
        count += static_cast<int>(r.lights.size());
    if (controller_.run(std::make_unique<plynth::PlanLightingCommand>(planned.rooms)).ok())
        controller_.showNotice(tr("Planned %n light(s). Each one can be moved, changed or removed.", nullptr, count));
    refresh();
}

// Clears the planned lights of the room or the building.
void LightPlanGroup::clear()
{
    plynth::LightPlanScope scope;
    if (target_ == Target::Room) {
        if (selection_.kind() != SelectionKind::Room)
            return;
        scope.room = selection_.id().toStdString();
    }
    if (target_ == Target::Building) {
        const auto answer = QMessageBox::question(clear_->window(), tr("Clear planned lights"),
                                                  tr("Take away every light the light plan placed in the building? Lights you placed yourself stay. Undo brings them back."));
        if (answer != QMessageBox::Yes)
            return;
    }
    controller_.run(std::make_unique<plynth::ClearPlannedLightsCommand>(scope));
    refresh();
}

// Shows the scene and the count of planned lights in the room or the building.
void LightPlanGroup::refresh()
{
    if (target_ == Target::Room && selection_.kind() != SelectionKind::Room)
        return;
    refreshing_ = true;
    const plynth::Plan& plan = controller_.document().plan();
    if (scene_ != nullptr) {
        const QSignalBlocker blocker(scene_);
        const int at = scene_->findData(plan.lightScene ? fromCore(*plan.lightScene) : QString());
        scene_->setCurrentIndex(at < 0 ? 0 : at);
    }
    const std::string room = target_ == Target::Room ? selection_.id().toStdString() : std::string();
    int planned = 0;
    for (const plynth::Floor& floor : plan.floors) {
        for (const plynth::LightMarker& light : floor.lights) {
            if (light.planned && (room.empty() || light.room == room))
                ++planned;
        }
    }
    const bool editable = !controller_.document().isReadOnly();
    plan_->setEnabled(editable);
    clear_->setEnabled(editable && planned > 0);
    if (planned > 0)
        note_->setText(tr("%n planned light(s). Select one on the plan to change it.", nullptr, planned));
    else if (controller_.catalog() == nullptr)
        note_->setText(tr("Plynth's own fixtures are used. With a library open, lamps tagged with a fixture's name "
                          "(for example pendant) stand in for them."));
    else
        note_->clear();
    refreshing_ = false;
}

}
