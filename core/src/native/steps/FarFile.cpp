#include "FarFile.h"

#include "ExportState.h"
#include "GlbPictures.h"
#include "Pictures.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/NativeFarBake.h"

#include <cstdint>
#include <string_view>

namespace plynth::nativeexport {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kFarEnding = "_Far";

// Saves a baked picture, whose bytes are red, green and blue, as a PNG.
bool save(const fs::path& file, const NativeFarImage& image)
{
    cv::Mat picture(image.size, image.size, CV_8UC3);
    for (int y = 0; y < image.size; ++y) {
        const std::uint8_t* from = image.rgb.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(image.size) * 3;
        std::uint8_t* to = picture.ptr<std::uint8_t>(y);
        for (int x = 0; x < image.size; ++x) {
            to[x * 3] = from[x * 3 + 2];
            to[x * 3 + 1] = from[x * 3 + 1];
            to[x * 3 + 2] = from[x * 3];
        }
    }
    return nativepictures::writePicture(file, picture);
}

// The triangles the far version is made from: the building without its rooms, its items and its site.
long long sourceTriangles(const NativeScene& scene)
{
    long long total = 0;
    for (const NativeInstance& inst : scene.instances) {
        const bool source = !inst.kind.empty() && inst.kind != "item" && inst.kind != "site" && inst.kind != "far";
        if (source && !inst.interior && inst.mesh < scene.meshes.size()) total += meshTriangles(scene.meshes[inst.mesh]);
    }
    return total;
}

}

Status writeFarFile(NativeBuildContext& context, State& state)
{
    if (!state.write) return {};
    NativeScene& scene = context.scene;
    const NativeExportShaping& shaping = context.shaping;
    const std::size_t instances = scene.instances.size();
    const std::size_t meshes = scene.meshes.size();
    ExportFarOutput output;
    output.sourceTriangles = sourceTriangles(scene);
    NativeFarBake bake;
    output.triangles = makeNativeFarMesh(scene, context.input != nullptr ? context.input->plan : nullptr, shaping, &bake);
    if (scene.instances.size() == instances) return {};
    NativeScene far;
    far.building = scene.building;
    far.floors = scene.floors;
    far.instances.push_back(scene.instances.back());
    far.meshes.push_back(scene.meshes[far.instances[0].mesh]);
    far.instances[0].mesh = 0;
    scene.instances.resize(instances);
    scene.meshes.resize(meshes);
    if (!bake.done) {
        state.notes.push_back("The far version was left out because its picture could not be made" +
                              (bake.warning.empty() ? std::string(".") : ": " + bake.warning + "."));
        return {};
    }

    NativeMesh& mesh = far.meshes[0];
    mesh.name = shaping.stem + std::string(kFarEnding);
    const fs::path folder = state.staging / "Textures";
    std::error_code ec;
    fs::create_directories(folder, ec);
    output.texture = farColourFileName(shaping.stem);
    const fs::path colour = folder / pathFromUtf8(output.texture);
    const fs::path glow = folder / pathFromUtf8(farGlowFileName(shaping.stem));
    if (!save(colour, bake.colour)) return fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(colour) + " could not be written.");
    if (bake.hasGlow && !save(glow, bake.glow)) return fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(glow) + " could not be written.");

    NativeMaterial material;
    material.key = bake.material;
    material.slot = bake.material;
    material.roughness = 0.9f;
    material.metallic = 0.0f;
    LibraryTexture picture;
    picture.file = colour;
    picture.role = "base_color";
    picture.colourSpace = "srgb";
    picture.width = bake.colour.size;
    picture.height = bake.colour.size;
    material.textures.push_back(std::move(picture));
    far.materials.push_back(std::move(material));

    output.file = shaping.stem + std::string(kFarEnding) + ".glb";
    output.textureSize = bake.colour.size;
    output.distance = shaping.farBudget.distance;
    if (const Status written = nativeglb::writePlainGlb(far, state.staging / pathFromUtf8(output.file), GlbWriteOptions{}, state); !written.ok()) return written;
    state.plainFar = std::move(output);
    return {};
}

}
