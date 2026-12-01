#include "SelectTool.h"

#include "document/Selection.h"
#include "tools/ToolController.h"

#include <plynth/core/Furnish.h>
#include <plynth/core/Snapping.h>

#include <QAction>
#include <QMenu>
#include <QString>

#include <optional>
#include <string>
#include <string_view>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

}

// Shows the menu of the room under a right click: furnish it with the preset that suits its type, furnish it with
// any other preset, or replace the furnishing just made with another try. Returns false when no room is there.
bool SelectTool::showRoomMenu(const ToolMouse& mouse)
{
    const plynth::Floor* floor = host_.floor();
    const std::optional<double> ppm = host_.pixelsPerMetre();
    if (floor == nullptr || !ppm.has_value() || host_.document().isReadOnly())
        return false;
    const plynth::Vec2 at{mouse.scene.x() / *ppm, mouse.scene.y() / *ppm};
    const plynth::Pick pick = plynth::pickAt(*floor, at, host_.snapRadiusMetres());
    if (pick.kind != plynth::PickKind::Room)
        return false;
    const plynth::Room* room = plynth::findRoom(*floor, pick.id);
    if (room == nullptr)
        return false;
    const plynth::Id roomId = room->id;
    host_.selection().set(SelectionKind::Room, QString::fromStdString(roomId));

    const plynth::FurnishPreset* suited = room->type.has_value() ? plynth::furnishPresetForRoomType(*room->type) : nullptr;
    const bool haveLibrary = host_.catalog() != nullptr;

    QMenu menu(host_.dialogParent());
    menu.setToolTipsVisible(true);
    QAction* furnish = menu.addAction(QObject::tr("Furnish this room"));
    furnish->setToolTip(suited != nullptr
                            ? QObject::tr("Fill the room with the %1 furniture from the library, as one undo step")
                                  .arg(fromCore(suited->name()))
                            : QObject::tr("Give this room a type, or use Furnish as, to choose what goes in it"));
    furnish->setEnabled(haveLibrary && suited != nullptr);
    QObject::connect(furnish, &QAction::triggered, &menu, [this, roomId]() { host_.furnishRoom(roomId, std::string(), 0); });

    QMenu* as = menu.addMenu(QObject::tr("Furnish as"));
    as->setToolTipsVisible(true);
    as->setToolTip(QObject::tr("Choose which furnishing preset fills this room"));
    as->setEnabled(haveLibrary);
    for (const plynth::FurnishPreset* preset : plynth::allFurnishPresets()) {
        QAction* entry = as->addAction(fromCore(preset->name()));
        entry->setToolTip(QObject::tr("Fill the room with the %1 furniture from the library").arg(fromCore(preset->name())));
        const std::string presetId(preset->id());
        QObject::connect(entry, &QAction::triggered, &menu,
                         [this, roomId, presetId]() { host_.furnishRoom(roomId, presetId, 0); });
    }

    QAction* another = menu.addAction(QObject::tr("Try another furnishing"));
    another->setToolTip(QObject::tr("Take back the furnishing just made and place other assets of the same kind"));
    another->setEnabled(host_.canTryAnotherFurnishing(roomId));
    QObject::connect(another, &QAction::triggered, &menu, [this, roomId]() {
        host_.tryAnotherFurnishing(roomId, host_.lastFurnishPreset(), host_.lastFurnishSeed() + 1);
    });
    menu.exec(mouse.global);
    return true;
}

}
