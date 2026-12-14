#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/ProjectFiles.h>
#include <plynth/core/catalog/AssetInfo.h>
#include <plynth/core/catalog/LampReport.h>

#include <memory>
#include <string>
#include <vector>

namespace plynth::cli {

namespace {

struct LampsOptions {
    std::string library;
    std::vector<std::string> ids;
    bool problemsOnly = false;
};

// Shows what Plynth found on lamp assets (issue 296): where each is fixed, its bulbs and its lights, and what is
// wrong. With ids it reports those assets; without, every asset in the lamp category or carrying a light.
Answer assetsLamps(const RunContext& context, const LampsOptions& options) {
    const std::string command = "assets lamps";
    for (const std::string& id : options.ids) {
        Answer badId;
        if (!checkIdArgument(command, id, badId)) {
            return badId;
        }
    }
    OpenedCatalog opened;
    Answer failed;
    if (!openCatalog(command, context, options.library, opened, failed)) {
        return failed;
    }
    std::vector<AssetRecord> records;
    if (options.ids.empty()) {
        records = opened.catalog->search(AssetQuery{});
    } else {
        for (const std::string& id : options.ids) {
            const auto record = opened.catalog->asset(id);
            if (!record) {
                return failure(command, fail(ErrorCode::NotFound, "There is no asset " + id + "."));
            }
            records.push_back(*record);
        }
    }
    Json lamps = Json::array();
    int withProblems = 0;
    for (const AssetRecord& record : records) {
        const AssetInfoRead read = readAssetInfo(record.folder / pathFromUtf8(kAssetInfoFileName), record.id);
        if (!read.status.ok()) {
            if (!options.ids.empty()) {
                return failure(command, read.status);
            }
            continue;
        }
        if (options.ids.empty() && !isLampAsset(read.info)) {
            continue;
        }
        const LampReport report = lampReportOf(read.info);
        if (!report.problems.empty()) {
            ++withProblems;
        } else if (options.problemsOnly) {
            continue;
        }
        lamps.push_back(lampReportToJson(report));
    }
    Json result = Json::object();
    result["count"] = lamps.size();
    result["with_problems"] = withProblems;
    result["lamps"] = std::move(lamps);
    return success(command, std::move(result));
}

}

std::vector<CommandSpec> lampCommands() {
    CommandSpec lamps;
    lamps.words = {"assets", "lamps"};
    lamps.description = "Show each lamp's mount, bulbs and lights, and what is wrong with them.";
    lamps.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<LampsOptions>();
        addLibraryOption(sub, options->library);
        sub.add_option("ids", options->ids,
                       "Ids of the assets. Without any: every asset in the lamp category or carrying a light.")
            ->type_name("id");
        sub.add_flag("--problems", options->problemsOnly, "List only the lamps with a problem.");
        return [options](const RunContext& context) { return assetsLamps(context, *options); };
    };
    return {lamps};
}

}
