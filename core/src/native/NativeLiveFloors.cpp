#include "NativeLiveFloors.h"

#include "GlbInternal.h"
#include "KeptWork.h"
#include "steps/LightmapUvs.h"

#include "plynth/core/Build.h"
#include "plynth/core/BuildResolve.h"
#include "plynth/core/ExportGroups.h"
#include "plynth/core/Generators.h"
#include "plynth/core/LookSettings.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/ProjectJson.h"
#include "plynth/core/QualityTargets.h"
#include "plynth/core/catalog/AssetCatalog.h"
#include "plynth/core/catalog/BuildChoices.h"
#include "plynth/core/catalog/MaterialCatalog.h"
#include "plynth/core/native/GlbReader.h"
#include "plynth/core/native/GlbWriter.h"
#include "plynth/core/native/NativeBuild.h"
#include "plynth/core/native/NativeKit.h"

#include <future>
#include <map>
#include <memory>
#include <set>
#include <string_view>
#include <system_error>
#include <utility>

namespace plynth::livefloors {

namespace fs = std::filesystem;

namespace {

// The last export step whose work a live change needs. What follows writes the files of a send.
constexpr int kLastStep = 290;

// What a build takes from the library.
struct Library {
    std::unique_ptr<AssetCatalog> assets;
    std::unique_ptr<MaterialCatalog> materials;
    BuildAssetSource assetSource;
    BuildMaterialSource materialSource;
    std::optional<GeneratorLibrary> generators;
    BuildChoices choices;

    explicit Library(const std::optional<LibraryPaths>& paths)
    {
        if (paths) {
            Status opened;
            assets = AssetCatalog::open(*paths, opened);
            if (assets) assetSource = buildAssetSourceFor(*assets);
            materials = MaterialCatalog::open(*paths, opened);
            if (materials) materialSource = buildMaterialSourceFor(*materials);
            generators = loadGeneratorFolder(paths->generators);
        }
        choices = buildChoicesFrom(assets.get(), materials.get());
    }

    // The plan of a resolved project, as a build makes it.
    BuildPlan planOf(const Project& resolved) const
    {
        static const GeneratorLibrary none{};
        const GeneratorLibrary* library = assetSource ? (generators ? &*generators : &none) : nullptr;
        return makeBuildPlan(resolved, assetSource, materialSource, library, &choices);
    }
};

// The plan a build keeps for the export, which reads it from a file.
Plan builtPlanOf(const Plan& resolved)
{
    PlanRead read = planFromJson(planToJson(resolved));
    return read.status.ok() ? std::move(read.plan) : resolved;
}

// Reads the floors' file back as an export reads the building's. The picture hashes come from the last export, whose record
// is only read: writing it would forget every picture these floors do not show.
GlbRead readBack(const fs::path& file, const fs::path& images, const fs::path& exportWork)
{
    const keptwork::Records records(exportWork / "kept" / "texture_hashes.bin");
    std::map<std::string, std::string> known;
    for (const auto& [name, record] : records.all()) {
        if (!record.second.is_string() || keptwork::markText(keptwork::markOf(pathFromUtf8(name))) != record.first) continue;
        known[name] = record.second.get<std::string>();
    }
    GlbReadOptions options;
    options.imageFolder = images;
    options.textureHashes = &known;
    std::map<std::string, std::string> made;
    return glbi::readGlbNotingHashes(file, options, made);
}

// Fills the state of the export steps as an export for a link does.
void fillState(nativeexport::State& state, const FloorsRequest& request, const Project& built)
{
    const ProjectSettings& settings = request.send.project.settings;
    state.link = true;
    state.budget = settings.budget;
    state.shaping = request.send.settings.shaping;
    applyProjectQualityTarget(state.shaping, settings);
    state.removeHiddenFaces = state.shaping.removeHiddenFaces;
    state.packOrm = state.shaping.packOrm;
    state.work = request.work / "work";
    state.staging = request.work / "staging";
    state.outputRoot = request.work / "out";
    state.library = request.send.library;
    state.built = &built;
    state.facts.write = true;
    state.bundleSettings.nanite = request.send.settings.shaping.nanite;
    state.projectName = settings.name;
    state.wholeGlass = request.glass;
    state.sentLightmaps = nativekit::sentLightmapFolder(buildFolder(request.send.projectFolder));
}

// Plans the kit of the floors as an export does. Nothing when the send has none or it cannot be made.
void planKit(nativeexport::State& state, const FloorsRequest& request, const Project& built)
{
    if (!request.send.kit) return;
    const SlotNameScope names(request.names->kit);
    const KitPieceScope pieces(request.names->pieces);
    NativeKitPlan planned = planNativeKit(built, request.send.library);
    if (!planned.kit) return;
    const LookSettings& look = request.send.project.settings.look;
    const BuildSettings kitBuild;
    state.kit = std::move(planned.kit);
    state.kitOptions.bevelWidth = lookBevelWidth(look, kitBuild.bevelWidth);
    state.kitOptions.narrowestBevel = look.bevel ? kMinLookBevel : 0.0;
    state.kitOptions.bevelSegments = kitBuild.bevelSegments;
    state.kitOptions.weightedNormals = look.weightedNormals;
    state.kitOptions.mergeParts = request.send.settings.shaping.mergeParts;
}

}

// Each plan is made with the same call a build or an export makes it with, since each sees the materials its own way.
WholeNames wholeNames(const Project& project, const std::optional<LibraryPaths>& paths)
{
    WholeNames out;
    const Library library(paths);
    const Project resolved = resolveBuild(project, library.choices).project;
    Project built = project;
    built.plan = builtPlanOf(resolved.plan);
    // The plans do not need each other, and for a tower each takes a second.
    std::future<void> build = std::async(std::launch::async, [&] {
        const SlotNameScope note(&out.build);
        const FaceLineScope lines(&out.lines);
        slabFaceJoins(library.planOf(resolved));
    });
    std::future<void> kit = std::async(std::launch::async, [&] {
        const Library own(paths);
        const SlotNameScope note(&out.kit);
        const KitPieceScope pieces(&out.pieces);
        modularKit(built, kitBuildPlan(built, own.assetSource, own.materialSource), KitKinds{true, true});
    });
    {
        const SlotNameScope note(&out.parts);
        makeBuildPlan(built, BuildAssetSource{});
    }
    build.get();
    kit.get();
    return out;
}

// Builds, writes and reads back, then runs the export steps, so every mesh has gone the way it goes in a send.
FloorsMade makeFloors(const FloorsRequest& request, std::stop_token stop)
{
    FloorsMade out;
    const auto stopped = [&] {
        if (!stop.stop_requested()) return false;
        out.status = fail(ErrorCode::Cancelled, "The live change was stopped.");
        return true;
    };
    std::error_code ec;
    fs::create_directories(request.work / "staging", ec);
    fs::create_directories(request.work / "work", ec);
    if (ec) {
        out.status = fail(ErrorCode::CannotWrite, "The folder " + pathToUtf8(request.work) + " could not be created.");
        return out;
    }

    const FaceLineScope lines(request.names->lines);
    const Library library(request.send.library);
    const ResolvedBuild resolved = resolveBuild(request.send.project, library.choices);
    Project built = request.send.project;
    built.plan = builtPlanOf(resolved.project.plan);
    const fs::path file = request.work / pathFromUtf8(kBuildGlbFileName);

    // The kit and the slots of the parts are planned beside the scene, which needs neither.
    nativeexport::State state;
    fillState(state, request, built);
    BuildPlan slotPlan;
    std::future<void> kit = std::async(std::launch::async, [&] {
        const FaceLineScope sameLines(request.names->lines);
        planKit(state, request, built);
    });
    std::future<void> slots = std::async(std::launch::async, [&] {
        const FaceLineScope sameLines(request.names->lines);
        const SlotNameScope names(request.names->parts);
        slotPlan = makeBuildPlan(built, BuildAssetSource{});
    });
    {
        BuildPlan plan;
        {
            const SlotNameScope names(request.names->build);
            plan = library.planOf(resolved.project);
        }
        if (stopped()) return out;
        NativeBuildInput input;
        input.project = &resolved.project;
        input.plan = &plan;
        input.projectFolder = request.send.projectFolder;
        input.library = request.send.library;
        NativeBuildOutcome outcome = buildNativeScene(input, stop);
        for (const std::vector<BuildProblem>* problems : {&plan.problems, &outcome.problems}) {
            for (const BuildProblem& p : *problems) out.problems.insert(p.code + " " + p.object);
        }
        if (!outcome.status.ok()) {
            out.status = outcome.status;
            return out;
        }
        GlbWriteOptions options;
        options.embedTextures = false;
        options.meshFolder = std::string(kBuildMeshFolderName);
        if (out.status = writeGlb(outcome.scene, file, options); !out.status.ok()) return out;
    }
    if (stopped()) return out;

    GlbRead read = readBack(file, request.work / "images", buildFolder(request.send.projectFolder) / pathFromUtf8(kExportWorkFolder));
    kit.get();
    slots.get();
    state.builtPlan = &slotPlan;
    if (!read.status.ok()) {
        out.status = read.status;
        return out;
    }

    NativeBuildInput input;
    input.project = &request.send.project;
    input.library = request.send.library;
    NativeBuildContext context;
    context.input = &input;
    context.scene = std::move(read.scene);
    context.stop = stop;
    context.shaping.lods = true;
    context.shaping.nanite = state.shaping.nanite;
    context.shaping.lodCount = state.shaping.lodCount;
    context.shaping.stem = context.scene.building;
    const SlotNameScope names(request.names->parts);
    const nativeexport::Scope scope(state);
    // Room pictures and the far version wait for a send, a smaller picture changes no mesh, and the kit's step would write
    // the layout of the whole building.
    static const std::set<std::string_view> left{"fake_interiors", "texture_limits", "far_proxy"};
    for (const NativeStep* step : nativeSteps(NativePhase::Export)) {
        if (step->order() > kLastStep) break;
        if (stopped()) return out;
        if (left.count(step->id())) continue;
        if (step->id() == "kit") {
            if (!state.kit) continue;
            out.status = addKitToScene(context.scene, *state.kit, state.kitOptions).status;
            out.kit = true;
        } else {
            out.status = step->run(context);
        }
        if (!out.status.ok()) return out;
    }
    out.scene = std::move(context.scene);
    out.openings = std::move(state.openingsGlass);
    out.glass = std::move(state.glassFrame);
    return out;
}

}
