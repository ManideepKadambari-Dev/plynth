#include "FileIo.h"

#include "plynth/core/EngineLink.h"
#include "plynth/core/LiveLink.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/UnrealLink.h"
#include "plynth/core/UnrealPlugin.h"
#include "plynth/core/UnrealConnection.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// How long the editor may take to import one building before the run counts as failed.
constexpr std::chrono::seconds kUnrealDeliveryTimeout{30 * 60};
// How long the editor gets to draw the building before the job with the furniture keeps it busy again.
constexpr std::chrono::milliseconds kUnrealDrawTime{2000};
// What a message adds when the send ended after the building came in and before its furniture did.
constexpr std::string_view kUnrealFurnitureMissing =
    " The building is in Unreal with plain boxes in place of its furniture. Send it again to bring the furniture in.";
// How many of the editor's last output lines a failure message quotes.
constexpr std::size_t kQuotedOutputLines = 3;

// The last few output lines of the editor, for a message when the script gave no usable answer.
std::string lastLines(const std::vector<std::string>& output)
{
    std::string out;
    const std::size_t from = output.size() > kQuotedOutputLines ? output.size() - kQuotedOutputLines : 0;
    for (std::size_t i = from; i < output.size(); ++i) {
        if (!out.empty()) out += " ";
        out += output[i];
    }
    return out.empty() ? std::string("It printed nothing.") : "Its last output: " + out;
}

// The engine limits the result says once for the send (issue 189), each once and in order. A missing or broken
// list reads as none, since notes only explain and never decide anything.
std::vector<std::string> resultNotes(const Json& answer)
{
    std::vector<std::string> out;
    if (!answer.is_object() || !answer.contains("notes") || !answer["notes"].is_array()) return out;
    for (const Json& note : answer["notes"]) {
        if (!note.is_string() || note.get<std::string>().empty()) continue;
        if (std::find(out.begin(), out.end(), note.get<std::string>()) == out.end()) out.push_back(note.get<std::string>());
    }
    return out;
}

// Joins what the job that showed the building did to the result of the job after it, so the report reads like that of one
// send: what the first made counts as made, though the second found it there.
void joinFirstJob(UnrealResult& result, const UnrealResult& first)
{
    for (const EngineAssetResult& made : first.assets) {
        const auto same = std::find_if(result.assets.begin(), result.assets.end(), [&](const EngineAssetResult& a) { return a.path == made.path; });
        if (same == result.assets.end()) {
            result.assets.push_back(made);
        } else if (same->action == "unchanged" || (same->action == "updated" && made.action == "created")) {
            same->action = made.action;
        }
    }
    for (const EngineActorResult& placed : first.actors) {
        const auto same = std::find_if(result.actors.begin(), result.actors.end(), [&](const EngineActorResult& a) { return a.label == placed.label; });
        if (same == result.actors.end()) result.actors.push_back(placed);
        else if (same->action == "kept") same->action = placed.action;
    }
    for (const std::string& level : first.oldActorsElsewhere) {
        if (std::find(result.oldActorsElsewhere.begin(), result.oldActorsElsewhere.end(), level) == result.oldActorsElsewhere.end())
            result.oldActorsElsewhere.push_back(level);
    }
    result.ms += first.ms;
}

// Waits for a time, or until the run is stopped.
void waitOrStop(std::chrono::milliseconds time, std::stop_token stop)
{
    const auto until = std::chrono::steady_clock::now() + time;
    while (!stop.stop_requested() && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(50));
}

// The editor's node with the session of its Plynth Link: the project's link.json when it names this editor's process,
// checked with a ping. Port 0 when the plugin is not loaded or does not answer.
UnrealEditorNode connectedNode(const EngineEditor& editor, std::stop_token stop)
{
    UnrealEditorNode node;
    node.nodeId = editor.id;
    node.projectName = editor.target.projectName;
    node.projectRoot = editor.target.projectRoot;
    node.engineVersion = editor.target.engineVersion;
    node.user = editor.user;
    node.machine = editor.machine;
    const UnrealLinkFile link = readUnrealLinkFile(node.projectRoot);
    if (!link.status.ok() || std::to_string(link.pid) != editor.id) return node;
    node.port = link.port;
    node.token = link.token;
    if (!pingUnrealEditor(node, std::chrono::seconds(5), stop).ok()) {
        node.port = 0;
        node.token.clear();
    }
    return node;
}

// Whether the program of an editor is still running.
bool editorIsOpen(const UnrealEditorNode& node)
{
    const std::vector<UnrealProcess> running = runningUnrealProcesses();
    return std::any_of(running.begin(), running.end(), [&](const UnrealProcess& p) { return std::to_string(p.pid) == node.nodeId; });
}

// One command at a time goes to the editor, whose plugin refuses a second one.
std::mutex& editorTurn()
{
    static std::mutex turn;
    return turn;
}

// The script that takes live changes, how its answer line starts, and how long the editor may take.
constexpr std::string_view kUnrealLiveScript = "plynth_live.py";
constexpr std::string_view kUnrealLiveAnswer = "plynth_live: ";
constexpr std::chrono::seconds kUnrealLiveTimeout{30};

// The Unreal Engine link: finds the open editors and runs the Plynth script inside one through its Plynth Link plugin.
class UnrealLink final : public EngineLink {
public:
    std::string_view id() const override { return kUnrealLinkId; }
    std::string_view name() const override { return "Unreal Engine"; }
    std::string_view description() const override
    {
        return "Puts the building into the project open in Unreal Engine and updates it after every build.";
    }
    ExportProfile profile() const override { return ExportProfile::Unreal; }

    // What Unreal Engine takes best: repeated assets once, each floor cut into walls, floors and ceilings meshes, one
    // glass mesh for the building and at most kUnrealMaxMeshSlots slots, occlusion, roughness and metallic in one image,
    // and the small parts and kit pieces of each floor joined into a few meshes.
    ExportShaping shaping() const override
    {
        ExportShaping shaping;
        shaping.removeHiddenFaces = true;
        shaping.instances = true;
        shaping.splitByFloor = true;
        shaping.translucentApart = true;
        shaping.glassTogether = true;
        shaping.surfacesApart = true;
        shaping.maxMeshSlots = kUnrealMaxMeshSlots;
        shaping.packOrm = true;
        shaping.partsApart = true;
        shaping.mergeParts = true;
        return shaping;
    }

    // Lists the running Unreal editors that have a project open.
    EngineEditorSearch findEditors(std::chrono::milliseconds wait, std::stop_token stop) const override
    {
        EngineEditorSearch search;
        const UnrealDiscovery found = findUnrealEditors(wait, stop);
        search.status = found.status;
        for (const UnrealEditorNode& node : found.editors) {
            EngineEditor editor;
            editor.id = node.nodeId;
            editor.target.projectName = node.projectName;
            editor.target.projectRoot = node.projectRoot;
            editor.target.engineVersion = node.engineVersion;
            editor.user = node.user;
            editor.machine = node.machine;
            search.editors.push_back(std::move(editor));
        }
        return search;
    }

    // Before a native send: the project has the current plugin and the editor has loaded it.
    Status checkEditor(const EngineEditor& editor, std::stop_token stop) const override
    {
        const UnrealEditorNode node = connectedNode(editor, stop);
        if (node.port == 0 && !editorIsOpen(node)) return fail(ErrorCode::EngineNotFound, std::string(kUnrealClosed));
        return checkUnrealPluginReady(node);
    }

    // Writes the Unreal job, runs the Plynth script in the editor and reads what it did. The first send of a building with
    // much new furniture takes two jobs: the script shows the building with plain boxes for the furniture, then the same
    // job runs again and builds the real furniture in their place.
    Status deliver(const EngineDelivery& delivery, EngineLinkReport& report,
                   const std::function<void(const EngineLinkProgress&)>& onProgress, std::stop_token stop) const override
    {
        const auto progress = [&](std::string message, bool buildingShown = false) {
            if (!onProgress) return;
            EngineLinkProgress p;
            p.stage = EngineLinkStage::Delivering;
            p.message = std::move(message);
            p.buildingShown = buildingShown;
            onProgress(p);
        };
        const auto deliverStart = std::chrono::steady_clock::now();
        const fs::path scripts = unrealScriptsFolder();
        if (scripts.empty()) {
            return fail(ErrorCode::NotFound, "The Plynth scripts for Unreal Engine were not found. Install Plynth again.");
        }
        const UnrealEditorNode node = connectedNode(delivery.editor, stop);
        if (node.port == 0) return editorIsOpen(node) ? checkUnrealPluginReady(node) : fail(ErrorCode::EngineNotFound, std::string(kUnrealClosed));

        std::error_code ec;
        fs::create_directories(delivery.workFolder, ec);
        const fs::path jobFile = delivery.workFolder / pathFromUtf8(kUnrealJobFileName);
        const fs::path resultFile = delivery.workFolder / pathFromUtf8(kUnrealResultFileName);

        EngineLinkReport::Timing timing;
        UnrealJobChecks checks;
        checks.enabled = delivery.selfCheck;
        if (delivery.selfCheck) {
            checks.expectedBounds = expectedWallBounds(delivery.project, wallRoundingWidth(delivery.project));
            checks.screenshot = delivery.screenshot;
            checks.swapProbe = delivery.swapProbe;
        }
        // The shared library: every library asset and material the building uses is exported once and cached, and
        // the manifest lists them with every texture by content hash.
        {
            const fs::path source = delivery.workFolder / pathFromUtf8(kLinkOutputFolder);
            const std::string stem = unrealBuildingName(delivery.project.settings.name);
            std::error_code removing;
            const fs::path manifest = source / pathFromUtf8(stem + std::string(kLibraryManifestSuffix));
            // The export wrote the manifest with the bundle (NativeLibrarySend.h).
            const fs::path written = delivery.exported ? delivery.exported->libraryManifestFile : fs::path();
            if (written.empty()) {
                fs::remove(manifest, removing);
            } else {
                if (written.lexically_normal() != manifest.lexically_normal()) {
                    fs::copy_file(written, manifest, fs::copy_options::overwrite_existing, removing);
                    fs::remove(written, removing);
                }
                report.libraryMade = delivery.exported->libraryMade;
                report.libraryReused = delivery.exported->libraryReused;
            }
        }
        Json job = makeUnrealJob(delivery, checks, resultFile);
        report.contentPath = job["content_path"].get<std::string>();
        const bool cleaning = delivery.action == EngineAction::CleanShared;
        const bool removing = delivery.action == EngineAction::Remove || cleaning;
        if (!removing && job["meshes"].empty()) {
            return fail(ErrorCode::InvalidValue, "The export wrote no building file to send to Unreal Engine.");
        }

        const std::string command = "\"" + pathToUtf8(scripts / pathFromUtf8(kUnrealLinkScript)) + "\" \"" + pathToUtf8(jobFile) + "\"";
        const std::string project = node.projectName.empty() ? std::string("Unreal Engine") : node.projectName;
        progress(cleaning ? "Looking for unused shared materials in " + project + "."
                         : removing ? "Taking the building out of " + project + "." : "Importing the building into " + project + ".");
        const std::lock_guard<std::mutex> turn(editorTurn());
        report.timing = timing;
        report.logFile = delivery.workFolder / L"editor.log";
        std::string log;
        Json answer;
        UnrealResult result;
        // Runs the job in the editor and reads its result. The log keeps the lines of every job of the send.
        const auto runJob = [&]() -> Status {
            std::error_code old;
            fs::remove(resultFile, old);
            if (const Status written = fileio::writeAtomic(jobFile, job.dump(2) + "\n"); !written.ok()) return written;
            const UnrealCommandResult ran = runUnrealCommand(node, command, UnrealExecMode::ExecuteFile, kUnrealDeliveryTimeout, stop);
            for (const std::string& line : ran.output) log += line + "\n";
            if (!ran.result.empty()) log += "Result: " + ran.result + "\n";
            fileio::writeAtomic(report.logFile, log);
            if (!ran.status.ok()) return ran.status;

            std::ifstream in(resultFile, std::ios::binary);
            if (!in) {
                return fail(ErrorCode::EngineFailed, "Unreal Engine ran the Plynth script, but it wrote no result. " + lastLines(ran.output));
            }
            answer = Json::parse(in, nullptr, false);
            if (answer.is_discarded()) {
                return fail(ErrorCode::EngineFailed, "The result of the Plynth script in Unreal Engine is not JSON. " + lastLines(ran.output));
            }
            result = readUnrealResult(answer, delivery.jobId);
            if (!result.status.ok()) {
                return fail(ErrorCode::EngineFailed, result.status.message + " " + lastLines(ran.output));
            }
            return {};
        };
        if (const Status ran = runJob(); !ran.ok()) return ran;
        const bool buildingFirst = result.ok && result.standIns > 0;
        if (buildingFirst) {
            const UnrealResult first = result;
            timing.buildingMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - deliverStart).count();
            timing.editorMs = first.ms;
            report.timing = timing;
            progress("The building is in " + project + ". The furniture is still coming.", true);
            waitOrStop(kUnrealDrawTime, stop);
            job.erase("quick_first");
            const Status ran = stop.stop_requested() ? fail(ErrorCode::Cancelled, "The send was stopped.") : runJob();
            if (!ran.ok()) return fail(ran.code, ran.message + std::string(kUnrealFurnitureMissing));
            joinFirstJob(result, first);
        }
        if (!result.contentPath.empty()) report.contentPath = result.contentPath;
        timing.editorMs = result.ms;
        report.timing = timing;
        report.assets = result.assets;
        report.actors = result.actors;
        report.userSlots = result.userSlots;
        report.blueprint = result.blueprint;
        if (result.interior) report.interior = EngineLinkReport::Interior{result.interior->blueprint, result.interior->dataLayer};
        if (result.packed) report.packed = EngineLinkReport::Packed{result.packed->blueprint, result.packed->level};
        report.changedMeshes = 0;
        report.unchangedMeshes = 0;
        for (const EngineAssetResult& asset : result.assets) {
            if (asset.kind != "static_mesh") continue;
            if (asset.action == "unchanged") ++report.unchangedMeshes;
            else if (asset.action == "created" || asset.action == "updated") ++report.changedMeshes;
        }
        report.oldActorsElsewhere = result.oldActorsElsewhere;
        report.usedElsewhere = result.usedElsewhere;
        report.checks.clear();
        for (const UnrealCheck& c : result.checks) report.checks.push_back({c.id, c.status, c.message});
        report.materialNotExact = result.materialNotExact;
        report.notes.clear();
        for (std::string& note : resultNotes(answer)) report.notes.push_back(std::move(note));
        if (!removing) {
            for (std::string& note : unrealLumenNotes(delivery.project.plan)) {
                if (std::find(report.notes.begin(), report.notes.end(), note) == report.notes.end()) report.notes.push_back(std::move(note));
            }
        }
        report.shaderPermutations = result.shaderPermutations;
        report.screenshot = result.screenshot;
        if (!result.ok) {
            const char* what = cleaning ? "Cleaning the shared materials in Unreal Engine failed."
                               : removing ? "Removing the building in Unreal Engine failed." : "The import in Unreal Engine failed.";
            // The script stops before its first step when the editor has not loaded the plugin, and says why.
            const ErrorCode code = result.errorCode == "plugin_not_loaded" ? ErrorCode::EnginePluginMissing : ErrorCode::EngineFailed;
            return fail(code, (result.errorMessage.empty() ? std::string(what) : result.errorMessage) +
                                  (buildingFirst ? std::string(kUnrealFurnitureMissing) : std::string()));
        }
        return {};
    }

    // Runs a live change in the editor that has the linked project open. The project's link file names that editor.
    LiveReport live(const EngineTarget& target, const fs::path& message, std::stop_token stop) const override
    {
        LiveReport report;
        const auto skip = [&](std::string why) {
            report.skipped = true;
            report.message = std::move(why);
            return report;
        };
        const UnrealLinkFile link = readUnrealLinkFile(target.projectRoot);
        UnrealEditorNode node;
        node.nodeId = std::to_string(link.pid);
        node.projectRoot = target.projectRoot;
        node.projectName = target.projectName;
        if (!link.status.ok() || !editorIsOpen(node)) return skip(std::string(kUnrealClosed));
        node.port = link.port;
        node.token = link.token;
        const fs::path scripts = unrealScriptsFolder();
        if (scripts.empty()) {
            report.status = fail(ErrorCode::NotFound, "The Plynth scripts for Unreal Engine were not found. Install Plynth again.");
            return report;
        }
        const std::string command = "\"" + pathToUtf8(scripts / pathFromUtf8(kUnrealLiveScript)) + "\" \"" + pathToUtf8(message) + "\"";
        const std::unique_lock<std::mutex> turn(editorTurn(), std::try_to_lock);
        if (!turn.owns_lock()) return skip("A send to Unreal Engine is running.");
        const UnrealCommandResult ran = runUnrealCommand(node, command, UnrealExecMode::ExecuteFile, kUnrealLiveTimeout, stop);
        if (!ran.status.ok()) {
            report.status = ran.status;
            return report;
        }
        for (const std::string& line : ran.output) {
            const std::size_t at = line.find(kUnrealLiveAnswer);
            if (at == std::string::npos) continue;
            const Json answer = Json::parse(line.substr(at + kUnrealLiveAnswer.size()), nullptr, false);
            if (!answer.is_object()) continue;
            report.changed = answer.value("changed", 0);
            report.needsBuild = answer.value("needs_build", false);
            report.message = answer.value("message", std::string());
            return report;
        }
        report.status = fail(ErrorCode::EngineFailed, "Unreal Engine did not answer the live change. " + lastLines(ran.output));
        return report;
    }
};

const EngineLinkRegistrar registrar(std::make_unique<UnrealLink>());

}

}
