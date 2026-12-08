#include "plynth/core/LibraryRef.h"

namespace plynth {

// The stable name of a library entry kind.
std::string_view libraryEntryKindName(LibraryEntryKind kind)
{
    switch (kind) {
    case LibraryEntryKind::Asset: return "asset";
    case LibraryEntryKind::Material: return "material";
    }
    return "material";
}

// The kind of a name.
std::optional<LibraryEntryKind> libraryEntryKindFromName(std::string_view name)
{
    for (const LibraryEntryKind kind : {LibraryEntryKind::Asset, LibraryEntryKind::Material}) {
        if (libraryEntryKindName(kind) == name) return kind;
    }
    return std::nullopt;
}

}
