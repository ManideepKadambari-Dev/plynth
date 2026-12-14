#pragma once

#include "../Blender.h"
#include "../BlenderJob.h"
#include "../Status.h"
#include "ImportFetch.h"
#include "Importer.h"
#include "MaterialImporter.h"

#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>

namespace plynth {

// Running the fetch job of ImportFetch.h and handing what it brought to the cleanup.
//
// Every fetch task, whatever the store, writes into params.output_folder and reports the same output
// (schema/blender-result.schema.json "fetchOutput"):
//   {"file": "Wooden_chair_2K.blend", "format": "blend", "kind": "model", "name": "Wooden chair" or null,
//    "author": "Some Author" or null, "license": "royalty_free" or null,
//    "reference": "https://www.blendkit.com/asset-gallery-detail/<id>/" or null, "material": null}
// file is relative to output_folder. format is a cleanup_asset format (AssetJobs.h) for a model and a worker
// material source (MaterialImporter.h) for a material; both are "blend" for BlenderKit. license is a license
// id of the catalogs or null when the store's license is not known. material names the material inside file
// for a material fetch, null otherwise.
//
// In the imports: importAsset and importMaterial run the plan's fetch, when it has one, after the importer's
// plan and before the cleanup job, in the work folder of the import, with progress in the Blender stage, and
// then call applyFetch. The two jobs share job.json, result.json and blender.log in that folder, one after the
// other. A failed fetch keeps the work folder like a failed cleanup. Its log holds only the steps of
// ImportFetch::steps, never what Blender or an add-on printed.
//
// A fetch task's failure is a fixed sentence, to which it may add the add-on's version (digits, dots and
// hyphens). It
// never puts an add-on's output, log text, exception text or other values into a result, at most an
// exception's type name, also for a failure it did not expect.
// A refusal by applyFetch is not Blender's failure, so the work folder is removed.
//
// The user's files are kept safe by code, for every store:
// - One fetch at a time for the signed in Windows user, across the app, the CLI and every library (a named
//   mutex). A second fetch waits. Waiting does not count toward the timeout and a stop ends it as Cancelled.
// - The fetch folder: the one chooseFetchFolder picks. It is Plynth's own, labelled low integrity
//   (makeLowIntegrityFolder) and kept between fetches, so a store's helper keeps one program path and one
//   machine id; only the last resort folder of rule 4 is removed after every fetch. At most
//   kMaxFetchFolderBytes in UTF-8, because the helper fails on long paths. With the
//   mutex held, each fetch first empties it except kFetchKeptFolder, and in that folder removes the logs;
//   it does the same after the job, once every process of the job has ended. Nothing in it is followed
//   through a link and it is never named in a message.
// - Blender runs inside that folder at low integrity: the job, its result, its log and output_folder are
//   there, and core moves output_folder to workFolder/kFetchOutputFolder after a good end. So neither
//   Blender, its add-ons, nor a helper program they start can write the user's files, folders or registry,
//   whatever their code does. Blender's own start may then fail to write its caches, which is fine.
// - The guard (blender/guard/startup/plynth_fetch_guard.py) loads before the user's add-ons and cannot be
//   taken out again. In that Blender, Python can create, change, rename, link or delete files only inside
//   the fetch folder, cannot write the registry or end other programs, starts no program from outside the
//   fetch folder and cannot save preferences or install extensions. A refused write raises PermissionError.
//   A task refuses to run without it.
// - Not covered, and so told to the user: what a store's server sends (the helper unpacks and writes what it
//   is given, inside what low integrity allows), a program on the PC that finds the helper's port while a
//   download runs, and places Windows lets every low integrity program write (LocalLow and the like).
inline constexpr std::string_view kFetchFolderVariable = "PLYNTH_FETCH_FOLDER";
inline constexpr std::string_view kFetchKeptFolder = "client";
inline constexpr std::size_t kMaxFetchFolderBytes = 95;

// The fetch folder Plynth picks by itself (issue 29), the first of these that is at most kMaxFetchFolderBytes:
//   1. kFetchFolderVariable when set (a longer one is CannotWrite, naming the variable; nothing else is tried)
//   2. %LOCALAPPDATA%/Plynth/fetch
//   3. the same folder by its short 8.3 path, when Windows has one for it
//   4. %SystemDrive%/PlynthFetch/<the first 8 hex digits of the FNV hash of the user's SID>, made with access
//      for this user only
// When none fits: CannotWrite "The folder for store downloads would need a path of at most 95 characters. Set
// PLYNTH_FETCH_FOLDER to a short folder, for example C:/PlynthFetch." chooseFetchFolder only picks and makes
// nothing. runImportFetch makes and labels the folder as the rules above say, gives the same sentence when the
// folder of rule 4 cannot be made, and removes that folder with everything in it after every fetch, and
// PlynthFetch too when it is then empty. used tells the front end which rule gave it, for the setup check's
// detail line.
struct FetchFolderChoice {
    Status status;
    std::filesystem::path folder;
    int used = 0; // 1 to 4 as above; 0 on failure
};

FetchFolderChoice chooseFetchFolder();

struct FetchOutput {
    BlenderResultHeader header;
    std::string file;      // relative to the fetch's output folder
    std::string format;
    std::string kind;      // kFetchKindModel or kFetchKindMaterial
    std::string name;      // empty when the store gave none
    std::string author;
    std::string license;   // a license id, or empty
    std::string reference; // the item's page address or the store's id for it, or empty
    std::string material;  // material fetches only
    std::string category;  // the store's category of the item, such as "ceiling-light", or empty
};

// Reads and checks a fetch result. BadFile when a field is missing, kind is unknown, or file is absolute or
// leaves the output folder. When ok is false the header holds the worker's error code and message.
FetchOutput readFetchResult(const Json& result, std::string_view task, std::string_view jobId);

struct FetchRun {
    // Ok when the file is there. BlenderFailed with the worker's message and errorCode when the task failed
    // (BlenderKit.h lists its codes), BlenderFailed when the reported file does not exist or the timeout
    // passed, Cancelled on stop.
    Status status;
    std::string errorCode;
    FetchOutput output;
    std::filesystem::path file; // absolute: the output folder / output.file
};

// Runs a fetch: takes the mutex, empties and labels the fetch folder, writes the job there with output_folder
// and private_folder inside it, and runs it with runBlenderJob with factory startup off, base's scripts
// folder, fetch.timeout, fetch.steps and privateFolder. Always with --background and --disable-autoexec.
// After a good end moves output_folder to workFolder/kFetchOutputFolder and writes the rebuilt log there.
// Empties the fetch folder and gives the mutex back on every end. Blocks.
FetchRun runImportFetch(const ImportFetch& fetch, const std::filesystem::path& blender,
                        const BlenderRunOptions& base, const std::filesystem::path& workFolder,
                        const std::function<void(const BlenderProgress&)>& onProgress = {},
                        std::stop_token stop = {});

// Puts what a fetch brought into an asset plan: file, format, and defaultName, license and reference where
// the plan has none. InvalidValue when the fetched kind is not the plan's expected kind, for example "This
// BlenderKit item is a material. Import it in the Materials window or with plynth materials import."
// The BlenderKit task itself already fails such an item with wrong_asset_kind and the same sentence
// (BlenderFailed); this check is for a task that reports the other kind as a success.
Status applyFetch(const FetchRun& run, const ImportFetch& fetch, ImportPlan& plan);

// The same for a material plan: path, workerSource from format, blendMaterial from material, and the
// defaults. The asset sentence is "This BlenderKit item is a model. Import it in the Assets window or with
// plynth assets import."
Status applyFetch(const FetchRun& run, const ImportFetch& fetch, MaterialImportPlan& plan);

}
