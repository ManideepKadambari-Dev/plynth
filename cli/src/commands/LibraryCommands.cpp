#include "../CatalogCommon.h"
#include "../Common.h"
#include "../LinkCommon.h"

#include <plynth/core/EngineLink.h>
#include <plynth/core/Generators.h>
#include <plynth/core/OpeningShapes.h>
#include <plynth/core/ProjectFiles.h>

#include <memory>
#include <optional>

namespace plynth::cli {

namespace {

struct InitOptions {
    std::string folder;
    bool use = false;
};

struct InfoOptions {
    std::string library;
};

struct SampleShapesOptions {
    std::string library;
    std::string from;
};

struct CacheCleanOptions {
    std::string library;
    std::string project;
    bool dryRun = false;
};

struct RescanOptions {
    std::string library;
    BlenderOption blender;
    bool noBlender = false;
};

// How many folders and files a folder holds directly. Zero when it does not exist.
int countEntries(const std::filesystem::path& folder) {
    int count = 0;
    std::error_code folderWalk;
    for (std::filesystem::directory_iterator it(folder, folderWalk), end; !folderWalk && it != end;
         it.increment(folderWalk)) {
        const std::filesystem::directory_entry& entry = *it;
        const std::string name = pathToUtf8(entry.path().filename());
        if (name.empty() || name.front() == '.' || name.front() == '~') {
            continue;
        }
        ++count;
    }
    return count;
}

// The library entry shared by library init and library info.
Answer libraryInfoAnswer(const std::string& command, const OpenedCatalog& opened) {
    AssetQuery uncategorized;
    uncategorized.uncategorizedOnly = true;
    std::error_code ignored;
    const auto space = std::filesystem::space(opened.paths.root, ignored);

    Json assets = Json::object();
    assets["db"] = pathToUtf8(opened.paths.assetsDb);
    assets["items"] = opened.catalog->assetCount();
    assets["uncategorized"] = opened.catalog->search(uncategorized).size();
    assets["inbox_waiting"] = inboxEntries(opened.paths).size();
    Json materials = Json::object();
    materials["db"] = pathToUtf8(opened.paths.materialsDb);
    materials["items"] = countEntries(opened.paths.materialItems);
    Json shapes = Json::array();
    for (const OpeningShape* shape : allOpeningShapes()) {
        if (!shape->builtIn()) {
            shapes.push_back(std::string(shape->id()));
        }
    }
    Json generators = Json::array();
    for (const GeneratorInfo& generator : loadGeneratorFolder(opened.paths.generators).generators) {
        generators.push_back(generator.id);
    }
    Json result = Json::object();
    result["root"] = pathToUtf8(opened.paths.root);
    result["free_bytes"] = static_cast<unsigned long long>(space.available);
    result["assets"] = std::move(assets);
    result["materials"] = std::move(materials);
    result["shapes"] = std::move(shapes);
    result["generators"] = std::move(generators);
    return success(command, std::move(result));
}

// Makes a folder into a library, and with --use saves it as the library in the settings.
Answer libraryInit(const RunContext& context, const InitOptions& options) {
    const std::string command = "library init";
    const std::filesystem::path folder = userPath(context, options.folder);
    SettingsLoad loaded;
    if (options.use) {
        loaded = loadSettings();
        if (!loaded.status.ok()) {
            return failure(command, loaded.status);
        }
    }
    const Status made = initLibrary(folder);
    if (!made.ok()) {
        return failure(command, made);
    }
    if (options.use) {
        loaded.settings.library = folder;
        const Status saved = saveSettings(loaded.settings);
        if (!saved.ok()) {
            return failure(command, saved);
        }
    }
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, pathToUtf8(folder), opened, failed)) {
        return failed;
    }
    return libraryInfoAnswer(command, opened);
}

// Describes the library in use.
Answer libraryInfo(const RunContext& context, const InfoOptions& options) {
    const std::string command = "library info";
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    return libraryInfoAnswer(command, opened);
}

// Rebuilds the asset index from the folders on disk.
Answer libraryRescan(const RunContext& context, const RescanOptions& options) {
    const std::string command = "library rescan";
    OpenedCatalog opened;
    Answer failed;
    if (refuseEmptyBlender(command, options.blender, failed)) {
        return failed;
    }
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    Json result = Json::object();
    result["assets"] = rescanAndRefresh(command, context, opened, options.blender, options.noBlender);
    return success(command, std::move(result));
}

// Copies the sample opening shapes into the library without replacing any file that is already there.
Answer libraryAddSampleShapes(const RunContext& context, const SampleShapesOptions& options) {
    const std::string command = "library add-sample-shapes";
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    std::filesystem::path from;
    if (options.from.empty()) {
        from = sampleShapesFolder();
        if (from.empty()) {
            return failure(command, fail(ErrorCode::NotFound,
                                         "The sample shapes were not found. Give the folder with --from, or set "
                                         "PLYNTH_SAMPLES to the samples folder."));
        }
    } else {
        from = userPath(context, options.from);
    }
    const SampleShapesCopy copy = addSampleShapes(opened.paths, from);
    if (!copy.status.ok()) {
        return failure(command, copy.status);
    }
    Json result = Json::object();
    result["copied"] = copy.copied;
    result["skipped"] = copy.skipped;
    return success(command, std::move(result));
}

// Removes the cached exports of library items that nothing can use any more. Never runs by itself; a send never
// removes from the cache.
Answer libraryCacheClean(const RunContext& context, const CacheCleanOptions& options) {
    const std::string command = "library cache clean";
    Answer failed;
    std::optional<LibraryPaths> library;
    if (!linkLibrary(command, context, options.library, library, failed)) {
        return failed;
    }
    if (!library) {
        return failure(command, fail(ErrorCode::NoLibrary, "No library folder is set. Use --library or set one in the settings."));
    }
    const std::filesystem::path folder = resolveProjectFolder(context, options.project);
    Document document;
    if (!openProject(command, folder, document, failed, true)) {
        return failed;
    }
    const LibraryCacheClean cleaned = cleanEngineLibraryCache(*library, document.project(), options.dryRun);
    if (!cleaned.status.ok()) {
        return failure(command, cleaned.status);
    }
    Json result = Json::object();
    result["dry_run"] = options.dryRun;
    result["removed"] = cleaned.removed;
    result["kept"] = cleaned.kept;
    result["bytes"] = cleaned.bytes;
    result["folders"] = cleaned.folders;
    return success(command, std::move(result));
}

}

std::vector<CommandSpec> libraryCommands() {
    CommandSpec init;
    init.words = {"library", "init"};
    init.description = "Make a folder into a library, with its catalogs and folders. Never removes anything.";
    init.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<InitOptions>();
        sub.add_option("folder", options->folder, "The library folder.")->type_name("folder")->required();
        sub.add_flag("--use", options->use, "Also save it as the library in the settings.");
        return [options](const RunContext& context) { return libraryInit(context, *options); };
    };

    CommandSpec info;
    info.words = {"library", "info"};
    info.description = "Describe the library: folder, free space, assets, materials, custom shapes and generators.";
    info.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<InfoOptions>();
        addLibraryOption(sub, options->library);
        return [options](const RunContext& context) { return libraryInfo(context, *options); };
    };

    CommandSpec rescan;
    rescan.words = {"library", "rescan"};
    rescan.description = "Rebuild the asset index from the folders on disk and measure assets that changed.";
    rescan.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RescanOptions>();
        addLibraryOption(sub, options->library);
        addBlenderOption(sub, options->blender);
        sub.add_flag("--no-blender", options->noBlender, "List changed assets without measuring them again.");
        return [options](const RunContext& context) { return libraryRescan(context, *options); };
    };

    CommandSpec sampleShapes;
    sampleShapes.words = {"library", "add-sample-shapes"};
    sampleShapes.description =
        "Copy the sample opening shapes into the library. Files already there are left as they are.";
    sampleShapes.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SampleShapesOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("--from", options->from, "A folder holding the *.shape.json files.")->type_name("folder");
        return [options](const RunContext& context) { return libraryAddSampleShapes(context, *options); };
    };

    CommandSpec cacheClean;
    cacheClean.words = {"library", "cache", "clean"};
    cacheClean.description =
        "Remove the cached exports of library items that are gone or have changed. They are made again when a building "
        "needs them. Only this command removes from the cache.";
    cacheClean.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<CacheCleanOptions>();
        addLibraryOption(sub, options->library);
        addProjectOption(sub, options->project);
        sub.add_flag("--dry-run", options->dryRun, "Say what would be removed and remove nothing.");
        return [options](const RunContext& context) { return libraryCacheClean(context, *options); };
    };

    return {init, info, rescan, sampleShapes, cacheClean};
}

}
