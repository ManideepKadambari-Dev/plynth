#include "../CatalogCommon.h"
#include "../Common.h"
#include "../EngineOption.h"
#include "../LinkCommon.h"
#include "../SessionKeeper.h"

#include <plynth/core/Blender.h>
#include <plynth/core/Export.h>
#include <plynth/core/ExportBudget.h>
#include <plynth/core/ExportBudgetReport.h>
#include <plynth/core/ExportFormat.h>
#include <plynth/core/ExportGroups.h>
#include <plynth/core/ExportReady.h>
#include <plynth/core/PlanSheet.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/Settings.h>
#include <plynth/core/catalog/LicensedItems.h>
#include <plynth/core/commands/ExportBudgetCommands.h>
#include <plynth/core/native/NativeBuild.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

namespace plynth::cli {

namespace {

// A choice that is given alone (for this export) or with on or off (for 'export options set').
struct OnOffArg {
    std::string value;
    CLI::Option* option = nullptr;

    bool given() const { return option != nullptr && option->count() > 0; }
};

struct ExportArgs {
    std::vector<std::string> what;
    std::string project;
    BlenderOption blender;
    std::string engine;
    std::string library;
    std::string name;
    std::string into;
    std::string to;
    std::string floor;
    std::string format;
    std::string paper;
    std::string out;
    bool noDimensions = false;
    bool quiet = false;
    bool check = false;
    bool force = false;
    bool noReuse = false;
    bool json = false;
    bool reset = false;
    bool packOrm = false;
    bool keepHiddenFaces = false;
    OnOffArg atlas;
    OnOffArg trimSheets;
    OnOffArg bakeWear;
    OnOffArg splitInterior;
    OnOffArg exteriorVersion;
    bool exteriorOnly = false;
    std::string embedTextures;
    CLI::Option* embedOption = nullptr;
    std::string lods;
    CLI::Option* lodsOption = nullptr;
    std::string materials;
    std::string textureSize;
    std::string smallTextureSize;
    std::string triangles;
    std::string itemTriangles;
    std::string drawCalls;
    std::string textureMemory;
    std::string lights;
    std::string shadowLights;
};

// Writes one progress line: {"progress": {"stage", "step", "index", "count", "message"}}.
void writeProgress(std::ostream& out, std::string_view stage, const BlenderProgress& step,
                   const std::string& message) {
    Json inner = Json::object();
    inner["stage"] = std::string(stage);
    inner["step"] = step.step;
    inner["index"] = step.index;
    inner["count"] = step.count;
    inner["message"] = message;
    Json line = Json::object();
    line["progress"] = std::move(inner);
    out << line.dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
    out.flush();
}

// The sentence shown for a stage that has no worker step.
std::string stageMessage(ExportStage stage) {
    switch (stage) {
    case ExportStage::Preparing:
        return "Preparing the export";
    case ExportStage::Finishing:
        return "Writing the files and the report";
    case ExportStage::Blender:
    case ExportStage::Done:
        break;
    }
    return "Done";
}

}

namespace {

// True when the report holds a measure of the budget. A report from before the budget reads as all zeros.
bool budgetMeasured(const ExportReport& report) {
    const ExportBudgetReport& measure = report.budget;
    return measure.slotCount > 0 || measure.materials > 0 || measure.drawnTriangles > 0;
}

// A count of triangles in millions for the budget line: "1.2", "3", "0.04".
std::string millions(long long triangles) {
    const double value = static_cast<double>(triangles) / 1000000.0;
    const double scale = value >= 0.095 ? 10.0 : 100.0;
    std::string text = std::to_string(std::round(value * scale) / scale);
    text.erase(text.find_last_not_of('0') + 1);
    if (!text.empty() && text.back() == '.') {
        text.pop_back();
    }
    return text;
}

// One warning for each finding of the report's budget check, so a script sees what is over.
void addBudgetWarnings(Answer& answer, const ExportReport& report) {
    for (const QualityCheckResult& check : report.checks) {
        if (check.id != "budget" || check.status != QualityStatus::Warning) {
            continue;
        }
        if (check.findings.empty()) {
            answer.warnings.push_back({"over_budget", check.message});
        }
        for (const QualityFinding& finding : check.findings) {
            answer.warnings.push_back({"over_budget", finding.message});
        }
    }
}

}

// The one line that sums up an export against the budget: "12 of 16 materials, 240 slots, 1.2 of 3 million
// triangles, 14 instanced meshes". The instanced part is left out when there are none. Empty when the report
// holds no measure.
std::string budgetLine(const ExportReport& report) {
    if (!budgetMeasured(report)) {
        return {};
    }
    const ExportBudgetReport& measure = report.budget;
    std::string line = std::to_string(measure.materials) + " of " + std::to_string(measure.budget.materials) +
                       " materials, " + std::to_string(measure.slotCount) + (measure.slotCount == 1 ? " slot, " : " slots, ") +
                       millions(measure.drawnTriangles) + " of " + millions(measure.budget.buildingTriangles) +
                       " million triangles";
    if (measure.instanceMeshes > 0) {
        line += ", " + std::to_string(measure.instanceMeshes) + " instanced " +
                (measure.instanceMeshes == 1 ? "mesh" : "meshes");
    }
    return line;
}

// Adds the budget line to an answer's result and the budget check's findings as warnings.
void addBudgetToAnswer(Answer& answer, const ExportReport& report) {
    const std::string line = budgetLine(report);
    answer.result["budget_line"] = line.empty() ? Json(nullptr) : Json(line);
    addBudgetWarnings(answer, report);
}

namespace {

// The export report as the answer's result, with the count of its part slots added. The budget line is added by
// addBudgetToAnswer. The file format, its notes and the weight come with the report (issues 182 to 184).
Json reportResult(const ExportReport& report) {
    Json json = exportReportToJson(report);
    json["part_slot_count"] = report.partSlots.size();
    // Issue 241: always present, so a script can tell a full export (0) from one that copied what did not change.
    json["reused_files"] = report.reusedFiles;
    json["reused_textures"] = report.reusedTextures;
    return json;
}

// Reads --embed-textures: given alone or as "on" it is true, "off" false. False with the refusal in failed for any
// other word.
bool parseEmbed(const std::string& command, const ExportArgs& args, std::optional<bool>& embed, Answer& failed) {
    if (args.embedOption == nullptr || args.embedOption->count() == 0) {
        return true;
    }
    if (args.embedTextures.empty() || args.embedTextures == "on") {
        embed = true;
        return true;
    }
    if (args.embedTextures == "off") {
        embed = false;
        return true;
    }
    failed = badArguments(command, "bad_arguments", "--embed-textures takes on or off, not '" + args.embedTextures + "'.");
    return false;
}

// Reads one of the shared choices for this export: given alone or as "on" it is true. "off" is refused because a saved
// choice is switched off with 'export options set', not by one export.
bool parseThisExport(const std::string& command, const char* flag, const OnOffArg& arg, bool& on, Answer& failed) {
    if (!arg.given()) {
        return true;
    }
    if (arg.value.empty() || arg.value == "on") {
        on = true;
        return true;
    }
    failed = badArguments(command, "bad_arguments",
                          std::string(flag) + " switches a choice on for this export. To turn a saved choice off use "
                                              "'export options set " + flag + " off'.");
    return false;
}

// Reads --lods: given alone or as "on" it is true, "off" false. False with the refusal in failed for any other word.
bool parseLods(const std::string& command, const ExportArgs& args, std::optional<bool>& lods, Answer& failed) {
    if (args.lodsOption == nullptr || args.lodsOption->count() == 0) {
        return true;
    }
    if (args.lods.empty() || args.lods == "on") {
        lods = true;
        return true;
    }
    if (args.lods == "off") {
        lods = false;
        return true;
    }
    failed = badArguments(command, "bad_arguments", "--lods takes on or off, not '" + args.lods + "'.");
    return false;
}

// The export file formats a user can choose. FBX export was removed in 0.7.0, so it is left out even while the
// Blender worker still knows it for the engine links.
std::vector<const ExportFormat*> offeredFormats() {
    std::vector<const ExportFormat*> formats;
    for (const ExportFormat* format : allExportFormats()) {
        if (format->id() != kFbxFormatId) {
            formats.push_back(format);
        }
    }
    return formats;
}

// The ids of every export file format a user can choose, for messages: "glb".
std::string formatChoices() {
    std::string text;
    const std::vector<const ExportFormat*> formats = offeredFormats();
    for (std::size_t i = 0; i < formats.size(); ++i) {
        if (i > 0) {
            text += i + 1 == formats.size() ? " or " : ", ";
        }
        text += std::string(formats[i]->id());
    }
    return text;
}

// Finds the export file format a --format option or argument names. Null with the refusal in failed when there is
// none of that id.
const ExportFormat* parseFormat(const std::string& command, const std::string& id, Answer& failed) {
    if (id == kFbxFormatId) {
        failed = badArguments(command, "bad_arguments",
                              "FBX export was removed in Plynth 0.7.0. Use glb: 'export --format glb', or leave "
                              "--format out. For Unreal Engine use 'link unreal send'.");
        return nullptr;
    }
    const ExportFormat* format = findExportFormat(id);
    if (format == nullptr) {
        failed = badArguments(command, "bad_arguments", "There is no export file format '" + id + "'. Use " + formatChoices() + ".");
    }
    return format;
}

// The label of a part slot; reports from before labels were kept fall back to the name with spaces for underscores.
std::string slotLabel(const UsedPartSlot& slot) {
    if (!slot.label.empty()) return slot.label;
    std::string name = slot.name;
    std::ranges::replace(name, '_', ' ');
    return name;
}

// Answers with the part slots of the last export and, when the export wrote one, the contents of its materials
// file.
Answer exportSlots(const ExportArgs& options, const RunContext& context) {
    const std::string command = "export";
    if (options.check || options.force) {
        return failure(command, fail(ErrorCode::InvalidValue, "export slots takes no --check or --force."));
    }
    const std::filesystem::path folder = resolveProjectFolder(context, options.project);
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    const ExportReportRead read = readExportReport(folder);
    if (!read.status.ok()) {
        return failure(command, read.status);
    }
    Json slots = Json::array();
    for (const UsedPartSlot& slot : read.report.partSlots) {
        slots.push_back(Json{{"name", slot.name}, {"label", slotLabel(slot)}, {"base", slot.base},
                             {"object", slot.object}});
    }
    Json result = Json::object();
    result["count"] = slots.size();
    result["slots"] = std::move(slots);
    result["materials_file"] = nullptr;
    result["materials"] = nullptr;
    if (!read.report.materialsFile.empty()) {
        result["materials_file"] = pathToUtf8(read.report.materialsFile);
        std::ifstream file(read.report.materialsFile, std::ios::binary);
        if (file) {
            Json parsed = Json::parse(file, nullptr, false);
            if (!parsed.is_discarded()) {
                result["materials"] = std::move(parsed);
            }
        }
    }
    Answer answer = success(command, std::move(result));
    if (exportReportOutOfDate(read.report, folder)) {
        answer.warnings.push_back({"out_of_date", "This export was made from an older build. Export again to bring the "
                                                  "files up to date."});
    }
    return answer;
}

// Answers with the last export report of the project, with an out_of_date warning when it comes from an older
// build than the last one, as the app's Export window marks it.
Answer exportReport(const std::string& command, const ExportArgs& options, const RunContext& context) {
    if (options.check || options.force) {
        return failure(command, fail(ErrorCode::InvalidValue, "export report takes no --check or --force."));
    }
    const std::filesystem::path folder = resolveProjectFolder(context, options.project);
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    const ExportReportRead read = readExportReport(folder);
    if (!read.status.ok()) {
        return failure(command, read.status);
    }
    Answer answer = success(command, reportResult(read.report));
    addBudgetToAnswer(answer, read.report);
    if (exportReportOutOfDate(read.report, folder)) {
        answer.warnings.push_back({"out_of_date", "This export was made from an older build. Export again to bring the "
                                                  "files up to date."});
    }
    return answer;
}

// The five limits as the answers print them.
Json budgetLimits(const ExportBudget& budget) {
    ExportBudgetReport report;
    report.budget = budget;
    return exportBudgetToJson(report).at("limits");
}

// Reads a whole number from an option. False with the refusal in failed when the text is anything else.
bool parseBudgetNumber(const std::string& command, const char* option, const std::string& text, long long& value,
                       Answer& failed) {
    const char* begin = text.data();
    const char* end = begin + text.size();
    const auto [stop, error] = std::from_chars(begin, end, value);
    if (text.empty() || error != std::errc() || stop != end) {
        failed = failure(command, fail(ErrorCode::InvalidValue, std::string(option) + " must be a whole number, not '" +
                                                                    text + "'."));
        return false;
    }
    return true;
}

// Reads an option into an int. A number too big for an int is refused here; every other range is checked by the
// budget check, which names the real limits.
bool parseBudgetInt(const std::string& command, const char* option, const std::string& text, int& target,
                    Answer& failed) {
    long long value = 0;
    if (!parseBudgetNumber(command, option, text, value, failed)) {
        return false;
    }
    if (value < 0 || value > (std::numeric_limits<int>::max)()) {
        failed = failure(command, fail(ErrorCode::InvalidValue, std::string(option) + " is out of range: " + text + "."));
        return false;
    }
    target = static_cast<int>(value);
    return true;
}

// Reads a texture cap option: "none" for full size, else a whole number as parseBudgetInt reads it.
bool parseBudgetCap(const std::string& command, const char* option, const std::string& text,
                    std::optional<int>& target, Answer& failed) {
    if (text == "none") {
        target.reset();
        return true;
    }
    int value = 0;
    if (!parseBudgetInt(command, option, text, value, failed)) {
        return false;
    }
    target = value;
    return true;
}

// Reads a performance limit option: "none" clears the limit, else a whole number of at least 0 that fits in the
// factor times the largest value an int takes (a bigger number is refused here, every other range by the budget check).
bool parseBudgetLimit(const std::string& command, const char* option, const std::string& text, long long factor,
                      std::optional<long long>& target, Answer& failed) {
    if (text == "none") {
        target.reset();
        return true;
    }
    long long value = 0;
    if (!parseBudgetNumber(command, option, text, value, failed)) {
        return false;
    }
    if (value < 0 || value > (std::numeric_limits<int>::max)()) {
        failed = failure(command, fail(ErrorCode::InvalidValue, std::string(option) + " is out of range: " + text + "."));
        return false;
    }
    target = value * factor;
    return true;
}

// True when a budget option was given.
bool hasBudgetOptions(const ExportArgs& args) {
    return args.reset || !args.materials.empty() || !args.textureSize.empty() || !args.smallTextureSize.empty() ||
           !args.triangles.empty() || !args.itemTriangles.empty() || !args.drawCalls.empty() ||
           !args.textureMemory.empty() || !args.lights.empty() || !args.shadowLights.empty();
}

// The answer of 'export budget set': the limits now, the ones before and whether now is the defaults.
Json budgetSetResult(const ExportBudget& budget, const ExportBudget& previous) {
    Json result = Json::object();
    result["budget"] = budgetLimits(budget);
    result["previous"] = budgetLimits(previous);
    result["is_default"] = budget == ExportBudget{};
    result["defaults"] = budgetLimits(ExportBudget{});
    return result;
}

// Shows the project's budget and what the last export measured against it.
Answer budgetShow(const ExportArgs& args, const RunContext& context) {
    const std::string command = "export budget";
    if (args.check || args.force || hasBudgetOptions(args) || !args.name.empty() || !args.into.empty() ||
        !args.to.empty()) {
        return badArguments(command, "bad_arguments",
                            "'export budget' takes only --project. Change the numbers with 'export budget set'.");
    }
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    const ExportBudget& budget = document.project().settings.budget;
    Json result = Json::object();
    result["budget"] = budgetLimits(budget);
    result["defaults"] = budgetLimits(ExportBudget{});
    result["is_default"] = budget == ExportBudget{};
    result["last_export"] = nullptr;
    result["line"] = nullptr;

    const ExportReportRead read = readExportReport(folder);
    if (!read.status.ok() || !budgetMeasured(read.report)) {
        Answer answer = success(command, std::move(result));
        if (!read.status.ok() && read.status.code != ErrorCode::NotFound) {
            answer.warnings.push_back({"report_unreadable", read.status.message});
        }
        return answer;
    }
    const ExportReport& report = read.report;
    Json last = Json::object();
    last["exported"] = report.exported;
    last["checked_only"] = report.checkedOnly;
    last["measure"] = exportBudgetToJson(report.budget);
    last["within_budget"] = std::ranges::none_of(report.checks, [](const QualityCheckResult& check) {
        return check.id == "budget" && check.status != QualityStatus::Pass;
    });
    last["same_limits"] = report.budget.budget == budget;
    result["last_export"] = std::move(last);
    result["line"] = budgetLine(report);
    Answer answer = success(command, std::move(result));
    addBudgetWarnings(answer, report);
    if (!(report.budget.budget == budget)) {
        answer.warnings.push_back({"budget_changed", "The last export was measured against other limits. Export again "
                                                     "to measure it against these."});
    }
    if (exportReportOutOfDate(report, folder)) {
        answer.warnings.push_back({"out_of_date", "This export was made from an older build. Export again to bring the "
                                                  "files up to date."});
    }
    return answer;
}

// Changes the numbers that were given, or puts every one back to its default first with --reset. What is left out
// stays. One undo step, and the project is saved.
Answer budgetSet(const ExportArgs& args, const RunContext& context) {
    const std::string command = "export budget set";
    if (args.check || args.force || !args.name.empty() || !args.into.empty() || !args.to.empty()) {
        return badArguments(command, "bad_arguments", "'export budget set' takes only --project and the budget options.");
    }
    if (!hasBudgetOptions(args)) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --materials, --texture-size, --small-texture-size, --triangles, "
                            "--item-triangles, --draw-calls, --texture-memory-mb, --lights, --shadow-lights or --reset.");
    }
    return editProject(command, context, args.project, [&](Document& document) {
        const ExportBudget previous = document.project().settings.budget;
        ExportBudget budget = args.reset ? ExportBudget{} : previous;
        Answer failed;
        long long value = 0;
        if ((!args.materials.empty() && !parseBudgetInt(command, "--materials", args.materials, budget.materials, failed)) ||
            (!args.textureSize.empty() &&
             !parseBudgetCap(command, "--texture-size", args.textureSize, budget.textureSize, failed)) ||
            (!args.smallTextureSize.empty() &&
             !parseBudgetCap(command, "--small-texture-size", args.smallTextureSize, budget.smallItemTextureSize,
                             failed))) {
            return failed;
        }
        if (!args.triangles.empty()) {
            if (!parseBudgetNumber(command, "--triangles", args.triangles, value, failed)) {
                return failed;
            }
            budget.buildingTriangles = value;
        }
        if (!args.itemTriangles.empty()) {
            if (!parseBudgetNumber(command, "--item-triangles", args.itemTriangles, value, failed)) {
                return failed;
            }
            budget.itemTriangles = value;
        }
        const auto limit = [&](const std::string& text, const char* option, long long factor, auto& target) {
            if (text.empty()) {
                return true;
            }
            std::optional<long long> found;
            if (!parseBudgetLimit(command, option, text, factor, found, failed)) {
                return false;
            }
            if (found) {
                target = static_cast<std::decay_t<decltype(*target)>>(*found);
            } else {
                target.reset();
            }
            return true;
        };
        if (!limit(args.drawCalls, "--draw-calls", 1, budget.drawCalls) ||
            !limit(args.textureMemory, "--texture-memory-mb", 1048576, budget.textureMemory) ||
            !limit(args.lights, "--lights", 1, budget.lights) ||
            !limit(args.shadowLights, "--shadow-lights", 1, budget.shadowLights)) {
            return failed;
        }
        if (!runCommand(command, document, std::make_unique<SetExportBudgetCommand>(budget), failed)) {
            return failed;
        }
        return success(command, budgetSetResult(document.project().settings.budget, previous));
    });
}

// The one line that sums up what a building costs an engine: "1240 draw calls, 38 MB of textures, 6 lights (2 cast
// shadows), 1.2 million triangles".
std::string performanceLine(const PerformanceReport& report) {
    const PerformanceCounts& b = report.building;
    return std::to_string(b.drawCalls) + (b.drawCalls == 1 ? " draw call, " : " draw calls, ") +
           memoryWords(b.textureMemory) + " of textures, " + std::to_string(b.lights) + (b.lights == 1 ? " light" : " lights") +
           " (" + std::to_string(b.shadowLights) + " cast shadows), " + millions(b.triangles) + " million triangles";
}

// Shows what the last export costs an engine, for the whole building and for each floor, against the project's budget.
Answer exportPerformance(const ExportArgs& args, const RunContext& context) {
    const std::string command = "export performance";
    if (args.check || args.force || hasBudgetOptions(args) || !args.name.empty() || !args.into.empty() ||
        !args.to.empty()) {
        return badArguments(command, "bad_arguments", "'export performance' takes only --project.");
    }
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    const ExportReportRead read = readExportReport(folder);
    if (!read.status.ok()) {
        return failure(command, read.status);
    }
    const PerformanceReport& performance = read.report.budget.performance;
    if (!performance.measured) {
        return failure(command, fail(ErrorCode::NotFound, "The last export holds no performance measure. Export again."));
    }
    const ExportBudget& budget = document.project().settings.budget;
    Json result = performanceToJson(performance, budget);
    result["limits"] = budgetLimits(budget);
    result["line"] = performanceLine(performance);
    Answer answer = success(command, std::move(result));
    for (const PerformanceOver& over : performanceOver(performance, budget)) {
        answer.warnings.push_back({"over_budget", over.message});
    }
    if (exportReportOutOfDate(read.report, folder)) {
        answer.warnings.push_back({"out_of_date", "This export was made from an older build. Export again to bring the "
                                                  "files up to date."});
    }
    return answer;
}

// Refuses an export the app's Export window would not start, with core's first blocker and its error: no build
// yet, a build or export running, no Blender, or no library for an export that makes the license report. The
// --blender and --library options are passed on, so they are judged as the export would use them.
bool refuseBlockedExport(const std::string& command, const RunContext& context, const ExportArgs& options,
                         const std::filesystem::path& folder, const MachineSettings& settings, bool native,
                         Answer& failed) {
    ExportNeeds needs;
    needs.blender = blenderOptionPath(context, options.blender);
    if (!options.library.empty()) {
        needs.library = userPath(context, options.library);
    }
    for (const ExportBlocker& blocker : exportBlockers(folder, settings, needs)) {
        // A native export needs no Blender, and reads build/building.glb where the Blender export reads building.blend.
        if (native && (blocker.code == "no_blender" ||
                       (blocker.code == "no_build" &&
                        std::filesystem::exists(folder / "build" / std::string(kBuildGlbFileName))))) {
            continue;
        }
        failed = failure(command, fail(blocker.error, blocker.message));
        return true;
    }
    return false;
}

// Exports the last build, or only runs the checks with --check.
Answer exportProject(const RunContext& context, const ExportArgs& options) {
    const std::string command = "export";
    Answer failed;
    if (refuseEmptyBlender(command, options.blender, failed)) {
        return failed;
    }
    if (!options.name.empty() || !options.into.empty() || !options.to.empty()) {
        return badArguments(command, "bad_arguments", "--name, --into and --to belong to 'export groups'.");
    }
    if (!options.format.empty() && parseFormat(command, options.format, failed) == nullptr) {
        return failed;
    }
    const std::filesystem::path folder = resolveProjectFolder(context, options.project);
    Document document;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }

    const SettingsLoad loaded = loadSettings();
    if (!loaded.status.ok()) {
        return failure(command, loaded.status);
    }
    const std::optional<BuildEngine> engine = chooseEngine(command, options.engine, loaded.settings, failed);
    if (!engine) {
        return failed;
    }
    const bool native = *engine == BuildEngine::Native;
    if (refuseBlockedExport(command, context, options, folder, loaded.settings, native, failed)) {
        return failed;
    }
    BlenderChoice choice;
    if (!native) {
        choice = chooseBlender(blenderOptionPath(context, options.blender), loaded.settings);
        if (!choice.status.ok()) {
            return failure(command, choice.status);
        }
    }

    ExportRequest request;
    request.projectFolder = folder;
    request.project = document.project();
    request.engine = *engine;
    request.blender = choice.install;
    if (!linkLibrary(command, context, options.library, request.library, failed)) {
        return failed;
    }
    if (!options.format.empty()) {
        if (parseFormat(command, options.format, failed) == nullptr) {
            return failed;
        }
        request.format = options.format;
    } else {
        const ExportOptionsRead saved = readExportOptions(folder);
        if (!saved.status.ok()) {
            return failure(command, saved.status);
        }
        if (saved.options.plain.format == kFbxFormatId) {
            request.format = std::string(kGlbFormatId);
        }
    }
    if (!parseEmbed(command, options, request.embedTextures, failed)) {
        return failed;
    }
    if (!parseLods(command, options, request.lods, failed)) {
        return failed;
    }
    request.settings.force = options.force;
    request.reuse = !options.noReuse;
    request.settings.write = !options.check;
    request.settings.shaping.packOrm = options.packOrm;
    request.settings.shaping.removeHiddenFaces = !options.keepHiddenFaces;
    if (options.exteriorVersion.given()) {
        return badArguments(command, "bad_arguments",
                            "--exterior-version belongs to 'export options set'. One export uses --exterior-only.");
    }
    // The choices the project saved as shared are added by the export itself; these only switch more on for this export.
    if (!parseThisExport(command, "--atlas", options.atlas, request.settings.shaping.atlas, failed) ||
        !parseThisExport(command, "--trim-sheets", options.trimSheets, request.settings.shaping.trimSheet, failed) ||
        !parseThisExport(command, "--bake-wear", options.bakeWear, request.settings.shaping.bakeWear, failed) ||
        !parseThisExport(command, "--split-interior", options.splitInterior, request.settings.shaping.splitInterior, failed)) {
        return failed;
    }
    request.settings.shaping.exteriorOnly = options.exteriorOnly;

    std::ostream* progress = options.quiet ? nullptr : context.progress;
    std::optional<ExportStage> lastStage;
    const auto onProgress = [&](const ExportProgress& step) {
        if (progress == nullptr) {
            return;
        }
        if (step.stage == ExportStage::Blender) {
            if (step.blender.index < 1) {
                return;
            }
            writeProgress(*progress, exportStageName(step.stage), step.blender, step.blender.message);
        } else if (!lastStage || *lastStage != step.stage) {
            writeProgress(*progress, exportStageName(step.stage), BlenderProgress{}, stageMessage(step.stage));
        }
        lastStage = step.stage;
    };
    const SessionKeeper keeper(folder);
    const ExportReport report = runExport(request, onProgress, stopToken(context));
    if (!report.status.ok()) {
        return failure(command, report.status);
    }
    Answer answer = success(command, reportResult(report));
    addBudgetToAnswer(answer, report);
    for (const QualityCheckResult& check : report.checks) {
        if (options.check && check.status == QualityStatus::Fail) {
            answer.warnings.push_back({"quality_failed", "The check '" + check.id + "' failed."});
        } else if (check.status == QualityStatus::Error) {
            // A check that broke never blocks (issue 186), so the answer names it in a warning instead.
            answer.warnings.push_back({"check_error", "The check '" + check.id +
                                                          "' could not finish, so it does not block the export. See "
                                                          "the Blender log."});
        }
    }
    return answer;
}

// The groups answer: the exporter, whether its groups can be edited, where they came from, each group with
// its members, the notes of skipped edits and the kit switch of the Unreal Engine link.
Json groupsJson(const ExportGroupReview& review) {
    Json groups = Json::array();
    for (const ExportGroup& group : review.groups) {
        Json entry = Json::object();
        entry["id"] = group.id;
        entry["name"] = group.name;
        entry["file"] = group.file;
        entry["rest"] = group.rest;
        entry["automatic"] = std::ranges::any_of(
            review.automatic, [&](const ExportGroup& other) { return other.id == group.id; });
        Json members = Json::array();
        for (const ExportMember& member : group.members) {
            Json item = Json::object();
            item["kind"] = member.kind;
            item["id"] = member.id.empty() ? Json(nullptr) : Json(member.id);
            item["label"] = exportMemberLabel(review.plan, member);
            members.push_back(std::move(item));
        }
        entry["members"] = std::move(members);
        groups.push_back(std::move(entry));
    }
    Json notes = Json::array();
    for (const std::string& note : review.notes) {
        notes.push_back(note);
    }
    Json kit = Json::object();
    kit["enabled"] = engineLinkOptions(review.options, kUnrealLinkId).kit;
    Json result = Json::object();
    result["exporter"] = review.exporter;
    result["reviewable"] = review.reviewable;
    result["from_build"] = review.fromBuild;
    result["groups"] = std::move(groups);
    result["notes"] = std::move(notes);
    result["kit"] = std::move(kit);
    return result;
}

// True when an option of the group edits was given.
bool hasEditOptions(const ExportArgs& args) {
    return !args.name.empty() || !args.into.empty() || !args.to.empty();
}

// Lists the groups an export would write, with the saved edits applied.
Answer groupsList(const ExportArgs& args, const RunContext& context) {
    const std::string command = "export groups";
    if (hasEditOptions(args)) {
        return badArguments(command, "bad_arguments", "'export groups' takes no --name, --into or --to.");
    }
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    const ExportGroupReview review = reviewExportGroups(folder, document.project());
    if (!review.status.ok()) {
        return failure(command, review.status);
    }
    return success(command, groupsJson(review));
}

// Reads a member written as kind:id, or kind:* for every object of the kind.
bool parseMember(const std::string& command, const std::string& text, ExportMember& member, Answer& failed) {
    const std::size_t colon = text.find(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 == text.size()) {
        failed = failure(command, fail(ErrorCode::InvalidValue,
                                       "A member is written kind:id, for example item:i1, or kind:* for every "
                                       "object of a kind."));
        return false;
    }
    member.kind = text.substr(0, colon);
    const std::string id = text.substr(colon + 1);
    member.id = id == "*" ? std::string() : id;
    return true;
}

// Checks that the options and the argument fit the group edit. Returns false and fills failed when not.
bool checkEditArguments(const std::string& what, const std::string& target, const ExportArgs& args,
                        const std::string& command, Answer& failed) {
    const bool needsName = what == "rename" || what == "new";
    const bool takesTarget = what == "rename" || what == "merge" || what == "move";
    std::string problem;
    if (needsName && args.name.empty()) {
        problem = "'" + command + "' needs --name.";
    } else if (what == "merge" && args.into.empty()) {
        problem = "'" + command + "' needs --into.";
    } else if (what == "move" && args.to.empty()) {
        problem = "'" + command + "' needs --to.";
    } else if ((!needsName && !args.name.empty()) || (what != "merge" && !args.into.empty()) ||
               (what != "move" && !args.to.empty())) {
        problem = "'" + command + "' got an option it does not take.";
    } else if (takesTarget && target.empty()) {
        problem = "'" + command + "' needs " + (what == "move" ? "a member." : "a group.");
    } else if (!takesTarget && !target.empty()) {
        problem = "'" + command + "' takes no argument.";
    }
    if (problem.empty()) {
        return true;
    }
    failed = badArguments(command, "bad_arguments", problem);
    return false;
}

// Applies one group edit to the saved options and answers with the groups after it. what is rename, merge,
// move, new or reset; target is the group or member the edit names.
Answer groupsEdit(const std::string& what, const std::string& target, const ExportArgs& args,
                  const RunContext& context) {
    const std::string command = "export groups " + what;
    Answer failed;
    if (!checkEditArguments(what, target, args, command, failed)) {
        return failed;
    }
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    if (!openProject(command, folder, document, failed, false)) {
        return failed;
    }
    const std::vector<std::filesystem::path> kept = backupFiles(folder);
    std::optional<ExportOptionsRepair> repair;
    if (what == "reset") {
        repair = repairExportOptions(folder);
        if (!repair->status.ok()) {
            return failure(command, repair->status);
        }
    }
    const ExportGroupReview review = reviewExportGroups(folder, document.project());
    if (!review.status.ok()) {
        return failure(command, review.status);
    }
    if (!review.reviewable && repair && repair->repaired) {
        Json result = groupsJson(review);
        result["repaired"] = {{"backup", pathToUtf8(folder / (std::string(kExportOptionsFileName) + ".bad"))}};
        Answer answer = success(command, std::move(result));
        addNewBackups(answer, folder, kept);
        return answer;
    }
    if (!review.reviewable) {
        return failure(command, fail(ErrorCode::InvalidValue,
                                     "Groups can only be edited in grouped export mode. Run plynth project set "
                                     "--export grouped first."));
    }

    ExportOptions options = review.options;
    std::string newId;
    Status status;
    if (what == "rename") {
        status = renameExportGroup(options.groups, review.groups, target, args.name);
    } else if (what == "merge") {
        status = mergeExportGroups(options.groups, review.groups, target, args.into);
    } else if (what == "move") {
        ExportMember member;
        if (!parseMember(command, target, member, failed)) {
            return failed;
        }
        status = moveExportMember(options.groups, review.groups, member, args.to);
    } else if (what == "new") {
        status = addExportGroup(options.groups, review.groups, args.name, newId);
    } else {
        options.groups = {};
    }
    if (!status.ok()) {
        return failure(command, status);
    }
    if (const Status written = writeExportOptions(folder, options); !written.ok()) {
        return failure(command, written);
    }
    const ExportGroupReview after = reviewExportGroups(folder, document.project());
    if (!after.status.ok()) {
        return failure(command, after.status);
    }
    Json result = groupsJson(after);
    if (what == "new") {
        result["new_group"] = newId;
    }
    if (repair && repair->repaired) {
        const std::filesystem::path backup = folder / (std::string(kExportOptionsFileName) + ".bad");
        result["repaired"] = {{"backup", pathToUtf8(backup)}};
    }
    Answer answer = success(command, std::move(result));
    addNewBackups(answer, folder, kept);
    return answer;
}

// The switch of export-options.json that 'export kit', 'export gameplay' or 'export licenses' names. The kit
// and gameplay switches belong to the Unreal Engine link, so they live in links.unreal.
bool& exportSwitch(ExportOptions& options, const std::string& name) {
    if (name == "licenses") {
        return options.licenses.enabled;
    }
    EngineLinkOptions& unreal = options.links[std::string(kUnrealLinkId)];
    return name == "kit" ? unreal.kit : unreal.gameplay;
}

// Says that the kit or gameplay switch now belongs to the Unreal Engine link and is left out of plain export.
std::string linkSwitchNote(const std::string& name) {
    const std::string what = name == "kit" ? "The modular kit" : "The gameplay data file";
    return what + " belongs to the Unreal Engine link. This switch is saved as links.unreal." + name +
           " in export-options.json, and plain export does not write it. 'link unreal set --" + name +
           "' changes the same switch.";
}

// The license report of the last build, looked up in the library when there is one, or null with the reason.
void addLicenseReport(Json& result, const RunContext& context, const std::string& libraryOption,
                      const std::filesystem::path& folder, const std::string& projectName) {
    OpenedCatalog assets;
    OpenedMaterialCatalog materials;
    Answer ignored;
    const bool haveAssets = openCatalog("export licenses", context, libraryOption, assets, ignored);
    const bool haveMaterials = openMaterialCatalog("export licenses", context, libraryOption, materials, ignored);
    const LicenseReportRead report = projectLicenseReport(folder, projectName, haveAssets ? assets.catalog.get() : nullptr,
                                                          haveMaterials ? materials.catalog.get() : nullptr);
    if (report.status.ok()) {
        result["report"] = licenseReportToJson(report.report);
        result["reason"] = nullptr;
    } else {
        result["report"] = nullptr;
        result["reason"] = report.status.message;
    }
}

// Shows the modular kit or the gameplay data switch, or turns it on or off. what[0] is "kit" or "gameplay".
Answer optionSwitch(const std::vector<std::string>& what, const ExportArgs& args, const RunContext& context) {
    const std::string& name = what[0];
    const bool change = what.size() == 2;
    const std::string base = "export " + name;
    const std::string command = change ? base + " " + what[1] : base;
    if (change && what[1] != "on" && what[1] != "off") {
        return badArguments(command, "bad_arguments",
                            "Use '" + base + "', '" + base + " on' or '" + base + " off'.");
    }
    if (hasEditOptions(args)) {
        return badArguments(command, "bad_arguments", "'" + base + "' takes no --name, --into or --to.");
    }
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed, !change)) {
        return failed;
    }
    ExportOptionsRead read = readExportOptions(folder);
    if (!read.status.ok()) {
        return failure(command, read.status);
    }
    const std::vector<std::filesystem::path> kept = backupFiles(folder);
    if (change) {
        exportSwitch(read.options, name) = what[1] == "on";
        if (const Status written = writeExportOptions(folder, read.options); !written.ok()) {
            return failure(command, written);
        }
    }
    Json result = Json::object();
    result["enabled"] = exportSwitch(read.options, name);
    if (name == "licenses" && !change) {
        addLicenseReport(result, context, args.library, folder, document.project().settings.name);
    }
    if (name != "licenses") {
        result["note"] = linkSwitchNote(name);
    }
    Answer answer = success(command, std::move(result));
    addNewBackups(answer, folder, kept);
    return answer;
}

// Says whether an option that only 'export sheets' takes was given. --format belongs to 'export sheets' and to the
// export itself, so it is not one of them.
bool hasSheetOptions(const ExportArgs& args) {
    return !args.floor.empty() || !args.paper.empty() || !args.out.empty() || args.noDimensions;
}

// The answer of 'export format': the saved choice, what it means and every format there is.
Json formatResult(const PlainExportOptions& plain) {
    Json formats = Json::array();
    for (const ExportFormat* format : offeredFormats()) {
        formats.push_back(Json{{"id", std::string(format->id())},
                               {"name", std::string(format->name())},
                               {"extension", std::string(format->extension())},
                               {"description", std::string(format->description())},
                               {"always_embeds", format->alwaysEmbeds()},
                               {"can_embed", format->canEmbed()}});
    }
    const std::string saved = plain.format == kFbxFormatId ? std::string(kGlbFormatId) : plain.format;
    const ExportFormat* chosen = findExportFormat(saved);
    const bool embedded = chosen != nullptr && (chosen->alwaysEmbeds() || (chosen->canEmbed() && plain.embedTextures));
    Json result = Json::object();
    result["format"] = saved;
    result["embed_textures"] = plain.embedTextures;
    result["lods"] = plain.lods;
    result["embedded"] = embedded;
    Json notes = Json::array();
    if (chosen != nullptr) {
        for (const std::string& note : chosen->readerNotes(embedded)) {
            notes.push_back(note);
        }
    }
    result["format_notes"] = std::move(notes);
    result["formats"] = std::move(formats);
    return result;
}

// Shows the file format the plain export writes, or saves a new one with 'export format <id>' and the textures
// inside the file with --embed-textures on or off. Saved in export-options.json; an engine link always writes FBX.
Answer exportFormat(const std::vector<std::string>& what, const ExportArgs& args, const RunContext& context) {
    const bool lodsGiven = args.lodsOption != nullptr && args.lodsOption->count() > 0;
    const bool change = what.size() == 2 || lodsGiven || (args.embedOption != nullptr && args.embedOption->count() > 0);
    const std::string command = what.size() == 2 ? "export format " + what[1] : std::string("export format");
    if (args.check || args.force || hasEditOptions(args) || !args.format.empty()) {
        return badArguments(command, "bad_arguments",
                            "'export format' takes the format as its word, for example 'export format glb', and "
                            "--embed-textures and --lods on or off.");
    }
    Answer failed;
    std::optional<bool> embed;
    if (!parseEmbed(command, args, embed, failed)) {
        return failed;
    }
    if (args.embedOption != nullptr && args.embedOption->count() > 0 && args.embedTextures.empty()) {
        return badArguments(command, "bad_arguments", "With 'export format', --embed-textures takes on or off.");
    }
    std::optional<bool> lods;
    if (!parseLods(command, args, lods, failed)) {
        return failed;
    }
    if (lodsGiven && args.lods.empty()) {
        return badArguments(command, "bad_arguments", "With 'export format', --lods takes on or off.");
    }
    const ExportFormat* format = nullptr;
    if (what.size() == 2) {
        format = parseFormat(command, what[1], failed);
        if (format == nullptr) {
            return failed;
        }
    }
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    if (!openProject(command, folder, document, failed, !change)) {
        return failed;
    }
    ExportOptionsRead read = readExportOptions(folder);
    if (!read.status.ok()) {
        return failure(command, read.status);
    }
    const std::vector<std::filesystem::path> kept = backupFiles(folder);
    if (read.options.plain.format == kFbxFormatId) {
        read.options.plain.format = std::string(kGlbFormatId);
    }
    if (change) {
        if (format != nullptr) {
            read.options.plain.format = std::string(format->id());
        }
        if (embed) {
            read.options.plain.embedTextures = *embed;
        }
        if (lods) {
            read.options.plain.lods = *lods;
        }
        const ExportFormat* chosen = findExportFormat(read.options.plain.format);
        if (chosen != nullptr && read.options.plain.embedTextures && !chosen->canEmbed() && !chosen->alwaysEmbeds()) {
            return failure(command, fail(ErrorCode::InvalidValue, std::string(chosen->name()) +
                                                                      " files cannot hold their textures inside."));
        }
        if (const Status written = writeExportOptions(folder, read.options); !written.ok()) {
            return failure(command, written);
        }
    }
    Answer answer = success(command, formatResult(read.options.plain));
    addNewBackups(answer, folder, kept);
    return answer;
}

// The shared export choices in their answer form.
Json sharedResult(const SharedExportOptions& shared) {
    Json json = Json::object();
    json["atlas"] = shared.atlas;
    json["trim_sheets"] = shared.trimSheets;
    json["bake_wear"] = shared.bakeWear;
    json["split_interior"] = shared.splitInterior;
    json["exterior_version"] = shared.exteriorVersion;
    return json;
}

// Reads the value of one of the five choices of 'export options set': on or off, nothing else.
bool parseSharedValue(const std::string& command, const char* flag, const OnOffArg& arg, std::optional<bool>& value, Answer& failed) {
    if (!arg.given()) {
        return true;
    }
    if (arg.value == "on" || arg.value == "off") {
        value = arg.value == "on";
        return true;
    }
    failed = badArguments(command, "bad_arguments", std::string(flag) + " takes on or off with 'export options set'.");
    return false;
}

// Shows the export choices the plain export and the Unreal Engine link share ('export options show'), or changes them
// ('export options set --atlas on|off --trim-sheets on|off --bake-wear on|off --split-interior on|off
// --exterior-version on|off'). They are saved with the project as "shared" in export-options.json.
Answer exportOptionsCommand(const std::vector<std::string>& what, const ExportArgs& args, const RunContext& context) {
    const bool set = what.size() == 2 && what[1] == "set";
    const bool show = what.size() == 1 || (what.size() == 2 && what[1] == "show");
    const std::string command = set ? "export options set" : "export options show";
    if (!set && !show) {
        return badArguments("export options", "bad_arguments", "Use 'export options show' or 'export options set'.");
    }
    if (args.check || args.force || hasEditOptions(args) || !args.format.empty() || args.exteriorOnly || hasBudgetOptions(args)) {
        return badArguments(command, "bad_arguments",
                            "'export options' takes only --atlas, --trim-sheets, --bake-wear, --split-interior and "
                            "--exterior-version, each on or off, and only with 'set'.");
    }
    const bool anyGiven = args.atlas.given() || args.trimSheets.given() || args.bakeWear.given() ||
                          args.splitInterior.given() || args.exteriorVersion.given();
    if (show && anyGiven) {
        return badArguments(command, "bad_arguments", "'export options show' takes no choices. Use 'export options set'.");
    }
    if (set && !anyGiven) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --atlas, --trim-sheets, --bake-wear, --split-interior or "
                            "--exterior-version, each on or off.");
    }
    Answer failed;
    std::optional<bool> atlas;
    std::optional<bool> trimSheets;
    std::optional<bool> bakeWear;
    std::optional<bool> splitInterior;
    std::optional<bool> exteriorVersion;
    if (!parseSharedValue(command, "--atlas", args.atlas, atlas, failed) ||
        !parseSharedValue(command, "--trim-sheets", args.trimSheets, trimSheets, failed) ||
        !parseSharedValue(command, "--bake-wear", args.bakeWear, bakeWear, failed) ||
        !parseSharedValue(command, "--split-interior", args.splitInterior, splitInterior, failed) ||
        !parseSharedValue(command, "--exterior-version", args.exteriorVersion, exteriorVersion, failed)) {
        return failed;
    }
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    if (!openProject(command, folder, document, failed, show)) {
        return failed;
    }
    ExportOptionsRead read = readExportOptions(folder);
    if (!read.status.ok()) {
        return failure(command, read.status);
    }
    const std::vector<std::filesystem::path> kept = backupFiles(folder);
    if (set) {
        SharedExportOptions& shared = read.options.shared;
        shared.atlas = atlas.value_or(shared.atlas);
        shared.trimSheets = trimSheets.value_or(shared.trimSheets);
        shared.bakeWear = bakeWear.value_or(shared.bakeWear);
        shared.splitInterior = splitInterior.value_or(shared.splitInterior);
        shared.exteriorVersion = exteriorVersion.value_or(shared.exteriorVersion);
        if (const Status written = writeExportOptions(folder, read.options); !written.ok()) {
            return failure(command, written);
        }
    }
    Json result = Json::object();
    result["shared"] = sharedResult(read.options.shared);
    result["note"] = "These choices are saved with the project and apply to every plain export and every send to an engine. "
                     "One 'export' can still switch a choice on with --atlas, --trim-sheets, --bake-wear, --split-interior "
                     "or --exterior-only, and the project's quality target can force one on. The old 'link unreal set' "
                     "flags for the same choices write these values.";
    Answer answer = success(command, std::move(result));
    addNewBackups(answer, folder, kept);
    return answer;
}

// Writes each floor as a measured plan sheet (PDF or SVG). Reads the project only, so it works while a session
// is active, and needs neither a build nor Blender.
Answer exportSheets(const RunContext& context, const ExportArgs& args) {
    const std::string command = "export sheets";
    if (hasEditOptions(args) || args.check || args.force || !args.library.empty() || args.blender.given()) {
        return badArguments(command, "bad_arguments",
                            "'export sheets' takes only --floor, --format, --paper, --out and --no-dimensions.");
    }
    SheetExportOptions options;
    if (!args.floor.empty()) {
        options.floors.push_back(args.floor);
    }
    if (!args.format.empty()) {
        options.format = args.format;
    }
    if (!args.paper.empty()) {
        options.paper = args.paper;
    }
    options.dimensions = !args.noDimensions;
    options.out = pathFromUtf8(args.out);
    const std::filesystem::path folder = resolveProjectFolder(context, args.project);
    Document document;
    Answer failed;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    const SheetExportReport report = exportPlanSheets(folder, document.project(), options);
    if (!report.status.ok()) {
        return failure(command, report.status);
    }
    return success(command, sheetExportReportToJson(report));
}

// Sends the words after export to the report, the groups, the kit or gameplay switch or the export itself.
Answer exportDispatch(const RunContext& context, const ExportArgs& args) {
    const std::vector<std::string>& what = args.what;
    if (!what.empty() && what[0] == "sheets" && what.size() == 1) {
        return exportSheets(context, args);
    }
    if (hasSheetOptions(args)) {
        return badArguments("export", "bad_arguments",
                            "--floor, --format, --paper, --out and --no-dimensions belong to 'export sheets'.");
    }
    if (hasBudgetOptions(args) && (what.empty() || what[0] != "budget")) {
        return badArguments("export", "bad_arguments", "The budget options belong to 'export budget set'.");
    }
    if (args.keepHiddenFaces && !what.empty()) {
        return badArguments("export", "bad_arguments", "--keep-hidden-faces belongs to 'export' itself.");
    }
    if (!what.empty() && what[0] == "options") {
        return exportOptionsCommand(what, args, context);
    }
    if ((args.splitInterior.given() || args.exteriorOnly || args.exteriorVersion.given()) && !what.empty()) {
        return badArguments("export", "bad_arguments", "--split-interior and --exterior-only belong to 'export' itself.");
    }
    if (args.packOrm && !what.empty()) {
        return badArguments("export", "bad_arguments", "--pack-orm belongs to 'export' itself.");
    }
    if ((args.atlas.given() || args.trimSheets.given() || args.bakeWear.given()) && !what.empty()) {
        return badArguments("export", "bad_arguments", "--atlas, --trim-sheets and --bake-wear belong to 'export' itself.");
    }
    if (!what.empty() && what[0] == "format" && what.size() <= 2) {
        return exportFormat(what, args, context);
    }
    if ((!args.format.empty() || (args.embedOption != nullptr && args.embedOption->count() > 0) ||
         (args.lodsOption != nullptr && args.lodsOption->count() > 0)) && !what.empty()) {
        return badArguments("export", "bad_arguments",
                            "--format, --embed-textures and --lods belong to 'export' itself, 'export format' and, for "
                            "--format, 'export sheets'.");
    }
    if (what.empty()) {
        return exportProject(context, args);
    }
    const bool plain = !args.check && !args.force;
    if (what[0] == "report" && what.size() == 1) {
        return exportReport("export", args, context);
    }
    if (what[0] == "slots" && what.size() == 1) {
        return exportSlots(args, context);
    }
    if (what[0] == "performance" && what.size() == 1) {
        return exportPerformance(args, context);
    }
    if (what[0] == "budget" && what.size() == 1) {
        return budgetShow(args, context);
    }
    if (what[0] == "budget" && what.size() == 2 && what[1] == "set") {
        return budgetSet(args, context);
    }
    if (hasBudgetOptions(args)) {
        return badArguments("export", "bad_arguments", "The budget options belong to 'export budget set'.");
    }
    if (what[0] == "cancel" && what.size() == 1 && plain) {
        return cancelRunning("export", context, args.project);
    }
    if (what[0] == "groups" && plain) {
        if (what.size() == 1) {
            return groupsList(args, context);
        }
        static const std::vector<std::string> edits = {"rename", "merge", "move", "new", "reset"};
        if (std::ranges::find(edits, what[1]) != edits.end() && what.size() <= 3) {
            return groupsEdit(what[1], what.size() == 3 ? what[2] : std::string(), args, context);
        }
    }
    if ((what[0] == "kit" || what[0] == "gameplay" || what[0] == "licenses") && plain && what.size() <= 2) {
        return optionSwitch(what, args, context);
    }
    return badArguments("export", "bad_arguments",
                        "Unknown form of 'export'. Use: export, export report, export performance, export slots, export sheets, export budget, export budget set, export options show, export options set, export format, export format glb, export cancel, export groups, export groups "
                        "rename|merge|move|new|reset, export kit, export kit on|off, export gameplay, export "
                        "gameplay on|off, export licenses, export licenses on|off.");
}

}

std::vector<CommandSpec> exportCommands() {
    CommandSpec spec;
    spec.words = {"export"};
    spec.description =
        "Export the last build as plain GLB files for any tool behind the quality checks (FBX export was removed in 0.7.0). "
        "--engine native exports from the native build with no Blender (preview); the default is the 'build-engine' setting. "
        "With --check, only run the checks. With --force, export past failed checks. "
        "--format glb picks the file format for this export; a GLB always holds its textures. "
        "'export format' shows that choice and every format; 'export format glb' saves it. The report gives the weight before and "
        "after the lossless cuts and what common tools read from the format. "
        "'export report' shows the last export report and 'export cancel' stops a running export. "
        "'export performance' shows what the last export costs an engine, for the whole building and for each floor: "
        "triangles, draw calls, texture memory, lights and lights that cast shadows, with the limits the building is over. "
        "'export slots' lists the part slots of the last export. "
        "'export budget' shows the game budget of the project and what the last export measured against it; "
        "'export budget set' changes it with --materials, --texture-size, --small-texture-size, --triangles and "
        "--item-triangles, --draw-calls, --texture-memory-mb, --lights and --shadow-lights (each also takes none), or puts "
        "the defaults back with --reset. The budget only warns, and the export never "
        "writes a texture larger than its size. "
        "'export sheets' writes each floor as a measured plan sheet, as PDF or SVG, with dimensions, room names and areas; it needs no build. "
        "'export groups' lists the files a grouped export writes. "
        "'export groups rename <group> --name <text>', 'export groups merge <group> --into <group>', "
        "'export groups move <kind>:<id> --to <group>' (<kind>:* for every object of a kind), "
        "'export groups new --name <text>' and 'export groups reset' edit them. "
        "'export options show' lists the five choices the plain export and the Unreal Engine link share (texture atlas, trim sheets, "
        "wear from the building's shape, rooms as separate meshes and the outside only version); 'export options set "
        "--atlas on|off --trim-sheets on|off --bake-wear on|off --split-interior on|off --exterior-version on|off' saves them "
        "with the project, and every export and send then uses them. "
        "'export kit' shows the modular kit switch of the Unreal Engine link, which is on unless the project turned it off; "
        "'export kit on' and 'export kit off' change it. 'export gameplay' shows the gameplay data switch of the Unreal Engine link; 'export gameplay on' "
        "and 'export gameplay off' change it. Plain export writes neither. "
        "'export licenses' shows the license report switch and the report of the last build; 'export licenses on' and "
        "'export licenses off' change the switch.";
    spec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ExportArgs>();
        sub.add_option("what", options->what,
                       "Nothing to export; 'report'; 'performance'; 'slots'; 'sheets'; 'budget' or 'budget set'; 'options' with show or set; 'format' with glb; 'cancel'; 'groups' with rename, merge, move, new or reset and its "
                       "group or member; 'kit', 'gameplay' or 'licenses' with on or off.")
            ->expected(0, 3);
        addProjectOption(sub, options->project);
        addBlenderOption(sub, options->blender);
        addEngineOption(sub, options->engine);
        addLibraryOption(sub, options->library);
        sub.add_option("--name", options->name, "The group name, for 'export groups rename' and 'new'. Allowed: A-Z, a-z, 0-9, "
                       "spaces, hyphens and underscores, 1 to 64 characters, at least one letter or digit.")
            ->type_name("text");
        sub.add_option("--into", options->into, "The group to merge into, for 'export groups merge'.")
            ->type_name("group");
        sub.add_option("--to", options->to, "The group to move a member to, for 'export groups move'.")
            ->type_name("group");
        sub.add_option("--floor", options->floor, "With 'export sheets': the floor to write, for example f1. Default: every floor.")
            ->type_name("id");
        sub.add_option("--format", options->format, "With 'export sheets': pdf (the default) or svg. With 'export': the "
                       "file format of this export, glb (fbx was removed in 0.7.0 and is refused).")
            ->type_name("pdf|svg|glb");
        options->embedOption = sub.add_option("--embed-textures", options->embedTextures,
                                              "With 'export': put the textures inside each file, so one file holds "
                                              "everything (a GLB always does). With 'export format': on or off, saved "
                                              "for later exports.")
                                   ->expected(0, 1)
                                   ->type_name("on|off");
        options->lodsOption = sub.add_option("--lods", options->lods,
                                             "With 'export' (plain GLB): write simpler distance versions of the "
                                             "meshes that are worth it into each file as an LOD group, for engines that do "
                                             "not draw with Nanite. On by default; off leaves them out. With 'export "
                                             "format': on or off, saved for later exports.")
                                  ->expected(0, 1)
                                  ->type_name("on|off");
        sub.add_option("--paper", options->paper, "With 'export sheets': a3 (the default) or a4. The sheet turns to fit the plan.")
            ->type_name("a3|a4");
        sub.add_option("--out", options->out, "With 'export sheets': a folder, or a file name for one floor. Default: export/sheets in the project.")
            ->type_name("path");
        sub.add_flag("--no-dimensions", options->noDimensions, "With 'export sheets': leave the dimension lines out.");
        sub.add_flag("--quiet", options->quiet, "Write no progress lines to standard error.");
        sub.add_flag("--check", options->check, "Run the checks without writing any export files.");
        sub.add_flag("--force", options->force, "Export even when a check failed.");
        sub.add_flag("--no-reuse", options->noReuse, "Export everything again, even when nothing changed since the last export.");
        sub.add_flag("--pack-orm", options->packOrm, "Pack each material's occlusion, roughness and metallic maps "
                     "into one ORM image, without loss, for this export. The project's quality target may pack them too.");
        sub.add_flag("--keep-hidden-faces", options->keepHiddenFaces, "Keep the faces nobody can see (wall ends inside "
                     "walls, undersides of furniture, backs of wall items). Without it the export removes them.");
        options->atlas.option = sub.add_option("--atlas", options->atlas.value, "With 'export': put the pictures of small "
                     "fittings and props on shared atlas pages, for this export. No picture is made smaller: a page grows "
                     "or the pictures go on more pages. The project's saved choice and quality target may turn it on too. "
                     "With 'export options set': on or off, saved with the project.")
                                  ->expected(0, 1)
                                  ->type_name("on|off");
        options->trimSheets.option = sub.add_option("--trim-sheets", options->trimSheets.value, "With 'export': put the "
                     "pictures of skirtings, sills, casings, cornices, railings and guards on shared trim sheets, for this "
                     "export. No picture is made smaller. The project's saved choice and quality target may turn it on "
                     "too. With 'export options set': on or off, saved with the project.")
                                       ->expected(0, 1)
                                       ->type_name("on|off");
        options->bakeWear.option = sub.add_option("--bake-wear", options->bakeWear.value, "With 'export': write a vertex "
                     "colour layer Plynth_Shape from the real shape of the building: occlusion in red, edge in green, "
                     "thickness in blue. The project's saved choice and quality target may turn it on too. With 'export "
                     "options set': on or off, saved with the project.")
                                     ->expected(0, 1)
                                     ->type_name("on|off");
        options->splitInterior.option = sub.add_option("--split-interior", options->splitInterior.value, "With 'export': cut "
                     "the building into the faces that look into rooms and the rest, and write them as separate meshes "
                     "(<name>_Inside), so a game can hide the rooms while the player is outside. Nothing is lost: the "
                     "two halves hold every triangle. With 'export options set': on or off, saved with the project.")
                                        ->expected(0, 1)
                                        ->type_name("on|off");
        options->exteriorVersion.option = sub.add_option("--exterior-version", options->exteriorVersion.value, "With "
                     "'export options set': on or off, also make the outside only version of the building, saved with the "
                     "project. One export uses --exterior-only.")
                                           ->expected(0, 1)
                                           ->type_name("on|off");
        sub.add_flag("--exterior-only", options->exteriorOnly, "Also write <Name>_Exterior, the outside faces of the "
                     "building as one mesh with every opening closed by a back plane, for buildings that are never "
                     "entered. The building's own files are the same as without it.");
        sub.add_flag("--json", options->json, "Accepted for scripts. Every answer is JSON.");
        sub.add_flag("--reset", options->reset, "For 'export budget set': put every number back to its default first.");
        sub.add_option("--materials", options->materials, "For 'export budget set': most building materials, 1 to 1000.")
            ->type_name("count");
        sub.add_option("--texture-size", options->textureSize, "For 'export budget set': largest texture side in pixels, "
                       "a power of two from 128 to 8192, or none to keep every texture at full size (the default).")
            ->type_name("pixels|none");
        sub.add_option("--small-texture-size", options->smallTextureSize, "For 'export budget set': largest side for "
                       "textures only small items use, a power of two, at most --texture-size, or none for no cap of "
                       "its own (the default).")
            ->type_name("pixels|none");
        sub.add_option("--triangles,--building-triangles", options->triangles, "For 'export budget set': most triangles "
                       "drawn in one export, 1000 to 1000000000.")
            ->type_name("count");
        sub.add_option("--item-triangles", options->itemTriangles, "For 'export budget set': most triangles in one "
                       "placement of one item, 100 up to --triangles.")
            ->type_name("count");
        sub.add_option("--draw-calls", options->drawCalls, "For 'export budget set': most draw calls (meshes times "
                       "material slots) in the building, 1 to 1000000, or none for no limit (the default).")
            ->type_name("count|none");
        sub.add_option("--texture-memory-mb", options->textureMemory, "For 'export budget set': most texture memory "
                       "in megabytes before compression, 1 to 1048576, or none for no limit (the default).")
            ->type_name("megabytes|none");
        sub.add_option("--lights", options->lights, "For 'export budget set': most lights, 0 to 100000, or none for "
                       "no limit (the default).")
            ->type_name("count|none");
        sub.add_option("--shadow-lights", options->shadowLights, "For 'export budget set': most lights that cast "
                       "shadows, 0 to 100000 and at most --lights, or none for no limit (the default).")
            ->type_name("count|none");
        return [options](const RunContext& context) { return exportDispatch(context, *options); };
    };
    return {spec};
}

}
