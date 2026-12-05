#include "plynth/core/InteriorStyles.h"

#include <algorithm>

namespace plynth {

// Checks a style's own values. Filled in with the styles themselves.
Status checkInteriorStyle(const InteriorStyle& style)
{
    (void)style;
    return {};
}

// The style's file name.
std::string interiorStyleFileName(std::string_view id)
{
    return std::string(id) + std::string(kInteriorStyleFileSuffix);
}

// No file text until the format is written.
std::string interiorStyleToJson(const InteriorStyle& style)
{
    (void)style;
    return {};
}

// Refuses every text until the format is read.
InteriorStyleParse parseInteriorStyle(std::string_view text)
{
    (void)text;
    InteriorStyleParse parse;
    parse.status = fail(ErrorCode::BadFile, "Interior style files cannot be read yet.");
    return parse;
}

// Refuses every file until the format is read.
InteriorStyleParse readInteriorStyleFile(const std::filesystem::path& file)
{
    (void)file;
    return parseInteriorStyle({});
}

// No styles until the format is read.
InteriorStyleList listInteriorStyles(const std::filesystem::path& samplesFolder, const std::filesystem::path& userFolder)
{
    (void)samplesFolder;
    (void)userFolder;
    return {};
}

// Looks a style up by its id.
const InteriorStyle* findInteriorStyle(const InteriorStyleList& list, std::string_view id)
{
    for (const InteriorStyleEntry& entry : list.styles) {
        if (entry.style.id == id) return &entry.style;
    }
    return nullptr;
}

// The interiors folder beside the sample styles.
std::filesystem::path sampleInteriorStylesFolder(const std::filesystem::path& samplesStylesFolder)
{
    return samplesStylesFolder / "interiors";
}

// The interiors folder in the library's styles folder.
std::filesystem::path libraryInteriorStylesFolder(const std::filesystem::path& libraryRoot)
{
    return libraryRoot / "styles" / "interiors";
}

// Refuses to save until the format is written.
Status saveUserInteriorStyle(const std::filesystem::path& userFolder, const std::filesystem::path& samplesFolder,
                             const InteriorStyle& style, bool overwrite)
{
    (void)userFolder;
    (void)samplesFolder;
    (void)style;
    (void)overwrite;
    return fail(ErrorCode::CannotWrite, "Interior style files cannot be saved yet.");
}

// Puts the assets tagged with the style id first and keeps the order otherwise.
std::vector<AssetChoice> assetsForStyle(const std::vector<AssetChoice>& choices, std::string_view styleId)
{
    if (styleId.empty()) return choices;
    std::vector<AssetChoice> out = choices;
    std::stable_partition(out.begin(), out.end(), [&](const AssetChoice& choice) {
        return std::find(choice.tags.begin(), choice.tags.end(), styleId) != choice.tags.end();
    });
    return out;
}

}
