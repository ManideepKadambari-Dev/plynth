#pragma once

#include <plynth/core/EngineLink.h>
#include <plynth/core/Export.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/LightBudgetPlan.h>

namespace plynth {

// Asks an export for what an engine link needs, with the choices the user made for the link. A full send and a live
// change both use it, so they make the same meshes.
inline void applyLinkOptions(ExportRequest& request, const EngineLink& link, const EngineLinkOptions& options, const SharedExportOptions& shared)
{
    request.settings.profile = link.profile();
    ExportShaping& shaping = request.settings.shaping;
    shaping = link.shaping();
    shaping.mergeParts = shaping.mergeParts && options.mergeParts;
    shaping.atlas = shared.atlas;
    shaping.trimSheet = shared.trimSheets;
    shaping.bakeWear = shared.bakeWear;
    shaping.splitInterior = shared.splitInterior;
    shaping.interiorFloors = options.interiorFloors;
    shaping.exteriorOnly = shared.exteriorVersion;
    shaping.shellOnly = shared.shellOnly;
    shaping.fakeInteriors = options.fakeInteriors;
    shaping.fakeInteriorsFolder = options.interiorsFolder;
    shaping.fakeInteriorsCell = kInteriorPictureSize;
    request.kit = options.kit;
    request.gameplay = options.gameplay;
    request.lightRules = LightRules{true, options.shadowsPerRoom, options.allShadows};
}

}
