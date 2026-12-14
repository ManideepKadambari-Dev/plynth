#pragma once

#include "Status.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

// IES light profiles (issue 299): the shape of a lamp's beam, as a photometric file in the IESNA LM-63 format. A light
// marker (LightMarker::ies) or a lamp asset's light (AssetLight::ies) names a profile; the exports write the profile's
// file next to the assembly (IES/<name>.ies) and the Unreal link imports it as the light's IES texture. The light's
// brightness stays its lumens unless it asks for the profile's own (ies_brightness).
//
// Plynth makes its own profiles from simple beam shapes, so nothing from a lamp maker or a store is bundled:
//   downlight_narrow  a 30 degree beam straight down
//   downlight_wide    a 60 degree beam straight down
//   wall_washer       a 60 degree beam tilted 30 degrees toward the wall it washes (its 0 degree side)
//   sconce_up_down    two 40 degree beams, one up and one down
//   pendant           a wide beam down and a little light up through the shade
// Users add their own .ies files to the library's ies folder (importIesFile, "plynth ies import").

// The library folder that holds imported profiles, one <name>.ies file each.
inline constexpr std::string_view kLibraryIesFolder = "ies";
inline constexpr std::string_view kIesExtension = ".ies";
// The largest .ies file Plynth reads.
inline constexpr std::size_t kMaxIesFileBytes = 4 * 1024 * 1024;
// The lumens Plynth's own profiles are written for. Unreal scales by the light's own lumens unless it uses the
// profile's brightness.
inline constexpr double kBuiltInIesLumens = 1000.0;

// What an LM-63 file holds: the angles in degrees and the candela at each (candela[h * vertical.size() + v]), already
// multiplied by the file's multiplier. lumens is the file's lumens per lamp, -1 for absolute photometry.
struct IesData {
    double lumens = -1.0;
    std::vector<double> vertical;
    std::vector<double> horizontal;
    std::vector<double> candela;

    bool operator==(const IesData&) const = default;
};

// Reads the text of an LM-63 file (1986, 1991, 1995 or 2002), TILT=NONE or INCLUDE. InvalidValue with a plain sentence
// for anything else.
Status parseIes(std::string_view text, IesData& out);

// Writes an LM-63-2002 file of type C photometry in metres for a lamp of the given lumens.
std::string writeIes(const IesData& data, std::string_view name, std::string_view description);

// The names of Plynth's own profiles, in the order above.
std::vector<std::string> builtInIesNames();

// The file text of one of Plynth's own profiles. Empty when the name is not one of them.
std::optional<std::string> builtInIesText(std::string_view name);

// Says whether text is a well formed profile name: a lower case letter, then lower case letters, digits and "_", at
// most 64.
bool isIesName(std::string_view name);

// One profile Plynth knows.
struct IesProfileInfo {
    std::string name;
    bool builtIn = false;
    std::filesystem::path file; // empty for a built-in profile
    double peakCandela = 0.0;   // per 1000 lumens of lamp, so profiles compare
    double beamAngle = 0.0;     // degrees across where the light is above half its peak, on the 0 degree side

    bool operator==(const IesProfileInfo&) const = default;
};

// The ies folder of a library.
std::filesystem::path iesFolder(const std::filesystem::path& libraryRoot);

// Plynth's own profiles, then the library's by name. A library file that does not read is left out. libraryRoot may
// be empty: then only the built-in ones.
std::vector<IesProfileInfo> listIesProfiles(const std::filesystem::path& libraryRoot);

// The profile of a name, or empty when there is none.
std::optional<IesProfileInfo> findIesProfile(const std::filesystem::path& libraryRoot, std::string_view name);

// The text of a profile: a built-in one from Plynth, else the library's file. Empty when there is none or it does not
// read.
std::optional<std::string> iesProfileText(const std::filesystem::path& libraryRoot, std::string_view name);

// Copies a user's .ies file into the library as <name>.ies after reading it. An empty name takes the file's own name,
// lower case with other characters as "_". InvalidValue for a name that is not well formed or is one of Plynth's own,
// or a file that does not read; AlreadyExists when the library has the name and replace is false.
Status importIesFile(const std::filesystem::path& libraryRoot, const std::filesystem::path& file, std::string name,
                     bool replace, IesProfileInfo& imported);

// Removes an imported profile. InvalidValue for one of Plynth's own, NotFound when the library has none of that name.
Status removeIesProfile(const std::filesystem::path& libraryRoot, std::string_view name);

// The profile name a file would be imported as.
std::string iesNameFromFile(const std::filesystem::path& file);

// The folder beside an export's assembly that holds the profiles its lights use, one <name>.ies each.
inline constexpr std::string_view kExportIesFolder = "IES";

// Writes folder/<name>.ies for each name, once each, and removes other .ies files there. Names with no profile go to
// missing and get no file. CannotWrite when a file could not be written.
Status writeIesFiles(const std::filesystem::path& libraryRoot, const std::vector<std::string>& names,
                     const std::filesystem::path& folder, std::vector<std::string>& missing);

}
