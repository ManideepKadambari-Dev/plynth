#include <plynth/core/catalog/OpenStores.h>

#include "catalog/OpenStoreIntegration.h"
#include "plynth/core/catalog/AssetInfo.h"
#include "plynth/core/catalog/MaterialImporter.h"

namespace plynth {

namespace {

// Imports a CC0 material from a Poly Haven address through Poly Haven's public API.
class PolyHavenMaterialImporter final : public MaterialImporter {
public:
    std::string_view id() const override { return kPolyHavenImporterId; }
    std::string_view name() const override { return "Poly Haven"; }
    std::string_view description() const override
    {
        return "A Poly Haven texture address, for example https://polyhaven.com/a/rock_ground. Plynth downloads the CC0 maps.";
    }
    std::vector<std::string> fileSuffixes() const override { return {}; }

    // Takes only an address it can read, never a file.
    int score(const ImportSource& source) const override
    {
        if (!source.file.empty() || source.url.empty()) return 0;
        return parsePolyHavenAddress(source.url).status.ok() ? 30 : 0;
    }

    // Downloads the maps into the work folder and plans a cleanup of that folder like a texture set.
    Status plan(const ImportSource& source, const std::filesystem::path& workFolder, MaterialImportPlan& out) const override
    {
        if (!source.file.empty() || source.url.empty()) return fail(ErrorCode::InvalidValue, "Poly Haven cannot read this.");
        const OpenStoreAddress address = parsePolyHavenAddress(source.url);
        if (!address.status.ok()) return address.status;
        OpenStoreOptions options;
        if (const Status s = openStoreOptionsFromJson(source.options, options); !s.ok()) return s;

        out = {};
        out.details = Json{{"slug", address.id}, {"resolution", options.resolution}};
        PolyHavenMaterial material;
        const std::filesystem::path folder = workFolder / "polyhaven";
        if (const Status s = downloadPolyHavenMaterial(address.id, options, folder, material); !s.ok()) return s;

        out.workerSource = std::string(kMaterialSourceTextureSet);
        out.path = folder;
        out.sourceKind = std::string(kSourcePolyHaven);
        out.reference = "https://polyhaven.com/a/" + address.id;
        out.defaultName = material.name;
        out.license = std::string(kCc0LicenseId);
        out.author = material.author;
        out.tags = material.tags;
        out.materialClass = guessMaterialClass(material.name, material.tags, material.categories);
        out.details = Json{{"slug", address.id}, {"resolution", material.resolution}};
        return {};
    }
};

// The Poly Haven entry of the Sources window.
class PolyHavenIntegration final : public OpenStoreIntegration {
public:
    std::string_view id() const override { return kPolyHavenImporterId; }
    std::string_view name() const override { return "Poly Haven"; }
    std::string_view description() const override
    {
        return "CC0 materials from Poly Haven. Paste an item's address and Plynth downloads its textures, with no account or add-on.";
    }
    int order() const override { return 40; }
    std::vector<std::string> materialImporters() const override { return {std::string(kPolyHavenImporterId)}; }
    std::string_view site() const override { return kPolyHavenSite; }
    std::string_view addressHelp() const override
    {
        return "One texture: its page address from your browser (polyhaven.com/a/<name>) or polyhaven:<name>.";
    }
    std::vector<std::string> storeSourceKinds() const override { return {std::string(kSourcePolyHaven)}; }
    Status checkAddress(std::string_view text) const override { return parsePolyHavenAddress(text).status; }
};

const MaterialImporterRegistrar importerRegistrar(std::make_unique<PolyHavenMaterialImporter>());
const IntegrationRegistrar integrationRegistrar(std::make_unique<PolyHavenIntegration>());

}

}
