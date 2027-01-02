#pragma once

#include "Blender.h"
#include "EditSession.h"
#include "EngineLibrarySend.h"
#include "EngineSync.h"
#include "Export.h"
#include "ExportGroups.h"
#include "Library.h"
#include "Project.h"
#include "Status.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// Engine links (DESIGN.md section 7.16, owner 2026-11-27). Export writes a plain FBX for any use; everything one
// game engine needs lives in its link. Links are registry entries: each is one file in core/src/links/engines/
// with an EngineLinkRegistrar at namespace scope, so adding Unity later never means editing existing code. The
// Unreal Engine link (UnrealLink.h) is the first.
//
// A link run, used by the app's link window, "plynth link <id> send" and the sync after a build:
//   1. find the editor: the link looks for a running editor (EngineLink::findEditors). None, or none whose
//      project is the stored target when one is stored and the run is a sync, ends the run with skipped set.
//   2. prepare: runExport (Export.h) with the link's export profile, force and write from the request, the
//      link's kit and gameplay switches, and outputFolder build/links/<id>/out. A blocked export (a check
//      failed, not forced) ends the run with QualityFailed and nothing is sent.
//   3. deliver: the link hands the prepared files to the editor (EngineLink::deliver).
//   4. record: the target is stored in export-options.json (writeExportOptions) after the first delivery, and
//      the report is written to build/links/<id>/link_report.json. A skipped run, and one refused before the
//      prepare step, write no report, so the last real one stays.
// While it runs it holds build/build.lock like an export. Nothing in plan.json or project.json changes.

inline constexpr std::string_view kLinksFolderName = "links";         // inside build/
inline constexpr std::string_view kLinkOutputFolder = "out";          // inside build/links/<id>/
inline constexpr std::string_view kLinkReportFileName = "link_report.json";
inline constexpr std::string_view kLinkReportFormat = "plynth-link-report";
// Version 2 (Unreal 2.0) adds blueprint, changed_meshes, unchanged_meshes, removed, old_actors_elsewhere and
// used_elsewhere, each written only when set. A version 1 report still reads.
inline constexpr int kLinkReportVersion = 2;
// What the last good send delivered, per asset, so the next one imports only what changed (issue 241). Written by
// the link after an ok result, in build/links/<id>/.
inline constexpr std::string_view kLinkSentFileName = "sent.json";
inline constexpr std::string_view kLinkSentFormat = "plynth-link-sent";
inline constexpr int kLinkSentVersion = 1;

// projectFolder/build/links/<linkId>.
std::filesystem::path linkFolder(const std::filesystem::path& projectFolder, std::string_view linkId);

// One running editor a link can deliver into.
struct EngineEditor {
    std::string id;          // the link's own handle for it, for example the editor's process id
    EngineTarget target;     // its project and engine version
    std::string user;        // who runs it, for the picker; empty when unknown
    std::string machine;

    bool operator==(const EngineEditor&) const = default;
};

struct EngineEditorSearch {
    Status status;           // Ok also when none was found; NetworkFailed when the search itself could not run
    std::vector<EngineEditor> editors;
};

// What happened to one asset in the editor. kind: "static_mesh", "texture", "material", "material_instance", "blueprint",
// "file". action: "created", "updated", "unchanged", "removed", and "would_remove" in the dry run of a shared clean.
struct EngineAssetResult {
    std::string path; // the editor's path, for example "/Game/Plynth/My_Flat/Meshes/SM_My_Flat"
    std::string kind;
    std::string action;

    bool operator==(const EngineAssetResult&) const = default;
};

// What happened to one actor placed in the open level. action: "spawned", "kept", "removed".
struct EngineActorResult {
    std::string label;
    std::string asset;
    std::string action;

    bool operator==(const EngineActorResult&) const = default;
};

// A material slot that holds the user's own material in the editor, which the link kept (issue 70). state "kept":
// the slot still exists and keeps it; "gone": the slot is no longer in the building (its wall or part was removed
// or got a new id), so the user's material is no longer used there.
struct EngineSlotResult {
    std::string mesh;     // the editor's mesh path
    std::string slot;     // the slot name, for example "Wall_w3_Left"
    std::string material; // the editor's path of the user's material
    std::string state;    // "kept" or "gone"

    bool operator==(const EngineSlotResult&) const = default;
};

// What the link's deliver step is given.
// Issue 169. What a link run sends: the shell (walls, floors, slabs, ceilings and roofs), the parts (everything
// else, in its Plynth version or its swapped asset), or both.
enum class EngineSendPart { All, Shell, Parts }; // "all", "shell", "parts"

// "all", "shell" or "parts", and back. Empty for an unknown value. Kept for one release as the old flags' form;
// new code uses EngineSendSet (ExportGroups.h).
std::string_view engineSendPartName(EngineSendPart part);
std::optional<EngineSendPart> engineSendPartFromName(std::string_view name);

// The send set an old part stands for: all is shell, openings and props; shell is shell; parts is openings and props.
EngineSendSet sendSetOfPart(EngineSendPart part);

// What a send is asked to do: put the building into the editor, or take it out again (issue 242).
enum class EngineAction { Send, Remove, CleanShared }; // "send", "remove", "clean_shared"

std::string_view engineActionName(EngineAction action);

struct EngineDelivery {
    std::filesystem::path projectFolder;
    Project project;
    EngineLinkOptions options;
    SharedExportOptions shared;      // the project's shared export choices (issue 307)
    bool grouped = false;            // linkGrouped of the options and the project
    EngineEditor editor;
    const ExportReport* exported = nullptr; // the prepare step's report: files, textures, kit, gameplay
    std::filesystem::path workFolder;       // build/links/<id>, for the link's job and result files
    std::string jobId;
    bool selfCheck = false;                 // from the request
    std::filesystem::path screenshot;
    std::string swapProbe;                  // from the request, UnrealJobChecks::swapProbe
    EngineSendPart part = EngineSendPart::All; // from the request (issue 169), the old form of send
    EngineSendSet send;                        // from the request, or the project's stored one: the parts to deliver (issue 241)
    EngineAction action = EngineAction::Send;  // from the request
    bool removeFolder = false;                 // from the request: a remove also deletes the building's content folder
    bool cleanDelete = false;                  // from the request: a shared clean deletes; false only lists
    std::vector<std::string> cleanOnly;        // from the request: with cleanDelete, only these assets may go
    EngineChanges changes;                     // issue 241: what changed since the last good send; everything when unsure
    // Issue 168: what the link needs to export the library items the building uses, from the request.
    std::optional<LibraryPaths> library;
    bool reuse = true;
};

// One check the editor side ran after a self check delivery. status "pass", "warning" or "fail".
struct EngineCheckResult {
    std::string id;
    std::string status;
    std::string message;

    bool operator==(const EngineCheckResult&) const = default;
};

enum class EngineLinkStage {
    Finding,    // "finding": looking for the editor
    Preparing,  // "preparing": the export with the link's profile; blender is filled during its Blender stage
    Delivering, // "delivering": the editor imports; message comes from the link
    Done,       // "done"
};

std::string_view engineLinkStageName(EngineLinkStage stage);

struct EngineLinkProgress {
    EngineLinkStage stage = EngineLinkStage::Finding;
    BlenderProgress blender;
    std::string message; // one plain sentence
    bool buildingShown = false; // the building is in the engine and its furniture is still coming
};

// One material the engine could not show exactly, with the neutral feature names it left out.
struct EngineNotExact {
    std::string material;
    std::vector<std::string> features;

    bool operator==(const EngineNotExact&) const = default;
};

// The report of one link run. Also the CLI's result and link_report.json (engineLinkReportToJson).
struct EngineLinkReport {
    // Ok when delivered, or when skipped. NotFound for no build ("Build the project first."), InUse when a build or
    // export holds the lock, QualityFailed when the prepare step was blocked, EngineNotFound when no editor was
    // found and the run was asked for by hand, EngineFailed with the editor's message, Cancelled, CannotWrite.
    Status status;
    std::string link;            // "unreal"
    std::string jobId;           // "link-3f9a07c1"
    SessionTime startedAt{};
    long long elapsedMs = 0;
    bool skipped = false;        // a sync that found no target editor; status is Ok
    std::string skippedReason;   // for example "Unreal Engine is not open, so the building was not updated."
    std::optional<EngineTarget> target;
    std::string contentPath;     // for example "/Game/Plynth/My_Flat"
    bool packMaterials = true;
    bool grouped = false;
    ExportReport exported;       // the prepare step
    std::vector<EngineAssetResult> assets;
    std::vector<EngineActorResult> actors;
    std::vector<EngineSlotResult> userSlots; // slots with the user's own material, kept or gone
    std::vector<EngineCheckResult> checks; // only after a self check
    std::filesystem::path screenshot;      // only after a self check that asked for one
    std::filesystem::path reportFile; // build/links/<id>/link_report.json, absolute
    std::filesystem::path logFile;    // the editor's output of this run, build/links/<id>/editor.log
    // Unreal 2.0 (link report version 2); each is written only when set.
    std::string blueprint;                     // the Blueprint's path, "blueprint"
    // Issue 123: the inside in its own Blueprint, "interior", written only when the send split the inside off. dataLayer is
    // empty when the open level has no World Partition and then reads and writes as null.
    struct Interior {
        std::string blueprint;
        std::string dataLayer;

        bool operator==(const Interior&) const = default;
    };
    std::optional<Interior> interior;
    // Issue 276: the packed level version, "packed": {"blueprint", "level"}, written only when the send made it.
    struct Packed {
        std::string blueprint;
        std::string level;

        bool operator==(const Packed&) const = default;
    };
    std::optional<Packed> packed;
    int changedMeshes = 0;                    // meshes imported because they changed, "changed_meshes"
    int unchangedMeshes = 0;                   // meshes left as they were, "unchanged_meshes"
    bool removed = false;                      // the run was a remove and it removed the building, "removed"
    // Issue 220, after a shared clean: "dry_run" when it only listed what would go, "done" when it deleted. Empty for
    // any other run. The assets list holds one entry for each shared instance and texture, "would_remove" or "removed"
    // for those no building uses and "unchanged" for those kept. "shared_clean".
    std::string sharedClean;
    std::vector<std::string> oldActorsElsewhere; // levels, not open, still holding old loose actors, "old_actors_elsewhere"
    // Issue 242: after a remove, the levels and assets that still use the building, so what they need was kept,
    // "used_elsewhere".
    std::vector<std::string> usedElsewhere;
    // Issues 168 and 169.
    std::vector<std::string> parts;   // what this run delivered: "shell", "parts"; link_report.json "parts"
    int libraryMade = 0;              // cached library exports made by this run; "library_made"
    int libraryReused = 0;            // "library_reused"
    // Issue 254: the shader permutations of the master this send uses; "shader_permutations", written only when
    // above 0.
    int shaderPermutations = 0;
    // Issue 167: the features a material's one surface model could not show, by instance name; "material_not_exact",
    // written only when not empty.
    std::vector<EngineNotExact> materialNotExact;
    // Issue 189: engine limits said once per send, never as warnings; link_report.json "notes", written only when
    // not empty.
    std::vector<std::string> notes;
    // Issue 241, fast sync. changes counts what core found changed before the editor ran ("sync", written when the run
    // reached the editor); timing says where the time went ("timing").
    struct Sync {
        bool everything = false;       // no usable record, so everything was sent
        int changedMeshes = 0, unchangedMeshes = 0;
        int changedMaterials = 0, unchangedMaterials = 0;
        int changedTextures = 0, unchangedTextures = 0;

        bool operator==(const Sync&) const = default;
    };
    struct Timing {
        long long exportMs = 0;   // the prepare step as a whole
        long long workerMs = 0;   // inside it, the Blender worker's steps added together; 0 when the export was kept
        long long libraryMs = 0;  // the shared library step inside the delivery
        long long editorMs = 0;   // what the editor script reports for its own work (UnrealResult::ms)
        long long deliverMs = 0;  // the whole delivery: library, job file, the editor run
        long long buildingMs = 0; // from the start of the run until the building was in the engine with plain boxes for its
                                  // furniture; 0 when everything came at once. A link counts it from the start of deliver.

        bool operator==(const Timing&) const = default;
    };
    std::optional<Sync> sync;
    std::optional<Timing> timing;
};

struct LiveReport;

class EngineLink {
public:
    virtual ~EngineLink() = default;

    // Stable lower case id, its key in export-options.json "links", for example "unreal".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "Unreal Engine".
    virtual std::string_view name() const = 0;
    // One plain sentence on what it does.
    virtual std::string_view description() const = 0;
    // The export profile its prepare step uses (ExportJob.h).
    virtual ExportProfile profile() const = 0;
    // How its prepare step reshapes the export, in engine neutral words (ExportBudget.h ExportShaping). The default
    // removes hidden faces only, as the plain export does.
    virtual ExportShaping shaping() const { return {}; }
    // Looks for running editors, waiting at most wait. Blocks.
    virtual EngineEditorSearch findEditors(std::chrono::milliseconds wait, std::stop_token stop) const = 0;
    // Checks before a native send or sync exports anything that the chosen editor can take it, for example that its
    // project has the link's plugin loaded. The default accepts every editor.
    virtual Status checkEditor(const EngineEditor&, std::stop_token) const { return {}; }
    // Hands the prepared files to the editor and fills assets, actors, contentPath and logFile of the report.
    // EngineFailed with the editor's message when the editor refused or failed. Blocks.
    virtual Status deliver(const EngineDelivery& delivery, EngineLinkReport& report,
                           const std::function<void(const EngineLinkProgress&)>& onProgress,
                           std::stop_token stop) const = 0;
    // Hands a live change (LiveLink.h), written to a file, to the editor the building is linked to. Only asks an editor
    // that is open already. The default takes none.
    virtual LiveReport live(const EngineTarget& target, const std::filesystem::path& message, std::stop_token stop) const;
};

// Adds a link. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerEngineLink(std::unique_ptr<EngineLink> link);

// Registers a link while the program starts.
struct EngineLinkRegistrar {
    explicit EngineLinkRegistrar(std::unique_ptr<EngineLink> link);
};

// The link with this id. Null when there is none.
const EngineLink* findEngineLink(std::string_view id);

// Every link, sorted by id.
std::vector<const EngineLink*> allEngineLinks();

// How long a sync after a build waits for an editor to answer before it counts as not open.
inline constexpr std::chrono::milliseconds kSyncEditorWait{1500};
// How long a run by hand waits.
inline constexpr std::chrono::milliseconds kSendEditorWait{3000};

struct EngineLinkRequest {
    std::filesystem::path projectFolder; // must hold build/building.glb
    Project project;                     // as in memory, saved or not
    std::string link;                    // the link id
    std::optional<LibraryPaths> library; // for the kit, as ExportRequest::library
    ExportSettings settings;             // force and write; profile is replaced by the link's
    // The editor to deliver into, by EngineEditor::id. Empty: the stored target's editor when it is open, else
    // the only editor found when nothing is stored; with several, or with a stored target that the only open
    // editor does not match, EngineNotFound so the front end can ask which one. Naming an editor overrides.
    std::string editor;
    bool sync = false;                   // a sync after a build: skip quietly when the target editor is not open
    // For the headless test ("plynth link <id> send --self-check [--screenshot <file>]"): the editor side checks
    // the import after it (UnrealLink.h UnrealCheck) and saves a picture of the level. Off for users.
    bool selfCheck = false;
    std::filesystem::path screenshot;
    std::optional<bool> shellOnly; // for this send only: nothing but the outside, or the whole building. Unset: the project's choice
    std::string swapProbe; // headless test only, UnrealJobChecks::swapProbe
    EngineSendPart part = EngineSendPart::All; // issue 169, the old form of send, kept one release
    // Issue 241: what to deliver. The run sends what both send and part allow, so a caller that only sets part keeps
    // working for one release.
    // Unset: the project's stored send set (export-options.json, links.<id>.send), all three when none is stored. A
    // sync after a build always leaves it unset. Assigning a set sends exactly that for this run only.
    std::optional<EngineSendSet> send;
    EngineAction action = EngineAction::Send;  // issue 242
    // Issue 242, with action Remove: also delete the building's content folder in the editor (its Blueprint, meshes,
    // materials and textures) and the shared kit pieces nothing else uses. Off: only the actors leave the open level.
    bool removeFolder = false;
    // Issue 220, with action CleanShared: false lists the shared material instances and textures no building uses and
    // deletes nothing (the dry run); true deletes them.
    bool cleanDelete = false;
    // With cleanDelete: delete only these shared assets (package paths), and only the ones that are still unused when
    // the editor looks again. This is how a front end deletes exactly what the user saw in a dry run and confirmed, not
    // what a fresh look finds. Empty: everything unused goes, as before.
    std::vector<std::string> cleanOnly;
    // With cleanDelete: the project the confirmed list came from. The run is refused when the editor chosen now has
    // another project open, so a list is never applied to a different project.
    std::optional<EngineTarget> cleanTarget;
    bool reuse = true;                         // issue 170; false exports everything again
};

// The parts a request delivers: its send set (stored is used when the request has none) cut down by its old part.
EngineSendSet effectiveSendSet(const EngineLinkRequest& request, const EngineSendSet& stored = {});

// Runs one link as the header says. Blocks; the app runs it on a worker thread and passes stop for Cancel.
EngineLinkReport runEngineLink(const EngineLinkRequest& request,
                               const std::function<void(const EngineLinkProgress&)>& onProgress = {},
                               std::stop_token stop = {});

// The sync the app and "plynth build" run after every successful build: runEngineLink with sync set, for every
// link whose options have syncAfterBuild and a target. Links without a target are not run. One report per link
// that was run, in link id order.
std::vector<EngineLinkReport> syncEngineLinks(const EngineLinkRequest& base,
                                              const std::function<void(const EngineLinkProgress&)>& onProgress = {},
                                              std::stop_token stop = {});

// Issue 242. Takes the building out of the editor: runEngineLink with the action set to Remove. The editor is found as for
// a send (the stored target's, the one named, or the only one open), but nothing is built or exported, so a project
// that was never built can be removed too. The link destroys every placed copy of the building and the loose actors of
// an older send in the open level (the level is left unsaved), and with removeFolder also deletes the building's
// content folder and each shared kit piece nothing else uses. Library assets are never deleted, and an asset another
// level or asset still uses is kept with what it needs; the report lists those users in usedElsewhere. After an ok
// remove, removed is set, the target is forgotten (as unlinkEngine) and sent.json is deleted, so the next send places
// the building again from scratch. Fills report and returns its status.
Status removeFromEngine(const EngineLinkRequest& request, EngineLinkReport& report);

// Issue 220. Cleans the shared folder of the editor's project: runEngineLink with the action set to CleanShared. The
// shared material instances and textures (/Game/Plynth/Shared) are made once for every building and never deleted by a
// send or a remove, so the ones no Plynth building Blueprint and no other asset uses any more pile up. The editor
// asks its own reference lookup what uses each one and keeps whatever is used, with what it needs. Nothing is built or
// exported and no building is touched, so a project that was never built can clean too. With cleanDelete false (the
// default) it only lists what would go; with true it deletes. The report lists each shared asset in assets and sets
// sharedClean. A clean never runs inside a send: both hold the project's build lock, and a sync is refused. Fills
// report and returns its status.
Status cleanSharedInEngine(const EngineLinkRequest& request, EngineLinkReport& report);

// Reads build/links/<linkId>/sent.json, {"format": "plynth-link-sent", "version": 1, "target": "<project root>",
// "assets": {"<package path>": "<hash>"}}: the hash of each asset the last good send put in the editor. Empty when
// there is no file, it is not valid, or its target is not targetRoot (so everything counts as changed).
std::map<std::string, std::string> readSentRecord(const std::filesystem::path& projectFolder, std::string_view linkId,
                                                  const std::filesystem::path& targetRoot);

// The sent record in its file form, for the writer that runs after an ok result.
Json sentRecordToJson(const std::filesystem::path& targetRoot, const std::map<std::string, std::string>& assets);

// Forgets a link's target ("Unlink"), so later builds no longer update that editor. The assets already in the
// editor are left as they are. Ok when there was none.
Status unlinkEngine(const std::filesystem::path& projectFolder, std::string_view linkId);

// Issue 168. Removes the cached library exports (in <library>/cache) that no link can use any more: the library item is
// gone, or its content key fits neither the shaping of any engine link nor the project's texture budget. With dryRun
// nothing is removed and the result says what would be. Only this call ever removes from the cache; no send does.
LibraryCacheClean cleanEngineLibraryCache(const LibraryPaths& library, const Project& project, bool dryRun);

// The report in the form of schema/link-report.schema.json. Paths are absolute, UTF-8, forward slashes.
Json engineLinkReportToJson(const EngineLinkReport& report);

struct EngineLinkReportRead {
    Status status; // NotFound when there is none, BadFile when it is not a valid report
    EngineLinkReport report;
};

// Reads build/links/<linkId>/link_report.json, for the app when it opens a project and "plynth link <id> report".
// Of the prepare step's report it gives back the outcome, job id, profile, files, textures and log, not the checks.
EngineLinkReportRead readEngineLinkReport(const std::filesystem::path& projectFolder, std::string_view linkId);

}
