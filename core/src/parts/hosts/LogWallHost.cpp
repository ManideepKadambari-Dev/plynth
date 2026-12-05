#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// Log walls (LogWalls.h): one asset over each corner where the logs cross, on the wall's id.
class LogWallHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "log_wall"; }

    std::vector<PartAssetRole> roles() const override { return {{"corner", PartAssetFit::Box, "trim", "Log corners"}}; }

    // The corner asset of a log wall. A log wall with no log settings yet is given the defaults.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "corner") return nullptr;
        for (Floor& floor : plan.floors) {
            Wall* wall = findWall(floor, partId);
            if (!wall) continue;
            if (wall->kind != WallKind::Log) return nullptr;
            if (!wall->log) wall->log = LogWall{};
            return &wall->log->cornerAsset;
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<LogWallHost>());

}

}
