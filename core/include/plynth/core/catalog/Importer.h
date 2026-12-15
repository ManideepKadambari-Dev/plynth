#pragma once

#include "../Status.h"
#include "AssetInfo.h"
#include "ImportFetch.h"
#include "MaterialJobs.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// Importers are registry entries. Each is one route assets come in by: own files, BlenderKit addresses and
// Fab zips (BlenderKit.h and FabZip.h). Each route also has one entry in the Sources window
// (Integrations.h). An importer lives in its own file in
// core/src/catalog/importers/ with an ImporterRegistrar at namespace scope, built into the OBJECT library
// plynth_importers like the detectors, so adding one never means editing existing code.
//
// An importer only decides what Blender should read. The shared steps (staging, the Blender cleanup job,
// info.json, the index, removing the original) are done once for every route by importAsset in AssetImport.h.

using Json = nlohmann::ordered_json;

// What the user handed in: a file or folder on disk, or a web address. Exactly one is set.
struct ImportSource {
    std::filesystem::path file;
    std::string url;
    // The importer's options: its integration's defaults, then what integrations.json saves,
    // then the request's importerOptions on top (optionsForImporter in Integrations.h). Filled by the import
    // before plan is called; an empty object for score and for importers without options.
    Json options = Json::object();
    // True when Plynth guessed where the source is from: the request names no importer, so the best score
    // picked it, and gives no "license" option for this import. An importer then claims no license of its own
    // (Fab gives unknown). Filled by the import and the dry run before plan is called.
    bool guessed = false;
};

// What the user asked for. Empty fields take defaults: the id and name from the file name (for an address
// from the name the fetch reports), no categories (uncategorized), no tags, the importer's license or
// kUnknownLicenseId.
struct ImportRequest {
    ImportSource source;
    std::string id;
    std::string name;
    std::vector<std::string> categories;
    std::vector<std::string> tags;
    std::string license;
    double scale = 1.0;
    int rotateZ = 0;
    // Quarter turns about X and Y in degrees (0, 90, 180 or 270), made before rotateZ, for a model that lies on
    // its back or its side, such as one made with Y up.
    int rotateX = 0;
    int rotateY = 0;
    // Pixels across a material map made by baking; the same limits as kDefaultBakeSize in MaterialJobs.h.
    int bakeSize = kDefaultBakeSize;
    // Bake materials whose nodes use object or generated coordinates over the model's own surface (see AssetJobs.h).
    // False keeps the bake over the material's UV square, with the warning material_approximated.
    bool surfaceBake = true;
    // How the model's normal maps are read (CleanupJob::normal in AssetJobs.h): Auto goes by each image's file
    // name and the material's height map, DirectX flips the green of every one, OpenGl leaves them alone. A model
    // fetched from a store that keeps Blender files is read as OpenGl when this is Auto.
    NormalConvention normal = NormalConvention::Auto;
    std::optional<bool> keepOriginal; // empty: the keepImportedZips setting
    // The importer to use by id; empty picks the one with the highest score (pickImporter).
    // NotFound for an unknown id, InvalidValue "<name> cannot read this." when its score is 0.
    std::string importer;
    // Options for this import only, checked by the importer's integration (Integrations.h) and put on top of
    // the saved ones, for example {"quality": "high"} or {"model": "Chair/FBX/High/Chair.fbx"} for a Fab zip.
    Json importerOptions = Json::object();
    // Issue 167. False (the default): an image a material uses that cannot be found stops the import with
    // images_missing, naming every missing image. Never pink. True ("Import anyway" in the app,
    // --allow-missing-images in the CLI): the import goes on, each missing image's channel gets a neutral value
    // (base colour mid grey 0.5 sRGB, normal flat, every other channel the shader input's own value) and the
    // warning image_missing names the image and the material. Inbox imports never set it.
    bool allowMissingImages = false;
    // Issue 293. True (the default): a model whose words say it hangs from a ceiling, is fixed to a wall or stands
    // (mountKindFromWords) is turned at import when the mount check is sure of its mounting face, unless the request
    // turns it about X or Y itself. False ("--keep-orientation" in the CLI): it is only checked and the turn proposed.
    bool autoMount = true;
};

// What an importer decided.
struct ImportPlan {
    std::filesystem::path file;  // the file Blender reads (may be inside the work folder)
    std::string format;          // a format id from AssetJobs.h
    std::string sourceKind;      // for info.json, for example kSourceLocalFile
    std::string reference;       // for info.json: the original file name or the address
    std::string defaultName;     // used when the request has no name
    std::string license;         // used when the request has none; empty means kUnknownLicenseId
    std::string author;          // who made it, when the source says; empty when unknown
    std::string storeCategory;   // the store's own category, such as "ceiling-light"; empty when it gave none
    // True when the original is a zip file to remove after a successful import (moveToRecycleBin), unless
    // the request or the settings keep it.
    bool originalIsZip = false;
    // Issue 193. Folders where the model's textures may also be: the folder the user picked when the model sits
    // one level below it (Chair/source/chair.fbx beside Chair/textures). Empty otherwise.
    std::vector<std::filesystem::path> searchFolders;
    // A Blender job to run before the cleanup when the source is not a file yet (a store
    // address). file and format are then filled from what it fetched (applyFetch in StoreFetch.h), and so are
    // defaultName, license and reference where the fetch reports them.
    std::optional<ImportFetch> fetch;
    // What the importer chose and why, for "assets import --dry-run" and the app's import check, for example
    // the Fab zip's model variants and the textures taken (FabZip.h). An empty object when there is nothing
    // to say.
    Json details = Json::object();
};

class Importer {
public:
    virtual ~Importer() = default;

    // Stable lower case id, for example "local_file".
    virtual std::string_view id() const = 0;
    // Short name for the app's import screen, for example "Own files".
    virtual std::string_view name() const = 0;
    // One plain sentence on what it takes.
    virtual std::string_view description() const = 0;
    // File endings it reads, lower case with the dot, for file dialogs, for example ".obj". Empty for an
    // importer that takes addresses.
    virtual std::vector<std::string> fileSuffixes() const = 0;
    // How well it handles a source: 0 means not at all, higher wins. The local file importer gives 10 for its
    // endings, so a later importer that recognises a particular kind of zip can win by giving more.
    virtual int score(const ImportSource& source) const = 0;
    // Decides what Blender reads. workFolder is an empty folder of this import, for files it needs to make.
    // InvalidValue with a plain sentence when the source cannot be used after all; out.details may still say
    // what it found. An importer that lets the user pick lists {"models": [{"entry": "..."}...]} there and
    // takes the option "model" with an entry. The front ends offer the pick from that list, whatever the
    // sentence says.
    virtual Status plan(const ImportSource& source, const std::filesystem::path& workFolder,
                        ImportPlan& out) const = 0;
};

// Adds an importer. Returns false and drops it when its id is taken or not a well formed lower case name.
bool registerImporter(std::unique_ptr<Importer> importer);

// Registers an importer while the program starts, for example
// const ImporterRegistrar registrar(std::make_unique<LocalFileImporter>());
struct ImporterRegistrar {
    explicit ImporterRegistrar(std::unique_ptr<Importer> importer);
};

// The importer with this id. Null when there is none.
const Importer* findImporter(std::string_view id);

// Every importer, sorted by id.
std::vector<const Importer*> allImporters();

// The importer with the highest score for a source; ties go to the lower id. Null when every score is 0.
const Importer* pickImporter(const ImportSource& source);

// Every file ending some importer reads, sorted, without repeats.
std::vector<std::string> importableSuffixes();

// The local file importer (id "local_file", name "Own files"), core/src/catalog/importers/LocalFileImporter.cpp:
// - endings .blend, .fbx, .obj, .gltf, .glb and .zip, any letter case, score 10
// - a folder scores 10 when it holds a model file (.blend, .fbx, .obj, .gltf, .glb) directly in it or one
//   folder down; the plan picks one with the zip preference of AssetJobs.h and Blender reads it in place;
//   two of the best kind is InvalidValue naming them
// - format from the ending (.glb is "gltf"), source kind kSourceLocalFile, reference the file or folder name,
//   default name from the stem (catalogNameFromStem), no license, originalIsZip for .zip
// - an .obj next to its .mtl and textures is read in place, so its relative texture paths work
inline constexpr std::string_view kLocalFileImporterId = "local_file";

}
