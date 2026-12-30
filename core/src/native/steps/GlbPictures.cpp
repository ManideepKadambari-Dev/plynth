#include "GlbPictures.h"

#include "ExportState.h"
#include "Pictures.h"

#include "../GlbInternal.h"

#include "plynth/core/BlenderDownload.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/catalog/MaterialCatalog.h"
#include "plynth/core/native/NativeBuild.h"
#include "plynth/core/native/NativeExport.h"
#include "plynth/core/native/SceneMaterials.h"

#include "Sha1.h"

#include <opencv2/imgproc.hpp>

#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>

namespace plynth {

namespace fs = std::filesystem;

namespace nativeglb {

namespace {

using nativepictures::PictureKind;

constexpr long long kPixelsAtOnce = 2LL * 8192 * 8192;
constexpr float kFullOpacity = 0.999f;
constexpr double kCutOutLevel = 0.5;
// An opacity from here to its mirror near 1 is neither shown nor hidden.
constexpr double kClearEdge = 0.1;
constexpr double kFadedShare = 0.5;
constexpr std::uint64_t kMostFileBytes = 4000000000ull;

int find(const NativeMaterial& m, std::string_view role)
{
    for (std::size_t i = 0; i < m.textures.size(); ++i) {
        if (m.textures[i].role == role && !m.textures[i].file.empty()) return static_cast<int>(i);
    }
    return -1;
}

const LibraryTexture& at(const NativeMaterial& m, int index) { return m.textures[static_cast<std::size_t>(index)]; }

// What tells one picture from another: its content hash, or its file when it has none.
std::string idOf(const LibraryTexture& t) { return t.hash.empty() ? pathToUtf8(t.file) : t.hash; }

// The one channel of a map that holds its value, the red one of a colour picture, with 8 or 16 bits. Empty when the
// picture cannot be read.
cv::Mat planeOf(const fs::path& file)
{
    const cv::Mat picture = nativepictures::readPicture(file);
    if (picture.empty()) return {};
    cv::Mat plane;
    cv::extractChannel(picture, plane, picture.channels() >= 3 ? 2 : 0);
    if (plane.depth() != CV_8U && plane.depth() != CV_16U) plane.convertTo(plane, CV_16U, 65535.0);
    return plane;
}

// The same values with 16 bits: 8 bit ones times 257, which is exact.
cv::Mat deeper(const cv::Mat& picture)
{
    if (picture.depth() == CV_16U) return picture;
    cv::Mat out;
    picture.convertTo(out, CV_16U, 257.0);
    return out;
}

// True when a file can go into a GLB as it is.
bool fits(const fs::path& file) { return !glbi::imageMime(file).empty(); }

// True when every channel of a picture holds the same values, so any of them can be read.
bool isGrey(const fs::path& file)
{
    const cv::Mat picture = nativepictures::readPicture(file);
    if (picture.empty()) return false;
    if (picture.channels() < 3) return true;
    std::vector<cv::Mat> planes;
    cv::split(picture, planes);
    return cv::countNonZero(planes[0] != planes[1]) == 0 && cv::countNonZero(planes[0] != planes[2]) == 0;
}

// A picture to make for the GLB, from the maps it joins.
struct Job {
    enum class Kind { RoughnessMetallic, ColourOpacity, Convert };
    Kind kind = Kind::Convert;
    std::optional<LibraryTexture> first;   // roughness, base colour or the picture to convert
    std::optional<LibraryTexture> second;  // metallic or opacity
    std::string name;
    LibraryTexture made;
    bool plain = false;                    // the first picture serves as it is
    std::string problem;                   // the file that could not be read or written
};

long long pixelsOf(const Job& job)
{
    long long most = 1;
    for (const auto& t : {job.first, job.second}) {
        if (t) most = std::max(most, static_cast<long long>(t->width) * t->height);
    }
    return most;
}

// Joins roughness and metallic into the green and blue of one picture. A missing map is white, so the material's own number
// stands.
cv::Mat joinRoughnessMetallic(Job& job)
{
    cv::Mat planes[2];
    int width = 0;
    int height = 0;
    bool deep = false;
    const std::optional<LibraryTexture>* sources[2] = {&job.first, &job.second};
    for (int i = 0; i < 2; ++i) {
        if (!*sources[i]) continue;
        planes[i] = planeOf((*sources[i])->file);
        if (planes[i].empty()) {
            job.problem = pathToUtf8((*sources[i])->file.filename());
            return {};
        }
        width = std::max(width, planes[i].cols);
        height = std::max(height, planes[i].rows);
        deep = deep || planes[i].depth() == CV_16U;
    }
    const int depth = deep ? CV_16U : CV_8U;
    const cv::Mat white(height, width, CV_MAKETYPE(depth, 1), cv::Scalar(deep ? 65535.0 : 255.0));
    for (cv::Mat& plane : planes) {
        if (plane.empty()) {
            plane = white;
            continue;
        }
        if (deep) plane = deeper(plane);
        plane = nativepictures::resized(plane, width, height, PictureKind::Data);
    }
    cv::Mat out;
    cv::merge(std::vector<cv::Mat>{planes[1], planes[0], white}, out);
    return out;
}

// Puts an opacity map into the alpha of a base colour map, whose colours stay as they are.
cv::Mat joinColourOpacity(Job& job)
{
    cv::Mat alpha = planeOf(job.second->file);
    if (alpha.empty()) {
        job.problem = pathToUtf8(job.second->file.filename());
        return {};
    }
    cv::Mat colour;
    if (job.first) {
        colour = nativepictures::readPicture(job.first->file);
        if (!nativepictures::canResize(colour)) {
            job.problem = pathToUtf8(job.first->file.filename());
            return {};
        }
        if (colour.channels() == 4) cv::cvtColor(colour, colour, cv::COLOR_BGRA2BGR);
        else if (colour.channels() != 3) {
            cv::Mat grey;
            cv::extractChannel(colour, grey, 0);
            cv::cvtColor(grey, colour, cv::COLOR_GRAY2BGR);
        }
    } else {
        colour = cv::Mat(alpha.rows, alpha.cols, CV_8UC3, cv::Scalar(255, 255, 255));
    }
    if (colour.depth() == CV_16U || alpha.depth() == CV_16U) {
        colour = deeper(colour);
        alpha = deeper(alpha);
    }
    const int width = std::max(colour.cols, alpha.cols);
    const int height = std::max(colour.rows, alpha.rows);
    colour = nativepictures::resized(colour, width, height, PictureKind::Colour);
    alpha = nativepictures::resized(alpha, width, height, PictureKind::Data);
    std::vector<cv::Mat> planes;
    cv::split(colour, planes);
    planes.push_back(alpha);
    cv::Mat out;
    cv::merge(planes, out);
    return out;
}

// Makes the picture of a job, or takes the one an earlier export made of the same maps.
void make(Job& job, const std::string& key, const fs::path& folder)
{
    // Roughness alone in a grey picture reads right from green, and the metallic number is 0, so the file goes in untouched.
    if (job.plain) {
        if (isGrey(job.first->file)) {
            job.made = *job.first;
            job.made.role = "metallic_roughness";
            return;
        }
        job.plain = false;
    }
    Sha1 sha;
    sha.add(key);
    const fs::path place = folder / pathFromUtf8(sha.finish().substr(0, 16));
    const fs::path file = place / pathFromUtf8(job.name + ".png");
    if (glbi::imageFactsOf(file).width < 1) {
        cv::Mat picture;
        if (job.kind == Job::Kind::RoughnessMetallic) picture = joinRoughnessMetallic(job);
        else if (job.kind == Job::Kind::ColourOpacity) picture = joinColourOpacity(job);
        else picture = nativepictures::readPicture(job.first->file);
        if (!job.problem.empty()) return;
        std::error_code ec;
        fs::create_directories(place, ec);
        if (!nativepictures::canResize(picture) || !nativepictures::writePicture(file, picture)) {
            job.problem = pathToUtf8((job.first ? job.first : job.second)->file.filename());
            return;
        }
    }
    const glbi::ImageFacts facts = glbi::imageFactsOf(file);
    job.made.file = file;
    job.made.width = facts.width;
    job.made.height = facts.height;
    job.made.bits = facts.bits;
    const FileHash hash = sha256OfFile(file);
    if (hash.status.ok() && hash.sha256.size() >= 16) job.made.hash = hash.sha256.substr(0, 16);
}

// The start of the name of a material's new pictures.
std::string stemOf(const NativeMaterial& m)
{
    std::string out;
    for (const char c : m.key) out.push_back(std::isalnum(static_cast<unsigned char>(c)) ? c : '_');
    if (out.size() > 60) out.resize(60);
    return out.empty() ? std::string("Material") : out;
}

}

std::optional<OpacityLook> opacityLookOf(const fs::path& file)
{
    const cv::Mat plane = planeOf(file);
    if (plane.empty()) return std::nullopt;
    const double top = plane.depth() == CV_16U ? 65535.0 : 255.0;
    double low = 0.0;
    double high = 0.0;
    cv::minMaxLoc(plane, &low, &high);
    OpacityLook look;
    look.constant = low == high;
    look.value = static_cast<float>(low / top);
    const int shown = cv::countNonZero(plane > kClearEdge * top);
    const int solid = cv::countNonZero(plane >= (1.0 - kClearEdge) * top);
    look.faded = shown > 0 && static_cast<double>(shown - solid) >= kFadedShare * shown;
    return look;
}

void setLibraryOpacity(NativeMaterial& material, bool glass)
{
    const int opacity = find(material, "opacity");
    if (opacity < 0) return;
    if (glass) {
        material.alpha = NativeAlpha::Blend;
        return;
    }
    const std::optional<OpacityLook> look = opacityLookOf(at(material, opacity).file);
    if (look && look->constant) {
        const bool solid = look->value >= kFullOpacity;
        material.alpha = solid ? NativeAlpha::Opaque : NativeAlpha::Blend;
        material.baseColour[3] = solid ? 1.0f : look->value;
        std::erase_if(material.textures, [](const LibraryTexture& t) { return t.role == "opacity"; });
        return;
    }
    material.alpha = NativeAlpha::Mask;
    material.alphaCutoff = static_cast<float>(kCutOutLevel);
}

std::vector<NativeMaterial> glbMaterials(const std::vector<NativeMaterial>& materials, const fs::path& folder,
                                         const std::set<std::string>& packed, const MaterialCatalog* catalog,
                                         std::vector<std::string>& notes)
{
    std::vector<NativeMaterial> out = materials;

    // How each opacity map shows, read once for each picture.
    std::map<std::string, fs::path> opacityFiles;
    for (const NativeMaterial& m : materials) {
        if (const int o = find(m, "opacity"); o >= 0) opacityFiles.emplace(idOf(at(m, o)), at(m, o).file);
    }
    std::vector<std::pair<std::string, fs::path>> opacityList(opacityFiles.begin(), opacityFiles.end());
    std::vector<std::optional<OpacityLook>> looks(opacityList.size());
    tbb::parallel_for(std::size_t(0), opacityList.size(), [&](std::size_t i) { looks[i] = opacityLookOf(opacityList[i].second); });
    std::map<std::string, std::optional<OpacityLook>> lookOfPicture;
    for (std::size_t i = 0; i < opacityList.size(); ++i) lookOfPicture[opacityList[i].first] = looks[i];

    std::map<std::string, Job> jobs;
    struct Use {
        std::size_t material;
        std::string role;
        std::string job;
    };
    std::vector<Use> uses;
    std::set<std::string> unread;
    for (std::size_t i = 0; i < materials.size(); ++i) {
        const NativeMaterial& m = materials[i];
        NativeMaterial& shown = out[i];
        const auto want = [&](const std::string& role, const std::string& key, Job job) {
            jobs.emplace(key, std::move(job));
            uses.push_back({i, role, key});
        };

        const int base = find(m, "base_color");
        int opacity = find(m, "opacity");
        if (opacity >= 0) {
            const std::optional<OpacityLook>& look = lookOfPicture[idOf(at(m, opacity))];
            shown.baseColour[3] = 1.0f;
            if (!look) {
                unread.insert(pathToUtf8(at(m, opacity).file.filename()));
                shown.alpha = NativeAlpha::Opaque;
                opacity = -1;
            } else if (look->constant) {
                shown.baseColour[3] = look->value;
                shown.alpha = look->value >= kFullOpacity ? NativeAlpha::Opaque : NativeAlpha::Blend;
                if (shown.alpha == NativeAlpha::Opaque) shown.baseColour[3] = 1.0f;
                opacity = -1;
            } else if (m.alpha != NativeAlpha::Mask || !m.library.empty()) {
                // The model file of an asset says itself that a material is blended. For any other material the map tells a
                // cut-out, such as a leaf or a grating, from something sheer.
                const bool said = m.alpha == NativeAlpha::Blend && m.library.empty() && isAssetMaterial(m);
                const bool glass = nativeMaterialClass(m, catalog) == MaterialClass::Glass;
                shown.alpha = said || glass || look->faded ? NativeAlpha::Blend : NativeAlpha::Mask;
                if (shown.alpha == NativeAlpha::Mask) shown.alphaCutoff = static_cast<float>(kCutOutLevel);
            }
        }
        if (opacity >= 0) {
            Job job;
            job.kind = Job::Kind::ColourOpacity;
            if (base >= 0) job.first = at(m, base);
            job.second = at(m, opacity);
            job.name = stemOf(m) + "_BaseColorOpacity";
            want("base_color", "colour_opacity|" + (base >= 0 ? idOf(at(m, base)) : std::string("none")) + "|" + idOf(at(m, opacity)), std::move(job));
        }

        const int orm = find(m, "orm");
        const int pair = find(m, "metallic_roughness");
        const int rough = find(m, "roughness");
        const int metal = find(m, "metallic");
        if (orm >= 0 && packed.count(at(m, orm).hash) != 0) {
            shown.roughness = 1.0f;
            shown.metallic = 1.0f;
        } else if (orm < 0 && pair < 0 && (rough >= 0 || metal >= 0)) {
            Job job;
            job.kind = Job::Kind::RoughnessMetallic;
            if (rough >= 0) job.first = at(m, rough);
            if (metal >= 0) job.second = at(m, metal);
            job.name = stemOf(m) + "_RoughnessMetallic";
            job.plain = metal < 0 && m.metallic == 0.0f && fits(job.first->file);
            if (rough >= 0) shown.roughness = 1.0f;
            if (metal >= 0) shown.metallic = 1.0f;
            want("metallic_roughness", std::string(job.plain ? "roughness|" : "roughness_metallic|") + (rough >= 0 ? idOf(at(m, rough)) : std::string("none")) + "|" +
                                           (metal >= 0 ? idOf(at(m, metal)) : std::string("none")), std::move(job));
        }

        // Pictures of a kind glTF does not know, such as TIFF, become PNG.
        for (const char* role : {"base_color", "normal", "orm", "metallic_roughness", "occlusion", "emission"}) {
            const int index = find(m, role);
            if (index < 0 || fits(at(m, index).file) || (opacity >= 0 && index == base)) continue;
            Job job;
            job.first = at(m, index);
            job.name = pathToUtf8(at(m, index).file.stem());
            want(role, "convert|" + idOf(at(m, index)), std::move(job));
        }
        std::erase_if(shown.textures, [](const LibraryTexture& t) { return t.role == "roughness" || t.role == "metallic" || t.role == "opacity"; });
    }

    std::vector<std::pair<const std::string*, Job*>> list;
    for (auto& [key, job] : jobs) list.push_back({&key, &job});
    for (std::size_t first = 0; first < list.size();) {
        std::size_t last = first;
        long long pixels = 0;
        while (last < list.size() && (last == first || pixels < kPixelsAtOnce)) pixels += pixelsOf(*list[last++].second);
        tbb::parallel_for(first, last, [&](std::size_t j) { make(*list[j].second, *list[j].first, folder); });
        first = last;
    }

    for (const Use& use : uses) {
        const Job& job = jobs.at(use.job);
        std::vector<LibraryTexture>& textures = out[use.material].textures;
        if (!job.problem.empty()) {
            unread.insert(job.problem);
            continue;
        }
        LibraryTexture made = job.made;
        made.role = use.role;
        made.colourSpace = nativepictures::kindOfRole(use.role) == PictureKind::Colour ? "srgb" : "linear";
        std::erase_if(textures, [&](const LibraryTexture& t) { return t.role == use.role; });
        textures.push_back(std::move(made));
    }
    for (const std::string& file : unread) notes.push_back("The picture " + file + " could not be read, so the GLB shows its material without it.");

    // The pictures no material uses any more go.
    std::set<std::string> keep;
    for (const auto& [key, job] : jobs) {
        if (job.made.file.has_parent_path()) keep.insert(pathToUtf8(job.made.file.parent_path().filename()));
    }
    std::error_code ec;
    std::vector<fs::path> old;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (keep.count(pathToUtf8(it->path().filename())) == 0) old.push_back(it->path());
    }
    for (const fs::path& place : old) fs::remove_all(place, ec);
    return out;
}

Status writePlainGlb(NativeScene& scene, const fs::path& file, GlbWriteOptions options, nativeexport::State& state)
{
    // Only the materials the file's own meshes show, so no file carries the pictures of another.
    std::set<std::string> names;
    std::uint64_t bytes = 0;
    for (const NativeInstance& inst : scene.instances) names.insert(inst.materials.begin(), inst.materials.end());
    for (const NativeMesh& mesh : scene.meshes) {
        for (const NativeSubmesh& sub : mesh.submeshes) {
            // A part slot shows the material of the shared slot it came from.
            const auto part = scene.partSlots.find(sub.slot);
            names.insert(part != scene.partSlots.end() ? part->second : sub.slot);
        }
        bytes += static_cast<std::uint64_t>(mesh.positions.size()) * (12 + 12 + 16 + 16 + 8 * mesh.uvs.size()) + mesh.indices.size() * 4;
        for (const NativeLod& lod : mesh.lods) bytes += lod.indices.size() * 4;
    }
    // A slot no material has by name leaves open which material it shows, so then every one stays.
    std::set<std::string> known{std::string()};
    for (const NativeMaterial& m : scene.materials) known.insert({m.key, m.slot});
    if (std::all_of(names.begin(), names.end(), [&](const std::string& name) { return known.count(name) != 0; })) {
        std::erase_if(scene.materials, [&](const NativeMaterial& m) { return names.count(m.key) == 0 && names.count(m.slot) == 0; });
    }

    std::set<std::string> counted;
    for (const NativeMaterial& m : scene.materials) {
        for (const LibraryTexture& t : m.textures) {
            std::error_code ec;
            const auto size = fs::file_size(t.file, ec);
            if (!ec && counted.insert(pathToUtf8(t.file)).second) bytes += size;
        }
    }
    options.extras = false;
    options.embedTextures = bytes < kMostFileBytes;
    if (!options.embedTextures) {
        const fs::path folder = state.staging / "Textures";
        std::error_code ec;
        fs::create_directories(folder, ec);
        for (NativeMaterial& m : scene.materials) {
            for (LibraryTexture& t : m.textures) {
                if (t.file.empty() || t.file.parent_path() == folder) continue;
                const fs::path target = folder / pathFromUtf8((t.hash.empty() ? std::string() : t.hash + "_") + pathToUtf8(t.file.filename()));
                fs::copy_file(t.file, target, fs::copy_options::overwrite_existing, ec);
                if (ec) return fail(ErrorCode::CannotWrite, "The texture " + pathToUtf8(t.file) + " could not be copied.");
                t.file = target;
            }
        }
        state.picturesBeside = true;
        state.notes.push_back("The pictures of " + pathToUtf8(file.filename()) +
                              " are more than one GLB file can hold (4 GB), so they are in the Textures folder. Keep it beside the file.");
    }
    return writeGlb(scene, file, options);
}

}

namespace {

// Makes the pictures the GLB files of a plain export need, once for all of its files. The Textures folder and the materials
// file keep the separate maps.
class GlbPicturesStep : public NativeStep {
public:
    std::string_view id() const override { return "glb_pictures"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 790; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || state->link || !state->write) return {};
        std::unique_ptr<MaterialCatalog> catalog;
        if (state->library) {
            Status opened;
            catalog = MaterialCatalog::open(*state->library, opened);
        }
        std::set<std::string> packed;
        for (const auto& [hash, pixels] : state->ormSourcePixels) packed.insert(hash);
        const fs::path work = (state->work.empty() ? state->staging : state->work) / "glb_pictures";
        state->glbMaterials = nativeglb::glbMaterials(context.scene.materials, work, packed, catalog.get(), state->notes);
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<GlbPicturesStep>());

}

}
