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
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

// Live changes: a moved, turned, removed or repeated item, a moved light, or other paint on a wall, floor or ceiling
// goes straight into the building that is open in the editor, with no build, no export and no send. A change always says
// how the plan differs from the last full send, never from the change before it, so undo needs nothing of its own and a
// lost change does no harm. What cannot go live (new assets, floor heights, roofs) is left for the next build and send, and
// the answer says so. Paint goes live when a whole material slot changes from one library material to another that an earlier
// send of the project brought over. It still waits for a send too, because the far version of the building keeps its
// old look until then.
//
// A changed wall, window or door, and paint of one room that shares its slot with others, change the building's own meshes.
// Then only the floors round the change are made, twice: as they were sent and as they are now. What differs between the
// two is put into the building in the editor. Every mesh that goes must be one the last full send delivered, or the change
// waits. Such a change always needs a build and a send as well, for the far version, the gameplay files and the real doors.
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

// A mesh made for a live change. It becomes an asset of its own, so the ones of the last full send stay as they are.
struct LiveMesh {
    std::string asset;
    std::string hash;
    std::vector<std::string> slotNames;
    bool translucent = false;
    bool panes = false; // the building's glass, whose panes carry marks
};

// One placed mesh of the building that shows another mesh, another place or other materials. keys has the material of each
// slot, empty for one that stays as it is.
struct LiveSwap {
    std::string mesh; // the asset the last full send delivered
    AssemblyTransform from;
    AssemblyTransform to;
    std::string made; // the new asset; empty keeps the mesh
    std::vector<std::string> keys;
    std::vector<std::string> wasSlots; // the slot names of the sent mesh
    // Slots of the sent mesh to hide. Then the mesh stays, and made, when there is one, shows beside it.
    std::vector<std::string> hidden;
};

// One more part of the building that shows a new mesh, drawn like a part that was sent.
struct LiveAdded {
    std::string name;
    std::string likeMesh;
    AssemblyTransform like;
    AssemblyTransform to;
    std::string made;
    std::vector<std::string> keys;
    std::vector<std::string> likeTags; // the tags of the part in like that this one does not keep, with tags for its own
    std::vector<std::string> tags;
};

// A door leaf or window sash that swings: its still version, which the editor shows. No place takes it out. A new one is
// made like the one named in like. An empty mesh keeps the one it has.
struct LiveLeaf {
    std::string name; // such as Window_o3
    std::string like;
    std::optional<AssemblyTransform> from;
    std::optional<AssemblyTransform> to;
    std::string made;
    bool glassOnly = false; // it has nothing but panes, which the building's glass shows
    std::vector<std::string> keys;
};

// The changed meshes of the building.
struct LiveFloors {
    std::filesystem::path bundle; // the link bundle with the new meshes; empty without any
    std::vector<LiveMesh> meshes;
    std::vector<LiveSwap> swaps;
    std::vector<LiveAdded> added;
    std::vector<LiveLeaf> leaves;
    std::vector<LivePaint> looks; // the materials of new slots, each known from an earlier send
    int moved = 0;  // how many of the change's last parts belong to these floors
    int copied = 0; // and how many of its last copies

    bool empty() const { return swaps.empty() && added.empty() && leaves.empty() && moved == 0 && copied == 0; }
};

// What differs between the plan and the last full send.
struct LiveChange {
    std::string baseJob;     // the job id of the full send it starts from
    std::string contentPath; // the building's folder in the editor
    std::vector<LivePart> parts;
    std::vector<LiveCopy> copies;
    std::vector<LiveLight> lights;
    std::vector<LivePaint> paint;
    LiveFloors floors;
    std::string waits;       // why a change of the building itself waits for a build, as a sentence; empty when it does not
    bool needsBuild = false; // something else changed too, which only a build and a send bring over
    bool onlyFar = false;    // the build is needed only because the far version of the building keeps its old look

    bool empty() const { return parts.empty() && copies.empty() && lights.empty() && paint.empty() && floors.empty(); }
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
    bool shellOnly = false; // only the outside was sent, so walls, windows, doors and items wait for a full send
    std::map<Id, std::vector<Part>> parts;              // by item or light id
    std::map<Id, std::vector<LiveLight>> lights;        // by the id of the item or light marker, each with its place
    LivePaintFacts paint;
    std::vector<AssemblyMesh> meshes;          // every mesh of the building as it was sent
    std::vector<AssemblyComponent> components; // what shows them, without the lights
    std::set<std::string> materials;           // the keys of the materials that were sent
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

// Makes the floors round a changed wall, window, door or paint again and adds what differs in the building's meshes to a
// change that liveChange and livePaint have filled. Takes a second or two, and more the first time after a send. What cannot
// go live leaves the sentence that says why.
void liveFloors(const LiveBase& base, const std::filesystem::path& projectFolder, std::string_view link, const Project& project,
                const std::optional<LibraryPaths>& library, LiveChange& change, std::stop_token stop = {});

// Works out ahead what the first changed wall, window or door after a send would wait for. Does nothing when it is there.
void warmLiveFloors(const LiveBase& base, const std::filesystem::path& projectFolder, std::string_view link, const Project& project,
                    const LibraryPaths& library);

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
    std::string waits;       // why a change of the building itself waits, as a sentence; empty when it does not
    double ms = 0.0;
};

// Brings the building in the linked editor to the plan as far as that goes live. Blocks, usually well under a tenth of
// a second, and a few seconds when walls, windows or doors changed. Without the library those wait for a build.
LiveReport runLiveLink(const std::filesystem::path& projectFolder, std::string_view link, const Project& project,
                       std::stop_token stop = {}, const std::optional<LibraryPaths>& library = std::nullopt);

// Gets ready for the first live change of a project that was sent, without telling the editor anything. Blocks for a second or
// two, so the app calls it on a thread of its own. Does nothing without a full send or when it was done before.
void warmLiveLink(const std::filesystem::path& projectFolder, std::string_view link, const Project& project, const LibraryPaths& library);

}
