#include "ExportState.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/NativeBuild.h"

#include <algorithm>
#include <oneapi/tbb/parallel_for.h>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// Copies each texture of the scene into the export's Textures folder as it is, once by content hash. A link's output
// folder belongs to Plynth, so there the textures are hard linked (copied when that fails) and the scene keeps pointing
// at the library's own files; the materials file then names files that exist beside it.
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
        const fs::path folder = state->staging / "Textures";
        std::error_code ec;
        std::map<std::string, std::string> nameOfHash;
        std::map<std::string, int> used;
        std::vector<std::pair<fs::path, fs::path>> copies;
        for (NativeMaterial& m : context.scene.materials) {
            for (LibraryTexture& t : m.textures) {
                if (t.file.empty()) continue;
                const auto found = nameOfHash.find(t.hash);
                if (found != nameOfHash.end() && !t.hash.empty()) {
                    if (!link) t.file = folder / pathFromUtf8(found->second);
                    continue;
                }
                if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The export was stopped.");
                fs::create_directories(folder, ec);
                std::string name = pathToUtf8(t.file.filename());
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
                // A user's export folder always gets a real copy; only a link's own folder gets hard links.
                std::error_code copyError;
                if (link) {
                    std::error_code same;
                    if (fs::equivalent(copies[i].first, copies[i].second, same) && !same) continue;
                    fs::remove(copies[i].second, same);
                    fs::create_hard_link(copies[i].first, copies[i].second, copyError);
                    if (!copyError) continue;
                    copyError.clear();
                }
                fs::copy_file(copies[i].first, copies[i].second, fs::copy_options::overwrite_existing, copyError);
                if (copyError) {
                    failed[g] = pathToUtf8(copies[i].first);
                    return;
                }
            }
        });
        for (const std::string& file : failed) {
            if (!file.empty()) return fail(ErrorCode::CannotWrite, "The texture " + file + " could not be copied.");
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
