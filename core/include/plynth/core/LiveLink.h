#pragma once

#include <plynth/core/EngineLink.h>
#include <plynth/core/ExportAssembly.h>
#include <plynth/core/Library.h>
#include <plynth/core/catalog/MaterialInfo.h>

#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Live changes: a moved, turned, removed or repeated item, a moved light, or other paint on a wall, floor or ceiling
// goes straight into the building that is open in the editor, with no build, no export and no send. A change always says
// how the plan differs from the last full send, never from the change before it, so undo needs nothing of its own and a
// lost change does no harm. What cannot go live (walls, new assets, sizes) is left for the next build and send, and the
// answer says so. Paint goes live when a whole material slot changes from one library material to another that an earlier
// send of the project brought over. It still waits for a send too, because the far version of the building keeps its
// old look until then.
namespace plynth {

// One mesh of an item: the place it was sent at and its new one. No new place takes it out.
struct LivePart {
    std::string mesh;
    AssemblyTransform from;
    std::optional<AssemblyTransform> to;
};

// One more copy of a mesh the building already has, like the one sent at a place.
struct LiveCopy {
    std::string mesh;
    AssemblyTransform like;
    AssemblyTransform to;
};

// A light by the name of its component and its new place. No new place takes it out.
struct LiveLight {
    std::string name;
    std::optional<AssemblyTransform> to;
};

// A material slot that shows another library material than at the last full send.
struct LivePaint {
    std::string slot;     // the key in the materials file, such as Living_Wall
    std::string material; // the library material it shows now
    std::string entry;    // its entry of the materials file as a full send writes it for this slot, as JSON text
    TileSize sentTile;    // the tile size the texture coordinates in the editor were made for, in metres
    TileSize tile;        // the tile size of the new material
};

// What differs between the plan and the last full send.
struct LiveChange {
    std::string baseJob;     // the job id of the full send it starts from
    std::string contentPath; // the building's folder in the editor
    std::vector<LivePart> parts;
    std::vector<LiveCopy> copies;
    std::vector<LiveLight> lights;
    std::vector<LivePaint> paint;
    bool needsBuild = false; // something else changed too, which only a build and a send bring over
    bool onlyFar = false;    // the build is needed only because the far version of the building keeps its old paint

    bool empty() const { return parts.empty() && copies.empty() && lights.empty() && paint.empty(); }
};

// A material slot of a wall, floor or ceiling and every place of the plan it takes its material from.
struct LiveSlot {
    std::string key;                  // the slot's name while it shows one material, such as Living_Wall
    std::vector<std::string> sources; // such as "room_wall:r3", "wall_outside:w1" or "default:floor"
    bool mixed = false;               // something that cannot be repainted live shows in it too
};

// A library material as an earlier full send wrote it.
struct LiveLook {
    std::string entry;                        // its entry in the materials file, as JSON text
    TileSize tile;                            // in metres
    std::string placement;                    // its texture offset and turn, as text
    std::map<std::string, std::string> files; // its pictures in the library, each with its size and time as text
};

// What live paint needs to know of a full send.
struct LivePaintFacts {
    std::vector<LiveSlot> slotList;
    std::map<std::string, std::string> shown; // the library material of each key of the materials file
    std::map<std::string, LiveLook> looks;    // by library material id
};

// What the last full send put in the editor, as far as live changes need it.
struct LiveBase {
    struct Part {
        std::string mesh;
        std::array<double, 16> matrix{}; // row by row, the position in the last column
    };
    std::string jobId;
    std::string contentPath;
    Plan plan;            // as the user had it, not as the build filled it in
    std::string settings; // the project settings that count for a build, as text
    std::map<Id, std::vector<Part>> parts;              // by item or light id
    std::map<Id, std::vector<LiveLight>> lights;        // by the id of the item or light marker, each with its place
    LivePaintFacts paint;
};

// The folder of a link that keeps the last full send for live changes, inside build/links/<id>/.
inline constexpr std::string_view kLiveFolder = "live";

// Works out which places of the plan give each wall, floor and ceiling slot its material, with the code a build uses.
// Takes as long as planning a build, so it is done once for a send. Empty when the build itself picks materials.
std::vector<LiveSlot> liveSlots(const Project& project);

// Works out what live paint needs from a send: the slots, and the materials the materials file lists.
LivePaintFacts livePaintFacts(const Project& project, const std::filesystem::path& materialsFile,
                              const std::optional<LibraryPaths>& library);

// Keeps what a good full send of a project delivered, or forgets it when the send left parts out. Called under the
// build lock. The materials of earlier sends with the same settings stay known, so their paint can come back live.
void keepLiveBase(const std::filesystem::path& projectFolder, std::string_view link, const Project& project,
                  const EngineLinkReport& report, bool complete, LivePaintFacts paint = {});

// True when a full send has been kept, so changes can go live. Reads no file.
bool hasLiveBase(const std::filesystem::path& projectFolder, std::string_view link);

// Reads what the last full send delivered. Null when there is none. The last one read is kept in memory.
std::shared_ptr<const LiveBase> readLiveBase(const std::filesystem::path& projectFolder, std::string_view link);

// Works out how a plan differs from the last full send.
LiveChange liveChange(const LiveBase& base, const Plan& plan);

// Adds the slots that show another material than at the last full send to a change, and says what of it needs a build.
void livePaint(const LiveBase& base, const Project& project, LiveChange& change);

// The message an engine's script reads.
std::string liveChangeJson(const LiveChange& change);

// How a live change ended.
struct LiveReport {
    Status status;           // not ok when the editor could not take it
    bool skipped = false;    // nothing to do: no full send yet, or the editor is not open
    bool needsBuild = false; // some or all of the changes wait for a build and a send
    bool onlyFar = false;    // all of them show, and only the far version of the building waits
    int changed = 0;         // parts of the building that changed in the editor
    std::string message;
    double ms = 0.0;
};

// Brings the building in the linked editor to the plan as far as that goes live. Blocks, usually well under a tenth of
// a second.
LiveReport runLiveLink(const std::filesystem::path& projectFolder, std::string_view link, const Project& project,
                       std::stop_token stop = {});

}
