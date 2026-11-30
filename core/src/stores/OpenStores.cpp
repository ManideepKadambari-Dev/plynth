#include <plynth/core/catalog/OpenStores.h>

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/catalog/AssetInfo.h"
#include "plynth/core/catalog/MaterialClass.h"
#include "plynth/core/catalog/MaterialInfo.h"
#include "update/Http.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <system_error>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// The text in lower case.
std::string lower(std::string_view text)
{
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

// The text without spaces and line breaks at both ends.
std::string trimmed(std::string_view text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    return std::string(text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1));
}

// Splits "https://host/path?query" into its parts. False when the text has no http or https scheme, holds a
// user name, or has no host.
struct Parts {
    std::string host;
    std::string path;
    std::string query;
};

bool splitAddress(const std::string& text, Parts& out)
{
    std::size_t start = 0;
    if (lower(text.substr(0, 8)) == "https://") start = 8;
    else if (lower(text.substr(0, 7)) == "http://") start = 7;
    else return false;
    const auto hostEnd = text.find_first_of("/?#", start);
    out.host = lower(text.substr(start, hostEnd == std::string::npos ? std::string::npos : hostEnd - start));
    if (out.host.empty() || out.host.find('@') != std::string::npos || out.host.find(':') != std::string::npos) return false;
    out.path.clear();
    out.query.clear();
    if (hostEnd == std::string::npos) return true;
    std::string rest = text.substr(hostEnd);
    if (const auto hash = rest.find('#'); hash != std::string::npos) rest.erase(hash);
    const auto question = rest.find('?');
    out.path = rest.substr(0, question);
    if (question != std::string::npos) out.query = rest.substr(question + 1);
    return true;
}

// True when every character is allowed by the test.
template <typename Test>
bool allOf(std::string_view text, Test test)
{
    return std::all_of(text.begin(), text.end(), [&](unsigned char c) { return test(c); });
}

bool isSlugChar(unsigned char c) { return std::islower(c) || std::isdigit(c) || c == '_'; }
bool isIdChar(unsigned char c) { return std::isalnum(c) != 0; }

// The value of "id=" in a query, empty when it is not there.
std::string queryId(const std::string& query)
{
    std::size_t pos = 0;
    while (pos <= query.size()) {
        const auto end = query.find('&', pos);
        const std::string pair = query.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
        if (pair.rfind("id=", 0) == 0) return pair.substr(3);
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    return {};
}

// The transport in force: a test's when installed, else the WinHTTP one.
std::mutex gTransportMutex;
const OpenStoreTransport* gTransport = nullptr;

// A GET through WinHTTP for the allowed hosts only.
Status defaultGetText(const std::string& url, std::string& body)
{
    update_detail::HttpRequest request;
    request.url = url;
    request.accept = "application/json";
    request.maxBytes = kMaxOpenStoreAnswerBytes;
    request.allowedHosts = openStoreHosts();
    return update_detail::httpGetText(request, body).status;
}

// A GET of a file through WinHTTP, written as it arrives.
Status defaultGetFile(const std::string& url, const fs::path& file)
{
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) return fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(file) + " could not be written.");
    update_detail::HttpRequest request;
    request.url = url;
    request.accept = "*/*";
    request.maxBytes = kMaxOpenStoreFileBytes;
    request.allowedHosts = openStoreHosts();
    const auto result = update_detail::httpGet(request, [&](std::string_view piece) -> Status {
        out.write(piece.data(), static_cast<std::streamsize>(piece.size()));
        return out ? Status{} : fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(file) + " could not be written.");
    });
    out.close();
    return result.status;
}

Status getText(const std::string& url, std::string& body)
{
    const OpenStoreTransport* transport;
    {
        const std::scoped_lock lock(gTransportMutex);
        transport = gTransport;
    }
    if (transport != nullptr && transport->getText) return transport->getText(url, body);
    return defaultGetText(url, body);
}

Status getFile(const std::string& url, const fs::path& file)
{
    const OpenStoreTransport* transport;
    {
        const std::scoped_lock lock(gTransportMutex);
        transport = gTransport;
    }
    if (transport != nullptr && transport->getFile) return transport->getFile(url, file);
    return defaultGetFile(url, file);
}

// Reads an answer as JSON.
Status parseAnswer(const std::string& body, Json& out)
{
    out = Json::parse(body, nullptr, false);
    if (out.is_discarded()) return fail(ErrorCode::NetworkFailed, "The service gave an answer Plynth cannot read.");
    return {};
}

// A text member of an object, empty when it is missing or not text.
std::string textOf(const Json& object, const char* key)
{
    if (!object.is_object()) return {};
    const auto found = object.find(key);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}

// The whole number before the "k" of "2k", 0 when the text is not a resolution name.
int resolutionNumber(std::string_view text)
{
    const std::string name = lower(text);
    if (name.size() < 2 || name.back() != 'k') return 0;
    int value = 0;
    const auto [end, ec] = std::from_chars(name.data(), name.data() + name.size() - 1, value);
    if (ec != std::errc() || end != name.data() + name.size() - 1 || value <= 0 || value > 64) return 0;
    return value;
}

// The wanted size when it is among the available ones, else the largest below it, else the smallest above.
int chooseResolution(const std::set<int>& available, int wanted)
{
    if (available.empty()) return 0;
    if (available.count(wanted) != 0) return wanted;
    int below = 0;
    for (const int value : available) {
        if (value < wanted) below = value;
    }
    return below != 0 ? below : *available.begin();
}

// A tag the catalog accepts from a word of the service, or empty.
std::string tagFromWord(std::string_view word)
{
    std::string tag;
    for (const unsigned char c : lower(trimmed(word))) {
        if (std::isalnum(c)) tag += static_cast<char>(c);
        else if (!tag.empty() && tag.back() != '-') tag += '-';
    }
    while (!tag.empty() && tag.back() == '-') tag.pop_back();
    if (tag.size() > kMaxTagLength) tag.resize(kMaxTagLength);
    return checkTag(tag).ok() ? tag : std::string();
}

// The valid tags of a JSON list of words, sorted, without repeats, at most 16.
std::vector<std::string> tagsFromList(const Json& list)
{
    std::set<std::string> tags;
    if (list.is_array()) {
        for (const Json& item : list) {
            if (item.is_string()) {
                if (const std::string tag = tagFromWord(item.get<std::string>()); !tag.empty()) tags.insert(tag);
            }
        }
    }
    std::vector<std::string> out(tags.begin(), tags.end());
    if (out.size() > 16) out.resize(16);
    return out;
}

// True when a link is https and on the host.
bool linkOnHost(const std::string& url, std::string_view host)
{
    Parts parts;
    return url.rfind("https://", 0) == 0 && splitAddress(url, parts) && parts.host == host;
}

// The file name of a map: the channel, with the ending of the file type.
std::string mapFileName(std::string_view channel, std::string_view type)
{
    return std::string(channel) + "." + std::string(type);
}

// Poly Haven's map key for each channel, in the order they are tried.
struct PolyHavenChannel {
    const char* channel;
    const char* key;
};
constexpr PolyHavenChannel kPolyHavenChannels[] = {
    {"base_color", "Diffuse"}, {"normal", "nor_gl"}, {"normal", "nor_dx"},
    {"roughness", "Rough"},   {"metallic", "Metal"}, {"occlusion", "AO"},
};

// The authors of an /info answer, joined.
std::string authorsOf(const Json& info)
{
    std::string out;
    const auto found = info.find("authors");
    if (found != info.end() && found->is_object()) {
        for (auto it = found->begin(); it != found->end(); ++it) out += (out.empty() ? "" : ", ") + it.key();
    }
    if (out.size() > kMaxAuthorLength) out.resize(kMaxAuthorLength);
    return checkAuthor(out).ok() ? out : std::string();
}

// The name of an ambientCG id with its words split: "PaintedPlaster017" gives "Painted Plaster 017".
std::string wordsOfId(std::string_view id)
{
    std::string out;
    for (std::size_t i = 0; i < id.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(id[i]);
        if (i > 0) {
            const unsigned char before = static_cast<unsigned char>(id[i - 1]);
            const bool newWord = (std::isupper(c) && (std::islower(before) || std::isdigit(before))) ||
                                 (std::isdigit(c) && !std::isdigit(before));
            if (newWord) out += ' ';
        }
        out += static_cast<char>(c);
    }
    return out;
}

}

struct ScopedOpenStoreTransport::Impl {
    OpenStoreTransport transport;
    const OpenStoreTransport* previous = nullptr;
};

ScopedOpenStoreTransport::ScopedOpenStoreTransport(OpenStoreTransport transport) : impl_(new Impl{std::move(transport), nullptr})
{
    const std::scoped_lock lock(gTransportMutex);
    impl_->previous = gTransport;
    gTransport = &impl_->transport;
}

ScopedOpenStoreTransport::~ScopedOpenStoreTransport()
{
    {
        const std::scoped_lock lock(gTransportMutex);
        gTransport = impl_->previous;
    }
    delete impl_;
}

const std::vector<std::string>& openStoreHosts()
{
    static const std::vector<std::string> hosts{"api.polyhaven.com", "dl.polyhaven.org", "ambientcg.com", "www.ambientcg.com", "acg-download.struffelproductions.com"};
    return hosts;
}

OpenStoreAddress parsePolyHavenAddress(std::string_view text)
{
    OpenStoreAddress out;
    const std::string value = trimmed(text);
    if (const std::string prefix = lower(value.substr(0, 10)); prefix == "polyhaven:") {
        out.id = value.substr(10);
    } else {
        Parts parts;
        if (!splitAddress(value, parts) || (parts.host != "polyhaven.com" && parts.host != "www.polyhaven.com")) {
            out.status = fail(ErrorCode::InvalidValue, "This is not a Poly Haven address.");
            return out;
        }
        if (parts.path.rfind("/a/", 0) == 0) {
            out.id = parts.path.substr(3);
            while (!out.id.empty() && out.id.back() == '/') out.id.pop_back();
        }
    }
    if (out.id.empty() || out.id.size() > 64 || !allOf(out.id, isSlugChar)) {
        out.id.clear();
        out.status = fail(ErrorCode::InvalidValue, "The address does not name one Poly Haven item. Copy it from the item's page.");
    }
    return out;
}

OpenStoreAddress parseAmbientCgAddress(std::string_view text)
{
    OpenStoreAddress out;
    const std::string value = trimmed(text);
    if (const std::string prefix = lower(value.substr(0, 10)); prefix == "ambientcg:") {
        out.id = value.substr(10);
    } else {
        Parts parts;
        if (!splitAddress(value, parts) || (parts.host != "ambientcg.com" && parts.host != "www.ambientcg.com")) {
            out.status = fail(ErrorCode::InvalidValue, "This is not an ambientCG address.");
            return out;
        }
        if (parts.path == "/view" || parts.path == "/view/") out.id = queryId(parts.query);
    }
    if (out.id.empty() || out.id.size() > 64 || !allOf(out.id, isIdChar)) {
        out.id.clear();
        out.status = fail(ErrorCode::InvalidValue, "The address does not name one ambientCG item. Copy it from the item's page.");
    }
    return out;
}

bool isOpenStoreResolution(std::string_view resolution)
{
    return resolution == "1k" || resolution == "2k" || resolution == "4k" || resolution == "8k";
}

Status openStoreOptionsFromJson(const Json& json, OpenStoreOptions& out)
{
    out = {};
    if (json.is_null()) return {};
    if (!json.is_object()) return fail(ErrorCode::InvalidValue, "The options must be an object.");
    for (auto it = json.begin(); it != json.end(); ++it) {
        if (it.key() != "resolution") return fail(ErrorCode::InvalidValue, "There is no option called " + it.key() + ".", "/" + it.key());
        if (!it.value().is_string() || !isOpenStoreResolution(it.value().get<std::string>())) {
            return fail(ErrorCode::InvalidValue, "The option resolution must be 1k, 2k, 4k or 8k.", "/resolution");
        }
        out.resolution = it.value().get<std::string>();
    }
    return {};
}

PolyHavenMaterial readPolyHavenMaterial(const Json& info, const Json& files, std::string_view resolution)
{
    PolyHavenMaterial out;
    if (!info.is_object() || !files.is_object()) {
        out.status = fail(ErrorCode::BadFile, "Poly Haven gave an answer Plynth cannot read.");
        return out;
    }
    const int type = info.contains("type") && info.at("type").is_number_integer() ? info.at("type").get<int>() : -1;
    if (type != 1) {
        out.status = fail(ErrorCode::InvalidValue, type == 0 ? "This Poly Haven item is a HDRI, not a material."
                                                    : type == 2 ? "This Poly Haven item is a model, not a material."
                                                                : "Poly Haven gave an answer Plynth cannot read.");
        return out;
    }
    out.name = trimmed(textOf(info, "name"));
    if (out.name.size() > kMaxAssetNameLength) out.name.resize(kMaxAssetNameLength);
    out.author = authorsOf(info);
    out.tags = tagsFromList(info.contains("tags") ? info.at("tags") : Json::array());
    if (info.contains("categories") && info.at("categories").is_array()) {
        for (const Json& item : info.at("categories")) {
            if (item.is_string()) out.categories.push_back(lower(item.get<std::string>()));
        }
    }

    const int wanted = std::max(1, resolutionNumber(resolution));
    out.normalConvention = "opengl";
    std::set<std::string> taken;
    int chosenResolution = 0;
    for (const PolyHavenChannel& entry : kPolyHavenChannels) {
        if (taken.count(entry.channel) != 0) continue;
        const auto map = files.find(entry.key);
        if (map == files.end() || !map->is_object()) continue;
        std::map<int, const Json*> bySize;
        std::set<int> sizes;
        for (auto it = map->begin(); it != map->end(); ++it) {
            if (const int n = resolutionNumber(it.key()); n != 0 && it.value().is_object()) {
                sizes.insert(n);
                bySize[n] = &it.value();
            }
        }
        const int size = chooseResolution(sizes, wanted);
        if (size == 0) continue;
        const Json& byType = *bySize.at(size);
        std::string fileType;
        for (const char* candidate : {"jpg", "png"}) {
            if (byType.contains(candidate) && byType.at(candidate).is_object()) {
                fileType = candidate;
                break;
            }
        }
        if (fileType.empty()) continue;
        const Json& file = byType.at(fileType);
        const std::string url = textOf(file, "url");
        if (!linkOnHost(url, "dl.polyhaven.org")) continue;
        out.maps.push_back({entry.channel, url, mapFileName(entry.channel, fileType)});
        taken.insert(entry.channel);
        if (std::string_view(entry.channel) == "normal") out.normalConvention = std::string(entry.key) == "nor_dx" ? "directx" : "opengl";
        if (std::string_view(entry.channel) == "base_color") chosenResolution = size;
    }
    if (taken.count("base_color") == 0) {
        out.maps.clear();
        out.status = fail(ErrorCode::InvalidValue, "Poly Haven has no color texture for this item that Plynth can download.");
        return out;
    }
    out.resolution = std::to_string(chosenResolution) + "k";
    return out;
}

AmbientCgMaterial readAmbientCgMaterial(const Json& response, std::string_view assetId, std::string_view resolution)
{
    AmbientCgMaterial out;
    out.assetId = std::string(assetId);
    const auto assets = response.is_object() ? response.find("foundAssets") : response.end();
    if (!response.is_object() || assets == response.end() || !assets->is_array()) {
        out.status = fail(ErrorCode::BadFile, "ambientCG gave an answer Plynth cannot read.");
        return out;
    }
    const Json* asset = nullptr;
    for (const Json& candidate : *assets) {
        if (textOf(candidate, "assetId") == assetId) asset = &candidate;
    }
    if (asset == nullptr) {
        out.status = fail(ErrorCode::NotFound, "ambientCG has no material called " + std::string(assetId) + ".");
        return out;
    }
    const std::string dataType = textOf(*asset, "dataType").empty() ? std::string("Material") : textOf(*asset, "dataType");
    if (dataType != "Material") {
        out.status = fail(ErrorCode::InvalidValue, "This ambientCG item is a " + lower(dataType) + ", not a material.");
        return out;
    }
    out.assetId = std::string(assetId);
    out.name = wordsOfId(assetId);
    out.tags = tagsFromList(asset->contains("tags") ? asset->at("tags") : Json::array());

    // The zips of the default download folder, by size and then jpg before png.
    struct Candidate {
        int size;
        std::string url;
        std::string format;
    };
    std::vector<Candidate> zips;
    const Json* downloads = nullptr;
    if (asset->contains("downloadFolders") && asset->at("downloadFolders").is_object()) {
        const Json& folders = asset->at("downloadFolders");
        if (folders.contains("default") && folders.at("default").is_object()) {
            const Json& folder = folders.at("default");
            if (folder.contains("downloadFiletypeCategories") && folder.at("downloadFiletypeCategories").is_object()) {
                const Json& categories = folder.at("downloadFiletypeCategories");
                if (categories.contains("zip") && categories.at("zip").is_object() && categories.at("zip").contains("downloads")) {
                    downloads = &categories.at("zip").at("downloads");
                }
            }
        }
    }
    if (downloads != nullptr && downloads->is_array()) {
        for (const Json& item : *downloads) {
            if (!item.is_object()) continue;
            const std::string attribute = textOf(item, "attribute");
            const std::string link = textOf(item, "downloadLink");
            const auto dash = attribute.find('-');
            if (dash == std::string::npos || !linkOnHost(link, "ambientcg.com")) continue;
            const std::string format = lower(attribute.substr(dash + 1));
            const int size = resolutionNumber(attribute.substr(0, dash));
            if (size != 0 && (format == "jpg" || format == "png")) zips.push_back({size, link, format});
        }
    }
    if (zips.empty()) {
        out.status = fail(ErrorCode::InvalidValue, "ambientCG has no jpg or png download for " + std::string(assetId) + " that Plynth can use.");
        return out;
    }
    std::set<int> sizes;
    for (const Candidate& c : zips) sizes.insert(c.size);
    const int size = chooseResolution(sizes, std::max(1, resolutionNumber(resolution)));
    const Candidate* best = nullptr;
    for (const Candidate& c : zips) {
        if (c.size != size) continue;
        if (best == nullptr || (best->format == "png" && c.format == "jpg")) best = &c;
    }
    out.resolution = std::to_string(size) + "k";
    out.url = best->url;
    out.file = std::string(assetId) + "_" + std::to_string(size) + "K-" + (best->format == "jpg" ? "JPG" : "PNG") + ".zip";
    return out;
}

Json makePolyHavenSourceJson(const PolyHavenMaterial& material)
{
    Json maps = Json::object();
    for (const OpenMapDownload& map : material.maps) maps[map.channel] = map.file;
    Json out = Json::object();
    out["format"] = "plynth-material-source";
    out["version"] = 1;
    if (!material.name.empty()) out["name"] = material.name;
    out["maps"] = std::move(maps);
    out["normal"] = material.normalConvention;
    return out;
}

Status downloadPolyHavenMaterial(std::string_view slug, const OpenStoreOptions& options, const fs::path& folder,
                                 PolyHavenMaterial& material)
{
    std::string infoText, filesText;
    Json info, files;
    if (const Status s = getText("https://api.polyhaven.com/info/" + std::string(slug), infoText); !s.ok()) return s;
    if (const Status s = parseAnswer(infoText, info); !s.ok()) return s;
    if (const Status s = getText("https://api.polyhaven.com/files/" + std::string(slug), filesText); !s.ok()) return s;
    if (const Status s = parseAnswer(filesText, files); !s.ok()) return s;
    material = readPolyHavenMaterial(info, files, options.resolution);
    if (!material.status.ok()) return material.status;

    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec) return fail(ErrorCode::CannotWrite, "The folder " + pathToUtf8(folder) + " could not be created.");
    for (const OpenMapDownload& map : material.maps) {
        if (const Status s = getFile(map.url, folder / pathFromUtf8(map.file)); !s.ok()) return s;
    }
    std::ofstream out(folder / pathFromUtf8(std::string(kMaterialSourceFileName)), std::ios::binary | std::ios::trunc);
    out << makePolyHavenSourceJson(material).dump(2) << "\n";
    out.close();
    if (!out) return fail(ErrorCode::CannotWrite, "The file material.json could not be written.");
    return {};
}

Status downloadAmbientCgMaterial(std::string_view assetId, const OpenStoreOptions& options, const fs::path& folder,
                                 AmbientCgMaterial& material)
{
    std::string text;
    Json response;
    const std::string url = "https://ambientcg.com/api/v2/full_json?id=" + std::string(assetId) +
                            "&type=Material&include=downloadData,tagData";
    if (const Status s = getText(url, text); !s.ok()) return s;
    if (const Status s = parseAnswer(text, response); !s.ok()) return s;
    material = readAmbientCgMaterial(response, assetId, options.resolution);
    if (!material.status.ok()) return material.status;
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec) return fail(ErrorCode::CannotWrite, "The folder " + pathToUtf8(folder) + " could not be created.");
    return getFile(material.url, folder / pathFromUtf8(material.file));
}

}
