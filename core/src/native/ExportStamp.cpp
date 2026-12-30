#include "ExportStamp.h"

#include "../Sha1.h"

#include "plynth/core/Build.h"
#include "plynth/core/ExportGroups.h"
#include "plynth/core/LicenseReport.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/catalog/AssetCatalog.h"
#include "plynth/core/catalog/AssetInfo.h"
#include "plynth/core/catalog/LicensedItems.h"
#include "plynth/core/catalog/MaterialCatalog.h"
#include "plynth/core/catalog/MaterialInfo.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <system_error>
#include <vector>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// Adds values to a hash one by one, each with an end mark, so two lists never read the same.
class Marks {
public:
    void text(const std::string& value)
    {
        sha_.add(value);
        sha_.add("|");
    }

    void number(double value)
    {
        char out[40];
        std::snprintf(out, sizeof out, "%.17g", value);
        text(out);
    }

    // The bytes of a file; a missing file counts as an empty one.
    void file(const fs::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        text(in ? std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()) : std::string());
    }

    std::string finish() { return sha_.finish(); }

private:
    Sha1 sha_;
};

// What the catalogs say of the assets and materials the last build used.
void addCatalogs(Marks& marks, const ExportRequest& request, bool licenses)
{
    Status opened;
    const std::unique_ptr<AssetCatalog> assets = AssetCatalog::open(*request.library, opened);
    const std::unique_ptr<MaterialCatalog> materials = MaterialCatalog::open(*request.library, opened);
    const UsedItemsRead used = readUsedItems(buildFolder(request.projectFolder) / pathFromUtf8(kUsedItemsFileName));
    if (!used.status.ok()) return;
    for (const std::string& id : used.items.materials) {
        marks.text(id);
        const std::optional<MaterialRecord> record = materials ? materials->material(id) : std::nullopt;
        if (!record) continue;
        marks.number(static_cast<int>(record->materialClass));
        marks.number(record->tileSize.width);
        marks.number(record->tileSize.height);
        marks.number(static_cast<int>(record->state));
        marks.file(record->folder / pathFromUtf8(kMaterialInfoFileName));
    }
    for (const std::string& id : used.items.assets) {
        marks.text(id);
        const std::optional<AssetRecord> record = assets ? assets->asset(id) : std::nullopt;
        if (!record) continue;
        marks.number(static_cast<int>(record->state));
        marks.file(record->folder / pathFromUtf8(kAssetInfoFileName));
    }
    if (!licenses) return;
    const LicenseReportRead report = projectLicenseReport(request.projectFolder, request.project.settings.name, assets.get(), materials.get());
    marks.text(report.status.ok() ? licenseReportToJson(report.report).dump(-1, ' ', false, Json::error_handler_t::replace) : report.status.message);
}

}

std::string exportStampExtras(const ExportRequest& request, const fs::path& exportDir)
{
    Marks marks;
    marks.text(pathToUtf8(exportDir));
    marks.text(std::string(exportModeName(request.project.settings.exportMode)));
    marks.number(request.embedTextures ? (*request.embedTextures ? 1 : 2) : 0);
    marks.text(request.library ? pathToUtf8(request.library->root) : std::string());
    const ExportOptionsRead options = readExportOptions(request.projectFolder);
    const bool licenses = options.status.ok() && options.options.licenses.enabled;
    marks.number(licenses ? 1 : 0);
    // An engine link stores where it last sent the building among the options, so only what a link reads of them counts
    // for it, which is the license switch here and the shared choices in the request.
    if (request.settings.profile == ExportProfile::Plain) marks.file(request.projectFolder / pathFromUtf8(kExportOptionsFileName));

    const fs::path build = buildFolder(request.projectFolder);
    marks.file(build / pathFromUtf8(kBuiltPlanFileName));
    marks.file(build / pathFromUtf8(kUsedItemsFileName));
    const BuildReportRead built = readBuildReport(request.projectFolder);
    marks.number(built.status.ok() ? 1 : 0);
    marks.text(built.report.planFingerprint);
    for (const BuildProblem& problem : built.report.problems) {
        if (problem.severity == BuildSeverity::Error) marks.text(problem.object + " " + problem.message);
    }

    if (request.library) addCatalogs(marks, request, licenses);
    return marks.finish();
}

std::string exportedFilesMark(const ExportReport& report)
{
    std::set<fs::path> files(report.files.begin(), report.files.end());
    for (const fs::path& file : {report.reportFile, report.materialsFile, report.exteriorFile, report.exteriorData, report.licenses.jsonFile,
                                 report.licenses.textFile, report.interiors ? report.interiors->file : fs::path()}) {
        if (!file.empty()) files.insert(file);
    }
    if (!report.texturesFolder.empty()) {
        std::error_code ec;
        for (fs::recursive_directory_iterator it(report.texturesFolder, ec), end; !ec && it != end; it.increment(ec)) files.insert(it->path());
    }
    Marks marks;
    for (const fs::path& file : files) {
        std::error_code ec;
        marks.text(pathToUtf8(file));
        const std::uintmax_t size = fs::file_size(file, ec);
        marks.text(ec ? std::string("none") : std::to_string(size));
        const auto time = fs::last_write_time(file, ec);
        marks.text(ec ? std::string("none") : std::to_string(time.time_since_epoch().count()));
    }
    return marks.finish();
}

bool sameBytes(const fs::path& a, const fs::path& b)
{
    std::error_code first;
    std::error_code second;
    const std::uintmax_t size = fs::file_size(a, first);
    if (size != fs::file_size(b, second) || first || second) return false;
    std::ifstream left(a, std::ios::binary);
    std::ifstream right(b, std::ios::binary);
    std::vector<char> one(1 << 20);
    std::vector<char> two(1 << 20);
    for (std::uintmax_t done = 0; done < size;) {
        const std::size_t part = static_cast<std::size_t>(std::min<std::uintmax_t>(size - done, one.size()));
        if (!left.read(one.data(), static_cast<std::streamsize>(part)) || !right.read(two.data(), static_cast<std::streamsize>(part))) return false;
        if (!std::equal(one.begin(), one.begin() + static_cast<std::ptrdiff_t>(part), two.begin())) return false;
        done += part;
    }
    return true;
}

}
