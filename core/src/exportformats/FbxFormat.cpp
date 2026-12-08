#include "plynth/core/ExportFormat.h"

namespace plynth {

namespace {

// FBX: the format every engine link uses, with the textures beside the file or inside it.
class FbxFormat final : public ExportFormat {
public:
    std::string_view id() const override { return kFbxFormatId; }
    std::string_view name() const override { return "FBX"; }
    std::string_view extension() const override { return ".fbx"; }
    std::string_view description() const override { return "FBX files for game engines and 3D programs."; }
    bool alwaysEmbeds() const override { return false; }
    bool canEmbed() const override { return true; }

    // What common tools read from an FBX file, with or without its textures inside.
    std::vector<std::string> readerNotes(bool embedded) const override
    {
        if (embedded) return {"The textures are inside each FBX file, so one file holds everything."};
        return {"The textures are in the Textures folder beside the FBX files. Keep them together when you move the export."};
    }
};

const ExportFormatRegistrar registrar(std::make_unique<FbxFormat>());

}

}
