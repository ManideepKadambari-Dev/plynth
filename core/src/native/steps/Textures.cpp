#include "ExportState.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/NativeBuild.h"

#include <algorithm>
#include <oneapi/tbb/parallel_for.h>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// Copies each texture of the scene into the export's Textures folder as it is, once by content hash. A link keeps
// pointing at the library's own files instead.
class TexturesStep : public NativeStep {
public:
    std::string_view id() const override { return "textures"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 300; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || state->link) return {};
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
                    t.file = folder / pathFromUtf8(found->second);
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
                t.file = target;
                ++state->textureCount;
            }
        }
        // The files are copied side by side; the first failure is the one reported.
        std::vector<std::string> failed(copies.size());
        tbb::parallel_for(std::size_t(0), copies.size(), [&](std::size_t i) {
            std::error_code copyError;
            fs::copy_file(copies[i].first, copies[i].second, fs::copy_options::overwrite_existing, copyError);
            if (copyError) failed[i] = pathToUtf8(copies[i].first);
        });
        for (const std::string& file : failed) {
            if (!file.empty()) return fail(ErrorCode::CannotWrite, "The texture " + file + " could not be copied.");
        }
        // Every texture of every material now has its file in the export.
        for (const NativeMaterial& m : context.scene.materials) {
            for (const LibraryTexture& t : m.textures) {
                if (state->textureFile.count(t.hash) == 0 && !t.file.empty()) state->textureFile[t.hash] = "Textures/" + pathToUtf8(t.file.filename());
            }
        }
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<TexturesStep>());

}

}
