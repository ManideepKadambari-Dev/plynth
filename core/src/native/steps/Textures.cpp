#include "ExportState.h"

#include "../FileCopy.h"
#include "../KeptWork.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/ExportBudgetReport.h"
#include "plynth/core/native/NativeBuild.h"

#include "Sha1.h"

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <optional>
#include <set>
#include <string_view>
#include <oneapi/tbb/parallel_for.h>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// A picture read from its bytes, so a folder with letters outside ASCII in its name does not matter.
cv::Mat readImage(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty()) return {};
    return cv::imdecode(bytes, cv::IMREAD_UNCHANGED);
}

// One channel of a picture as floats from 0 to 1, scaled to a size, and the bits a channel of the file holds. The red
// channel of a colour picture is taken, the only channel of a grey one.
bool readPlane(const fs::path& file, int width, int height, cv::Mat& plane, int& bits)
{
    cv::Mat image = readImage(file);
    if (image.empty()) return false;
    bits = image.depth() == CV_16U || image.depth() == CV_32F ? 16 : 8;
    std::vector<cv::Mat> channels;
    cv::split(image, channels);
    cv::Mat red = channels.size() >= 3 ? channels[2] : channels[0];
    const double top = image.depth() == CV_16U ? 65535.0 : (image.depth() == CV_32F ? 1.0 : 255.0);
    red.convertTo(plane, CV_32F, 1.0 / top);
    if (plane.cols != width || plane.rows != height) cv::resize(plane, plane, cv::Size(width, height), 0, 0, cv::INTER_LINEAR);
    return true;
}

// Packs the occlusion, roughness and metallic maps of each material that has two or more of them into one picture,
// <Material>_ORM.png in red, green and blue, with no loss: 16 bits a channel when a map has more than 8, the widest width
// and tallest height of its maps, a value from the material for a missing map. The pictures go in work and the material's
// texture list then names the ORM picture in their place. A picture an earlier export packed from the same maps stays as it
// is, so nothing that copies it has to copy it again.
Status packOrmTextures(NativeScene& scene, const fs::path& work, nativeexport::State& state)
{
    std::error_code ec;
    struct Job {
        std::size_t material;
        std::array<int, 3> source{-1, -1, -1};
        fs::path target;
    };
    static const char* const roles[3] = {"occlusion", "roughness", "metallic"};
    std::vector<Job> jobs;
    std::set<std::string> taken;
    for (std::size_t m = 0; m < scene.materials.size(); ++m) {
        const NativeMaterial& material = scene.materials[m];
        bool has = false;
        Job job;
        job.material = m;
        int found = 0;
        for (std::size_t t = 0; t < material.textures.size(); ++t) {
            if (material.textures[t].role == "orm") has = true;
            for (int c = 0; c < 3; ++c) {
                if (material.textures[t].role == roles[c] && job.source[static_cast<std::size_t>(c)] < 0 && !material.textures[t].file.empty()) {
                    job.source[static_cast<std::size_t>(c)] = static_cast<int>(t);
                    ++found;
                }
            }
        }
        if (has || found < 2) continue;
        std::string name;
        for (const char c : material.key) name.push_back(std::isalnum(static_cast<unsigned char>(c)) ? c : '_');
        if (name.empty()) name = "Material";
        std::string unique = name + "_ORM";
        for (int n = 2; !taken.insert(unique).second; ++n) unique = name + "_" + std::to_string(n) + "_ORM";
        job.target = work / pathFromUtf8(unique + ".png");
        jobs.push_back(std::move(job));
    }
    if (jobs.empty()) return {};
    fs::create_directories(work, ec);
    std::vector<std::string> failed(jobs.size());
    std::vector<LibraryTexture> made(jobs.size());
    std::vector<long long> saved(jobs.size(), 0);
    std::vector<long long> sourcePixels(jobs.size(), 0);
    keptwork::Records records(state.work.empty() ? fs::path() : state.work / "kept" / "orm_made.bin");
    tbb::parallel_for(std::size_t(0), jobs.size(), [&](std::size_t k) {
        const Job& job = jobs[k];
        const NativeMaterial& material = scene.materials[job.material];
        const float defaults[3] = {1.0f, material.roughness, material.metallic};
        keptwork::Packer inputs;
        inputs.text("orm 1");
        for (std::size_t c = 0; c < 3; ++c) {
            const int index = job.source[c];
            inputs.value(static_cast<char>(index < 0 ? 0 : 1));
            if (index < 0) {
                inputs.value(defaults[c]);
                continue;
            }
            const LibraryTexture& t = material.textures[static_cast<std::size_t>(index)];
            inputs.text(keptwork::fileText(t.file));
            inputs.text(t.hash);
            inputs.value(t.width);
            inputs.value(t.height);
        }
        const std::string recordName = pathToUtf8(job.target.filename());
        const std::string recordInputs = sha1Hex(inputs.bytes);
        int width = 0;
        int height = 0;
        long long separate = 0;
        for (const int index : job.source) {
            if (index < 0) continue;
            const LibraryTexture& t = material.textures[static_cast<std::size_t>(index)];
            separate += static_cast<long long>(t.width) * t.height;
        }
        const auto finish = [&](int bits, const std::string& hash) {
            LibraryTexture texture;
            texture.file = job.target;
            texture.role = "orm";
            texture.colourSpace = "linear";
            texture.bits = bits;
            texture.width = width;
            texture.height = height;
            texture.hash = hash;
            made[k] = texture;
            sourcePixels[k] = separate;
            saved[k] = textureMemoryBytes(separate) - textureMemoryBytes(static_cast<long long>(width) * height);
        };
        if (const auto kept = records.find(recordName, recordInputs)) {
            const std::optional<keptwork::FileMark> mark = keptwork::markOf(job.target);
            if (mark && keptwork::markText(mark) == kept->at("mark").get<std::string>()) {
                width = kept->at("width").get<int>();
                height = kept->at("height").get<int>();
                finish(kept->at("bits").get<int>(), kept->at("hash").get<std::string>());
                return;
            }
        }
        for (const int index : job.source) {
            if (index < 0) continue;
            const LibraryTexture& t = material.textures[static_cast<std::size_t>(index)];
            width = std::max(width, t.width);
            height = std::max(height, t.height);
        }
        if (width <= 0 || height <= 0) {
            for (const int index : job.source) {
                if (index < 0) continue;
                const cv::Mat first = readImage(material.textures[static_cast<std::size_t>(index)].file);
                width = std::max(width, first.cols);
                height = std::max(height, first.rows);
            }
        }
        cv::Mat planes[3];
        int bits = 8;
        for (int c = 0; c < 3; ++c) {
            const int index = job.source[static_cast<std::size_t>(c)];
            if (index < 0) {
                planes[c] = cv::Mat(height, width, CV_32F, cv::Scalar(std::clamp(defaults[c], 0.0f, 1.0f)));
                continue;
            }
            int depth = 8;
            if (!readPlane(material.textures[static_cast<std::size_t>(index)].file, width, height, planes[c], depth)) {
                failed[k] = pathToUtf8(material.textures[static_cast<std::size_t>(index)].file);
                return;
            }
            bits = std::max(bits, depth);
        }
        const double top = bits == 16 ? 65535.0 : 255.0;
        std::vector<cv::Mat> channels(3);
        // OpenCV writes blue, green, red: red is occlusion, blue is metallic.
        const int order[3] = {2, 1, 0};
        for (int c = 0; c < 3; ++c) {
            planes[c].convertTo(channels[static_cast<std::size_t>(order[c])], bits == 16 ? CV_16U : CV_8U, top);
        }
        cv::Mat merged;
        cv::merge(channels, merged);
        std::vector<unsigned char> encoded;
        if (!cv::imencode(".png", merged, encoded)) {
            failed[k] = pathToUtf8(job.target);
            return;
        }
        {
            std::ofstream out(job.target, std::ios::binary);
            out.write(reinterpret_cast<const char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
            if (!out) {
                failed[k] = pathToUtf8(job.target);
                return;
            }
        }
        const std::string hash = sha1Hex(std::string_view(reinterpret_cast<const char*>(encoded.data()), encoded.size())).substr(0, 16);
        finish(bits, hash);
        records.put(recordName, recordInputs,
                    {{"mark", keptwork::markText(keptwork::markOf(job.target))}, {"width", width}, {"height", height}, {"bits", bits}, {"hash", hash}});
    });
    records.save();
    for (const std::string& file : failed) {
        if (!file.empty()) return fail(ErrorCode::BadFile, "The picture " + file + " could not be read to pack the ORM image.");
    }
    for (std::size_t k = 0; k < jobs.size(); ++k) {
        NativeMaterial& material = scene.materials[jobs[k].material];
        std::vector<LibraryTexture> kept;
        // With a size limit the packed picture came from the maps as they were before it.
        for (const int index : jobs[k].source) {
            if (index < 0) continue;
            const auto before = state.textureSources.find(material.textures[static_cast<std::size_t>(index)].hash);
            if (before == state.textureSources.end()) continue;
            NativeTextureSource map = before->second;
            NativeTextureSource& packed = state.textureSources[made[k].hash];
            packed.width = std::max({packed.width, map.width, made[k].width});
            packed.height = std::max({packed.height, map.height, made[k].height});
            if (const auto kind = state.partKindOfMaterial.find(material.key); kind != state.partKindOfMaterial.end()) packed.partKind = kind->second;
        }
        for (std::size_t t = 0; t < material.textures.size(); ++t) {
            if (std::find(jobs[k].source.begin(), jobs[k].source.end(), static_cast<int>(t)) == jobs[k].source.end()) kept.push_back(material.textures[t]);
        }
        kept.push_back(made[k]);
        material.textures = std::move(kept);
        Sha1 sha;
        sha.add(material.hash);
        sha.add(made[k].hash);
        material.hash = sha.finish();
        state.packedOrm += 1;
        state.ormSourcePixels[made[k].hash] = sourcePixels[k];
        state.ormSavedBytes += std::max<long long>(saved[k], 0);
    }
    return {};
}

// A file name with letters, digits, "_", "-" and "." only, the form the materials file takes. Every other character, not
// every byte, becomes one "_".
std::string fileSafe(const std::string& name)
{
    std::string out;
    for (const char c : name) {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (byte >= 0x80 && byte < 0xC0) continue;
        out.push_back(byte < 0x80 && (std::isalnum(byte) || c == '_' || c == '-' || c == '.') ? c : '_');
    }
    return out;
}

// Copies each texture of the scene into the export's Textures folder as it is, once by content hash. A link's scene keeps
// pointing at the library's own files, and the materials file names the copies beside it. Never a hard link: a write to a
// link would change the library's original.
class TexturesStep : public NativeStep {
public:
    std::string_view id() const override { return "textures"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 300; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state) return {};
        const bool link = state->link;
        if (state->packOrm) {
            if (const Status packed = packOrmTextures(context.scene, state->work / "orm", *state); !packed.ok()) return packed;
        }
        // A link keeps its copies in place between sends, so a copy that is still right is not made again.
        const fs::path folder = (link ? state->outputRoot : state->staging) / "Textures";
        std::error_code ec;
        std::map<std::string, std::string> nameOfHash;
        std::map<std::string, int> used;
        std::vector<std::pair<fs::path, fs::path>> copies;
        for (NativeMaterial& m : context.scene.materials) {
            for (LibraryTexture& t : m.textures) {
                if (t.file.empty()) continue;
                // The far version's pictures were written into the staging folder by the far step, which gave their file
                // as the place they will have in the output, so there is nothing to copy for them.
                if (link && !t.hash.empty() && state->textureFile.count(t.hash) != 0) continue;
                const auto found = nameOfHash.find(t.hash);
                if (found != nameOfHash.end() && !t.hash.empty()) {
                    if (!link) t.file = folder / pathFromUtf8(found->second);
                    continue;
                }
                if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The export was stopped.");
                if (copies.empty()) fs::create_directories(folder, ec);
                std::string name = fileSafe(pathToUtf8(t.file.filename()));
                std::string lower = name;
                std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (used[lower]++ > 0) name = t.hash + "_" + name;
                const fs::path target = folder / pathFromUtf8(name);
                copies.push_back({t.file, target});
                state->textureFile[t.hash] = "Textures/" + name;
                nameOfHash[t.hash] = name;
                if (!link) t.file = target;
                ++state->textureCount;
            }
        }
        // The files are copied side by side. Copies that share a target name go one after the other, in order, as before.
        std::map<std::string, std::vector<std::size_t>> byTarget;
        for (std::size_t i = 0; i < copies.size(); ++i) byTarget[pathToUtf8(copies[i].second)].push_back(i);
        std::vector<const std::vector<std::size_t>*> groups;
        for (const auto& entry : byTarget) groups.push_back(&entry.second);
        std::vector<std::string> failed(groups.size());
        tbb::parallel_for(std::size_t(0), groups.size(), [&](std::size_t g) {
            for (const std::size_t i : *groups[g]) {
                std::error_code copyError;
                if (link) {
                    if (!copyFreshFile(copies[i].first, copies[i].second)) copyError = std::make_error_code(std::errc::io_error);
                } else {
                    fs::copy_file(copies[i].first, copies[i].second, fs::copy_options::overwrite_existing, copyError);
                }
                if (copyError) {
                    failed[g] = pathToUtf8(copies[i].first);
                    return;
                }
            }
        });
        for (const std::string& file : failed) {
            if (!file.empty()) return fail(ErrorCode::CannotWrite, "The texture " + file + " could not be copied.");
        }
        if (link) {
            std::set<std::string> keep;
            for (const auto& copy : copies) keep.insert(pathToUtf8(copy.second.filename()));
            for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
                if (keep.count(pathToUtf8(it->path().filename())) == 0) state->facts.stale.push_back(it->path());
            }
        }
        // Every texture of every material now has its file in the export.
        if (!link) {
            for (const NativeMaterial& m : context.scene.materials) {
                for (const LibraryTexture& t : m.textures) {
                    if (state->textureFile.count(t.hash) == 0 && !t.file.empty()) state->textureFile[t.hash] = "Textures/" + pathToUtf8(t.file.filename());
                }
            }
        }
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<TexturesStep>());

}

}
