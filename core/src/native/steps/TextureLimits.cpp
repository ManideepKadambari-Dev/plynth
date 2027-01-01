#include "TextureLimits.h"

#include "ExportState.h"
#include "Pictures.h"
#include "SlotLook.h"

#include "../GlbInternal.h"
#include "../KeptWork.h"

#include "plynth/core/BlenderDownload.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/NativeBuild.h"
#include "plynth/core/native/NativeExport.h"

#include "Sha1.h"

#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <cmath>
#include <map>

namespace plynth {

namespace fs = std::filesystem;

namespace nativelimits {

namespace {

constexpr double kSideSlack = 1e-6;

int floorPowerOfTwo(int value)
{
    int p = 1;
    while (p <= value / 2) p *= 2;
    return p;
}

// The power of two nearest to a value, the larger one on a tie.
int nearestPowerOfTwo(int value)
{
    const int lower = floorPowerOfTwo(std::max(value, 1));
    return value - lower < lower * 2 - value ? lower : lower * 2;
}

}

bool hasLimits(const ExportBudget& budget)
{
    return budget.textureSize || budget.smallItemTextureSize || !budget.partTextures.sizes.empty();
}

std::string partKindOf(const std::string& kind)
{
    for (const char* shell : {"walls", "floor", "ceiling", "slab", "roof", "kit", "exterior", "far"}) {
        if (kind == shell) return {};
    }
    if (kind.empty()) return {};
    return isPartTextureKind(kind) ? kind : std::string("part");
}

std::vector<Usage> materialUsage(const NativeScene& scene, const std::vector<std::string>& heroMaterials)
{
    // The size of an asset is that of its largest copy.
    std::map<std::string, double> largest;
    for (const NativeInstance& inst : scene.instances) {
        if (!inst.library || inst.mesh >= scene.meshes.size()) continue;
        double& side = largest[inst.library->asset];
        side = std::max(side, nativelook::placedSide(scene.meshes[inst.mesh], inst.transform));
    }
    // Glass cut from a part is still that part's.
    std::map<std::string, std::string> kindOfObject;
    for (const NativeInstance& inst : scene.instances) kindOfObject.emplace(inst.object, inst.kind);
    const nativelook::SlotLook look(scene);
    std::vector<Usage> out(scene.materials.size());
    std::vector<char> shown(scene.materials.size(), 0);
    for (const NativeInstance& inst : scene.instances) {
        if (inst.mesh >= scene.meshes.size() || inst.kind == "far" || inst.kind == "exterior") continue;
        std::string kind = inst.kind;
        constexpr std::string_view cut = "_Glass";
        if (kind == "glass" && inst.object.size() > cut.size()) {
            const auto whole = kindOfObject.find(inst.object.substr(0, inst.object.size() - cut.size()));
            if (whole != kindOfObject.end()) kind = whole->second;
        }
        const std::string part = partKindOf(kind);
        const bool small = inst.library && largest[inst.library->asset] <= kSmallItemSize + kSideSlack;
        const std::vector<NativeSubmesh>& submeshes = scene.meshes[inst.mesh].submeshes;
        for (std::size_t s = 0; s < submeshes.size(); ++s) {
            const std::size_t m = look.of(inst, s, submeshes[s].slot);
            if (m == nativelook::kNoMaterial) continue;
            Usage& usage = out[m];
            shown[m] = 1;
            if (part.empty()) usage.shell = true;
            else usage.kinds.insert(part);
            usage.decal = usage.decal && kind == "decal";
            usage.small = usage.small && small;
        }
    }
    for (std::size_t m = 0; m < out.size(); ++m) {
        const std::string& id = scene.materials[m].library;
        out[m].hero = !id.empty() && std::find(heroMaterials.begin(), heroMaterials.end(), id) != heroMaterials.end();
        if (shown[m]) continue;
        out[m].shell = true;
        out[m].decal = false;
        out[m].small = false;
    }
    return out;
}

Usage together(const Usage& a, const Usage& b)
{
    Usage out = a;
    out.shell = a.shell || b.shell;
    out.hero = a.hero || b.hero;
    out.decal = a.decal && b.decal;
    out.small = a.small && b.small;
    // A decal has no limit of its own, so its kind does not lift the limit of the other user.
    if (a.decal != b.decal) out.kinds = a.decal ? b.kinds : a.kinds;
    else out.kinds.insert(b.kinds.begin(), b.kinds.end());
    return out;
}

std::optional<int> partLimit(const Usage& usage, const PartTextureBudget& parts)
{
    if (usage.shell || usage.kinds.empty()) return std::nullopt;
    int largest = 0;
    for (const std::string& kind : usage.kinds) {
        const auto size = parts.sizes.find(kind);
        if (size == parts.sizes.end()) return std::nullopt;
        largest = std::max(largest, size->second);
    }
    return largest;
}

std::optional<int> limitFor(const Usage& usage, const ExportBudget& budget)
{
    if (usage.decal) return std::nullopt;
    std::optional<int> limit = budget.textureSize;
    if (usage.hero) return limit;
    const auto stricter = [&](std::optional<int> other) {
        if (other && (!limit || *other < *limit)) limit = other;
    };
    if (usage.small) stricter(budget.smallItemTextureSize);
    stricter(partLimit(usage, budget.partTextures));
    return limit;
}

std::pair<int, int> limitedSize(int width, int height, int limit)
{
    if (width <= 0 || height <= 0 || limit <= 0 || std::max(width, height) <= limit) return {width, height};
    const int cap = floorPowerOfTwo(limit);
    const double scale = static_cast<double>(cap) / std::max(width, height);
    const auto side = [&](int value) {
        return std::min(nearestPowerOfTwo(std::max(1, static_cast<int>(std::lround(value * scale)))), cap);
    };
    return {side(width), side(height)};
}

std::string reportedKind(const Usage& usage, const PartTextureBudget& parts)
{
    std::string best;
    int size = 0;
    for (const std::string& kind : usage.kinds) {
        const auto found = parts.sizes.find(kind);
        if (found != parts.sizes.end() && found->second > size) {
            best = kind;
            size = found->second;
        }
    }
    return best;
}

}

namespace {

using namespace nativelimits;

// As many pixels as two 8K pictures are held decoded at once, whatever the number of cores.
constexpr long long kPixelsAtOnce = 2LL * 8192 * 8192;

// One picture of the export with a limit on it.
struct Job {
    std::string key;
    LibraryTexture source;
    int limit = 0;
    LibraryTexture made;
    int sourceWidth = 0;
    int sourceHeight = 0;
    bool smaller = false;
    std::string folder;   // its place in the work folder, when it is made smaller
    std::string problem;
};

// Makes one picture smaller, or takes the copy an earlier export made of the same picture at the same size.
void makeSmaller(Job& job, const fs::path& work, bool write, keptwork::Records& hashes)
{
    cv::Mat picture;
    int width = job.source.width;
    int height = job.source.height;
    if (width < 1 || height < 1) {
        picture = nativepictures::readPicture(job.source.file);
        width = picture.cols;
        height = picture.rows;
    }
    job.sourceWidth = width;
    job.sourceHeight = height;
    const auto [newWidth, newHeight] = limitedSize(width, height, job.limit);
    if (newWidth == width && newHeight == height) return;
    job.made = job.source;
    job.made.width = newWidth;
    job.made.height = newHeight;
    if (!write) {
        job.smaller = true;
        return;
    }
    std::string name = job.key;
    std::replace(name.begin(), name.end(), ':', '_');
    name += "_" + std::to_string(newWidth) + "x" + std::to_string(newHeight);
    const fs::path folder = work / pathFromUtf8(name);
    const fs::path file = folder / pathFromUtf8(pathToUtf8(job.source.file.stem()) + ".png");
    const glbi::ImageFacts kept = glbi::imageFactsOf(file);
    if (kept.width == newWidth && kept.height == newHeight) {
        job.made.bits = kept.bits;
    } else {
        if (picture.empty()) picture = nativepictures::readPicture(job.source.file);
        if (!nativepictures::canResize(picture)) {
            job.problem = "could not be read";
            return;
        }
        std::error_code ec;
        fs::create_directories(folder, ec);
        const cv::Mat small = nativepictures::resized(picture, newWidth, newHeight, nativepictures::kindOfRole(job.source.role));
        if (!nativepictures::writePicture(file, small)) {
            job.problem = "could not be written";
            return;
        }
        job.made.bits = small.depth() == CV_16U ? 16 : 8;
    }
    const std::string recordName = pathToUtf8(file);
    const std::string mark = keptwork::markText(keptwork::markOf(file));
    if (const auto known = hashes.find(recordName, mark)) {
        job.made.hash = known->get<std::string>();
    } else {
        const FileHash hash = sha256OfFile(file);
        if (!hash.status.ok() || hash.sha256.size() < 16) {
            job.problem = "could not be read back";
            return;
        }
        job.made.hash = hash.sha256.substr(0, 16);
        hashes.put(recordName, mark, job.made.hash);
    }
    job.made.file = file;
    job.folder = name;
    job.smaller = true;
}

// Gives each library asset that shows a smaller picture a key of its own, so the shared library keeps it apart from the
// asset at full size.
void renameLibraryKeys(NativeScene& scene, const std::set<std::size_t>& changed)
{
    struct Group {
        std::set<std::string> parts;
        bool changed = false;
    };
    const nativelook::SlotLook look(scene);
    std::map<std::pair<std::string, std::string>, Group> groups;
    for (const NativeInstance& inst : scene.instances) {
        if (!inst.library || inst.mesh >= scene.meshes.size()) continue;
        Group& group = groups[{inst.library->asset, inst.library->variant}];
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        group.parts.insert(mesh.hash);
        group.parts.insert(inst.library->key);
        for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
            const std::size_t m = look.of(inst, s, mesh.submeshes[s].slot);
            if (m == nativelook::kNoMaterial) continue;
            group.parts.insert(scene.materials[m].hash);
            group.changed = group.changed || changed.count(m) != 0;
        }
    }
    std::map<std::pair<std::string, std::string>, std::string> keys;
    for (const auto& [id, group] : groups) {
        if (!group.changed) continue;
        Sha1 sha;
        sha.add(id.first + "|" + id.second);
        for (const std::string& part : group.parts) sha.add("|" + part);
        keys[id] = sha.finish().substr(0, 16);
    }
    for (NativeInstance& inst : scene.instances) {
        if (!inst.library) continue;
        const auto key = keys.find({inst.library->asset, inst.library->variant});
        if (key != keys.end()) inst.library->key = key->second;
    }
}

// Makes the pictures larger than the limits of the project's budget smaller, each once, before any step packs them or puts
// them on a page. The library's own files are never touched.
class TextureLimitsStep : public NativeStep {
public:
    std::string_view id() const override { return "texture_limits"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 60; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || !hasLimits(state->budget)) return {};
        NativeScene& scene = context.scene;
        const ExportBudget& budget = state->budget;
        const std::vector<Usage> usage = materialUsage(scene, budget.partTextures.heroMaterials);

        std::map<std::string, Usage> usageOf;
        std::map<std::string, LibraryTexture> pictureOf;
        for (std::size_t m = 0; m < scene.materials.size(); ++m) {
            if (partLimit(usage[m], budget.partTextures) && !usage[m].hero && budget.partTextures.streaming) {
                state->partKindOfMaterial[scene.materials[m].key] = reportedKind(usage[m], budget.partTextures);
            }
            for (const LibraryTexture& t : scene.materials[m].textures) {
                if (t.file.empty() || t.hash.empty()) continue;
                const std::string key = nativeTextureKey(t);
                const auto [found, fresh] = usageOf.emplace(key, usage[m]);
                if (!fresh) found->second = together(found->second, usage[m]);
                pictureOf.emplace(key, t);
            }
        }
        std::vector<Job> jobs;
        for (const auto& [key, used] : usageOf) {
            const LibraryTexture& picture = pictureOf[key];
            NativeTextureSource& source = state->textureSources[picture.hash];
            source.width = picture.width;
            source.height = picture.height;
            if (budget.partTextures.streaming && !used.hero && !used.decal && partLimit(used, budget.partTextures)) {
                source.partKind = reportedKind(used, budget.partTextures);
            }
            const std::optional<int> limit = limitFor(used, budget);
            if (!limit) continue;
            if (picture.width > 0 && picture.height > 0 && std::max(picture.width, picture.height) <= *limit) continue;
            Job job;
            job.key = key;
            job.source = picture;
            job.limit = *limit;
            jobs.push_back(std::move(job));
        }
        if (jobs.empty()) return {};

        const fs::path work = (state->work.empty() ? state->staging : state->work) / "limits";
        keptwork::Records hashes(state->work.empty() ? fs::path() : state->work / "kept" / "limit_hashes.bin");
        for (std::size_t first = 0; first < jobs.size();) {
            std::size_t last = first;
            long long pixels = 0;
            while (last < jobs.size() && (last == first || pixels < kPixelsAtOnce)) {
                pixels += std::max(1LL, static_cast<long long>(jobs[last].source.width) * jobs[last].source.height);
                ++last;
            }
            if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The export was stopped.");
            tbb::parallel_for(first, last, [&](std::size_t j) { makeSmaller(jobs[j], work, state->write, hashes); });
            first = last;
        }
        hashes.save();

        std::map<std::string, const Job*> madeOf;
        std::set<std::string> folders;
        for (const Job& job : jobs) {
            if (!job.problem.empty()) {
                state->notes.push_back("The picture " + pathToUtf8(job.source.file.filename()) + " " + job.problem +
                                       ", so it keeps its size of " + std::to_string(job.sourceWidth) + " by " +
                                       std::to_string(job.sourceHeight) + ".");
                continue;
            }
            if (!job.smaller) continue;
            madeOf[job.key] = &job;
            folders.insert(job.folder);
            NativeTextureSource source = state->textureSources[job.source.hash];
            source.width = job.sourceWidth;
            source.height = job.sourceHeight;
            state->textureSources[job.made.hash] = source;
        }
        std::set<std::size_t> changed;
        for (std::size_t m = 0; m < scene.materials.size(); ++m) {
            NativeMaterial& material = scene.materials[m];
            std::string hashes;
            for (LibraryTexture& t : material.textures) {
                if (t.file.empty() || t.hash.empty()) continue;
                const auto made = madeOf.find(nativeTextureKey(t));
                if (made == madeOf.end()) continue;
                const LibraryTexture& small = made->second->made;
                t.file = small.file;
                t.hash = small.hash;
                t.width = small.width;
                t.height = small.height;
                t.bits = small.bits;
                hashes += "|" + small.hash;
            }
            if (hashes.empty()) continue;
            Sha1 sha;
            sha.add(material.hash);
            sha.add(hashes);
            material.hash = sha.finish();
            changed.insert(m);
        }
        if (state->link) renameLibraryKeys(scene, changed);
        if (state->write) dropUnused(work, folders);
        return {};
    }

private:
    // Removes the smaller pictures of earlier exports that this one did not use.
    static void dropUnused(const fs::path& work, const std::set<std::string>& used)
    {
        std::error_code ec;
        std::vector<fs::path> old;
        for (fs::directory_iterator it(work, ec), end; !ec && it != end; it.increment(ec)) {
            if (used.count(pathToUtf8(it->path().filename())) == 0) old.push_back(it->path());
        }
        for (const fs::path& folder : old) fs::remove_all(folder, ec);
    }
};

const NativeStepRegistrar registrar(std::make_unique<TextureLimitsStep>());

}

}
