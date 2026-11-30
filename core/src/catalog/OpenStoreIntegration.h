#pragma once

#include "plynth/core/catalog/Integrations.h"
#include "plynth/core/catalog/OpenStores.h"

#include <string>
#include <vector>

namespace plynth {

// The shared part of the Poly Haven and ambientCG entries of the Sources window: material importers only,
// one saved option (the texture size), items never bundled.
class OpenStoreIntegration : public Integration {
public:
    bool takesAddresses() const override { return true; }
    std::string_view setupItem() const override { return {}; }
    std::vector<std::string> assetImporters() const override { return {}; }
    std::string_view note() const override
    {
        return "Plynth downloads the files straight from the site's public download service. The materials are CC0.";
    }
    Json defaultOptions() const override { return Json{{"resolution", OpenStoreOptions{}.resolution}}; }

    // Refuses options for a single import and checks the saved ones.
    Status checkOptions(const Json& options, OptionUse use) const override
    {
        if (use == OptionUse::Import && options.is_object() && !options.empty()) {
            return fail(ErrorCode::InvalidValue, "This source has no options for a single import. Change them with "
                                                 "plynth library integration set " + std::string(id()) + ".");
        }
        OpenStoreOptions scratch;
        return openStoreOptionsFromJson(options, scratch);
    }

    // The one saved option as the app draws it.
    std::vector<OptionField> optionFields() const override
    {
        OptionField resolution;
        resolution.key = "resolution";
        resolution.label = "Texture resolution";
        resolution.help = "The size of the textures to download. A smaller one is taken when the site has no such size.";
        resolution.kind = OptionKind::Choice;
        resolution.choices = {{"1k", "1K"}, {"2k", "2K"}, {"4k", "4K"}, {"8k", "8K"}};
        return {resolution};
    }
};

}
