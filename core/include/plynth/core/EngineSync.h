#pragma once

#include "ExportAssembly.h"
#include "ExportGroups.h"
#include "Export.h"
#include "Status.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

using Json = nlohmann::ordered_json;

// Fast sync (issue 241). After every good send core keeps a fingerprint for each mesh, material and texture it put in
// the editor (build/links/<id>/sent.json). The next send works out what changed and tells the editor, so only those
// assets are imported again, in place. When anything is unsure (no record, another target, a missing hash, the
// run asked to ignore the record) the item counts as changed, so a wrong "unchanged" is never possible.

inline constexpr std::string_view kFingerprintMesh = "mesh";
inline constexpr std::string_view kFingerprintMaterial = "material";
inline constexpr std::string_view kFingerprintTexture = "texture";

// One thing a send puts in the editor. name is the asset name of a mesh, the key of a materials file entry, or the file
// of a texture inside Textures/. hash is empty when it could not be worked out. needs lists the parts a run must send
// for the thing to count as delivered, so a shell only send never marks a prop mesh as sent.
struct EngineFingerprint {
    std::string kind;
    std::string name;
    std::string hash;
    EngineSendSet needs;

    bool operator==(const EngineFingerprint&) const = default;
};

// The key a fingerprint has in sent.json, for example "mesh/SM_My_Flat_Shell_f1" or "texture/T_brick_C.png".
std::string fingerprintKey(std::string_view kind, std::string_view name);

// The fingerprints of an export: every mesh the group files hold (hash from the worker; empty when it gave none), every
// entry of the materials file (a hash of the entry's text) and every texture (the worker's hash, else one worked out
// from the file).
std::vector<EngineFingerprint> exportFingerprints(const ExportReport& exported);

// What changed against the last good send. everything is true when there was no usable record, so every entry is
// changed. An entry is changed when its hash is empty, it is not in the record, or its hash differs.
struct EngineChanges {
    bool everything = true;
    std::map<std::string, bool> meshes;    // asset name -> changed
    std::map<std::string, bool> materials; // materials file key -> changed
    std::map<std::string, bool> textures;  // file inside Textures/ -> changed

    int changedCount(const std::map<std::string, bool>& list) const;
    int unchangedCount(const std::map<std::string, bool>& list) const;
    bool operator==(const EngineChanges&) const = default;
};

// Compares the fingerprints of this export with the sent record (readSentRecord; empty when there is none) and with
// reuse (false: the run asked to send everything again).
EngineChanges detectChanges(const std::vector<EngineFingerprint>& now, const std::map<std::string, std::string>& sent, bool reuse);

// The job's "changed" section: {"everything": bool, "meshes": {"<asset>": bool}, "materials": {...}, "textures": {...}}.
Json changesToJson(const EngineChanges& changes);

// Sets the changed flag of an assembly's meshes (by asset name), materials (by key) and textures (by file).
void applyChangesToAssembly(ExportAssembly& assembly, const EngineChanges& changes);

// The record after a good run that delivered send: the new hash of every fingerprint whose parts were all delivered, the
// old hash of one that was not (so it still counts as changed against what the editor really has), and nothing for
// anything no longer exported.
std::map<std::string, std::string> nextSentRecord(const std::vector<EngineFingerprint>& now,
                                                  const std::map<std::string, std::string>& previous, const EngineSendSet& delivered);

// Writes build/links/<linkId>/sent.json. Not written when assets is empty and nothing was recorded before.
Status writeSentRecord(const std::filesystem::path& projectFolder, std::string_view linkId, const std::filesystem::path& targetRoot,
                       const std::map<std::string, std::string>& assets);

}
