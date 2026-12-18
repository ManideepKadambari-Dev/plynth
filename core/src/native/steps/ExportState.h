#pragma once

#include "plynth/core/BuildJob.h"
#include "plynth/core/ExportGroups.h"
#include "plynth/core/ExportJob.h"
#include "plynth/core/Kit.h"
#include "plynth/core/Library.h"
#include "plynth/core/native/NativeKit.h"
#include "plynth/core/native/LinkBundle.h"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

// What runNativeExport gives the Export steps that write files (textures, write_glb, link_bundle), since a step is
// given only the context. Set for the thread that runs the steps; absent when the steps run by themselves.
namespace plynth::nativeexport {

struct State {
    bool link = false;                      // an engine link's output folder, not a plain export
    bool embedTextures = false;
    bool lods = false;
    std::filesystem::path staging;          // where new files are written first
    std::filesystem::path outputRoot;       // the folder the files end up in
    std::vector<ExportGroup> groups;        // plain export: the files to write
    std::optional<LibraryPaths> library;
    std::vector<std::string> sentHashes;    // link: what the last good send held
    LinkBundleSettings bundleSettings;
    std::vector<BuildStepTime> steps;       // the steps done so far, for the link bundle
    std::optional<ModularKit> kit;          // link: the kit to put in the scene (NativeKit.h); empty for none
    NativeKitOptions kitOptions;
    std::string projectName;

    // Results.
    std::vector<ExportFileOutput> files;
    std::vector<std::string> emptyGroups;
    std::map<std::string, std::string> textureFile; // texture hash to its file inside the export folder, "Textures/x.png"
    int textureCount = 0;
    std::filesystem::path linkBundleFile;   // final place of <Stem>_link.json
    std::string partsFileName;             // <Stem>_parts.json when the building places library assets, else empty
    long long partsPlacements = 0;
    std::string libraryManifestName;        // <Stem>_library.json when the building uses library assets, else empty
    int libraryMade = 0;                    // library assets whose cache folder this send wrote
    int libraryReused = 0;                  // library assets whose cache folder was already right
    int meshesWritten = 0;
    int meshesKept = 0;
    bool kitWritten = false;                // the kit is in the scene and its layout is in staging
    std::vector<std::string> kitMerged;     // pieces whose placements joined the shell's meshes
    std::string kitFile;                    // <Stem>_Kit.fbx, the name the layout gives the kit; no such file is written
    std::string kitLayoutName;
    int kitPieces = 0;
    int kitPlacements = 0;
    long long kitTriangles = 0;
    long long objects = 0;
    long long triangles = 0;
};

inline thread_local State* g_state = nullptr;

// Makes a state the current one for this thread while it lives.
class Scope {
public:
    explicit Scope(State& state) : previous_(g_state) { g_state = &state; }
    ~Scope() { g_state = previous_; }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    State* previous_;
};

}
