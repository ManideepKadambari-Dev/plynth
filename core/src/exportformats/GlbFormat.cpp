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
    std::vector<std::string> readerNotes(bool) const override
    {
        return {"The textures are inside each GLB file, so one file holds everything."};
    }
};

const ExportFormatRegistrar registrar(std::make_unique<GlbFormat>());

}

}
