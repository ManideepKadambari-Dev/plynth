#pragma once

#include <plynth/core/EngineLink.h>
#include <plynth/core/ExportAssembly.h>

#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Live changes: a moved, turned, removed or repeated item, or a moved light, goes straight into the building that is
// open in the editor, with no build, no export and no send. A change always says how the plan differs from the last
// full send, never from the change before it, so undo needs nothing of its own and a lost change does no harm. What
// cannot go live (walls, paint, new assets, sizes) is left for the next build and send, and the answer says so.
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

// What differs between the plan and the last full send.
struct LiveChange {
    std::string baseJob;     // the job id of the full send it starts from
    std::string contentPath; // the building's folder in the editor
    std::vector<LivePart> parts;
    std::vector<LiveCopy> copies;
    std::vector<LiveLight> lights;
    bool needsBuild = false; // something else changed too, which only a build and a send bring over

    bool empty() const { return parts.empty() && copies.empty() && lights.empty(); }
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
};

// The folder of a link that keeps the last full send for live changes, inside build/links/<id>/.
inline constexpr std::string_view kLiveFolder = "live";

// Keeps what a good full send of a project delivered, or forgets it when the send left parts out. Called under the
// build lock.
void keepLiveBase(const std::filesystem::path& projectFolder, std::string_view link, const Project& project,
                  const EngineLinkReport& report, bool complete);

// True when a full send has been kept, so changes can go live. Reads no file.
bool hasLiveBase(const std::filesystem::path& projectFolder, std::string_view link);

// Reads what the last full send delivered. Null when there is none. The last one read is kept in memory.
std::shared_ptr<const LiveBase> readLiveBase(const std::filesystem::path& projectFolder, std::string_view link);

// Works out how a plan differs from the last full send.
LiveChange liveChange(const LiveBase& base, const Plan& plan);

// The message an engine's script reads.
std::string liveChangeJson(const LiveChange& change);

// How a live change ended.
struct LiveReport {
    Status status;           // not ok when the editor could not take it
    bool skipped = false;    // nothing to do: no full send yet, or the editor is not open
    bool needsBuild = false; // some or all of the changes wait for a build and a send
    int changed = 0;         // parts of the building that changed in the editor
    std::string message;
    double ms = 0.0;
};

// Brings the building in the linked editor to the plan as far as that goes live. Blocks, usually well under a tenth of
// a second.
LiveReport runLiveLink(const std::filesystem::path& projectFolder, std::string_view link, const Project& project,
                       std::stop_token stop = {});

}
