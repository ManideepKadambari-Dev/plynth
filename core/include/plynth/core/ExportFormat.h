#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Issues 183 and 184. The file formats an export writes, registry entries like the exporters (Exporter.h): each
// in its own file in core/src/exportformats/ with an ExportFormatRegistrar, so a new format is one new file. The
// Blender side has the entry with the same id in blender/plynth/exporters/. Engine links always use "fbx".
class ExportFormat {
public:
    virtual ~ExportFormat() = default;

    // Stable lower case id, for example "fbx" or "glb".
    virtual std::string_view id() const = 0;
    // Short name for the app, for example "FBX" or "GLB (binary glTF)".
    virtual std::string_view name() const = 0;
    // The file name extension with its dot, for example ".fbx".
    virtual std::string_view extension() const = 0;
    // One plain sentence on what the format is good for.
    virtual std::string_view description() const = 0;
    // True when the textures are always inside the file (glb), so no Textures/ folder is written.
    virtual bool alwaysEmbeds() const = 0;
    // True when the user may put the textures inside the file (fbx).
    virtual bool canEmbed() const = 0;
    // Plain sentences for the export report on what common tools read from a file of this format.
    virtual std::vector<std::string> readerNotes(bool embedded) const = 0;
};

// Adds a format. False, and it is dropped, when its id is taken or not a well formed lower case name.
bool registerExportFormat(std::unique_ptr<ExportFormat> format);

// Registers a format while the program starts.
struct ExportFormatRegistrar {
    explicit ExportFormatRegistrar(std::unique_ptr<ExportFormat> format);
};

// The format with this id. Null when there is none.
const ExportFormat* findExportFormat(std::string_view id);

// Every format, sorted by id.
std::vector<const ExportFormat*> allExportFormats();

inline constexpr std::string_view kFbxFormatId = "fbx";
inline constexpr std::string_view kGlbFormatId = "glb";

// A group's file in a format: the file name with its extension replaced by the format's, so "Flat.fbx" gives
// "Flat.glb" for GLB. A name without an extension gets the format's.
std::string exportFileInFormat(std::string_view file, const ExportFormat& format);

}
