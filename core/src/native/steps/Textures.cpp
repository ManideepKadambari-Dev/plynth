#include "ExportState.h"

#include "../FileCopy.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/NativeBuild.h"

#include <algorithm>
#include <set>
#include <oneapi/tbb/parallel_for.h>

namespace plynth {

namespace fs = std::filesystem;

namespace {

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
                if (keep.count(pathToUtf8(it->path().filename())) == 0) {
                    std::error_code removed;
                    fs::remove(it->path(), removed);
                }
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
