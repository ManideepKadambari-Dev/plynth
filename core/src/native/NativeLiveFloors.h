#pragma once

#include "../FaceLines.h"
#include "../KitPieces.h"
#include "../SlotNames.h"
#include "steps/ExportState.h"

#include "plynth/core/Export.h"
#include "plynth/core/Project.h"
#include "plynth/core/Status.h"
#include "plynth/core/native/NativeScene.h"

#include <filesystem>
#include <optional>
#include <set>
#include <stop_token>
#include <string>

// A few floors of a building made the way a build and a send make the whole, in memory and for one live change. It uses the
// steps of the build and of the export, and leaves out what a live change does not show: the far version, the pictures,
// the lights, the checks and every file of the send.
namespace plynth::livefloors {

// The slot names of the whole building in each of the plans a build and an export make of it (SlotNames.h), and where the
// patterns of its faces start (FaceLines.h), and the pieces of its kit (KitPieces.h).
struct WholeNames {
    SlotNames build;
    SlotNames kit;
    SlotNames parts;
    FaceLines lines;
    KitPieces pieces;
};

// Works the slot names out from the whole project as it was sent.
WholeNames wholeNames(const Project& project, const std::optional<LibraryPaths>& library);

struct FloorsRequest {
    ExportRequest send;                            // the project cut down to the floors, the project folder, the library and the link's choices
    const WholeNames* names = nullptr;
    std::optional<nativeexport::GlassFrame> glass; // what the sent glass was marked by
    std::filesystem::path work;                    // a folder of its own for kept work
};

struct FloorsMade {
    Status status;
    NativeScene scene;
    NativeOpeningsGlass openings;
    std::optional<nativeexport::GlassFrame> glass; // where the one mesh of the glass stands, as a send keeps it
    std::set<std::string> problems; // what could not be built, each as its code and the object
    bool kit = false;               // the kit's pieces are in the scene
};

// Makes the floors. Takes no lock and writes only into the work folder.
FloorsMade makeFloors(const FloorsRequest& request, std::stop_token stop);

}
