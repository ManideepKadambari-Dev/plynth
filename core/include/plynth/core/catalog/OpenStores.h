#pragma once

#include "../Status.h"
#include "ImportFetch.h"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// One click import of CC0 materials from Poly Haven and ambientCG, through the public download services
// those two sites document for programs. Unlike BlenderKit, no Blender add-on and no sign in are involved:
// core asks the service for the item, downloads the texture files into the import's work folder and hands
// that folder (or zip) to the same texture set cleanup as any own files. Both sites publish their materials
// under CC0, so the material gets license "cc0" and the source and author are kept in info.json.
// Nothing downloaded is bundled or put in packs (kSourcePolyHaven and kSourceAmbientCg are store sources),
// and no private or undocumented endpoint is used.
//
// Poly Haven (https://api.polyhaven.com, documented at https://github.com/Poly-Haven/Public-API):
//   GET /info/<slug>   {"name": "Rock Ground", "type": 1, "authors": {"Rob Tuytel": "All"},
//                       "categories": ["rock", "ground"], "tags": ["rocky", "forest floor"], ...}
//                      type is 0 for a HDRI, 1 for a texture (a material) and 2 for a model
//   GET /files/<slug>  {"Diffuse": {"1k": {"jpg": {"url": "https://dl.polyhaven.org/...", "size": 1, "md5": "x"},
//                       "png": {...}}, "2k": {...}}, "nor_gl": {...}, "nor_dx": {...}, "Rough": {...},
//                       "Metal": {...}, "AO": {...}, "Displacement": {...}, "arm": {...}, "blend": {...}}
//                      Map keys read: Diffuse, nor_gl (else nor_dx), Rough, Metal, AO. The rest is left out.
// ambientCG (https://ambientcg.com/api/v2/full_json, documented at https://docs.ambientcg.com/api/v2/full_json/):
//   GET /api/v2/full_json?id=<assetId>&type=Material&include=downloadData,tagData
//     {"numberOfResults": 1, "foundAssets": [{"assetId": "Rock030", "dataType": "Material",
//       "tags": ["rock", "stone"], "downloadFolders": {"default": {"downloadFiletypeCategories": {"zip":
//       {"downloads": [{"fileName": "Rock030_2K-JPG.zip", "attribute": "2K-JPG",
//                       "downloadLink": "https://ambientcg.com/get?file=Rock030_2K-JPG.zip", "size": 1}]}}}}}]}
// Both services ask programs to name themselves; the request carries the User-Agent "Plynth".
//
// Registry entries, one file each in core/src/catalog/material_importers/:
//   PolyHavenMaterialImporter.cpp   importer and integration kPolyHavenImporterId
//   AmbientCgMaterialImporter.cpp   importer and integration kAmbientCgImporterId
// Each takes addresses only (no file endings): score 30 for an address it accepts, 0 for anything else.

inline constexpr std::string_view kPolyHavenImporterId = "polyhaven";
inline constexpr std::string_view kAmbientCgImporterId = "ambientcg";
inline constexpr std::string_view kSourcePolyHaven = "polyhaven";
inline constexpr std::string_view kSourceAmbientCg = "ambientcg";
inline constexpr std::string_view kPolyHavenSite = "https://polyhaven.com/";
inline constexpr std::string_view kAmbientCgSite = "https://ambientcg.com/";
inline constexpr std::string_view kCc0LicenseId = "cc0";

// The most one answer of a service and one download may hold, bytes.
inline constexpr long long kMaxOpenStoreAnswerBytes = 8LL * 1024 * 1024;
inline constexpr long long kMaxOpenStoreFileBytes = 400LL * 1024 * 1024;

// What an address names.
struct OpenStoreAddress {
    Status status;  // InvalidValue with a plain sentence when the text is not an address of that site
    std::string id; // a Poly Haven slug (lower case) or an ambientCG asset id (as written)
};

// Reads the item from what the user pasted, after trimming spaces:
// - Poly Haven: https://polyhaven.com/a/<slug> (also www, an http scheme, a query or a last slash), or
//   "polyhaven:<slug>". A slug is lower case letters, digits and "_", at most 64.
// - ambientCG: https://ambientcg.com/view?id=<assetId> (also www), or "ambientcg:<assetId>". An id is letters
//   and digits, at most 64.
// Another site "This is not a Poly Haven address." / "This is not an ambientCG address."; a right site without
// an item "The address does not name one Poly Haven item. Copy it from the item's page."
OpenStoreAddress parsePolyHavenAddress(std::string_view text);
OpenStoreAddress parseAmbientCgAddress(std::string_view text);

// The options of both integrations, saved in integrations.json (Integrations.h):
//   "resolution": 1k, 2k, 4k or 8k, default "2k". When a map or zip is not there in that size, the largest
//                 smaller one is taken, else the smallest larger one.
// InvalidValue naming the option for an unknown key or a bad value.
struct OpenStoreOptions {
    std::string resolution = "2k";
};
bool isOpenStoreResolution(std::string_view resolution);
Status openStoreOptionsFromJson(const Json& json, OpenStoreOptions& out);

// The two ways core reaches a service: the text of an address, and an address into a file. The default goes
// through WinHTTP (core/src/update/Http.h) to the hosts of openStoreHosts only, with the User-Agent
// "Plynth", at most five redirects. A test installs its own and no network is touched.
struct OpenStoreTransport {
    std::function<Status(const std::string& url, std::string& body)> getText;
    std::function<Status(const std::string& url, const std::filesystem::path& file)> getFile;
};

// The hosts a download may reach: api.polyhaven.com, dl.polyhaven.org, ambientcg.com, www.ambientcg.com.
const std::vector<std::string>& openStoreHosts();

// Replaces the transport for as long as it lives. Not for the programs themselves.
class ScopedOpenStoreTransport {
public:
    explicit ScopedOpenStoreTransport(OpenStoreTransport transport);
    ~ScopedOpenStoreTransport();
    ScopedOpenStoreTransport(const ScopedOpenStoreTransport&) = delete;
    ScopedOpenStoreTransport& operator=(const ScopedOpenStoreTransport&) = delete;

private:
    struct Impl;
    Impl* impl_;
};

// What a Poly Haven item turned into, ready to download.
struct OpenMapDownload {
    std::string channel; // base_color, normal, roughness, metallic or occlusion
    std::string url;
    std::string file;    // the local file name, for example "base_color.jpg"
};

struct PolyHavenMaterial {
    Status status;
    std::string name;
    std::string author; // the names of "authors", joined with ", "
    std::vector<std::string> tags;       // valid catalog tags, sorted
    std::vector<std::string> categories;
    std::string normalConvention;        // "opengl" or "directx"
    std::string resolution;              // the size the maps were taken in
    std::vector<OpenMapDownload> maps;
};

// Reads the answers of /info and /files. InvalidValue "This Poly Haven item is a HDRI, not a material." (or
// a model) for another type, and when no base color file is there; BadFile when the shape is wrong. Taken
// addresses must be https on dl.polyhaven.org.
PolyHavenMaterial readPolyHavenMaterial(const Json& info, const Json& files, std::string_view resolution);

struct AmbientCgMaterial {
    Status status;
    std::string assetId;
    std::string name;                // the id with its words split, "Painted Plaster 017"
    std::vector<std::string> tags;   // valid catalog tags, sorted
    std::string resolution;
    std::string url;                 // the zip
    std::string file;                // the local zip name
};

// Reads the answer of full_json for one asset id. NotFound "ambientCG has no material called <id>." when
// nothing is found, InvalidValue when it is not a material or has no jpg or png zip. The link must be
// https on ambientcg.com.
AmbientCgMaterial readAmbientCgMaterial(const Json& response, std::string_view assetId, std::string_view resolution);

// The material.json of a Poly Haven folder: the files by channel, the normal convention and the name.
Json makePolyHavenSourceJson(const PolyHavenMaterial& material);

// Downloads a Poly Haven material into folder (its maps and material.json). The reference, name, author and
// tags come back in material.
Status downloadPolyHavenMaterial(std::string_view slug, const OpenStoreOptions& options,
                                 const std::filesystem::path& folder, PolyHavenMaterial& material);

// Downloads an ambientCG zip to folder/<file>.
Status downloadAmbientCgMaterial(std::string_view assetId, const OpenStoreOptions& options,
                                 const std::filesystem::path& folder, AmbientCgMaterial& material);

}
