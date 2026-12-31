#include "Registry.h"

#include <utility>

namespace plynth::cli {

const std::vector<CommandSpec>& allCommands() {
    static const std::vector<CommandSpec> commands = [] {
        std::vector<CommandSpec> all;
        for (auto* group : {&versionCommands, &helpCommands, &projectCommands, &scaleCommands, &pointCommands,
                             &wallCommands, &claddingCommands, &openingCommands, &floorCommands, &stairCommands, &deckCommands, &railingCommands, &roofCommands, &canopyCommands, &slatScreenCommands, &columnCommands, &awningCommands, &facadeTrimCommands, &frameCommands, &pergolaCommands, &stairCoreCommands, &flatCommands, &dormerCommands,
                             &roomCommands, &furnishCommands, &styleCommands, &selectCommands, &lightCommands, &lightPlanCommands, &iesCommands, &lightStripCommands, &lightingCommands, &siteCommands, &foundationCommands, &trimCommands, &detailCommands, &variationCommands, &detectCommands, &sessionCommands, &settingsCommands,
                             &libraryCommands, &nativeCommands, &assetCommands, &lampCommands, &lighterCommands, &doctorCommands, &blenderCommands, &importCommands, &itemCommands, &buildCommands, &exportCommands, &budgetChoiceCommands, &linkCommands, &materialCommands,
                             &materialCatalogCommands, &materialImportCommands, &generatorCommands, &renderCommands, &packCommands, &guideCommands, &agentGuideCommands, &updateCommands, &lightWellCommands, &partAssetCommands, &towerCommands, &bayWindowCommands, &ruinCommands, &qualityCommands, &lookCommands, &surfaceCommands,
                             &floorVoidCommands, &roofCoveringCommands, &roofEaveCommands, &wallFinishCommands, &interiorCommands, &interiorStyleCommands, &shapeCommands, &objectCommands}) {
            for (auto& spec : group()) {
                all.push_back(std::move(spec));
            }
        }
        return all;
    }();
    return commands;
}

std::string joinWords(const std::vector<std::string>& words) {
    std::string joined;
    for (const auto& word : words) {
        if (!joined.empty()) {
            joined += ' ';
        }
        joined += word;
    }
    return joined;
}

}
