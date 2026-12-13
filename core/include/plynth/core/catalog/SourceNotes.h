#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <string>
#include <string_view>

namespace plynth {

using Json = nlohmann::ordered_json;

// What a model's own files said about where it is from, kept word for word: the asset block of a glTF or GLB
// (asset.copyright and the title, author, license and source a model site writes into asset.extras), a
// license.txt, LICENSE or readme in the zip or folder it came in, or the custom data of a USD layer. The worker
// reports it as "source_info" in the cleanup_asset output and the import keeps it in info.json as
// "source_notes", every key optional and left out when empty:
//   {"title": "Old Crate", "author": "Tessa Maker (https://models.example/tessa)",
//    "license_text": "CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)\nAuthor must be credited.",
//    "license_url": "http://creativecommons.org/licenses/by/4.0/",
//    "source_url": "https://models.example/3d-models/old-crate", "copyright": "2024 Tessa Maker",
//    "file": "license.txt"}
// file is the file that gave the license, or else the first one that said anything. The texts are never dropped
// or reworded: a license the catalog has no id for stays readable here, and the license report prints them, since
// a license such as CC BY asks for the credit to be shown.
struct AssetSourceNotes {
    std::string title;
    std::string author;
    std::string licenseText;
    std::string licenseUrl;
    std::string sourceUrl;
    std::string copyright;
    std::string file;

    // True when nothing besides the file name is set.
    bool empty() const;
    bool operator==(const AssetSourceNotes&) const = default;
};

// The longest value of a note, in characters.
inline constexpr std::size_t kMaxSourceNoteLength = 2000;

// The notes as JSON with only the keys that are set.
Json sourceNotesToJson(const AssetSourceNotes& notes);

// Reads notes from JSON. False with the bad key (empty for the object itself) and a sentence when the value is
// not an object, has an unknown key, or a value is not text or is longer than kMaxSourceNoteLength. With clip a
// longer value is cut to that length instead, which is how a worker's result is read.
bool sourceNotesFromJson(const Json& json, AssetSourceNotes& out, std::string& badKey, std::string& message,
                         bool clip = false);

// The catalog license id a license text and address stand for, or "" when none of the built-in licenses is
// exactly that license. A Creative Commons address decides when there is one, else the text:
//   cc0           CC0, CC0-1.0, "CC0 Public Domain", "Creative Commons Zero", .../publicdomain/zero/...
//   cc_by_4       CC-BY-4.0, "CC BY 4.0", "CC Attribution", "Creative Commons Attribution 4.0 International",
//                 .../licenses/by/4.0/; CC BY with no version is read as 4.0
//   royalty_free  "Standard" and "Sketchfab Standard" (the store license of Sketchfab), "Royalty free"
//   ""            CC BY-SA, BY-NC, BY-ND, BY-NC-SA, BY-NC-ND, any CC BY before 4.0, "Editorial", "Public domain"
//                 alone, and every other text. The catalog has no id that is exactly these, so the license stays
//                 unknown and the text stays in the notes.
std::string licenseIdFromSource(std::string_view text, std::string_view url);

// An author that passes checkAuthor made from what the source wrote: control characters become spaces, and a
// text longer than kMaxAuthorLength loses its address in brackets first and is then cut.
std::string authorFromSource(std::string_view raw);

}
