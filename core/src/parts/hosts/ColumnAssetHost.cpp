#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// Columns take one asset in place of the whole column, fitted like a post.
class ColumnAssetHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "column"; }

    std::vector<PartAssetRole> roles() const override { return {{"column", PartAssetFit::Post, "column", "Column"}}; }

    // The asset of a column of any floor.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "column") return nullptr;
        for (Floor& floor : plan.floors) {
            for (Column& column : floor.columns) {
                if (column.id == partId) return &column.asset;
            }
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<ColumnAssetHost>());

}

}
