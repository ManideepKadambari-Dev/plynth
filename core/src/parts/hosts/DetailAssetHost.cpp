#include "plynth/core/ArchDetails.h"
#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// The architectural details (issue 298) take one asset per role on the part "details": skirting, cornices and sills
// repeated along every straight piece, a casing stretched round each face of each door, copings along every parapet
// side and slab edge bands along every straight piece.
class DetailAssetHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "details"; }

    std::vector<PartAssetRole> roles() const override
    {
        return {{std::string(kSkirtingRole), PartAssetFit::Run, "trim", "Skirting"},
                {std::string(kCorniceRole), PartAssetFit::Run, "trim", "Cornice"},
                {std::string(kCasingRole), PartAssetFit::Box, "trim", "Door casing"},
                {std::string(kSillRole), PartAssetFit::Run, "trim", "Window sill"},
                {std::string(kCopingRole), PartAssetFit::Run, "trim", "Parapet coping"},
                {std::string(kSlabEdgeRole), PartAssetFit::Run, "trim", "Slab edge band"}};
    }

    // The asset of one detail role, on the part id "details" only.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (partId != kDetailsPartId) return nullptr;
        return detailAssetField(plan.details, role);
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<DetailAssetHost>());

}

}
