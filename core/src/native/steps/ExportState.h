#pragma once

#include "ExportFacts.h"

#include "plynth/core/BuildJob.h"
#include "plynth/core/ExportGroups.h"
#include "plynth/core/ExportJob.h"
#include "plynth/core/Kit.h"
#include "plynth/core/Library.h"
#include "plynth/core/PartSlots.h"
#include "plynth/core/Project.h"
#include "plynth/core/native/NativeBudget.h"
#include "plynth/core/native/NativeKit.h"
#include "plynth/core/native/NativeMesh.h"
#include "plynth/core/native/LinkBundle.h"
#include "plynth/core/native/NativeOpenings.h"

#include "FarBake.h"

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

// What runExport gives the Export steps that write files (textures, write_glb, link_bundle), since a step is
// given only the context. Set for the thread that runs the steps; absent when the steps run by themselves.
namespace plynth::nativeexport {

// What the marks of the building's glass are worked out from: the middle of the building and the order of its rooms.
struct GlassFrame {
    std::array<double, 3> middle{};
    std::vector<std::string> rooms;
};

struct State {
    bool link = false;                      // an engine link's output folder, not a plain export
    bool write = true;                      // false for a run that only checks: no picture is made
    ExportBudget budget;                    // the project's budget, for the texture size limits
    ExportShaping shaping;                  // what the engine link asks of the meshes, with the project's quality target
    bool embedTextures = false;
    bool lods = false;
    bool packOrm = false;                   // occlusion, roughness and metallic maps of a material in one image
    bool removeHiddenFaces = false;         // the faces nobody can see go (HiddenFaces.h)
    bool splitInterior = false;             // rooms as separate meshes (shaping or the project's shared export options)
    bool interiorFloors = false;            // the inside of a tall building is told apart by floor (InteriorFloors.h)
    bool exteriorOnly = false;              // also the outside only version
    bool shellOnly = false;                 // nothing but the outside (ShellOnly.h)
    bool atlas = false;                     // small library parts share atlas pages
    bool trimSheet = false;                 // trims share trim sheets
    bool bakeWear = false;                  // a baked wear colour layer on every mesh
    bool fakeInteriors = false;             // room pictures for the windows; false for a run that only checks
    std::string interiorsFolder;            // pictures to use in place of the building's own rooms, else empty
    int interiorsCell = 1024;               // the side of one room picture, in pixels
    std::filesystem::path staging;          // where new files are written first
    std::filesystem::path work;             // build/export_work, for pictures made on the way
    std::filesystem::path outputRoot;       // the folder the files end up in
    std::vector<ExportGroup> groups;        // plain export: the files to write
    std::optional<LibraryPaths> library;
    std::vector<std::string> sentHashes;    // link: what the last good send held
    LinkBundleSettings bundleSettings;
    std::vector<BuildStepTime> steps;       // the steps done so far, for the link bundle
    std::optional<ModularKit> kit;          // link: the kit to put in the scene (NativeKit.h); empty for none
    NativeKitOptions kitOptions;
    std::filesystem::path sentLightmaps;    // a live change: the light map layouts the last send kept
    std::optional<GlassFrame> wholeGlass;   // the frame of the whole building, for a scene that holds only a part of it
    std::string projectName;
    const Project* built = nullptr;         // the project with the plan of the last build, for the part slots; null when unknown
    const BuildPlan* builtPlan = nullptr;   // that project's plan without library assets, for the part slots

    // Results.
    std::vector<UsedPartSlot> partSlots;    // the slots of single wall faces and parts
    std::vector<PartSlot> partInfo;         // what each of them stands for
    std::vector<std::string> notes;         // plain sentences for the report, such as a picture that could not be read
    std::map<std::string, NativeTextureSource> textureSources; // texture hash to what a size limit found, only with a limit set
    std::map<std::string, std::string> partKindOfMaterial; // material key to the kind of part its pictures stream as
    long long hiddenFaces = 0;              // faces nobody can see that went, for every placement
    long long hiddenTriangles = 0;          // their triangles
    std::vector<std::array<Float3, 3>> hiddenWalls; // the ones that went from walls, in the world
    std::vector<ExportFileOutput> files;
    std::vector<std::string> emptyGroups;
    std::map<std::string, std::string> textureFile; // texture hash to its file inside the export folder, "Textures/x.png"
    int textureCount = 0;
    std::vector<NativeMaterial> glbMaterials; // plain export: the scene's materials with the pictures a GLB holds, in the same order
    std::optional<ExportFarOutput> plainFar; // plain export: the far version's own file, <Stem>_Far.glb
    bool picturesBeside = false;            // plain export: the pictures of a file were too big to go inside it
    std::filesystem::path linkBundleFile;   // final place of <Stem>_link.json
    std::string partsFileName;             // <Stem>_parts.json when the building places library assets, else empty
    long long partsPlacements = 0;
    std::string libraryManifestName;        // <Stem>_library.json when the building uses library assets, else empty
    int libraryMade = 0;                    // library assets whose cache folder this send wrote
    int libraryReused = 0;                  // library assets whose cache folder was already right
    std::optional<ExportInteriorSplit> interiorSplit; // how the faces were told inside from outside; set when asked for
    std::optional<ExportInteriors> interiors; // the room pictures made, file as its name; set when asked for
    bool wantsRoomColour = false; // the colour of the rooms is needed, but no pictures of them
    std::optional<std::array<float, 3>> roomColour; // the mean linear colour of the rooms, from pictures of them
    std::optional<ExportShellOnly> shell;   // what a shell only export left out and closed; set when asked for
    std::optional<NativeMesh> exteriorMesh; // the outside only version's mesh, in world coordinates; written by exterior_only
    std::string exteriorFileName;           // <Stem>_Exterior.glb, once written
    std::string exteriorDataName;           // <stem>_exterior.json, once written
    long long exteriorTriangles = 0;
    long long exteriorBackPlanes = 0;
    std::map<std::string, long long> ormSourcePixels; // packed picture hash to the pixels of the separate maps it holds
    int packedOrm = 0;                      // materials whose maps were packed into one ORM image
    long long ormSavedBytes = 0;            // texture memory the packed images save in an engine
    Json sheets = Json::object();           // what the atlas, trim sheets and baked wear did, by "atlas", "trim_sheet", "bake_wear"
    std::optional<ExportFarOutput> farOutput; // link: the far version with its picture, when one was made
    std::optional<nativefar::RoomTable> windowRooms; // link: the rooms the windows light, found before the kit takes the floors
    std::optional<GlassFrame> glassFrame;   // link: what the glass was marked by
    NativeOpeningsGlass openingsGlass;      // link: the still copies of the leaves whose glass is in the building's glass mesh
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
    ExportFacts facts;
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
