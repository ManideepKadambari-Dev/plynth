#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace plynth {

// The two kinds of item the shared engine library holds (EngineLibrary.h).
enum class LibraryEntryKind { Asset, Material }; // "asset", "material"

// "asset" or "material", and back. Empty for an unknown value.
std::string_view libraryEntryKindName(LibraryEntryKind kind);
std::optional<LibraryEntryKind> libraryEntryKindFromName(std::string_view name);

// A library item a building's materials file entry stands for. Written as the entry's "library" object
// {"kind", "id", "key"}.
struct LibraryRef {
    LibraryEntryKind kind = LibraryEntryKind::Material;
    std::string id;
    std::string key;

    bool operator==(const LibraryRef&) const = default;
};

}
