#include "ExportState.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/LinkBundle.h"
#include "plynth/core/native/NativeBuild.h"
#include "plynth/core/native/NativeLibrarySend.h"
#include "plynth/core/native/NativeOpenings.h"
#include "plynth/core/native/NativeParts.h"

#include <set>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// Writes the Plynth Link bundle of a link: the mesh files in the output folder's Meshes folder, which stay between
// sends, and <Stem>_link.json next to the assembly. Nothing for a plain export.
class LinkBundleStep : public NativeStep {
public:
    std::string_view id() const override { return "link_bundle"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 850; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (!state || !state->link) return {};
        const NativeScene& scene = context.scene;
        const LibraryPaths* library = state->library ? &*state->library : nullptr;
        // The plugin builds under the building's own content folder; the library goes beside it.
        LinkBundleSettings settings = state->bundleSettings;
        if (settings.contentRoot == LinkBundleSettings{}.contentRoot && !scene.building.empty()) {
            settings.contentRoot += "/" + scene.building;
        }
        LinkBundleMade made = makeLinkBundle(scene, state->outputRoot, library, state->sentHashes, settings);
        if (!made.status.ok()) return made.status;
        state->meshesWritten = made.written;
        state->meshesKept = made.kept;
        made.bundle.steps = state->steps;
        for (const NativeInstance& inst : scene.instances) {
            ++state->objects;
            state->triangles += meshTriangles(scene.meshes[inst.mesh]);
        }

        // Mesh files of meshes that are gone are removed; the bundle lists the ones in use.
        std::set<std::string> keep;
        for (const LinkBundleMesh& m : made.bundle.meshes) {
            if (!m.library) keep.insert(pathToUtf8(m.file.filename()));
        }
        std::error_code ec;
        const fs::path meshes = state->outputRoot / pathFromUtf8(kLinkMeshesFolder);
        for (fs::directory_iterator it(meshes, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->path().extension() == ".glb" && keep.count(pathToUtf8(it->path().filename())) == 0) {
                std::error_code removed;
                fs::remove(it->path(), removed);
            }
        }

        const std::string name = scene.building + std::string(kLinkBundleSuffix);
        if (const Status written = writeLinkBundle(state->staging / pathFromUtf8(name), made.bundle); !written.ok()) return written;
        state->linkBundleFile = state->outputRoot / pathFromUtf8(name);

        // The door leaves and window sashes that swing, as the file the Unreal link reads them from.
        if (const NativeOpeningsOutcome openings = writeNativeOpenings(scene, made.bundle, state->staging, scene.building, state->openingsGlass); !openings.status.ok()) {
            return openings.status;
        }

        // The parts file: the kind and the places of every library asset, which the Unreal link reads.
        const NativePartsOutcome parts = writeNativeParts(scene, made.bundle, state->staging, scene.building);
        if (!parts.status.ok()) return parts.status;
        state->partsFileName = parts.fileName;
        state->partsPlacements = parts.placements;

        // The library manifest of the building's library assets, from the scene, with no Blender.
        if (library) {
            const NativeLibraryOutcome sent = writeNativeLibrary(scene, made.bundle, *library, state->staging, scene.building);
            if (!sent.status.ok()) return sent.status;
            state->libraryManifestName = sent.manifestName;
            state->libraryMade = sent.made;
            state->libraryReused = sent.reused;
        }
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<LinkBundleStep>());

}

}
