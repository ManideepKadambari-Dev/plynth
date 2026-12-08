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
        std::vector<std::string> notes;
        if (embedded) {
            notes.push_back("The textures are inside each FBX file, so one file holds everything. Blender and Unreal Engine "
                            "take them out when they import the file.");
        } else {
            notes.push_back("The textures are in the Textures folder beside the FBX files. Keep them together when you move "
                            "the export.");
        }
        notes.push_back("Blender, Unreal Engine and most 3D programs read the base colour, normal map, opacity and glow of "
                        "each material from the file.");
        notes.push_back("FBX has no standard place for roughness and metallic maps. Blender reads them back from the file; "
                        "other tools may not, so the materials file beside the export lists every map and value.");
        return notes;
    }
};

const ExportFormatRegistrar registrar(std::make_unique<FbxFormat>());

}

}
