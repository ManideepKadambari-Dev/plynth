#include "plynth/core/PartAssets.h"

#include <memory>

namespace plynth {

namespace {

// Frames over floors take one asset over the whole frame.
class FrameAssetHost final : public PartAssetHost {
public:
    std::string_view id() const override { return "frame"; }

    std::vector<PartAssetRole> roles() const override { return {{"frame", PartAssetFit::Box, "trim", "Frame"}}; }

    // The asset of a frame of the plan.
    std::optional<PartAsset>* assetField(Plan& plan, std::string_view partId, std::string_view role) const override
    {
        if (role != "frame") return nullptr;
        for (FacadeFrame& frame : plan.frames) {
            if (frame.id == partId) return &frame.asset;
        }
        return nullptr;
    }
};

const PartAssetHostRegistrar registrar(std::make_unique<FrameAssetHost>());

}

}
