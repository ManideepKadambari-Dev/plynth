#include "FileIo.h"

#include "plynth/core/EngineLink.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/UnrealLink.h"
#include "plynth/core/UnrealPlugin.h"
#include "plynth/core/UnrealRemote.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <memory>
#include <string>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// How long the editor may take to import one building before the run counts as failed.
constexpr std::chrono::seconds kUnrealDeliveryTimeout{30 * 60};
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

// The Unreal Engine link: finds editors through remote execution and runs the Plynth script inside one.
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

    // Pings for running Unreal editors and lists those that answered.
    EngineEditorSearch findEditors(std::chrono::milliseconds wait, std::stop_token stop) const override
    {
        EngineEditorSearch search;
        const UnrealEndpointRead endpoint = unrealEndpoint();
        if (!endpoint.status.ok()) {
            search.status = endpoint.status;
            return search;
        }
        const UnrealDiscovery found = findUnrealEditors(endpoint.endpoint, wait, stop);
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

    // Writes the Unreal job, runs the Plynth script in the editor and reads what it did.
    Status deliver(const EngineDelivery& delivery, EngineLinkReport& report,
                   const std::function<void(const EngineLinkProgress&)>& onProgress, std::stop_token stop) const override
    {
        const auto progress = [&](std::string message) {
            if (!onProgress) return;
            EngineLinkProgress p;
            p.stage = EngineLinkStage::Delivering;
            p.message = std::move(message);
            onProgress(p);
        };
        const fs::path scripts = unrealScriptsFolder();
        if (scripts.empty()) {
            return fail(ErrorCode::NotFound, "The Plynth scripts for Unreal Engine were not found. Install Plynth again.");
        }
        const UnrealEndpointRead endpoint = unrealEndpoint();
        if (!endpoint.status.ok()) return endpoint.status;

        std::error_code ec;
        fs::create_directories(delivery.workFolder, ec);
        const fs::path jobFile = delivery.workFolder / pathFromUtf8(kUnrealJobFileName);
        const fs::path resultFile = delivery.workFolder / pathFromUtf8(kUnrealResultFileName);
        fs::remove(resultFile, ec);

        EngineLinkReport::Timing timing;
        UnrealJobChecks checks;
        checks.enabled = delivery.selfCheck;
        if (delivery.selfCheck) {
            checks.expectedBounds = expectedWallBounds(delivery.project);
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
            if (delivery.engine == BuildEngine::Native) {
                // A native send has no Blender: the export wrote the manifest with the bundle (NativeLibrarySend.h).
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
            } else {
                fs::remove(manifest, removing);
            }
            if (delivery.engine != BuildEngine::Native && delivery.library && delivery.exported) {
                LibrarySendRequest send;
                send.exports.library = *delivery.library;
                send.exports.link = std::string(id());
                send.exports.profile = ExportProfile::Unreal;
                send.exports.shaping = shaping();
                send.exports.budget = delivery.project.settings.budget;
                send.exports.blender = delivery.blender;
                send.exports.run = delivery.run;
                send.exports.reuse = delivery.reuse;
                send.sourceFolder = source;
                if (delivery.options.packMaterials) send.materialsFile = delivery.exported->materialsFile;
                send.reportFile = delivery.exported->reportFile;
                send.stem = stem;
                progress("Preparing the shared library.");
                const auto libraryStart = std::chrono::steady_clock::now();
                const LibrarySendOutcome sent = sendLibrary(send, [&](const BlenderProgress& p) { progress(p.message); }, stop);
                timing.libraryMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - libraryStart).count();
                if (!sent.status.ok()) return sent.status;
                report.libraryMade = sent.made;
                report.libraryReused = sent.reused;
            }
        }
        const Json job = makeUnrealJob(delivery, checks, resultFile);
        report.contentPath = job["content_path"].get<std::string>();
        const bool cleaning = delivery.action == EngineAction::CleanShared;
        const bool removing = delivery.action == EngineAction::Remove || cleaning;
        if (!removing && job["meshes"].empty()) {
            return fail(ErrorCode::InvalidValue, "The export wrote no building file to send to Unreal Engine.");
        }
        if (const Status written = fileio::writeAtomic(jobFile, job.dump(2) + "\n"); !written.ok()) return written;

        UnrealEditorNode node;
        node.nodeId = delivery.editor.id;
        node.projectName = delivery.editor.target.projectName;
        node.projectRoot = delivery.editor.target.projectRoot;
        node.engineVersion = delivery.editor.target.engineVersion;
        node.user = delivery.editor.user;
        node.machine = delivery.editor.machine;
        // The PlynthLink plugin goes into the project before the send, so the editor has it from its next start. A
        // problem only costs the faster route (a project folder or plugin that is not there says nothing): the send goes on the way it does without the plugin.
        std::vector<std::string> pluginNotes;
        if (!removing && !node.projectRoot.empty() && !node.engineVersion.empty()) {
            const UnrealPluginResult plugin = installUnrealPlugin(node.projectRoot, node.engineVersion);
            if (!plugin.status.ok() && plugin.status.code != ErrorCode::NotFound) {
                pluginNotes.push_back("The Plynth plugin could not be put into the project: " + plugin.status.message);
            } else if (plugin.status.ok() && plugin.installed) {
                pluginNotes.push_back("The Plynth plugin was put into the project. Close and open Unreal Engine once so it loads; the next send builds the meshes with it.");
            }
        }
        const std::string command = "\"" + pathToUtf8(scripts / pathFromUtf8(kUnrealLinkScript)) + "\" \"" + pathToUtf8(jobFile) + "\"";
        const std::string project = node.projectName.empty() ? std::string("Unreal Engine") : node.projectName;
        progress(cleaning ? "Looking for unused shared materials in " + project + "."
                         : removing ? "Taking the building out of " + project + "." : "Importing the building into " + project + ".");
        const UnrealCommandResult ran = runUnrealCommand(endpoint.endpoint, node, command, UnrealExecMode::ExecuteFile,
                                                         kUnrealDeliveryTimeout, stop);
        report.timing = timing;

        report.logFile = delivery.workFolder / L"editor.log";
        std::string log;
        for (const std::string& line : ran.output) log += line + "\n";
        if (!ran.result.empty()) log += "Result: " + ran.result + "\n";
        fileio::writeAtomic(report.logFile, log);
        if (!ran.status.ok()) return ran.status;

        std::ifstream in(resultFile, std::ios::binary);
        if (!in) {
            return fail(ErrorCode::EngineFailed, "Unreal Engine ran the Plynth script, but it wrote no result. " + lastLines(ran.output));
        }
        const Json answer = Json::parse(in, nullptr, false);
        if (answer.is_discarded()) {
            return fail(ErrorCode::EngineFailed, "The result of the Plynth script in Unreal Engine is not JSON. " + lastLines(ran.output));
        }
        const UnrealResult result = readUnrealResult(answer, delivery.jobId);
        if (!result.status.ok()) {
            return fail(ErrorCode::EngineFailed, result.status.message + " " + lastLines(ran.output));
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
        report.notes = pluginNotes;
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
            return fail(ErrorCode::EngineFailed, result.errorMessage.empty() ? std::string(what) : result.errorMessage);
        }
        return {};
    }
};

const EngineLinkRegistrar registrar(std::make_unique<UnrealLink>());

}

}
