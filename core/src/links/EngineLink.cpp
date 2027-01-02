#include "plynth/core/EngineLink.h"

#include "BuildLockFiles.h"
#include "FileIo.h"
#include "links/LinkShaping.h"

#include "plynth/core/BlenderJob.h"
#include "plynth/core/Build.h"
#include "plynth/core/ExportAssembly.h"
#include "plynth/core/LiveLink.h"
#include "plynth/core/ProjectFiles.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <exception>
#include <fstream>
#include <functional>
#include <future>
#include <map>
#include <mutex>
#include <sstream>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// The registry: links by id, guarded because registration and lookup may meet on different threads.
struct Registry {
    std::mutex mutex;
    std::map<std::string, std::unique_ptr<EngineLink>, std::less<>> links;
};

// The one registry. Made on first use so registrars in any file can use it while the program starts.
Registry& registry()
{
    static Registry instance;
    return instance;
}

// Says whether an id is a lower case name: a letter, then letters, digits or "_".
bool isWellFormedLinkId(std::string_view id)
{
    if (id.empty() || id[0] < 'a' || id[0] > 'z') return false;
    return std::all_of(id.begin(), id.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

// Holds build.lock while a link hands its files to the editor, and removes it at the end.
class DeliveryLock {
public:
    // Takes the lock. False when a live lock is there.
    bool take(const fs::path& file)
    {
        std::ostringstream text;
        const ProcessIdentity me = currentProcess();
        text << me.pid << " " << me.startKey << " " << lockfile::epochSeconds() << "\n";
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (lockfile::createExclusive(file, text.str())) {
                file_ = file;
                return true;
            }
            std::error_code ec;
            if (!fs::exists(file, ec)) continue;
            if (lockfile::lockIsLive(file)) return false;
            fs::remove(file, ec);
        }
        return false;
    }

    ~DeliveryLock()
    {
        if (file_.empty()) return;
        std::error_code ec;
        fs::remove(file_, ec);
    }

private:
    fs::path file_;
};

// Milliseconds since a start.
long long since(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

// A folder in a form that compares equal for the same folder, whatever its slashes, case or final slash.
std::string folderKey(const fs::path& folder)
{
    std::string text = pathToUtf8(folder.lexically_normal());
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    while (!text.empty() && text.back() == '/') text.pop_back();
    return text;
}

// True when an editor has the stored project open.
bool sameTarget(const EngineTarget& a, const EngineTarget& b)
{
    return !a.projectRoot.empty() && folderKey(a.projectRoot) == folderKey(b.projectRoot);
}

// A path in the file form, or null when empty.
Json pathOrNull(const fs::path& path)
{
    return path.empty() ? Json(nullptr) : Json(pathToUtf8(path));
}

// The error code with this stable name. None when unknown.
ErrorCode errorCodeFromName(std::string_view name)
{
    for (const ErrorCode code : allErrorCodes()) {
        if (errorCodeName(code) == name) return code;
    }
    return ErrorCode::None;
}

// How long one look for editors lasts when the run knows which editor it wants.
constexpr std::chrono::milliseconds kEditorLookSlice{250};

// Looks for editors for at most wait. When wanted is given, it looks in short slices and stops as soon as an
// editor with a project that wanted accepts has answered, instead of always waiting the whole time (issue 175).
// A link whose look returns well before its slice has said all it will, so it is asked once.
EngineEditorSearch findEditorsUntil(const EngineLink& link, std::chrono::milliseconds wait, std::stop_token stop,
                                    const std::function<bool(const EngineEditor&)>& wanted)
{
    if (!wanted) return link.findEditors(wait, stop);
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + wait;
    EngineEditorSearch all;
    while (true) {
        const auto now = Clock::now();
        if (now >= deadline) break;
        const auto slice = std::min<std::chrono::milliseconds>(kEditorLookSlice, std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now));
        const auto started = Clock::now();
        EngineEditorSearch found = link.findEditors(slice, stop);
        const auto took = Clock::now() - started;
        if (!found.status.ok()) {
            found.editors.insert(found.editors.begin(), all.editors.begin(), all.editors.end());
            return found;
        }
        bool done = false;
        for (EngineEditor& e : found.editors) {
            const bool known = std::any_of(all.editors.begin(), all.editors.end(), [&](const EngineEditor& seen) { return seen.id == e.id; });
            if (known) continue;
            if ((!e.target.projectName.empty() || !e.target.projectRoot.empty()) && wanted(e)) done = true;
            all.editors.push_back(std::move(e));
        }
        if (done || took < slice / 2) break;
    }
    return all;
}

// The editors a link can deliver into: those with a project open.
std::vector<EngineEditor> withProjects(const std::vector<EngineEditor>& editors)
{
    std::vector<EngineEditor> out;
    for (const EngineEditor& e : editors) {
        if (!e.target.projectName.empty() || !e.target.projectRoot.empty()) out.push_back(e);
    }
    return out;
}

// "MyGame (node-1), Castle (node-2)", for a message naming several editors.
std::string editorList(const std::vector<EngineEditor>& editors)
{
    std::string out;
    for (const EngineEditor& e : editors) {
        if (!out.empty()) out += ", ";
        out += (e.target.projectName.empty() ? std::string("a project") : e.target.projectName) + " (" + e.id + ")";
    }
    return out;
}

// Writes build/links/<id>/link_report.json.
Status writeLinkReport(const EngineLinkReport& report)
{
    std::error_code ec;
    fs::create_directories(report.reportFile.parent_path(), ec);
    const std::string text = engineLinkReportToJson(report).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
    return fileio::writeAtomic(report.reportFile, text);
}

// Stores the editor project a link delivered into, so later syncs go there and nowhere else.
Status storeTarget(const fs::path& projectFolder, std::string_view linkId, const EngineTarget& target)
{
    ExportOptionsRead read = readExportOptions(projectFolder);
    if (!read.status.ok()) return read.status;
    auto it = read.options.links.find(std::string(linkId));
    if (it == read.options.links.end()) it = read.options.links.emplace(std::string(linkId), EngineLinkOptions{}).first;
    if (it->second.target == target) return {};
    it->second.target = target;
    return writeExportOptions(projectFolder, read.options);
}

// Reads the part of a stored export report that the link report keeps: its outcome, files and counts.
ExportReport exportSummaryFromJson(const Json& json)
{
    ExportReport report;
    if (!json.is_object()) return report;
    const auto text = [&json](const char* key) {
        return json.contains(key) && json[key].is_string() ? json[key].get<std::string>() : std::string();
    };
    const auto flag = [&json](const char* key) {
        return json.contains(key) && json[key].is_boolean() && json[key].get<bool>();
    };
    if (json.contains("ok") && json["ok"].is_boolean() && !json["ok"].get<bool>() && json.contains("error") && json["error"].is_object()) {
        const Json& error = json["error"];
        report.status.code = errorCodeFromName(error.value("code", ""));
        if (report.status.code == ErrorCode::None) report.status.code = ErrorCode::BadFile;
        report.status.message = error.value("message", "");
        if (error.contains("worker_code") && error["worker_code"].is_string()) report.errorCode = error["worker_code"].get<std::string>();
    }
    report.exported = flag("exported");
    report.checkedOnly = flag("checked_only");
    report.forced = flag("forced");
    report.jobId = text("job_id");
    report.exporter = text("exporter");
    if (const auto profile = exportProfileFromName(text("profile"))) report.profile = *profile;
    if (const std::string materialsFile = text("materials_file"); !materialsFile.empty()) report.materialsFile = pathFromUtf8(materialsFile);
    if (json.contains("outputs") && json["outputs"].is_object()) {
        const Json& outputs = json["outputs"];
        if (outputs.contains("report_file") && outputs["report_file"].is_string()) {
            report.reportFile = pathFromUtf8(outputs["report_file"].get<std::string>());
        }
        if (outputs.contains("textures_folder") && outputs["textures_folder"].is_string()) {
            report.texturesFolder = pathFromUtf8(outputs["textures_folder"].get<std::string>());
        }
        if (outputs.contains("texture_count") && outputs["texture_count"].is_number_integer()) {
            report.textureCount = outputs["texture_count"].get<int>();
        }
        if (outputs.contains("files") && outputs["files"].is_array()) {
            for (const Json& f : outputs["files"]) {
                if (!f.is_object() || !f.contains("file") || !f["file"].is_string()) continue;
                ExportFileOutput out;
                out.group = f.value("group", "");
                out.name = f.value("name", "");
                out.file = f["file"].get<std::string>();
                out.objects = f.value("objects", 0LL);
                out.triangles = f.value("triangles", 0LL);
                report.fileOutputs.push_back(out);
                if (!report.reportFile.empty()) report.files.push_back(report.reportFile.parent_path() / pathFromUtf8(out.file));
            }
        }
    }
    return report;
}

}

// The link folder of a project.
fs::path linkFolder(const fs::path& projectFolder, std::string_view linkId)
{
    return buildFolder(projectFolder) / pathFromUtf8(kLinksFolderName) / pathFromUtf8(linkId);
}

// Gives the stable name of a link stage.
std::string_view engineLinkStageName(EngineLinkStage stage)
{
    switch (stage) {
    case EngineLinkStage::Finding: return "finding";
    case EngineLinkStage::Preparing: return "preparing";
    case EngineLinkStage::Delivering: return "delivering";
    case EngineLinkStage::Done: return "done";
    }
    return "finding";
}

// Gives the stable name of a send part.
std::string_view engineSendPartName(EngineSendPart part)
{
    switch (part) {
    case EngineSendPart::All: return "all";
    case EngineSendPart::Shell: return "shell";
    case EngineSendPart::Parts: return "parts";
    }
    return "all";
}

// The send part of a name.
std::optional<EngineSendPart> engineSendPartFromName(std::string_view name)
{
    for (const EngineSendPart part : {EngineSendPart::All, EngineSendPart::Shell, EngineSendPart::Parts}) {
        if (engineSendPartName(part) == name) return part;
    }
    return std::nullopt;
}

// The send set an old part stands for.
EngineSendSet sendSetOfPart(EngineSendPart part)
{
    switch (part) {
    case EngineSendPart::Shell: return EngineSendSet{true, false, false};
    case EngineSendPart::Parts: return EngineSendSet{false, true, true};
    case EngineSendPart::All: break;
    }
    return EngineSendSet{};
}

// Gives the stable name of an action.
std::string_view engineActionName(EngineAction action)
{
    switch (action) {
    case EngineAction::Remove: return "remove";
    case EngineAction::CleanShared: return "clean_shared";
    case EngineAction::Send: break;
    }
    return "send";
}

// The parts a request delivers: its send set, or the stored one when it has none, cut down by its old part.
EngineSendSet effectiveSendSet(const EngineLinkRequest& request, const EngineSendSet& stored)
{
    const EngineSendSet old = sendSetOfPart(request.part);
    const EngineSendSet wanted = request.send ? *request.send : stored;
    return EngineSendSet{wanted.shell && old.shell, wanted.openings && old.openings, wanted.props && old.props};
}

// Adds a link to the registry.
bool registerEngineLink(std::unique_ptr<EngineLink> link)
{
    if (!link) return false;
    const std::string id(link->id());
    if (!isWellFormedLinkId(id)) return false;
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    return r.links.emplace(id, std::move(link)).second;
}

// Registers a link while the program starts.
EngineLinkRegistrar::EngineLinkRegistrar(std::unique_ptr<EngineLink> link)
{
    registerEngineLink(std::move(link));
}

// Looks a link up by id.
const EngineLink* findEngineLink(std::string_view id)
{
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    const auto it = r.links.find(id);
    return it == r.links.end() ? nullptr : it->second.get();
}

// Lists the links in id order.
std::vector<const EngineLink*> allEngineLinks()
{
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    std::vector<const EngineLink*> out;
    for (const auto& entry : r.links) out.push_back(entry.second.get());
    return out;
}

// Removes the cached library exports no link can use.
LibraryCacheClean cleanEngineLibraryCache(const LibraryPaths& library, const Project& project, bool dryRun)
{
    std::vector<ExportShaping> shapings;
    for (const EngineLink* link : allEngineLinks()) shapings.push_back(link->shaping());
    if (shapings.empty()) shapings.push_back({});
    return cleanLibraryCache(library, shapings, project.settings.budget, dryRun);
}

namespace {

// The report's parts list for a run that sent this part.
std::vector<std::string> deliveredParts(const EngineSendSet& send)
{
    const bool parts = send.openings || send.props;
    if (send.shell && parts) return {"shell", "parts"};
    if (send.shell) return {"shell"};
    if (parts) return {"parts"};
    return {};
}

}

// Finds the editor, prepares the files with the link's export profile, hands them over and records the run.
EngineLinkReport runEngineLink(const EngineLinkRequest& request, const std::function<void(const EngineLinkProgress&)>& onProgress,
                               std::stop_token stop)
{
    const auto started = std::chrono::steady_clock::now();
    EngineLinkReport report;
    report.link = request.link;
    report.startedAt = sessionNow();
    const auto progress = [&](EngineLinkStage stage, std::string message, const BlenderProgress& blender = {}) {
        if (!onProgress) return;
        EngineLinkProgress p;
        p.stage = stage;
        p.blender = blender;
        p.message = std::move(message);
        onProgress(p);
    };
    const auto done = [&]() -> EngineLinkReport {
        progress(EngineLinkStage::Done, report.status.ok() ? "Done." : report.status.message);
        return report;
    };
    const auto finish = [&]() -> EngineLinkReport {
        report.elapsedMs = since(started);
        return done();
    };
    const auto skip = [&](std::string reason) -> EngineLinkReport {
        report.skipped = true;
        report.skippedReason = std::move(reason);
        report.status = {};
        return finish();
    };

    const EngineLink* link = findEngineLink(request.link);
    if (!link) {
        report.status = fail(ErrorCode::NotFound, "There is no engine link named " + request.link + ".");
        return finish();
    }
    const std::string name(link->name());
    std::error_code ec;
    if (!fs::is_directory(request.projectFolder, ec)) {
        report.status = fail(ErrorCode::NotFound, "The project folder " + pathToUtf8(request.projectFolder) + " does not exist.");
        return finish();
    }
    const bool cleaning = request.action == EngineAction::CleanShared;
    const bool removing = request.action == EngineAction::Remove || cleaning;
    if (removing && request.sync) {
        report.status = fail(ErrorCode::InvalidValue, cleaning ? "A sync never cleans the shared materials." : "A sync never removes the building.");
        return finish();
    }
    if (!removing && !fs::is_regular_file(buildFolder(request.projectFolder) / pathFromUtf8("building.glb"), ec)) {
        report.status = fail(ErrorCode::NotFound, "Build the project first.");
        return finish();
    }
    const ExportOptionsRead read = readExportOptions(request.projectFolder);
    if (!read.status.ok()) {
        report.status = read.status;
        return finish();
    }
    const EngineLinkOptions options = engineLinkOptions(read.options, request.link);
    report.packMaterials = options.packMaterials;
    report.grouped = linkGrouped(options, request.project);
    report.target = options.target;
    const EngineSendSet sendSet = effectiveSendSet(request, options.send);
    if (request.action == EngineAction::Send && !sendSet.shell && !sendSet.openings && !sendSet.props) {
        report.status = fail(ErrorCode::InvalidValue, "Nothing is selected to send. Switch on the shell, the doors and windows, or the furniture and props.");
        return finish();
    }
    if (request.sync && !options.target) return skip("This building is not linked to " + name + " yet, so it was not updated.");

    progress(EngineLinkStage::Finding, "Looking for " + name + ".");
    const auto wanted = [&](const EngineEditor& e) {
        if (!request.editor.empty()) return e.id == request.editor;
        return options.target.has_value() && sameTarget(*options.target, e.target);
    };
    const bool knowsWhich = !request.editor.empty() || options.target.has_value();
    const EngineEditorSearch search =
        findEditorsUntil(*link, request.sync ? kSyncEditorWait : kSendEditorWait, stop, knowsWhich ? std::function<bool(const EngineEditor&)>(wanted) : nullptr);
    if (search.status.code == ErrorCode::Cancelled || stop.stop_requested()) {
        report.status = fail(ErrorCode::Cancelled, "The link was stopped.");
        return finish();
    }
    if (!search.status.ok()) {
        if (request.sync) return skip(name + " could not be reached, so the building was not updated: " + search.status.message);
        report.status = search.status;
        return finish();
    }
    const std::vector<EngineEditor> open = withProjects(search.editors);
    const auto notOpen = name + " is not open, so the building was not updated.";
    std::optional<EngineEditor> chosen;
    if (!request.editor.empty()) {
        for (const EngineEditor& e : open) {
            if (e.id == request.editor) chosen = e;
        }
        if (!chosen) {
            if (request.sync) return skip(notOpen);
            report.status = fail(ErrorCode::EngineNotFound, "The " + name + " editor " + request.editor + " is not open with a project.");
            return finish();
        }
    } else if (options.target) {
        for (const EngineEditor& e : open) {
            if (!chosen && sameTarget(*options.target, e.target)) chosen = e;
        }
        if (!chosen && request.sync) {
            if (open.empty()) return skip(notOpen);
            return skip(name + " has another project open, not " + options.target->projectName + ", so the building was not updated.");
        }
        if (!chosen && open.size() == 1) {
            report.status = fail(ErrorCode::EngineNotFound,
                                 name + " has another project open (" + open.front().target.projectName + "), not " +
                                     options.target->projectName + ". Choose that editor to send to it anyway.");
            return finish();
        }
    } else if (open.size() == 1) {
        chosen = open.front();
    }
    if (!chosen) {
        if (open.empty()) {
            report.status = fail(ErrorCode::EngineNotFound, name + " is not open. Open your project in " + name + ", then send again.");
        } else {
            report.status = fail(ErrorCode::EngineNotFound, "Several " + name + " editors are open: " + editorList(open) +
                                                                 ". Choose the one to send to.");
        }
        return finish();
    }
    report.target = chosen->target;
    if (!removing) {
        if (const Status ready = link->checkEditor(*chosen, stop); !ready.ok()) {
            report.status = ready;
            return finish();
        }
    }
    if (cleaning && !request.cleanOnly.empty() && !request.cleanDelete) {
        report.status = fail(ErrorCode::InvalidValue, "A list of shared assets to delete only goes with a clean that deletes.");
        return finish();
    }
    if (cleaning && request.cleanTarget && !sameTarget(*request.cleanTarget, chosen->target)) {
        report.status = fail(ErrorCode::InvalidValue,
                             "The list of shared assets came from the project " + request.cleanTarget->projectName + ", but " +
                                 name + " has " + chosen->target.projectName + " open. List them again before deleting.");
        return finish();
    }

    const fs::path work = linkFolder(request.projectFolder, request.link);
    if (removing) {
        report.reportFile = work / pathFromUtf8(kLinkReportFileName);
        const auto recordRemove = [&]() -> EngineLinkReport {
            report.elapsedMs = since(started);
            if (const Status written = writeLinkReport(report); !written.ok() && report.status.ok()) report.status = written;
            return done();
        };
        fs::create_directories(buildFolder(request.projectFolder), ec);
        DeliveryLock lock;
        if (!lock.take(buildFolder(request.projectFolder) / pathFromUtf8(kBuildLockFileName))) {
            report.status = fail(ErrorCode::InUse, "A build or an export of this project is running.");
            return recordRemove();
        }
        EngineDelivery delivery;
        delivery.projectFolder = request.projectFolder;
        delivery.project = request.project;
        delivery.options = options;
        delivery.editor = *chosen;
        delivery.workFolder = work;
        delivery.jobId = newJobId("link");
        delivery.selfCheck = request.selfCheck;
        delivery.screenshot = request.screenshot;
        delivery.action = request.action;
        delivery.removeFolder = request.removeFolder;
        delivery.cleanDelete = request.cleanDelete;
        delivery.cleanOnly = request.cleanOnly;
        delivery.reuse = false;
        report.jobId = delivery.jobId;
        progress(EngineLinkStage::Delivering, cleaning ? "Looking for unused shared materials in " + name + "." : "Taking the building out of " + name + ".");
        const Status delivered = link->deliver(delivery, report, [&](const EngineLinkProgress& p) {
            if (onProgress) onProgress(p);
        }, stop);
        if (!delivered.ok()) {
            report.status = delivered;
            return recordRemove();
        }
        if (cleaning) {
            report.sharedClean = request.cleanDelete ? "done" : "dry_run";
            return recordRemove();
        }
        report.removed = true;
        // The editor no longer holds what the record says, and later builds must not put the building back.
        std::error_code gone;
        fs::remove(work / pathFromUtf8(kLinkSentFileName), gone);
        report.status = unlinkEngine(request.projectFolder, request.link);
        return recordRemove();
    }
    Project project = request.project;
    project.settings.exportMode = report.grouped ? ExportMode::Grouped : ExportMode::Single;

    progress(EngineLinkStage::Preparing, "Preparing the building for " + name + ".");
    ExportRequest prepare;
    prepare.projectFolder = request.projectFolder;
    prepare.project = project;
    prepare.settings = request.settings;
    prepare.library = request.library;
    prepare.outputFolder = work / pathFromUtf8(kLinkOutputFolder);
    SharedExportOptions shared = read.options.shared;
    shared.shellOnly = request.shellOnly.value_or(shared.shellOnly);
    applyLinkOptions(prepare, *link, options, shared);
    // A live change sends no glass colours, so only a full send asks for this.
    prepare.settings.shaping.roomColour = options.farGlassDistance > 0.0 && !options.fakeInteriors && !shared.shellOnly;
    prepare.reuse = request.reuse;
    report.reportFile = work / pathFromUtf8(kLinkReportFileName);
    const auto exportStart = std::chrono::steady_clock::now();
    report.exported = runExport(prepare, [&](const ExportProgress& p) {
        progress(EngineLinkStage::Preparing, "Preparing the building for " + name + ".", p.blender);
    }, stop);
    EngineLinkReport::Timing timing;
    timing.exportMs = since(exportStart);
    for (const BuildStepTime& step : report.exported.steps) {
        if (step.step != "prepare") timing.workerMs += step.ms;
    }

    const auto record = [&]() -> EngineLinkReport {
        report.elapsedMs = since(started);
        if (const Status written = writeLinkReport(report); !written.ok() && report.status.ok()) report.status = written;
        return done();
    };
    if (!report.exported.status.ok()) {
        report.status = report.exported.status;
        return record();
    }
    if (!report.exported.exported) return record();

    DeliveryLock lock;
    if (!lock.take(buildFolder(request.projectFolder) / pathFromUtf8(kBuildLockFileName))) {
        report.status = fail(ErrorCode::InUse, "A build or an export of this project is running.");
        return record();
    }
    EngineDelivery delivery;
    delivery.projectFolder = request.projectFolder;
    delivery.project = project;
    delivery.options = options;
    delivery.shared = shared;
    delivery.grouped = report.grouped;
    delivery.editor = *chosen;
    delivery.exported = &report.exported;
    delivery.workFolder = work;
    delivery.jobId = newJobId("link");
    delivery.selfCheck = request.selfCheck;
    delivery.screenshot = request.screenshot;
    delivery.swapProbe = request.swapProbe;
    delivery.part = request.part;
    delivery.send = sendSet;
    delivery.action = request.action;
    // Issue 241: what changed since the last good send to this editor project. Anything unsure counts as changed.
    const std::vector<EngineFingerprint> fingerprints = exportFingerprints(report.exported);
    const std::map<std::string, std::string> sentBefore =
        request.reuse ? readSentRecord(request.projectFolder, request.link, chosen->target.projectRoot) : std::map<std::string, std::string>{};
    delivery.changes = detectChanges(fingerprints, sentBefore, request.reuse);
    // The assembly file says the same: mark what the editor already holds as unchanged.
    if (!report.exported.assemblyFile.empty()) {
        ExportAssemblyRead assembly = readExportAssembly(report.exported.assemblyFile);
        if (assembly.status.ok()) {
            applyChangesToAssembly(assembly.assembly, delivery.changes);
            writeExportAssembly(report.exported.assemblyFile, assembly.assembly);
        }
    }
    delivery.library = request.library;
    delivery.reuse = request.reuse;
    report.jobId = delivery.jobId;
    progress(EngineLinkStage::Delivering, "Sending the building to " + name + ".");
    // What live paint needs is worked out while the editor is busy, so the send does not wait for it.
    const bool complete = sendSet.shell && sendSet.openings && sendSet.props;
    std::future<LivePaintFacts> paint;
    if (complete && !report.exported.materialsFile.empty()) {
        paint = std::async(std::launch::async, [&request, file = report.exported.materialsFile]() -> LivePaintFacts {
            try {
                return livePaintFacts(request.project, file, request.library);
            } catch (const std::exception&) {
                return {};
            }
        });
    }
    const auto deliverStart = std::chrono::steady_clock::now();
    const Status delivered = link->deliver(delivery, report, [&](const EngineLinkProgress& p) {
        if (onProgress) onProgress(p);
    }, stop);
    timing.deliverMs = since(deliverStart);
    if (report.timing) {
        timing.libraryMs = report.timing->libraryMs;
        timing.editorMs = report.timing->editorMs;
        if (report.timing->buildingMs > 0) {
            timing.buildingMs = report.timing->buildingMs +
                                std::chrono::duration_cast<std::chrono::milliseconds>(deliverStart - started).count();
        }
    }
    report.timing = timing;
    {
        EngineLinkReport::Sync sync;
        sync.everything = delivery.changes.everything;
        sync.changedMeshes = delivery.changes.changedCount(delivery.changes.meshes);
        sync.unchangedMeshes = delivery.changes.unchangedCount(delivery.changes.meshes);
        sync.changedMaterials = delivery.changes.changedCount(delivery.changes.materials);
        sync.unchangedMaterials = delivery.changes.unchangedCount(delivery.changes.materials);
        sync.changedTextures = delivery.changes.changedCount(delivery.changes.textures);
        sync.unchangedTextures = delivery.changes.unchangedCount(delivery.changes.textures);
        report.sync = sync;
    }
    if (!delivered.ok()) {
        report.status = delivered;
        return record();
    }
    // The record is written only after an ok result, so a failed run leaves the last good one and the next send
    // imports everything that run was meant to.
    if (const Status kept = writeSentRecord(request.projectFolder, request.link, chosen->target.projectRoot,
                                            nextSentRecord(fingerprints, sentBefore, delivery.send));
        !kept.ok()) {
        report.status = kept;
        return record();
    }
    report.parts = deliveredParts(delivery.send);
    // A forced send may hand over an older build than the plan, and a live change must not start from that plan.
    const bool asPlanned = report.exported.buildFingerprint.empty() || report.exported.buildFingerprint == report.exported.planFingerprint;
    keepLiveBase(request.projectFolder, request.link, request.project, report, complete && asPlanned, paint.valid() ? paint.get() : LivePaintFacts{});
    report.status = storeTarget(request.projectFolder, request.link, chosen->target);
    return record();
}

// Updates every linked editor after a good build.
std::vector<EngineLinkReport> syncEngineLinks(const EngineLinkRequest& base, const std::function<void(const EngineLinkProgress&)>& onProgress,
                                              std::stop_token stop)
{
    std::vector<EngineLinkReport> out;
    const ExportOptionsRead read = readExportOptions(base.projectFolder);
    if (!read.status.ok()) return out;
    for (const EngineLink* link : allEngineLinks()) {
        const EngineLinkOptions options = engineLinkOptions(read.options, link->id());
        if (!options.syncAfterBuild || !options.target) continue;
        if (stop.stop_requested()) break;
        EngineLinkRequest request = base;
        request.link = std::string(link->id());
        request.editor.clear();
        request.sync = true;
        request.part = EngineSendPart::All;
        request.send.reset();
        out.push_back(runEngineLink(request, onProgress, stop));
    }
    return out;
}

// Takes the building out of the editor: a link run with the remove action.
Status removeFromEngine(const EngineLinkRequest& request, EngineLinkReport& report)
{
    EngineLinkRequest remove = request;
    remove.action = EngineAction::Remove;
    remove.sync = false;
    report = runEngineLink(remove);
    return report.status;
}

// Cleans the shared materials and textures of the editor's project: a link run with the clean action.
Status cleanSharedInEngine(const EngineLinkRequest& request, EngineLinkReport& report)
{
    EngineLinkRequest clean = request;
    clean.action = EngineAction::CleanShared;
    clean.sync = false;
    report = runEngineLink(clean);
    return report.status;
}

// Reads the record of what the last good send put in the editor.
std::map<std::string, std::string> readSentRecord(const fs::path& projectFolder, std::string_view linkId, const fs::path& targetRoot)
{
    std::map<std::string, std::string> out;
    std::ifstream in(linkFolder(projectFolder, linkId) / pathFromUtf8(kLinkSentFileName), std::ios::binary);
    if (!in) return out;
    const Json json = Json::parse(in, nullptr, false);
    if (json.is_discarded() || !json.is_object()) return out;
    const auto format = json.find("format");
    const auto version = json.find("version");
    const auto target = json.find("target");
    const auto assets = json.find("assets");
    if (format == json.end() || !format->is_string() || format->get<std::string>() != kLinkSentFormat) return out;
    if (version == json.end() || !version->is_number_integer() || version->get<int>() != kLinkSentVersion) return out;
    if (target == json.end() || !target->is_string() || assets == json.end() || !assets->is_object()) return out;
    if (pathFromUtf8(target->get<std::string>()).lexically_normal() != targetRoot.lexically_normal()) return out;
    for (const auto& [path, hash] : assets->items()) {
        if (!hash.is_string()) return {};
        out.emplace(path, hash.get<std::string>());
    }
    return out;
}

// The sent record in its file form.
Json sentRecordToJson(const fs::path& targetRoot, const std::map<std::string, std::string>& assets)
{
    Json list = Json::object();
    for (const auto& [path, hash] : assets) list[path] = hash;
    return Json{{"format", std::string(kLinkSentFormat)},
                {"version", kLinkSentVersion},
                {"target", pathToUtf8(targetRoot)},
                {"assets", std::move(list)}};
}

// Forgets the editor project a link delivers into.
Status unlinkEngine(const fs::path& projectFolder, std::string_view linkId)
{
    ExportOptionsRead read = readExportOptions(projectFolder);
    if (!read.status.ok()) return read.status;
    const auto it = read.options.links.find(std::string(linkId));
    if (it == read.options.links.end() || !it->second.target) return {};
    it->second.target.reset();
    if (it->second == EngineLinkOptions{}) read.options.links.erase(it);
    return writeExportOptions(projectFolder, read.options);
}

// Gives the report in its file form.
Json engineLinkReportToJson(const EngineLinkReport& report)
{
    Json json = Json::object();
    json["format"] = std::string(kLinkReportFormat);
    json["version"] = kLinkReportVersion;
    json["link"] = report.link;
    json["job_id"] = report.jobId;
    json["status"] = Json{{"code", std::string(errorCodeName(report.status.code))}, {"message", report.status.message}};
    json["started_at"] = formatSessionTime(report.startedAt);
    json["elapsed_ms"] = std::max(0LL, report.elapsedMs);
    json["skipped"] = report.skipped;
    json["skipped_reason"] = report.skippedReason;
    if (report.target) {
        json["target"] = Json{{"project_name", report.target->projectName},
                              {"project_root", pathToUtf8(report.target->projectRoot)},
                              {"engine_version", report.target->engineVersion}};
    } else {
        json["target"] = nullptr;
    }
    json["content_path"] = report.contentPath;
    json["pack_materials"] = report.packMaterials;
    json["grouped"] = report.grouped;
    if (!report.parts.empty()) json["parts"] = report.parts;
    if (!report.blueprint.empty()) json["blueprint"] = report.blueprint;
    if (report.interior) {
        json["interior"] = Json{{"blueprint", report.interior->blueprint},
                                {"data_layer", report.interior->dataLayer.empty() ? Json(nullptr) : Json(report.interior->dataLayer)}};
    }
    if (report.packed) json["packed"] = Json{{"blueprint", report.packed->blueprint}, {"level", report.packed->level}};
    if (report.changedMeshes > 0) json["changed_meshes"] = report.changedMeshes;
    if (report.unchangedMeshes > 0) json["unchanged_meshes"] = report.unchangedMeshes;
    if (report.removed) json["removed"] = true;
    if (!report.sharedClean.empty()) json["shared_clean"] = report.sharedClean;
    if (!report.oldActorsElsewhere.empty()) json["old_actors_elsewhere"] = report.oldActorsElsewhere;
    if (!report.usedElsewhere.empty()) json["used_elsewhere"] = report.usedElsewhere;
    if (report.libraryMade > 0) json["library_made"] = report.libraryMade;
    if (report.libraryReused > 0) json["library_reused"] = report.libraryReused;
    if (report.shaderPermutations > 0) json["shader_permutations"] = report.shaderPermutations;
    if (!report.materialNotExact.empty()) {
        Json list = Json::array();
        for (const EngineNotExact& n : report.materialNotExact) list.push_back(Json{{"material", n.material}, {"features", n.features}});
        json["material_not_exact"] = std::move(list);
    }
    if (!report.notes.empty()) json["notes"] = report.notes;
    if (report.sync) {
        const EngineLinkReport::Sync& s = *report.sync;
        json["sync"] = Json{{"everything", s.everything},
                            {"meshes", Json{{"changed", s.changedMeshes}, {"unchanged", s.unchangedMeshes}}},
                            {"materials", Json{{"changed", s.changedMaterials}, {"unchanged", s.unchangedMaterials}}},
                            {"textures", Json{{"changed", s.changedTextures}, {"unchanged", s.unchangedTextures}}}};
    }
    if (report.timing) {
        const EngineLinkReport::Timing& t = *report.timing;
        json["timing"] = Json{{"export_ms", t.exportMs}, {"worker_ms", t.workerMs}, {"library_ms", t.libraryMs},
                              {"editor_ms", t.editorMs}, {"deliver_ms", t.deliverMs}};
        if (t.buildingMs > 0) json["timing"]["building_ms"] = t.buildingMs;
    }
    json["export"] = report.exported.jobId.empty() && report.exported.status.ok() ? Json(nullptr) : exportReportToJson(report.exported);
    Json assets = Json::array();
    for (const EngineAssetResult& a : report.assets) assets.push_back(Json{{"path", a.path}, {"kind", a.kind}, {"action", a.action}});
    json["assets"] = std::move(assets);
    Json actors = Json::array();
    for (const EngineActorResult& a : report.actors) actors.push_back(Json{{"label", a.label}, {"asset", a.asset}, {"action", a.action}});
    json["actors"] = std::move(actors);
    Json userSlots = Json::array();
    for (const EngineSlotResult& s : report.userSlots) {
        userSlots.push_back(Json{{"mesh", s.mesh}, {"slot", s.slot}, {"material", s.material}, {"state", s.state}});
    }
    json["user_slots"] = std::move(userSlots);
    if (!report.checks.empty()) {
        Json checks = Json::array();
        for (const EngineCheckResult& c : report.checks) checks.push_back(Json{{"id", c.id}, {"status", c.status}, {"message", c.message}});
        json["checks"] = std::move(checks);
    }
    json["screenshot"] = pathOrNull(report.screenshot);
    json["report_file"] = pathToUtf8(report.reportFile);
    json["log_file"] = pathOrNull(report.logFile);
    return json;
}

// Reads the last link report of a project.
EngineLinkReportRead readEngineLinkReport(const fs::path& projectFolder, std::string_view linkId)
{
    EngineLinkReportRead result;
    const fs::path file = linkFolder(projectFolder, linkId) / pathFromUtf8(kLinkReportFileName);
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        result.status = fail(ErrorCode::NotFound, "There is no link report in " + pathToUtf8(file.parent_path()) + ".");
        return result;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        result.status = fail(ErrorCode::CannotRead, "The link report " + pathToUtf8(file) + " could not be opened.");
        return result;
    }
    const Json json = Json::parse(in, nullptr, false);
    const auto bad = [&](const std::string& where) {
        EngineLinkReportRead out;
        out.status = fail(ErrorCode::BadFile, "The link report is not valid: the field " + where + " is missing or has the wrong type.", where);
        return out;
    };
    if (json.is_discarded() || !json.is_object()) return bad("");

    try {
        const auto member = [](const Json& object, const char* key, const std::string& where) -> const Json& {
            if (!object.is_object() || !object.contains(key)) throw std::string(where + "/" + key);
            return object[key];
        };
        const auto text = [&](const Json& object, const char* key, const std::string& where) -> std::string {
            const Json& v = member(object, key, where);
            if (!v.is_string()) throw std::string(where + "/" + key);
            return v.get<std::string>();
        };
        const auto optionalPath = [&](const Json& object, const char* key) -> fs::path {
            if (!object.contains(key) || object[key].is_null()) return {};
            if (!object[key].is_string()) throw std::string(std::string("/") + key);
            return pathFromUtf8(object[key].get<std::string>());
        };
        const auto flag = [&](const Json& object, const char* key) -> bool {
            const Json& v = member(object, key, "");
            if (!v.is_boolean()) throw std::string(std::string("/") + key);
            return v.get<bool>();
        };
        const auto array = [&](const Json& object, const char* key) -> const Json& {
            const Json& v = member(object, key, "");
            if (!v.is_array()) throw std::string(std::string("/") + key);
            return v;
        };

        if (text(json, "format", "") != kLinkReportFormat) throw std::string("/format");
        if (const Json& v = member(json, "version", ""); v != kLinkReportVersion && v != 1) throw std::string("/version");
        EngineLinkReport& report = result.report;
        report.link = text(json, "link", "");
        report.jobId = text(json, "job_id", "");
        const Json& status = member(json, "status", "");
        const std::string code = text(status, "code", "/status");
        if (code != "ok") {
            report.status.code = errorCodeFromName(code);
            if (report.status.code == ErrorCode::None) throw std::string("/status/code");
        }
        report.status.message = text(status, "message", "/status");
        const std::optional<SessionTime> when = parseSessionTime(text(json, "started_at", ""));
        if (!when) throw std::string("/started_at");
        report.startedAt = *when;
        const Json& elapsed = member(json, "elapsed_ms", "");
        if (!elapsed.is_number_integer() || elapsed.get<long long>() < 0) throw std::string("/elapsed_ms");
        report.elapsedMs = elapsed.get<long long>();
        report.skipped = flag(json, "skipped");
        report.skippedReason = text(json, "skipped_reason", "");
        const Json& target = member(json, "target", "");
        if (target.is_object()) {
            EngineTarget t;
            t.projectName = text(target, "project_name", "/target");
            t.projectRoot = pathFromUtf8(text(target, "project_root", "/target"));
            t.engineVersion = text(target, "engine_version", "/target");
            report.target = t;
        } else if (!target.is_null()) {
            throw std::string("/target");
        }
        report.contentPath = text(json, "content_path", "");
        report.packMaterials = flag(json, "pack_materials");
        report.grouped = flag(json, "grouped");
        if (json.contains("parts")) {
            for (const Json& part : array(json, "parts")) {
                if (!part.is_string() || !engineSendPartFromName(part.get<std::string>())) throw std::string("/parts");
                report.parts.push_back(part.get<std::string>());
            }
        }
        if (json.contains("blueprint")) report.blueprint = text(json, "blueprint", "");
        if (json.contains("interior")) {
            const Json& interior = json["interior"];
            if (!interior.is_object() || !interior.contains("blueprint") || !interior["blueprint"].is_string() ||
                !interior.contains("data_layer") || !(interior["data_layer"].is_null() || interior["data_layer"].is_string())) {
                throw std::string("/interior");
            }
            report.interior = EngineLinkReport::Interior{interior["blueprint"].get<std::string>(),
                                                         interior["data_layer"].is_null() ? std::string() : interior["data_layer"].get<std::string>()};
        }
        if (json.contains("packed")) {
            const Json& packed = json["packed"];
            if (!packed.is_object() || !packed.contains("blueprint") || !packed["blueprint"].is_string() || !packed.contains("level") ||
                !packed["level"].is_string()) {
                throw std::string("/packed");
            }
            report.packed = EngineLinkReport::Packed{packed["blueprint"].get<std::string>(), packed["level"].get<std::string>()};
        }
        if (json.contains("removed")) report.removed = flag(json, "removed");
        if (json.contains("shared_clean")) {
            if (!json["shared_clean"].is_string() || (json["shared_clean"] != "dry_run" && json["shared_clean"] != "done")) {
                throw std::string("/shared_clean");
            }
            report.sharedClean = json["shared_clean"].get<std::string>();
        }
        if (json.contains("old_actors_elsewhere")) {
            for (const Json& level : array(json, "old_actors_elsewhere")) {
                if (!level.is_string()) throw std::string("/old_actors_elsewhere");
                report.oldActorsElsewhere.push_back(level.get<std::string>());
            }
        }
        if (json.contains("used_elsewhere")) {
            for (const Json& user : array(json, "used_elsewhere")) {
                if (!user.is_string()) throw std::string("/used_elsewhere");
                report.usedElsewhere.push_back(user.get<std::string>());
            }
        }
        for (const auto& [key, field] : {std::pair<const char*, int*>{"library_made", &report.libraryMade},
                                         std::pair<const char*, int*>{"library_reused", &report.libraryReused},
                                         std::pair<const char*, int*>{"shader_permutations", &report.shaderPermutations},
                                         std::pair<const char*, int*>{"changed_meshes", &report.changedMeshes},
                                         std::pair<const char*, int*>{"unchanged_meshes", &report.unchangedMeshes}}) {
            if (!json.contains(key)) continue;
            if (!json[key].is_number_integer() || json[key].get<long long>() < 0) throw std::string("/") + key;
            *field = static_cast<int>(json[key].get<long long>());
        }
        if (json.contains("material_not_exact")) {
            const Json& list = array(json, "material_not_exact");
            for (std::size_t i = 0; i < list.size(); ++i) {
                const std::string where = "/material_not_exact/" + std::to_string(i);
                EngineNotExact n;
                n.material = text(list[i], "material", where);
                for (const Json& f : array(list[i], "features")) {
                    if (!f.is_string()) throw std::string(where + "/features");
                    n.features.push_back(f.get<std::string>());
                }
                report.materialNotExact.push_back(std::move(n));
            }
        }
        if (json.contains("notes")) {
            for (const Json& note : array(json, "notes")) {
                if (!note.is_string()) throw std::string("/notes");
                report.notes.push_back(note.get<std::string>());
            }
        }
        if (json.contains("sync")) {
            const Json& sync = json["sync"];
            EngineLinkReport::Sync s;
            s.everything = flag(sync, "everything");
            const auto counts = [&](const char* key, int& changed, int& unchanged) {
                const Json& entry = member(sync, key, "/sync");
                for (const auto& [name, field] : {std::pair<const char*, int*>{"changed", &changed}, std::pair<const char*, int*>{"unchanged", &unchanged}}) {
                    const Json& v = member(entry, name, std::string("/sync/") + key);
                    if (!v.is_number_integer() || v.get<long long>() < 0) throw std::string("/sync/") + key + "/" + name;
                    *field = static_cast<int>(v.get<long long>());
                }
            };
            counts("meshes", s.changedMeshes, s.unchangedMeshes);
            counts("materials", s.changedMaterials, s.unchangedMaterials);
            counts("textures", s.changedTextures, s.unchangedTextures);
            report.sync = s;
        }
        if (json.contains("timing")) {
            const Json& timing = json["timing"];
            EngineLinkReport::Timing t;
            for (const auto& [name, field] : {std::pair<const char*, long long*>{"export_ms", &t.exportMs},
                                              std::pair<const char*, long long*>{"worker_ms", &t.workerMs},
                                              std::pair<const char*, long long*>{"library_ms", &t.libraryMs},
                                              std::pair<const char*, long long*>{"editor_ms", &t.editorMs},
                                              std::pair<const char*, long long*>{"deliver_ms", &t.deliverMs}}) {
                const Json& v = member(timing, name, "/timing");
                if (!v.is_number_integer() || v.get<long long>() < 0) throw std::string("/timing/") + name;
                *field = v.get<long long>();
            }
            if (timing.contains("building_ms")) {
                const Json& v = timing["building_ms"];
                if (!v.is_number_integer() || v.get<long long>() < 0) throw std::string("/timing/building_ms");
                t.buildingMs = v.get<long long>();
            }
            report.timing = t;
        }
        const Json& exported = member(json, "export", "");
        if (!exported.is_null() && !exported.is_object()) throw std::string("/export");
        report.exported = exportSummaryFromJson(exported);
        const Json& assets = array(json, "assets");
        for (std::size_t i = 0; i < assets.size(); ++i) {
            const std::string where = "/assets/" + std::to_string(i);
            report.assets.push_back({text(assets[i], "path", where), text(assets[i], "kind", where), text(assets[i], "action", where)});
        }
        const Json& actors = array(json, "actors");
        for (std::size_t i = 0; i < actors.size(); ++i) {
            const std::string where = "/actors/" + std::to_string(i);
            report.actors.push_back({text(actors[i], "label", where), text(actors[i], "asset", where), text(actors[i], "action", where)});
        }
        if (json.contains("user_slots")) {
            const Json& slots = array(json, "user_slots");
            for (std::size_t i = 0; i < slots.size(); ++i) {
                const std::string where = "/user_slots/" + std::to_string(i);
                EngineSlotResult slot{text(slots[i], "mesh", where), text(slots[i], "slot", where), text(slots[i], "material", where),
                                      text(slots[i], "state", where)};
                if (slot.state != "kept" && slot.state != "gone") throw std::string(where + "/state");
                report.userSlots.push_back(std::move(slot));
            }
        }
        if (json.contains("checks")) {
            const Json& checks = array(json, "checks");
            for (std::size_t i = 0; i < checks.size(); ++i) {
                const std::string where = "/checks/" + std::to_string(i);
                report.checks.push_back({text(checks[i], "id", where), text(checks[i], "status", where), text(checks[i], "message", where)});
            }
        }
        report.screenshot = optionalPath(json, "screenshot");
        report.reportFile = pathFromUtf8(text(json, "report_file", ""));
        report.logFile = optionalPath(json, "log_file");
    } catch (const std::string& where) {
        return bad(where);
    }
    return result;
}

}
