#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/IesProfiles.h>
#include <plynth/core/ProjectFiles.h>

#include <memory>
#include <string>

namespace plynth::cli {

namespace {

struct ListOptions {
    std::string library;
};

struct ImportOptions {
    std::string library;
    std::string file;
    std::string name;
    bool replace = false;
};

struct RemoveOptions {
    std::string library;
    std::string name;
};

// One profile as the ies commands show it.
Json profileEntry(const IesProfileInfo& info) {
    Json entry = Json::object();
    entry["name"] = info.name;
    entry["built_in"] = info.builtIn;
    entry["file"] = info.file.empty() ? Json(nullptr) : Json(pathToUtf8(info.file));
    entry["peak_candela"] = info.peakCandela;
    entry["beam_angle"] = info.beamAngle;
    return entry;
}

// Lists Plynth's own profiles and the library's. Without a library only Plynth's own are listed.
Answer iesList(const RunContext& context, const ListOptions& options) {
    const std::string command = "ies list";
    MachineSettings settings;
    LibraryPaths paths;
    Answer failed;
    const bool library = chooseLibraryFolder(command, context, options.library, settings, paths, failed);
    if (!library && !options.library.empty()) return failed;
    Json profiles = Json::array();
    for (const IesProfileInfo& info : listIesProfiles(library ? paths.root : std::filesystem::path())) {
        profiles.push_back(profileEntry(info));
    }
    Json result = Json::object();
    result["profiles"] = std::move(profiles);
    return success(command, std::move(result));
}

// Copies a user's .ies file into the library after reading it.
Answer iesImport(const RunContext& context, const ImportOptions& options) {
    const std::string command = "ies import";
    MachineSettings settings;
    LibraryPaths paths;
    Answer failed;
    if (!chooseLibraryFolder(command, context, options.library, settings, paths, failed)) return failed;
    IesProfileInfo imported;
    const Status status = importIesFile(paths.root, pathFromUtf8(options.file), options.name, options.replace, imported);
    if (!status.ok()) return failure(command, status);
    return success(command, profileEntry(imported));
}

// Removes an imported profile from the library.
Answer iesRemove(const RunContext& context, const RemoveOptions& options) {
    const std::string command = "ies remove";
    MachineSettings settings;
    LibraryPaths paths;
    Answer failed;
    if (!chooseLibraryFolder(command, context, options.library, settings, paths, failed)) return failed;
    const Status status = removeIesProfile(paths.root, options.name);
    if (!status.ok()) return failure(command, status);
    Json result = Json::object();
    result["removed"] = options.name;
    return success(command, std::move(result));
}

}

std::vector<CommandSpec> iesCommands() {
    CommandSpec list;
    list.words = {"ies", "list"};
    list.description = "List the IES light profiles: Plynth's own and the ones imported into the library.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addLibraryOption(sub, options->library);
        return [options](const RunContext& context) { return iesList(context, *options); };
    };

    CommandSpec import;
    import.words = {"ies", "import"};
    import.description = "Import an IES light profile (.ies, LM-63) into the library, so lights and lamp assets can use it.";
    import.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ImportOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("file", options->file, "The .ies file.")->type_name("path")->required();
        sub.add_option("--name", options->name, "The profile's name. Default: the file's name in lower case.")->type_name("name");
        sub.add_flag("--replace", options->replace, "Replace a profile of the same name in the library.");
        return [options](const RunContext& context) { return iesImport(context, *options); };
    };

    CommandSpec remove;
    remove.words = {"ies", "remove"};
    remove.description = "Remove an imported IES light profile from the library. Plynth's own stay.";
    remove.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("name", options->name, "The profile's name.")->type_name("name")->required();
        return [options](const RunContext& context) { return iesRemove(context, *options); };
    };

    return {list, import, remove};
}

}
