#include "plynth/core/ExportFormat.h"

namespace plynth {

namespace {

// GLB: binary glTF with its textures always inside the file.
class GlbFormat final : public ExportFormat {
public:
    std::string_view id() const override { return kGlbFormatId; }
    std::string_view name() const override { return "GLB (binary glTF)"; }
    std::string_view extension() const override { return ".glb"; }
    std::string_view description() const override { return "One GLB file per group with its textures inside, for web viewers and engines that read glTF."; }
    bool alwaysEmbeds() const override { return true; }
    bool canEmbed() const override { return true; }

    // What common tools read from a GLB file.
    std::vector<std::string> readerNotes(bool embedded) const override
    {
        return {embedded ? "The textures are inside each GLB file, so one file holds everything."
                         : "The textures are in the Textures folder beside the GLB files, so keep them together.",
                "glTF viewers, Blender, Godot and web engines read the base colour, metallic and roughness, occlusion, normal "
                "map, glow and opacity of each material from the file.",
                "Glass made with transmission uses the glTF transmission extension; a viewer without it shows the glass by "
                "its opacity."};
    }
};

const ExportFormatRegistrar registrar(std::make_unique<GlbFormat>());

}

}
