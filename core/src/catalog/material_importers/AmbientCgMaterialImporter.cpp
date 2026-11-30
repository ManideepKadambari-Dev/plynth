#include <plynth/core/catalog/OpenStores.h>

#include "catalog/OpenStoreIntegration.h"
#include "plynth/core/catalog/AssetInfo.h"
#include "plynth/core/catalog/MaterialImporter.h"

namespace plynth {

namespace {

// Imports a CC0 material from an ambientCG address through ambientCG's public API.
class AmbientCgMaterialImporter final : public MaterialImporter {
public:
    std::string_view id() const override { return kAmbientCgImporterId; }
    std::string_view name() const override { return "ambientCG"; }
    std::string_view description() const override
    {
        return "An ambientCG material address, for example https://ambientcg.com/view?id=Rock030. Plynth downloads the CC0 zip.";
    }
    std::vector<std::string> fileSuffixes() const override { return {}; }

    // Takes only an address it can read, never a file.
    int score(const ImportSource& source) const override
    {
        if (!source.file.empty() || source.url.empty()) return 0;
        return parseAmbientCgAddress(source.url).status.ok() ? 30 : 0;
    }

    // Downloads the texture zip into the work folder and plans a cleanup of it like any texture zip.
    Status plan(const ImportSource& source, const std::filesystem::path& workFolder, MaterialImportPlan& out) const override
    {
        if (!source.file.empty() || source.url.empty()) return fail(ErrorCode::InvalidValue, "ambientCG cannot read this.");
        const OpenStoreAddress address = parseAmbientCgAddress(source.url);
        if (!address.status.ok()) return address.status;
        OpenStoreOptions options;
        if (const Status s = openStoreOptionsFromJson(source.options, options); !s.ok()) return s;

        out = {};
        out.details = Json{{"asset_id", address.id}, {"resolution", options.resolution}};
        AmbientCgMaterial material;
        const std::filesystem::path folder = workFolder / "ambientcg";
        if (const Status s = downloadAmbientCgMaterial(address.id, options, folder, material); !s.ok()) return s;

        out.workerSource = std::string(kMaterialSourceTextureSet);
        out.path = folder / std::filesystem::path(material.file);
        out.sourceKind = std::string(kSourceAmbientCg);
        out.reference = "https://ambientcg.com/view?id=" + address.id;
        out.defaultName = material.name;
        out.license = std::string(kCc0LicenseId);
        out.author = "ambientCG";
        out.tags = material.tags;
        out.materialClass = guessMaterialClass(material.name, material.tags, {});
        out.details = Json{{"asset_id", address.id}, {"resolution", material.resolution}};
        return {};
    }
};

// The ambientCG entry of the Sources window.
class AmbientCgIntegration final : public OpenStoreIntegration {
public:
    std::string_view id() const override { return kAmbientCgImporterId; }
    std::string_view name() const override { return "ambientCG"; }
    std::string_view description() const override
    {
        return "CC0 materials from ambientCG. Paste an item's address and Plynth downloads its textures, with no account or add-on.";
    }
    int order() const override { return 50; }
    std::vector<std::string> materialImporters() const override { return {std::string(kAmbientCgImporterId)}; }
    std::string_view site() const override { return kAmbientCgSite; }
    std::string_view addressHelp() const override
    {
        return "One material: its page address from your browser (ambientcg.com/view?id=<name>) or ambientcg:<name>.";
    }
    std::vector<std::string> storeSourceKinds() const override { return {std::string(kSourceAmbientCg)}; }
    Status checkAddress(std::string_view text) const override { return parseAmbientCgAddress(text).status; }
};

const MaterialImporterRegistrar importerRegistrar(std::make_unique<AmbientCgMaterialImporter>());
const IntegrationRegistrar integrationRegistrar(std::make_unique<AmbientCgIntegration>());

}

}
