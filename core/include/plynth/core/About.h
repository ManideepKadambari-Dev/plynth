#pragma once

#include "plynth/core/Status.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace plynth {

inline constexpr std::string_view kSourceLicense = "GPL-3.0-or-later";
inline constexpr std::string_view kBinaryLicense = "GPL-3.0-only";
inline constexpr std::string_view kSampleLicense = "CC0-1.0";
inline constexpr std::string_view kCopyrightLine = "Copyright 2026 the Plynth authors (see AUTHORS)";
inline constexpr std::string_view kNoticesFileName = "THIRD_PARTY_NOTICES.md";
inline constexpr std::string_view kLicenseTextsFolder = "texts";
inline constexpr std::string_view kSponsorsUrl = "https://github.com/sponsors/ManideepKadambari-Dev";

// One public sponsor thanked in the program: the name they show on GitHub, their login and profile link.
struct Sponsor {
    std::string name;
    std::string login;
    std::string url;
};

struct AboutInfo {
    Status status; // NotFound when the licenses folder or its notices file is missing
    std::string version;
    std::string copyright;
    std::string sourceLicense;
    std::string binaryLicense;
    std::string sampleLicense;
    std::string notices; // the Markdown of THIRD_PARTY_NOTICES.md, empty when missing
    std::filesystem::path noticesFile;
    std::vector<std::filesystem::path> licenseFiles; // every file below licenses/texts, sorted by path
    std::vector<Sponsor> sponsors; // the public sponsors on the early access tiers when this version was made
};

// The version and licenses, also when the licenses folder is missing. status says what is missing.
AboutInfo aboutInfo(const std::filesystem::path& licensesFolder);

// The sponsors this version thanks. The release step writes the list in SponsorList.cpp.
const std::vector<Sponsor>& sponsors();

}
