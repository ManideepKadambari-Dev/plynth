#include "../CatalogCommon.h"
#include "../Common.h"
#include "../GeneratorCommon.h"

#include <plynth/core/EditSession.h>
#include <plynth/core/ProjectFiles.h>

#include <cmath>
#include <memory>
#include <utility>

namespace plynth::cli {

namespace {

struct ListOptions {
    std::string library;
};

struct InfoOptions {
    std::string library;
    std::string id;
};

struct SamplesOptions {
    std::string library;
    std::string from;
};

// The spin box step of a parameter: its own, or the default for its unit and type.
double effectiveStep(const GeneratorParam& param) {
    if (param.step > 0.0) {
        return param.step;
    }
    if (param.type == GeneratorParamType::Integer || param.unit == GeneratorUnit::Degrees) {
        return 1.0;
    }
    return param.unit == GeneratorUnit::Metres ? 0.01 : 0.1;
}

// The size entry of a generator at the default ceiling height.
Json sizeJson(const ItemSize& size) {
    Json entry = Json::object();
    entry["width"] = size.width;
    entry["depth"] = size.depth;
    entry["height"] = size.height;
    return entry;
}

// Lists the generators of the library and the files that were refused.
Answer generatorList(const RunContext& context, const ListOptions& options) {
    const std::string command = "generator list";
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    const GeneratorEnv env = loadGeneratorEnv(opened.paths);

    Json generators = Json::array();
    for (const GeneratorInfo& info : env.library.generators) {
        generators.push_back(generatorEntry(info));
    }
    Json refused = Json::array();
    for (const auto& [file, status] : env.library.refused) {
        Json entry = Json::object();
        entry["file"] = pathToUtf8(file.filename());
        entry["code"] = std::string(errorCodeName(status.code));
        entry["message"] = status.message;
        refused.push_back(std::move(entry));
    }
    Json result = Json::object();
    result["generators"] = std::move(generators);
    result["refused"] = std::move(refused);
    return success(command, std::move(result));
}

// Describes one generator.
Answer generatorInfo(const RunContext& context, const InfoOptions& options) {
    const std::string command = "generator info";
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    const GeneratorEnv env = loadGeneratorEnv(opened.paths);
    const GeneratorInfo* info = env.library.find(options.id);
    if (info == nullptr) {
        return failure(command, fail(ErrorCode::NotFound, "There is no generator " + options.id + " in the library."));
    }
    Json result = Json::object();
    result["generator"] = generatorEntry(*info);
    return success(command, std::move(result));
}

// Copies the sample generators into the library's generators folder, leaving files that are there.
Answer generatorAddSamples(const RunContext& context, const SamplesOptions& options) {
    const std::string command = "library add-sample-generators";
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    std::filesystem::path from;
    if (options.from.empty()) {
        from = sampleGeneratorsFolder();
        if (from.empty()) {
            return failure(command, fail(ErrorCode::NotFound,
                                         "The sample generators were not found. Give the folder with --from, or set "
                                         "PLYNTH_SAMPLES to the samples folder."));
        }
    } else {
        from = userPath(context, options.from);
    }
    const SampleGeneratorsCopy copy = addSampleGenerators(opened.paths.generators, from);
    if (!copy.status.ok()) {
        return failure(command, copy.status);
    }
    Json result = Json::object();
    result["folder"] = pathToUtf8(opened.paths.generators);
    result["copied"] = copy.copied;
    result["skipped"] = copy.skipped;
    return success(command, std::move(result));
}

}

GeneratorEnv loadGeneratorEnv(const LibraryPaths& paths) {
    GeneratorEnv env;
    env.library = loadGeneratorFolder(paths.generators);
    return env;
}

Json generatorValueJson(const GeneratorParam* param, const GeneratorValue& value) {
    if (const double* number = std::get_if<double>(&value)) {
        if (param != nullptr && param->type == GeneratorParamType::Integer) {
            return static_cast<long long>(std::llround(*number));
        }
        return *number;
    }
    if (const bool* flag = std::get_if<bool>(&value)) {
        return *flag;
    }
    return std::get<std::string>(value);
}

Json generatorParamsJson(const GeneratorInfo* info, const std::vector<GeneratorParamValue>& params) {
    Json values = Json::object();
    for (const GeneratorParamValue& entry : params) {
        const GeneratorParam* param = info == nullptr ? nullptr : info->findParam(entry.id);
        values[entry.id] = generatorValueJson(param, entry.value);
    }
    return values;
}

std::string generatorItemState(const GeneratorEnv* env, const GeneratorUse& use) {
    if (env == nullptr) {
        return "unknown";
    }
    const GeneratorInfo* info = env->library.find(use.name);
    if (info == nullptr) {
        return "missing";
    }
    return checkGeneratorParams(*info, use.params).ok() ? "ok" : "changed";
}

Json generatorEntry(const GeneratorInfo& info) {
    const std::vector<GeneratorParamValue> defaults = defaultGeneratorParams(info, kDefaultCeilingHeight);
    Json params = Json::array();
    for (const GeneratorParam& param : info.params) {
        Json entry = Json::object();
        entry["id"] = param.id;
        entry["label"] = param.label;
        entry["help"] = param.help;
        entry["type"] = std::string(generatorParamTypeName(param.type));
        entry["unit"] = std::string(generatorUnitName(param.unit));
        const GeneratorValue* value = findGeneratorValue(defaults, param.id);
        entry["default"] = value == nullptr ? Json(nullptr) : generatorValueJson(&param, *value);
        entry["min"] = param.min ? Json(*param.min) : Json(nullptr);
        entry["max"] = param.max ? Json(*param.max) : Json(nullptr);
        entry["step"] = effectiveStep(param);
        Json choices = Json::array();
        for (const GeneratorChoice& choice : param.choices) {
            Json item = Json::object();
            item["id"] = choice.id;
            item["label"] = choice.label;
            choices.push_back(std::move(item));
        }
        entry["choices"] = std::move(choices);
        params.push_back(std::move(entry));
    }

    const GeneratorPlacement placement = makeGeneratorUse(info, defaults);

    Json entry = Json::object();
    entry["id"] = info.id;
    entry["name"] = info.name;
    entry["description"] = info.description;
    entry["file"] = pathToUtf8(info.file);
    entry["params"] = std::move(params);
    entry["default_size"] = placement.status.ok() ? sizeJson(placement.size) : Json(nullptr);
    return entry;
}

std::vector<CommandSpec> generatorCommands() {
    CommandSpec list;
    list.words = {"generator", "list"};
    list.description = "List the generators of the library and the files that were refused.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addLibraryOption(sub, options->library);
        return [options](const RunContext& context) { return generatorList(context, *options); };
    };

    CommandSpec info;
    info.words = {"generator", "info"};
    info.description = "Describe one generator: its parameters and default size.";
    info.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<InfoOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("id", options->id, "Id of the generator.")->type_name("id")->required();
        return [options](const RunContext& context) { return generatorInfo(context, *options); };
    };

    CommandSpec samples;
    samples.words = {"library", "add-sample-generators"};
    samples.description = "Copy the sample generators into the library. Files already there are kept.";
    samples.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SamplesOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("--from", options->from, "The folder of sample generators. Default: the ones that come with Plynth.")
            ->type_name("folder");
        return [options](const RunContext& context) { return generatorAddSamples(context, *options); };
    };

    return {list, info, samples};
}

}
