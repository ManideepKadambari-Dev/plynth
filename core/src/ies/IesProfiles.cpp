#include "plynth/core/IesProfiles.h"

#include "plynth/core/ProjectFiles.h"

#include "FileIo.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <numbers>
#include <sstream>
#include <system_error>

namespace plynth {

namespace {

namespace fs = std::filesystem;

constexpr double kDegrees = std::numbers::pi / 180.0;
// The vertical angles of Plynth's own profiles: every 5 degrees from straight down to straight up.
constexpr double kVerticalStep = 5.0;
// The horizontal angles of a profile that is not the same all round: every 15 degrees over one half, mirrored.
constexpr double kHorizontalStep = 15.0;

// One beam of a built-in profile: a cosine lobe aimed tilt degrees from straight down toward the 0 degree side
// (180 is straight up), narrower for a larger power, weighted against the profile's other beams.
struct Lobe {
    double tilt = 0.0;
    double power = 1.0;
    double weight = 1.0;
};

// One of Plynth's own profiles.
struct BuiltIn {
    std::string_view name;
    std::string_view description;
    std::vector<Lobe> lobes;
    bool allRound = true;
};

// The cosine power whose lobe falls to half at a half angle, so its full beam is twice that.
double powerForBeam(double fullBeam)
{
    return std::log(0.5) / std::log(std::cos(fullBeam / 2.0 * kDegrees));
}

// Plynth's profiles, in the order builtInIesNames gives.
const std::vector<BuiltIn>& builtIns()
{
    static const std::vector<BuiltIn> list = {
        {"downlight_narrow", "Downlight, narrow 30 degree beam", {{0.0, powerForBeam(30.0), 1.0}}, true},
        {"downlight_wide", "Downlight, wide 60 degree beam", {{0.0, powerForBeam(60.0), 1.0}}, true},
        {"wall_washer", "Wall washer, 60 degree beam tilted 30 degrees toward the wall", {{30.0, powerForBeam(60.0), 1.0}}, false},
        {"sconce_up_down", "Wall sconce, 40 degree beams up and down",
         {{0.0, powerForBeam(40.0), 1.0}, {180.0, powerForBeam(40.0), 1.0}}, true},
        {"pendant", "Pendant, wide beam down with some light up through the shade",
         {{0.0, powerForBeam(100.0), 1.0}, {180.0, 1.0, 0.15}}, true},
    };
    return list;
}

// The relative intensity of a profile in the direction of vertical angle v (0 down) and horizontal angle h, degrees.
double shapeAt(const BuiltIn& profile, double v, double h)
{
    const double sv = std::sin(v * kDegrees);
    const double dx = sv * std::cos(h * kDegrees);
    const double dy = sv * std::sin(h * kDegrees);
    const double dz = -std::cos(v * kDegrees);
    double sum = 0.0;
    for (const Lobe& lobe : profile.lobes) {
        const double ax = std::sin(lobe.tilt * kDegrees);
        const double az = -std::cos(lobe.tilt * kDegrees);
        const double c = dx * ax + dy * 0.0 + dz * az;
        if (c > 0.0) sum += lobe.weight * std::pow(c, lobe.power);
    }
    return sum;
}

// The lumens a candela table gives, by summing over the sphere. A table with one horizontal angle is the same all
// round; one that ends at 180 is mirrored over the other half.
double lumensOf(const IesData& data)
{
    const std::size_t nv = data.vertical.size();
    const std::size_t nh = data.horizontal.size();
    if (nv < 2 || nh == 0 || data.candela.size() != nv * nh) return 0.0;
    double total = 0.0;
    for (std::size_t h = 0; h < nh; ++h) {
        double width = 360.0;
        if (nh > 1) {
            const double before = h == 0 ? data.horizontal[0] : (data.horizontal[h - 1] + data.horizontal[h]) / 2.0;
            const double after = h + 1 == nh ? data.horizontal[nh - 1] : (data.horizontal[h] + data.horizontal[h + 1]) / 2.0;
            const double span = data.horizontal.back() - data.horizontal.front();
            width = (after - before) * (span > 0.0 ? 360.0 / span : 0.0);
        }
        for (std::size_t v = 0; v + 1 < nv; ++v) {
            const double a = data.vertical[v] * kDegrees;
            const double b = data.vertical[v + 1] * kDegrees;
            const double solid = (std::cos(a) - std::cos(b)) * width * kDegrees;
            total += (data.candela[h * nv + v] + data.candela[h * nv + v + 1]) / 2.0 * solid;
        }
    }
    return total;
}

// The candela table of a built-in profile for kBuiltInIesLumens.
IesData builtInData(const BuiltIn& profile)
{
    IesData data;
    data.lumens = kBuiltInIesLumens;
    for (double v = 0.0; v <= 180.0 + 1e-9; v += kVerticalStep) data.vertical.push_back(v);
    if (profile.allRound) {
        data.horizontal = {0.0};
    } else {
        for (double h = 0.0; h <= 180.0 + 1e-9; h += kHorizontalStep) data.horizontal.push_back(h);
    }
    for (double h : data.horizontal) {
        for (double v : data.vertical) data.candela.push_back(shapeAt(profile, v, h));
    }
    const double lumens = lumensOf(data);
    const double scale = lumens > 0.0 ? kBuiltInIesLumens / lumens : 0.0;
    for (double& c : data.candela) c = std::round(c * scale * 100.0) / 100.0;
    return data;
}

// Formats a number for a file: up to two decimals, no trailing zeros.
std::string number(double value)
{
    std::ostringstream out;
    out.setf(std::ios::fixed);
    out.precision(2);
    out << value;
    std::string text = out.str();
    while (!text.empty() && text.back() == '0') text.pop_back();
    if (!text.empty() && text.back() == '.') text.pop_back();
    if (text == "-0") text = "0";
    return text;
}

// Writes numbers on lines of at most ten.
void writeRow(std::ostringstream& out, const std::vector<double>& values, std::size_t first, std::size_t count)
{
    for (std::size_t i = 0; i < count; ++i) {
        out << number(values[first + i]) << ((i + 1) % 10 == 0 || i + 1 == count ? "\n" : " ");
    }
}

// The refusal for a file that does not read.
Status bad(const std::string& why)
{
    return fail(ErrorCode::InvalidValue, "The IES file does not read: " + why);
}

// Reads a whole file as text, at most kMaxIesFileBytes.
Status readFile(const fs::path& file, std::string& text)
{
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    if (ec) return fail(ErrorCode::NotFound, "There is no file " + pathToUtf8(file) + ".");
    if (size > kMaxIesFileBytes) return bad("it is larger than 4 MB.");
    std::ifstream in(file, std::ios::binary);
    if (!in) return fail(ErrorCode::CannotRead, "The file " + pathToUtf8(file) + " could not be opened.");
    std::ostringstream buffer;
    buffer << in.rdbuf();
    text = buffer.str();
    return {};
}

// The peak candela per 1000 lumens and the beam angle on the 0 degree side of a table.
void describe(const IesData& data, IesProfileInfo& info)
{
    const double lumens = lumensOf(data);
    double peak = 0.0;
    std::size_t peakAt = 0;
    const std::size_t nv = data.vertical.size();
    for (std::size_t v = 0; v < nv && v < data.candela.size(); ++v) {
        if (data.candela[v] > peak) {
            peak = data.candela[v];
            peakAt = v;
        }
    }
    info.peakCandela = lumens > 0.0 ? peak * 1000.0 / lumens : 0.0;
    double low = data.vertical.empty() ? 0.0 : data.vertical[peakAt];
    double high = low;
    for (std::size_t v = peakAt; v < nv && data.candela[v] >= peak / 2.0; ++v) high = data.vertical[v];
    for (std::size_t v = peakAt + 1; v-- > 0 && data.candela[v] >= peak / 2.0;) low = data.vertical[v];
    // A beam that starts straight down (or up) is as wide on the far side too.
    const bool fromPole = low <= 1e-9 || high >= 180.0 - 1e-9;
    info.beamAngle = fromPole ? 2.0 * (high - low) : high - low;
}

}

// Reads an LM-63 text: the keyword lines up to TILT=, the tilt data when included, then the numbers.
Status parseIes(std::string_view text, IesData& out)
{
    const std::size_t tilt = text.find("TILT=");
    if (tilt == std::string_view::npos) return bad("it has no TILT= line.");
    std::size_t lineEnd = text.find_first_of("\r\n", tilt);
    if (lineEnd == std::string_view::npos) lineEnd = text.size();
    std::string tiltValue(text.substr(tilt + 5, lineEnd - tilt - 5));
    while (!tiltValue.empty() && std::isspace(static_cast<unsigned char>(tiltValue.back()))) tiltValue.pop_back();
    std::istringstream in{std::string(text.substr(lineEnd))};
    // Reads one number, or says it could not.
    const auto next = [&in](double& value) {
        std::string token;
        if (!(in >> token)) return false;
        char* end = nullptr;
        value = std::strtod(token.c_str(), &end);
        return end != token.c_str() && *end == '\0' && std::isfinite(value);
    };
    if (tiltValue == "INCLUDE") {
        double geometry = 0.0;
        double pairs = 0.0;
        if (!next(geometry) || !next(pairs) || pairs < 0.0 || pairs > 1000.0) return bad("its tilt data is broken.");
        for (int i = 0; i < 2 * static_cast<int>(pairs); ++i) {
            double skip = 0.0;
            if (!next(skip)) return bad("its tilt data is broken.");
        }
    } else if (tiltValue != "NONE") {
        return bad("it names a separate tilt file, which Plynth does not read.");
    }
    double head[13] = {};
    for (double& value : head) {
        if (!next(value)) return bad("its header numbers are missing.");
    }
    const double lumens = head[1];
    const double multiplier = head[2];
    const double nv = head[3];
    const double nh = head[4];
    const double type = head[5];
    if (nv < 1.0 || nv > 1000.0 || nh < 1.0 || nh > 1000.0 || nv != std::floor(nv) || nh != std::floor(nh)) {
        return bad("its angle counts are not whole numbers from 1 to 1000.");
    }
    if (type != 1.0) return bad("it is not type C photometry, the kind lamps for rooms use.");
    if (multiplier <= 0.0) return bad("its candela multiplier is not above 0.");
    IesData data;
    data.lumens = lumens;
    const auto count = [](double n) { return static_cast<std::size_t>(n); };
    data.vertical.resize(count(nv));
    data.horizontal.resize(count(nh));
    for (double& v : data.vertical) {
        if (!next(v)) return bad("its vertical angles are missing.");
    }
    for (double& h : data.horizontal) {
        if (!next(h)) return bad("its horizontal angles are missing.");
    }
    if (!std::is_sorted(data.vertical.begin(), data.vertical.end()) ||
        std::adjacent_find(data.vertical.begin(), data.vertical.end()) != data.vertical.end() ||
        data.vertical.front() < 0.0 || data.vertical.back() > 180.0) {
        return bad("its vertical angles do not rise from 0 to at most 180.");
    }
    if (!std::is_sorted(data.horizontal.begin(), data.horizontal.end()) ||
        std::adjacent_find(data.horizontal.begin(), data.horizontal.end()) != data.horizontal.end() ||
        data.horizontal.front() < 0.0 || data.horizontal.back() > 360.0) {
        return bad("its horizontal angles do not rise from 0 to at most 360.");
    }
    data.candela.resize(data.vertical.size() * data.horizontal.size());
    for (double& c : data.candela) {
        if (!next(c)) return bad("it has fewer candela values than its angles need.");
        if (c < 0.0) return bad("it has a candela value below 0.");
        c *= multiplier;
    }
    out = std::move(data);
    return {};
}

// Writes the keyword lines, TILT=NONE and the numbers.
std::string writeIes(const IesData& data, std::string_view name, std::string_view description)
{
    std::ostringstream out;
    out << "IESNA:LM-63-2002\n";
    out << "[TEST] Made by Plynth from a beam shape\n";
    out << "[MANUFAC] Plynth\n";
    out << "[LUMCAT] " << name << "\n";
    out << "[LUMINAIRE] " << description << "\n";
    out << "TILT=NONE\n";
    out << "1 " << number(data.lumens) << " 1 " << data.vertical.size() << " " << data.horizontal.size() << " 1 2 0.1 0.1 0\n";
    out << "1 1 10\n";
    writeRow(out, data.vertical, 0, data.vertical.size());
    writeRow(out, data.horizontal, 0, data.horizontal.size());
    for (std::size_t h = 0; h < data.horizontal.size(); ++h) writeRow(out, data.candela, h * data.vertical.size(), data.vertical.size());
    return out.str();
}

// Lists the built-in names.
std::vector<std::string> builtInIesNames()
{
    std::vector<std::string> out;
    for (const BuiltIn& b : builtIns()) out.emplace_back(b.name);
    return out;
}

// Makes the file text of a built-in profile.
std::optional<std::string> builtInIesText(std::string_view name)
{
    for (const BuiltIn& b : builtIns()) {
        if (b.name == name) return writeIes(builtInData(b), b.name, b.description);
    }
    return std::nullopt;
}

// Checks a profile name.
bool isIesName(std::string_view name)
{
    if (name.empty() || name.size() > 64 || !(name[0] >= 'a' && name[0] <= 'z')) return false;
    return std::all_of(name.begin(), name.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

std::filesystem::path iesFolder(const std::filesystem::path& libraryRoot)
{
    return libraryRoot / std::string(kLibraryIesFolder);
}

// Lists the built-in profiles, then the library's .ies files that read.
std::vector<IesProfileInfo> listIesProfiles(const std::filesystem::path& libraryRoot)
{
    std::vector<IesProfileInfo> out;
    for (const BuiltIn& b : builtIns()) {
        IesProfileInfo info;
        info.name = std::string(b.name);
        info.builtIn = true;
        describe(builtInData(b), info);
        out.push_back(std::move(info));
    }
    if (libraryRoot.empty()) return out;
    std::error_code ec;
    const fs::path folder = iesFolder(libraryRoot);
    if (!fs::is_directory(folder, ec)) return out;
    std::vector<IesProfileInfo> found;
    for (const fs::directory_entry& entry : fs::directory_iterator(folder, ec)) {
        if (!entry.is_regular_file(ec) || entry.path().extension() != fs::path(kIesExtension)) continue;
        const std::string name = pathToUtf8(entry.path().stem());
        if (!isIesName(name) || builtInIesText(name)) continue;
        std::string text;
        IesData data;
        if (!readFile(entry.path(), text).ok() || !parseIes(text, data).ok()) continue;
        IesProfileInfo info;
        info.name = name;
        info.file = entry.path();
        describe(data, info);
        found.push_back(std::move(info));
    }
    std::sort(found.begin(), found.end(), [](const IesProfileInfo& a, const IesProfileInfo& b) { return a.name < b.name; });
    out.insert(out.end(), found.begin(), found.end());
    return out;
}

std::optional<IesProfileInfo> findIesProfile(const std::filesystem::path& libraryRoot, std::string_view name)
{
    for (IesProfileInfo& info : listIesProfiles(libraryRoot)) {
        if (info.name == name) return std::move(info);
    }
    return std::nullopt;
}

// The text of a built-in profile, or of the library's file of that name.
std::optional<std::string> iesProfileText(const std::filesystem::path& libraryRoot, std::string_view name)
{
    if (!isIesName(name)) return std::nullopt;
    if (std::optional<std::string> own = builtInIesText(name)) return own;
    if (libraryRoot.empty()) return std::nullopt;
    std::string text;
    IesData data;
    const fs::path file = iesFolder(libraryRoot) / (std::string(name) + std::string(kIesExtension));
    if (!readFile(file, text).ok() || !parseIes(text, data).ok()) return std::nullopt;
    return text;
}

// The file's name, lower case, with every other character as "_" and a letter first.
std::string iesNameFromFile(const std::filesystem::path& file)
{
    std::string name;
    for (char c : pathToUtf8(file.stem())) {
        const char lower = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const bool keep = (lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9');
        if (keep) name += lower;
        else if (!name.empty() && name.back() != '_') name += '_';
    }
    while (!name.empty() && name.back() == '_') name.pop_back();
    if (name.empty() || !(name[0] >= 'a' && name[0] <= 'z')) name = "ies_" + name;
    if (name.size() > 64) name.resize(64);
    return name;
}

// Reads the file, then writes its text into the library's ies folder.
Status importIesFile(const std::filesystem::path& libraryRoot, const std::filesystem::path& file, std::string name,
                     bool replace, IesProfileInfo& imported)
{
    if (name.empty()) name = iesNameFromFile(file);
    if (!isIesName(name)) {
        return fail(ErrorCode::InvalidValue, "The profile name \"" + name +
                                                 "\" must start with a lower case letter and hold only lower case letters, digits and _.");
    }
    if (builtInIesText(name)) {
        return fail(ErrorCode::InvalidValue, "The name " + name + " is one of Plynth's own profiles. Choose another name.");
    }
    std::string text;
    if (Status s = readFile(file, text); !s.ok()) return s;
    IesData data;
    if (Status s = parseIes(text, data); !s.ok()) return s;
    const fs::path folder = iesFolder(libraryRoot);
    const fs::path target = folder / (name + std::string(kIesExtension));
    std::error_code ec;
    if (fs::exists(target, ec) && !replace) {
        return fail(ErrorCode::AlreadyExists, "The library already has an IES profile " + name + ". Use --replace to replace it.");
    }
    fs::create_directories(folder, ec);
    if (ec) return fail(ErrorCode::CannotWrite, "The folder " + pathToUtf8(folder) + " could not be made.");
    if (Status s = fileio::writeAtomic(target, text); !s.ok()) return s;
    imported = IesProfileInfo{};
    imported.name = name;
    imported.file = target;
    describe(data, imported);
    return {};
}

// Writes the profiles an export uses into its IES folder and clears out the ones it no longer uses.
Status writeIesFiles(const std::filesystem::path& libraryRoot, const std::vector<std::string>& names,
                     const std::filesystem::path& folder, std::vector<std::string>& missing)
{
    std::error_code ec;
    std::vector<std::string> wanted;
    for (const std::string& name : names) {
        if (std::find(wanted.begin(), wanted.end(), name) != wanted.end()) continue;
        if (std::find(missing.begin(), missing.end(), name) != missing.end()) continue;
        if (!iesProfileText(libraryRoot, name)) {
            missing.push_back(name);
            continue;
        }
        wanted.push_back(name);
    }
    if (fs::is_directory(folder, ec)) {
        for (const fs::directory_entry& entry : fs::directory_iterator(folder, ec)) {
            const std::string stem = pathToUtf8(entry.path().stem());
            if (entry.path().extension() == fs::path(kIesExtension) && std::find(wanted.begin(), wanted.end(), stem) == wanted.end()) {
                fs::remove(entry.path(), ec);
            }
        }
    }
    if (wanted.empty()) return {};
    fs::create_directories(folder, ec);
    if (ec) return fail(ErrorCode::CannotWrite, "The folder " + pathToUtf8(folder) + " could not be made.");
    for (const std::string& name : wanted) {
        const std::optional<std::string> text = iesProfileText(libraryRoot, name);
        if (Status s = fileio::writeAtomic(folder / (name + std::string(kIesExtension)), *text); !s.ok()) return s;
    }
    return {};
}

Status removeIesProfile(const std::filesystem::path& libraryRoot, std::string_view name)
{
    if (builtInIesText(name)) return fail(ErrorCode::InvalidValue, "The profile " + std::string(name) + " is one of Plynth's own and stays.");
    if (!isIesName(name)) return fail(ErrorCode::NotFound, "There is no IES profile " + std::string(name) + " in the library.");
    const fs::path target = iesFolder(libraryRoot) / (std::string(name) + std::string(kIesExtension));
    std::error_code ec;
    if (!fs::exists(target, ec)) return fail(ErrorCode::NotFound, "There is no IES profile " + std::string(name) + " in the library.");
    fs::remove(target, ec);
    if (ec) return fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(target) + " could not be removed.");
    return {};
}

}
