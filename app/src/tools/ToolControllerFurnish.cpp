#include "ToolController.h"

#include "catalog/LibraryHost.h"
#include "document/Selection.h"

#include <plynth/core/Furnish.h>
#include <plynth/core/InteriorStyles.h>
#include <plynth/core/Library.h>
#include <plynth/core/catalog/BuildChoices.h>
#include <plynth/core/commands/FurnishCommands.h>

#include <QString>

#include <filesystem>
#include <memory>
#include <utility>
#include <vector>

namespace plynth::app {

namespace {

// Turns a core text into Qt text.
QString fromCore(const std::string& text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// The furnishing order of a room's interior style (its furniture, then assets tagged with it, then Plynth's own
// items), or the usual order when the room has no style or it cannot be found.
plynth::FurnishPreference stylePreference(const plynth::Room& room, const LibraryHost* library)
{
    if (!room.interiorStyle)
        return {};
    const std::filesystem::path styles = plynth::sampleStylesFolder();
    const std::filesystem::path samples = styles.empty() ? std::filesystem::path() : plynth::sampleInteriorStylesFolder(styles);
    const std::filesystem::path user = library != nullptr && library->hasLibrary()
                                           ? plynth::libraryInteriorStylesFolder(library->paths().root)
                                           : std::filesystem::path();
    const plynth::InteriorStyleList list = plynth::listInteriorStyles(samples, user);
    const plynth::InteriorStyle* style = plynth::findInteriorStyle(list, *room.interiorStyle);
    if (style == nullptr)
        return {};
    return plynth::furnishPreferenceFor(plynth::interiorRoomLook(*style, room.type), plynth::plynthItemIds());
}

}

// Plans the furniture of a preset for a room of the shown floor and places it with FurnishRoomCommand, as one undo
// step. The answer in the status bar says how many items went in and which slots found nothing that fits.
bool ToolController::furnishRoom(const plynth::Id& roomId, const std::string& presetId, std::uint32_t seed)
{
    const plynth::Floor* floor = this->floor();
    const plynth::Room* room = floor == nullptr ? nullptr : plynth::findRoom(*floor, roomId);
    if (room == nullptr) {
        showMessage(tr("This room is not on the shown floor."));
        return false;
    }
    plynth::AssetCatalog* assets = catalog();
    if (assets == nullptr) {
        showMessage(tr("Open a library first. The furniture comes from its assets."));
        return false;
    }
    const plynth::FurnishPreset* preset = nullptr;
    if (!presetId.empty()) {
        preset = plynth::findFurnishPreset(presetId);
    } else if (room->type.has_value()) {
        preset = plynth::furnishPresetForRoomType(*room->type);
    }
    if (preset == nullptr) {
        showMessage(presetId.empty() ? tr("No furnishing suits this room. Choose a preset in its Properties.")
                                     : tr("There is no furnishing preset %1.").arg(fromCore(presetId)));
        return false;
    }
    const plynth::BuildChoices choices = plynth::buildChoicesFrom(assets, nullptr);
    const plynth::FurnishPlan planned = plynth::planFurnishing(*floor, *room, *preset, choices.assets, seed,
                                                               stylePreference(*room, library()));
    if (!planned.status.ok()) {
        showMessage(fromCore(planned.status.message));
        return false;
    }
    if (planned.items.empty()) {
        QString why;
        for (const plynth::FurnishSkip& skip : planned.skipped)
            why += QLatin1Char(' ') + fromCore(skip.reason);
        showMessage(tr("Nothing could be placed in this room.") + why);
        return false;
    }
    std::vector<plynth::Item> items;
    for (const plynth::FurnishedItem& made : planned.items)
        items.push_back(made.item);
    const plynth::Id floorId = floor->id;
    const int count = static_cast<int>(items.size());
    const int skipped = static_cast<int>(planned.skipped.size());
    furnishRunning_ = true;
    const plynth::Status status = run(std::make_unique<plynth::FurnishRoomCommand>(floorId, std::move(items)));
    furnishRunning_ = false;
    if (!status.ok())
        return false;
    furnishedRoom_ = roomId;
    furnishSeed_ = seed;
    furnishPreset_ = presetId;
    QString text = tr("Placed %n item(s) in this room with the %1 preset.", nullptr, count).arg(fromCore(std::string(preset->name())));
    if (skipped > 0)
        text += QLatin1Char(' ') + tr("%n place(s) found nothing that fits: ", nullptr, skipped) + fromCore(planned.skipped.front().reason);
    showNotice(text);
    emit furnishingChanged();
    return true;
}

// Says whether the last change was the furnishing of this room, so it can be taken back.
bool ToolController::canTryAnotherFurnishing(const plynth::Id& roomId) const
{
    return !roomId.empty() && furnishedRoom_ == roomId && document_.canUndo() && document_.undoName() == "Furnish room";
}

// Undoes the furnishing just made and furnishes again with another seed. When the new furnishing places nothing,
// the old one is brought back so the room is never left empty by a try.
bool ToolController::tryAnotherFurnishing(const plynth::Id& roomId, const std::string& presetId, std::uint32_t seed)
{
    if (!canTryAnotherFurnishing(roomId)) {
        showMessage(tr("The last change was not the furnishing of this room, so there is nothing to replace. Furnish it first."));
        return false;
    }
    furnishRunning_ = true;
    document_.undo();
    furnishRunning_ = false;
    if (furnishRoom(roomId, presetId, seed))
        return true;
    furnishRunning_ = true;
    static_cast<void>(document_.redo());
    furnishRunning_ = false;
    furnishedRoom_ = roomId;
    return false;
}

}
