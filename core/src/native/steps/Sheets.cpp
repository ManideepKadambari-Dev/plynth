#include "Sheets.h"

#include "../KeptWork.h"
#include "ExportState.h"

#include "plynth/core/ExportBudget.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/NativeBuild.h"
#include "plynth/core/native/SceneMaterials.h"

#include "Sha1.h"

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <type_traits>
#include <fstream>
#include <set>
#include <string_view>
#include <tuple>

namespace plynth {

namespace fs = std::filesystem;

namespace nativesheets {

// The smallest power of two not below the value.
int pow2Up(int value)
{
    if (value <= 1) return 1;
    int p = 1;
    while (p < value) p <<= 1;
    return p;
}

// Packs padded rectangles into pages by shelves, tallest first.
std::vector<AtlasPage> packRects(const std::vector<Rect>& sizes, int maxSide)
{
    std::vector<Rect> remaining = sizes;
    std::sort(remaining.begin(), remaining.end(), [](const Rect& a, const Rect& b) {
        if (a.height != b.height) return a.height > b.height;
        if (a.width != b.width) return a.width > b.width;
        return a.key < b.key;
    });
    std::vector<AtlasPage> pages;
    // A rectangle past the limit fills a page alone, so nothing makes that page larger still.
    std::vector<Rect> fitting;
    for (const Rect& r : remaining) {
        if (r.width <= maxSide && r.height <= maxSide) {
            fitting.push_back(r);
            continue;
        }
        AtlasPage alone;
        alone.width = pow2Up(r.width);
        alone.height = pow2Up(r.height);
        alone.places[r.key] = {0, 0};
        pages.push_back(std::move(alone));
    }
    remaining = std::move(fitting);
    while (!remaining.empty()) {
        int widest = 0;
        int tallest = 0;
        long long area = 0;
        for (const Rect& r : remaining) {
            widest = std::max(widest, r.width);
            tallest = std::max(tallest, r.height);
            area += static_cast<long long>(r.width) * r.height;
        }
        const int limit = std::max({maxSide, pow2Up(widest), pow2Up(tallest)});
        const int root = static_cast<int>(std::floor(std::sqrt(static_cast<double>(area)))) + 1;
        const int width = std::min(limit, std::max(pow2Up(widest), pow2Up(root)));
        AtlasPage page;
        std::vector<Rect> left;
        int x = 0, y = 0, shelf = 0;
        for (const Rect& r : remaining) {
            if (x + r.width > width) {
                x = 0;
                y += shelf;
                shelf = 0;
            }
            if (y + r.height > limit) {
                left.push_back(r);
                continue;
            }
            page.places[r.key] = {x, y};
            x += r.width;
            shelf = std::max(shelf, r.height);
        }
        page.width = width;
        page.height = pow2Up(y + shelf);
        pages.push_back(std::move(page));
        remaining = std::move(left);
    }
    return pages;
}

// Stacks rows of one width into sheets of at most maxSide rows.
std::vector<SheetPage> stackRows(const std::vector<Rect>& rows, int maxSide)
{
    std::vector<Rect> order = rows;
    std::sort(order.begin(), order.end(), [](const Rect& a, const Rect& b) {
        if (a.height != b.height) return a.height > b.height;
        return a.key < b.key;
    });
    std::vector<SheetPage> sheets;
    std::vector<int> used;
    for (const Rect& r : order) {
        if (sheets.empty() || used.back() + r.height > maxSide) {
            sheets.emplace_back();
            used.push_back(0);
        }
        sheets.back().places[r.key] = used.back();
        used.back() += r.height;
    }
    for (std::size_t i = 0; i < sheets.size(); ++i) sheets[i].height = pow2Up(used[i]);
    return sheets;
}

// The rows of a picture a trim band needs.
std::optional<std::pair<int, int>> trimBand(double vmin, double vmax, int height)
{
    if (vmax - vmin > 1.0 + kEps) return std::nullopt;
    const int first = static_cast<int>(std::floor(vmin * height + kEps));
    const int last = static_cast<int>(std::ceil(vmax * height - kEps));
    return std::pair<int, int>{first, std::max(1, std::min(last - first, height))};
}

// Where a corner of an atlas member lands on its page.
std::pair<float, float> atlasUv(float u, float v, int shiftU, int shiftV, int width, int height, int placeX, int placeY, int pad,
                                int pageWidth, int pageHeight)
{
    const double mu = std::clamp(static_cast<double>(u) - shiftU, 0.0, 1.0);
    const double mv = std::clamp(static_cast<double>(v) - shiftV, 0.0, 1.0);
    return {static_cast<float>((placeX + pad + mu * width) / pageWidth), static_cast<float>((placeY + pad + mv * height) / pageHeight)};
}

// Where a corner of a trim member lands on its sheet.
std::pair<float, float> trimUv(float u, float v, int shiftV, int height, int first, int place, int sheetHeight, int pad)
{
    const double mv = static_cast<double>(v) - shiftV;
    return {u, static_cast<float>((place + pad + mv * height - first) / sheetHeight)};
}

}

namespace {

using namespace nativesheets;

constexpr int kTrimOrder = 70;
constexpr int kAtlasOrder = 80;
const char* const kMemoryReason = "stays separate because a page would use more memory than its pictures";

// A picture read from its bytes, so a folder with letters outside ASCII in its name does not matter.
cv::Mat readImage(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty()) return {};
    return cv::imdecode(bytes, cv::IMREAD_UNCHANGED);
}

bool isTrimKind(const std::string& kind) { return kind == "trim" || kind == "railing" || kind == "guard"; }

// One material that may go on a page, with the pictures it shows and what its faces need.
struct Member {
    std::size_t material = 0;
    std::string key;
    std::string slot;
    int width = 0;
    int height = 0;
    std::string signature;
    std::vector<std::size_t> meshes;   // the meshes that show it
    double vmin = 0.0;                 // trim: the V range its faces use, each moved to start in 0 to 1
    double vmax = 0.0;
    std::pair<int, int> band{0, 0};    // trim: first row and row count
    int placeX = 0;
    int placeY = 0;
    int pad = kAtlasPad;
    int pageWidth = 0;
    int pageHeight = 0;
};

struct Skipped {
    std::string material;
    std::string reason;
};

// A text that holds what two materials must share to sit on one page set: their numbers and the roles of their pictures.
std::string signatureOf(const NativeMaterial& m)
{
    char buffer[256];
    std::snprintf(buffer, sizeof(buffer), "%.6f,%.6f,%.6f,%.6f|%.6f|%.6f|%.6f,%.6f,%.6f|%.6f|%d|%.6f|%d", m.baseColour[0], m.baseColour[1],
                  m.baseColour[2], m.baseColour[3], m.metallic, m.roughness, m.emission[0], m.emission[1], m.emission[2],
                  m.emissionStrength, static_cast<int>(m.alpha), m.alphaCutoff, m.doubleSided ? 1 : 0);
    std::string text = buffer;
    std::vector<std::string> roles;
    for (const LibraryTexture& t : m.textures) roles.push_back(t.role + ":" + t.colourSpace);
    std::sort(roles.begin(), roles.end());
    for (const std::string& r : roles) text += "|" + r;
    return text;
}

// The picture of a material for a role, or null.
const LibraryTexture* textureOf(const NativeMaterial& m, const std::string& role)
{
    for (const LibraryTexture& t : m.textures) {
        if (t.role == role) return &t;
    }
    return nullptr;
}

// What a material's pictures are, or the reason they cannot go on a page: one size, 8 or 16 bits, 1, 3 or 4 channels, no role
// twice, and more than a few pixels.
struct PictureCheck {
    std::string reason;
    int width = 0;
    int height = 0;
};

// The size, depth and channels of a picture, zero for one that cannot be read.
struct PictureFacts {
    int width = 0;
    int height = 0;
    int depth = 0;
    int channels = 0;
};

// The facts of a picture, read from the file once and kept for as long as the file stays the same.
PictureFacts factsOf(const fs::path& file, keptwork::Records& known)
{
    const std::string name = pathToUtf8(file);
    const std::string mark = keptwork::markText(keptwork::markOf(file));
    if (const auto kept = known.find(name, mark)) {
        const std::vector<int> numbers = kept->get<std::vector<int>>();
        if (numbers.size() == 4) return {numbers[0], numbers[1], numbers[2], numbers[3]};
    }
    const cv::Mat image = readImage(file);
    if (image.empty()) return {};
    const PictureFacts facts{image.cols, image.rows, image.depth(), image.channels()};
    known.put(name, mark, std::vector<int>{facts.width, facts.height, facts.depth, facts.channels});
    return facts;
}

PictureCheck checkPictures(const NativeMaterial& m, keptwork::Records& known)
{
    PictureCheck out;
    if (m.textures.empty()) {
        out.reason = "has no pictures";
        return out;
    }
    std::set<std::string> roles;
    for (const LibraryTexture& t : m.textures) {
        if (t.file.empty()) {
            out.reason = "has a picture that is not a file";
            return out;
        }
        if (!roles.insert(t.role).second) {
            out.reason = "has two pictures for one role";
            return out;
        }
        const PictureFacts image = factsOf(t.file, known);
        if (image.width == 0 || image.height == 0) {
            out.reason = "has a picture that cannot be read";
            return out;
        }
        if ((image.depth != CV_8U && image.depth != CV_16U) || (image.channels != 1 && image.channels != 3 && image.channels != 4)) {
            out.reason = "has a picture in a format a page cannot hold without a change";
            return out;
        }
        if (out.width == 0) {
            out.width = image.width;
            out.height = image.height;
        } else if (out.width != image.width || out.height != image.height) {
            out.reason = "has pictures of different sizes";
            return out;
        }
    }
    if (out.width <= kTinySide && out.height <= kTinySide) out.reason = "is one colour, kept as a value";
    return out;
}

// The triangles of one slot of a mesh, as the index of their first corner.
template <typename Fn>
void forEachTriangle(const NativeMesh& mesh, const std::string& slot, Fn&& fn)
{
    for (const NativeSubmesh& sub : mesh.submeshes) {
        if (sub.slot != slot) continue;
        for (std::uint32_t i = sub.firstIndex; i + 2 < sub.firstIndex + sub.indexCount; i += 3) fn(i);
    }
}

// The lowest corner UV of a triangle and the whole numbers each axis is moved by to start in 0 to 1.
struct TriangleRange {
    double lowU, lowV, highU, highV;
    int shiftU, shiftV;
};

TriangleRange rangeOf(const std::vector<Float2>& uv, const std::vector<std::uint32_t>& indices, std::uint32_t at)
{
    TriangleRange r{1e30, 1e30, -1e30, -1e30, 0, 0};
    for (std::uint32_t k = 0; k < 3; ++k) {
        const Float2& p = uv[indices[at + k]];
        r.lowU = std::min(r.lowU, static_cast<double>(p.x));
        r.lowV = std::min(r.lowV, static_cast<double>(p.y));
        r.highU = std::max(r.highU, static_cast<double>(p.x));
        r.highV = std::max(r.highV, static_cast<double>(p.y));
    }
    r.shiftU = static_cast<int>(std::floor(r.lowU + kEps));
    r.shiftV = static_cast<int>(std::floor(r.lowV + kEps));
    return r;
}

// Reads the faces of every mesh that shows a member: whether they lie in one copy of the picture, and for a trim the rows
// they use. The reason it does not fit, or empty.
std::string readFaces(const NativeScene& scene, Member& member, bool atlasMode)
{
    bool any = false;
    double vmin = 1e30, vmax = -1e30;
    for (const std::size_t m : member.meshes) {
        const NativeMesh& mesh = scene.meshes[m];
        if (mesh.uvs.empty() || mesh.uvs[0].size() != mesh.positions.size()) return "is shown by a mesh without UVs";
        bool bad = false;
        forEachTriangle(mesh, member.slot, [&](std::uint32_t at) {
            any = true;
            const TriangleRange r = rangeOf(mesh.uvs[0], mesh.indices, at);
            if (!std::isfinite(r.lowU) || !std::isfinite(r.highU) || !std::isfinite(r.lowV) || !std::isfinite(r.highV)) {
                bad = true;
                return;
            }
            if (atlasMode) {
                if (r.highU - r.shiftU > 1.0 + kEps || r.highV - r.shiftV > 1.0 + kEps) bad = true;
            } else {
                vmin = std::min(vmin, r.lowV - r.shiftV);
                vmax = std::max(vmax, r.highV - r.shiftV);
            }
        });
        if (bad) return atlasMode ? "repeats its picture across a face" : "has a face without a usable UV";
    }
    if (!any) return "is shown by no face";
    if (!atlasMode) {
        member.vmin = vmin;
        member.vmax = vmax;
        const auto band = trimBand(vmin, vmax, member.height);
        if (!band) return "repeats its picture more than once across its height";
        member.band = *band;
    }
    return {};
}

// The pixels the pictures of the members take in an engine on their own: each side rounded up to a power of two.
long long separatePixels(const std::vector<const Member*>& members)
{
    long long total = 0;
    for (const Member* m : members) total += static_cast<long long>(pow2Up(m->width)) * pow2Up(m->height);
    return total;
}

// Lays the members of one group out on pages and returns the pages as lists of members, with place, padding and page size
// set. A page that holds more pixels than the separate pictures it replaces is not made, and its pictures stay separate.
std::vector<std::vector<Member*>> layOut(std::vector<Member*>& group, bool atlasMode, std::vector<Skipped>& skipped)
{
    std::map<std::string, Member*> byKey;
    for (Member* m : group) byKey[m->key] = m;
    std::vector<std::vector<Member*>> kept;
    std::vector<std::vector<Member*>> pages;
    const std::vector<int> tries = atlasMode ? std::vector<int>{kAtlasPad, kThinPad} : std::vector<int>{0};
    for (const int pad : tries) {
        pages.clear();
        if (atlasMode) {
            std::vector<Rect> sizes;
            for (const Member* m : group) sizes.push_back({m->key, m->width + 2 * pad, m->height + 2 * pad});
            for (const AtlasPage& page : packRects(sizes)) {
                std::vector<Member*> members;
                for (const auto& [key, place] : page.places) {
                    Member* m = byKey[key];
                    m->placeX = place.first;
                    m->placeY = place.second;
                    m->pad = pad;
                    m->pageWidth = page.width;
                    m->pageHeight = page.height;
                    members.push_back(m);
                }
                pages.push_back(std::move(members));
            }
        } else {
            std::vector<Rect> rows;
            for (const Member* m : group) rows.push_back({m->key, 0, m->band.second + 2 * kTrimPad});
            for (const SheetPage& sheet : stackRows(rows)) {
                std::vector<Member*> members;
                for (const auto& [key, place] : sheet.places) {
                    Member* m = byKey[key];
                    m->placeY = place;
                    m->pad = kTrimPad;
                    m->pageWidth = group.front()->width;
                    m->pageHeight = sheet.height;
                    members.push_back(m);
                }
                std::sort(members.begin(), members.end(), [](const Member* a, const Member* b) { return a->placeY < b->placeY; });
                pages.push_back(std::move(members));
            }
        }
        kept.clear();
        int multi = 0;
        for (const std::vector<Member*>& members : pages) {
            if (members.size() < 2) continue;
            ++multi;
            std::vector<const Member*> view(members.begin(), members.end());
            if (static_cast<long long>(members[0]->pageWidth) * members[0]->pageHeight <= separatePixels(view)) kept.push_back(members);
        }
        if (static_cast<int>(kept.size()) == multi) break;
    }
    std::set<std::string> placed;
    for (const auto& members : kept) {
        for (const Member* m : members) placed.insert(m->key);
    }
    std::set<std::string> alone;
    for (const auto& members : pages) {
        if (members.size() == 1) alone.insert(members[0]->key);
    }
    for (const Member* m : group) {
        if (alone.count(m->key) != 0) skipped.push_back({m->key, "is alone on its page"});
        else if (placed.count(m->key) == 0) skipped.push_back({m->key, kMemoryReason});
    }
    return kept;
}

// A picture as the page needs it: the channel count and bit depth of the page, nothing lost. A grey picture goes into every
// colour channel, a missing alpha is fully opaque, and 8 bits on a 16 bit page become the value times 257.
cv::Mat fitToPage(const cv::Mat& image, int channels, int bits)
{
    cv::Mat out = image;
    if (out.channels() == 1 && channels >= 3) cv::cvtColor(out, out, cv::COLOR_GRAY2BGR);
    if (out.depth() == CV_8U && bits == 16) out.convertTo(out, CV_16U, 257.0);
    if (out.channels() == 3 && channels == 4) {
        std::vector<cv::Mat> planes;
        cv::split(out, planes);
        planes.push_back(cv::Mat(out.rows, out.cols, out.depth() == CV_16U ? CV_16U : CV_8U, cv::Scalar(out.depth() == CV_16U ? 65535 : 255)));
        cv::merge(planes, out);
    }
    return out;
}

// The rows of a trim band of a picture: first - pad to first + rows + pad, going round the top and bottom as the picture repeats.
cv::Mat bandOf(const cv::Mat& picture, int first, int rows, int pad)
{
    const int band = rows + 2 * pad;
    cv::Mat out(band, picture.cols, picture.type());
    for (int k = 0; k < band; ++k) {
        const int row = (((first - pad + k) % picture.rows) + picture.rows) % picture.rows;
        picture.row(row).copyTo(out.row(k));
    }
    return out;
}

// Everything one picture of a page is made from: the pictures of its members and where each goes.
std::string pageInputs(const NativeScene& scene, const std::vector<Member*>& members, const std::string& role, bool atlasMode)
{
    keptwork::Packer inputs;
    inputs.text("page 1");
    inputs.text(role);
    inputs.value(static_cast<char>(atlasMode ? 1 : 0));
    inputs.value(members[0]->pageWidth);
    inputs.value(members[0]->pageHeight);
    for (const Member* m : members) {
        const LibraryTexture* t = textureOf(scene.materials[m->material], role);
        inputs.text(t ? keptwork::fileText(t->file) : std::string());
        inputs.text(t ? t->hash : std::string());
        for (const int v : {m->placeX, m->placeY, m->pad, m->band.first, m->band.second}) inputs.value(v);
    }
    return sha1Hex(inputs.bytes);
}

// Writes one picture of a page, the pictures of the members put in their places, and returns its file or an error text. A
// page an earlier export made from the same pictures stays as it is, so nothing that copies it has to copy it again.
std::string writePage(const NativeScene& scene, const std::vector<Member*>& members, const std::string& role, bool atlasMode,
                      const fs::path& file, LibraryTexture& made, keptwork::Records& pagesMade)
{
    const std::string recordName = pathToUtf8(file.filename());
    const std::string recordInputs = pageInputs(scene, members, role, atlasMode);
    const auto finish = [&](int bits, const std::string& hash) {
        const LibraryTexture* first = textureOf(scene.materials[members[0]->material], role);
        made.file = file;
        made.role = role;
        made.colourSpace = first->colourSpace;
        made.bits = bits;
        made.width = members[0]->pageWidth;
        made.height = members[0]->pageHeight;
        made.hash = hash;
    };
    if (const auto kept = pagesMade.find(recordName, recordInputs)) {
        const std::optional<keptwork::FileMark> mark = keptwork::markOf(file);
        if (mark && keptwork::markText(mark) == kept->at("mark").get<std::string>()) {
            finish(kept->at("bits").get<int>(), kept->at("hash").get<std::string>());
            return {};
        }
    }
    std::vector<cv::Mat> pictures;
    int channels = 1;
    int bits = 8;
    for (const Member* m : members) {
        const LibraryTexture* t = textureOf(scene.materials[m->material], role);
        if (!t) return "a material lost its " + role + " picture";
        cv::Mat image = readImage(t->file);
        if (image.empty()) return pathToUtf8(t->file);
        channels = std::max(channels, image.channels() == 1 ? 1 : (image.channels() == 4 ? 4 : 3));
        if (image.depth() == CV_16U) bits = 16;
        pictures.push_back(std::move(image));
    }
    for (cv::Mat& picture : pictures) picture = fitToPage(picture, channels, bits);
    const int width = members[0]->pageWidth;
    const int height = members[0]->pageHeight;
    const int type = CV_MAKETYPE(bits == 16 ? CV_16U : CV_8U, channels);
    // An unused corner holds the mean colour of the first picture, so it never pulls a strange colour into a mip level.
    cv::Scalar mean = cv::mean(pictures[0]);
    cv::Mat page(height, width, type, mean);
    for (std::size_t i = 0; i < members.size(); ++i) {
        const Member* m = members[i];
        cv::Mat piece;
        cv::Rect where;
        if (atlasMode) {
            cv::copyMakeBorder(pictures[i], piece, m->pad, m->pad, m->pad, m->pad, cv::BORDER_REPLICATE);
            where = cv::Rect(m->placeX, m->placeY, piece.cols, piece.rows);
        } else {
            piece = bandOf(pictures[i], m->band.first, m->band.second, m->pad);
            where = cv::Rect(0, m->placeY, piece.cols, piece.rows);
        }
        piece.copyTo(page(where));
    }
    std::vector<unsigned char> encoded;
    if (!cv::imencode(".png", page, encoded)) return pathToUtf8(file);
    {
        std::ofstream out(file, std::ios::binary);
        out.write(reinterpret_cast<const char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
        if (!out) return pathToUtf8(file);
    }
    const std::string hash = sha1Hex(std::string_view(reinterpret_cast<const char*>(encoded.data()), encoded.size())).substr(0, 16);
    finish(bits, hash);
    pagesMade.put(recordName, recordInputs, {{"mark", keptwork::markText(keptwork::markOf(file))}, {"bits", bits}, {"hash", hash}});
    return {};
}

// A page set placed: the carrier and its members, and the pictures of the page.
struct Placed {
    Member* carrier = nullptr;
    std::vector<Member*> members;
    std::vector<LibraryTexture> textures;
};

// Moves the UVs of one mesh that shows members of placed pages and gives their triangles the carrier's slot. A corner shared
// with triangles that move differently becomes corners of its own, and the corners nothing uses any more are dropped. The
// slots that came together are put side by side again.
void moveMesh(NativeMesh& mesh, const std::map<std::string, std::pair<const Member*, const Member*>>& moved, bool atlasMode,
              const std::vector<NativeMaterial>& materials)
{
    struct Added {
        std::uint32_t source;
        Float2 uv;
    };
    std::vector<Added> added;
    std::map<std::tuple<std::uint32_t, std::string, int, int>, std::uint32_t> made;
    const std::uint32_t base = static_cast<std::uint32_t>(mesh.positions.size());
    std::vector<std::uint32_t> indices = mesh.indices;
    std::vector<std::string> slots(indices.size() / 3);
    for (const NativeSubmesh& sub : mesh.submeshes) {
        const auto found = moved.find(sub.slot);
        for (std::uint32_t at = sub.firstIndex; at + 2 < sub.firstIndex + sub.indexCount; at += 3) {
            if (found == moved.end()) {
                slots[at / 3] = sub.slot;
                continue;
            }
            const Member* member = found->second.first;
            const Member* carrier = found->second.second;
            slots[at / 3] = carrier->slot;
            const TriangleRange r = rangeOf(mesh.uvs[0], mesh.indices, at);
            const int shiftU = atlasMode ? r.shiftU : 0;
            for (std::uint32_t k = 0; k < 3; ++k) {
                const std::uint32_t source = mesh.indices[at + k];
                const auto key = std::make_tuple(source, member->key, shiftU, r.shiftV);
                auto have = made.find(key);
                if (have == made.end()) {
                    const Float2 uv = mesh.uvs[0][source];
                    const auto placed = atlasMode ? atlasUv(uv.x, uv.y, shiftU, r.shiftV, member->width, member->height, member->placeX,
                                                            member->placeY, member->pad, member->pageWidth, member->pageHeight)
                                                  : trimUv(uv.x, uv.y, r.shiftV, member->height, member->band.first, member->placeY,
                                                           member->pageHeight, member->pad);
                    added.push_back({source, Float2{placed.first, placed.second}});
                    have = made.emplace(key, base + static_cast<std::uint32_t>(added.size() - 1)).first;
                }
                indices[at + k] = have->second;
            }
        }
    }
    // The new corners copy everything of the corner they came from but the first UV set.
    const auto extend = [&](auto& list) {
        if (list.size() != base) return;
        for (const Added& a : added) list.push_back(list[a.source]);
    };
    extend(mesh.positions);
    extend(mesh.normals);
    extend(mesh.tangents);
    extend(mesh.colours);
    extend(mesh.weathering);
    for (std::size_t s = 0; s < mesh.uvs.size(); ++s) {
        extend(mesh.uvs[s]);
        if (s == 0 && mesh.uvs[0].size() == base + added.size()) {
            for (std::size_t i = 0; i < added.size(); ++i) mesh.uvs[0][base + i] = added[i].uv;
        }
    }
    // Triangles by slot, slots in the order of first use.
    std::vector<std::string> order;
    for (const std::string& s : slots) {
        if (std::find(order.begin(), order.end(), s) == order.end()) order.push_back(s);
    }
    std::vector<std::uint32_t> sorted;
    std::vector<NativeSubmesh> submeshes;
    for (const std::string& s : order) {
        NativeSubmesh sub;
        sub.slot = s;
        sub.firstIndex = static_cast<std::uint32_t>(sorted.size());
        for (std::size_t t = 0; t < slots.size(); ++t) {
            if (slots[t] != s) continue;
            sorted.insert(sorted.end(), indices.begin() + static_cast<std::ptrdiff_t>(t * 3), indices.begin() + static_cast<std::ptrdiff_t>(t * 3 + 3));
        }
        sub.indexCount = static_cast<std::uint32_t>(sorted.size()) - sub.firstIndex;
        submeshes.push_back(std::move(sub));
    }
    // Drop the corners no triangle uses, keeping the order of the rest.
    const std::size_t count = mesh.positions.size();
    std::vector<std::uint32_t> remap(count, 0xffffffffu);
    for (const std::uint32_t i : sorted) remap[i] = 0;
    std::uint32_t next = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (remap[i] == 0) remap[i] = next++;
    }
    const auto compact = [&](auto& list) {
        if (list.size() != count) return;
        std::decay_t<decltype(list)> out;
        out.reserve(next);
        for (std::size_t i = 0; i < count; ++i) {
            if (remap[i] != 0xffffffffu) out.push_back(list[i]);
        }
        list = std::move(out);
    };
    compact(mesh.positions);
    compact(mesh.normals);
    compact(mesh.tangents);
    compact(mesh.colours);
    compact(mesh.weathering);
    for (auto& set : mesh.uvs) compact(set);
    for (std::uint32_t& i : sorted) i = remap[i];
    mesh.indices = std::move(sorted);
    mesh.submeshes = std::move(submeshes);
    (void)materials;
    setMeshHash(mesh);
}

// Runs one mode on the meshes its instances take: finds the materials that may share pages, writes the pages into the work
// folder, puts each page on the first material of its members, moves the UVs and slots of every mesh that shows the others
// and takes the merged materials out of the scene. The textures step then copies the pages like any other picture.
Status runSheets(NativeBuildContext& context, bool atlasMode)
{
    nativeexport::State* state = nativeexport::g_state;
    if (!state) return {};
    if (atlasMode ? !state->atlas : !state->trimSheet) return {};
    NativeScene& scene = context.scene;
    const char* name = atlasMode ? "atlas" : "trim_sheet";
    std::vector<Skipped> skipped;
    Json report = Json::object();
    report["mode"] = atlasMode ? "atlas" : "trim";
    report["materials_before"] = static_cast<long long>(scene.materials.size());
    long long picturesBefore = 0, picturesAfter = 0, pixelsBefore = 0, pixelsAfter = 0;
    Json pages = Json::array();

    // Which instances each mesh has, and which meshes a mode takes: every instance of it is wanted and all show the same
    // materials.
    std::vector<std::vector<std::size_t>> instancesOf(scene.meshes.size());
    for (std::size_t i = 0; i < scene.instances.size(); ++i) {
        if (scene.instances[i].mesh < scene.meshes.size()) instancesOf[scene.instances[i].mesh].push_back(i);
    }
    std::map<std::string, double> largest;
    if (atlasMode) {
        for (const NativeInstance& inst : scene.instances) {
            if (!inst.library || inst.mesh >= scene.meshes.size()) continue;
            const NativeMesh& mesh = scene.meshes[inst.mesh];
            double side = 0.0;
            for (int axis = 0; axis < 3; ++axis) {
                const float lo = axis == 0 ? mesh.boundsMin.x : (axis == 1 ? mesh.boundsMin.y : mesh.boundsMin.z);
                const float hi = axis == 0 ? mesh.boundsMax.x : (axis == 1 ? mesh.boundsMax.y : mesh.boundsMax.z);
                double scale = 0.0;
                for (int row = 0; row < 3; ++row) {
                    const double c = inst.transform[static_cast<std::size_t>(axis * 4 + row)];
                    scale += c * c;
                }
                side = std::max(side, (static_cast<double>(hi) - lo) * std::sqrt(scale));
            }
            double& big = largest[inst.library->asset];
            big = std::max(big, side);
        }
    }
    const auto wanted = [&](const NativeInstance& inst) {
        if (!atlasMode) return isTrimKind(inst.kind);
        if (!inst.library || state->link) return false;
        const auto found = largest.find(inst.library->asset);
        return found != largest.end() && found->second <= kSmallItemSize;
    };
    const SceneMaterials shown(scene);
    std::vector<char> eligible(scene.meshes.size(), 0);
    for (std::size_t m = 0; m < scene.meshes.size(); ++m) {
        const NativeMesh& mesh = scene.meshes[m];
        bool ok = !instancesOf[m].empty() && mesh.lods.empty() && !mesh.uvs.empty() && mesh.uvs[0].size() == mesh.positions.size();
        for (const std::size_t i : instancesOf[m]) {
            const NativeInstance& inst = scene.instances[i];
            if (!wanted(inst)) ok = false;
            for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
                if (shown.ofInstance(inst, mesh, s) != shown.ofMesh(m, s)) ok = false;
            }
        }
        eligible[m] = ok ? 1 : 0;
    }
    // A material may go on a page when only such meshes show it, on the slot of its own name: the faces are told by slot.
    std::vector<std::vector<std::size_t>> users(scene.materials.size());
    std::set<std::size_t> shared;
    std::map<std::string, std::size_t> slotTaken;
    for (std::size_t i = 0; i < scene.materials.size(); ++i) {
        if (const auto [at, fresh] = slotTaken.emplace(scene.materials[i].slot, i); !fresh) shared.insert({at->second, i});
    }
    const auto use = [&](std::size_t material, std::size_t m, const std::string& slot) {
        if (material == SceneMaterials::kNone) return;
        if (!eligible[m] || scene.materials[material].slot != slot) {
            shared.insert(material);
        } else if (std::find(users[material].begin(), users[material].end(), m) == users[material].end()) {
            users[material].push_back(m);
        }
    };
    for (std::size_t m = 0; m < scene.meshes.size(); ++m) {
        const NativeMesh& mesh = scene.meshes[m];
        for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
            if (instancesOf[m].empty()) use(shown.ofMesh(m, s), m, mesh.submeshes[s].slot);
            for (const std::size_t i : instancesOf[m]) use(shown.ofInstance(scene.instances[i], mesh, s), m, mesh.submeshes[s].slot);
        }
    }

    // The materials that may go on a page.
    std::vector<std::size_t> candidates;
    for (std::size_t i = 0; i < scene.materials.size(); ++i) {
        if (!users[i].empty() && shared.count(i) == 0) candidates.push_back(i);
    }
    std::vector<PictureCheck> checks(candidates.size());
    // The atlas and the trim sheets each have their own record, since a record drops what its step did not ask for.
    const fs::path recordStem = state->work.empty() ? fs::path() : state->work / "kept" / (atlasMode ? "atlas" : "trim");
    const auto recordFile = [&](const char* ending) { return recordStem.empty() ? fs::path() : fs::path(recordStem).concat(ending); };
    keptwork::Records pictureFacts(recordFile("_pictures.bin"));
    tbb::parallel_for(std::size_t(0), candidates.size(), [&](std::size_t k) { checks[k] = checkPictures(scene.materials[candidates[k]], pictureFacts); });
    pictureFacts.save();
    std::vector<Member> members;
    for (std::size_t k = 0; k < candidates.size(); ++k) {
        const NativeMaterial& material = scene.materials[candidates[k]];
        if (material.alpha == NativeAlpha::Blend) {
            skipped.push_back({material.key, "is see-through"});
            continue;
        }
        if (!checks[k].reason.empty()) {
            skipped.push_back({material.key, checks[k].reason});
            continue;
        }
        Member member;
        member.material = candidates[k];
        member.key = material.key;
        member.slot = material.slot;
        member.width = checks[k].width;
        member.height = checks[k].height;
        member.signature = signatureOf(material);
        member.meshes = users[candidates[k]];
        if (const std::string reason = readFaces(scene, member, atlasMode); !reason.empty()) {
            skipped.push_back({material.key, reason});
            continue;
        }
        members.push_back(std::move(member));
    }

    // Groups of members that may share pages: the same print, and for a trim sheet the same picture width, since a sheet
    // repeats along U exactly as its pictures did.
    std::map<std::string, std::vector<Member*>> groups;
    for (Member& m : members) groups[m.signature + (atlasMode ? std::string() : "|w" + std::to_string(m.width))].push_back(&m);
    std::vector<Placed> placed;
    for (auto& [signature, group] : groups) {
        std::sort(group.begin(), group.end(), [](const Member* a, const Member* b) { return a->key < b->key; });
        if (group.size() < 2) {
            skipped.push_back({group[0]->key, "is the only one of its kind"});
            continue;
        }
        for (std::vector<Member*>& pageMembers : layOut(group, atlasMode, skipped)) {
            Placed p;
            p.carrier = pageMembers.front();
            p.members = std::move(pageMembers);
            placed.push_back(std::move(p));
        }
    }
    std::sort(placed.begin(), placed.end(), [](const Placed& a, const Placed& b) { return a.carrier->key < b.carrier->key; });
    if (!placed.empty()) {
        const fs::path folder = state->work / "sheets";
        std::error_code ec;
        fs::create_directories(folder, ec);
        struct Job {
            std::size_t page;
            std::string role;
            std::size_t slot;
        };
        std::vector<Job> jobs;
        for (std::size_t p = 0; p < placed.size(); ++p) {
            std::vector<std::string> roles;
            for (const LibraryTexture& t : scene.materials[placed[p].carrier->material].textures) roles.push_back(t.role);
            std::sort(roles.begin(), roles.end());
            placed[p].textures.resize(roles.size());
            for (std::size_t r = 0; r < roles.size(); ++r) jobs.push_back({p, roles[r], r});
        }
        std::vector<std::string> failed(jobs.size());
        keptwork::Records pagesMade(recordFile("_pages.bin"));
        tbb::parallel_for(std::size_t(0), jobs.size(), [&](std::size_t j) {
            if (context.stop.stop_requested()) return;
            const Job& job = jobs[j];
            std::string part;
            for (const char c : job.role) part.push_back(std::isalnum(static_cast<unsigned char>(c)) ? c : '_');
            const std::string file = std::string(atlasMode ? "atlas" : "trim") + std::to_string(job.page + 1) + "_" + part + ".png";
            failed[j] = writePage(scene, placed[job.page].members, job.role, atlasMode, folder / pathFromUtf8(file), placed[job.page].textures[job.slot], pagesMade);
        });
        pagesMade.save();
        if (context.stop.stop_requested()) return fail(ErrorCode::Cancelled, "The export was stopped.");
        for (const std::string& problem : failed) {
            if (!problem.empty()) return fail(ErrorCode::BadFile, "The picture " + problem + " could not be put on a " + (atlasMode ? "texture atlas." : "trim sheet."));
        }

        // The UVs and slots of every mesh that shows a merged material.
        std::map<std::string, std::pair<const Member*, const Member*>> moved;
        std::set<std::size_t> touched;
        for (const Placed& p : placed) {
            for (const Member* m : p.members) {
                moved[m->slot] = {m, p.carrier};
                for (const std::size_t mesh : m->meshes) touched.insert(mesh);
            }
        }
        const std::vector<std::size_t> touchedList(touched.begin(), touched.end());
        // The material each instance of a touched mesh names on each slot, before the slots change.
        std::map<std::size_t, std::map<std::string, std::string>> namedBefore;
        for (const std::size_t mesh : touchedList) {
            for (const std::size_t i : instancesOf[mesh]) {
                const std::vector<std::string>& named = scene.instances[i].materials;
                for (std::size_t s = 0; s < scene.meshes[mesh].submeshes.size() && s < named.size(); ++s) {
                    namedBefore[i][scene.meshes[mesh].submeshes[s].slot] = named[s];
                }
            }
        }
        tbb::parallel_for(std::size_t(0), touchedList.size(), [&](std::size_t k) {
            moveMesh(scene.meshes[touchedList[k]], moved, atlasMode, scene.materials);
        });
        for (auto& [i, before] : namedBefore) {
            NativeInstance& inst = scene.instances[i];
            inst.materials.clear();
            for (const NativeSubmesh& sub : scene.meshes[inst.mesh].submeshes) {
                const auto page = moved.find(sub.slot);
                inst.materials.push_back(page != moved.end() ? page->second.second->key : before[sub.slot]);
            }
        }
        // Two meshes that came out equal are one mesh.
        std::map<std::string, std::size_t> byHash;
        std::vector<std::size_t> newIndex(scene.meshes.size());
        std::vector<NativeMesh> meshes;
        for (std::size_t m = 0; m < scene.meshes.size(); ++m) {
            const auto found = byHash.find(scene.meshes[m].hash);
            if (found != byHash.end() && !scene.meshes[m].hash.empty()) {
                newIndex[m] = found->second;
                continue;
            }
            newIndex[m] = meshes.size();
            byHash[scene.meshes[m].hash] = meshes.size();
            meshes.push_back(std::move(scene.meshes[m]));
        }
        scene.meshes = std::move(meshes);
        for (NativeInstance& inst : scene.instances) {
            if (inst.mesh < newIndex.size()) inst.mesh = newIndex[inst.mesh];
        }

        // The pages go on the carriers, and the merged materials leave the scene.
        std::set<std::string> gone;
        for (const Placed& p : placed) {
            for (const Member* m : p.members) {
                const long long pictures = static_cast<long long>(scene.materials[m->material].textures.size());
                picturesBefore += pictures;
                pixelsBefore += static_cast<long long>(m->width) * m->height * pictures;
                if (m != p.carrier) gone.insert(m->key);
            }
        }
        for (Placed& p : placed) {
            NativeMaterial& carrier = scene.materials[p.carrier->material];
            Sha1 sha;
            sha.add(carrier.hash);
            for (const LibraryTexture& t : p.textures) sha.add(t.hash);
            carrier.hash = sha.finish();
            carrier.textures = p.textures;
            Json entry = Json::object();
            entry["carrier"] = p.carrier->key;
            Json names = Json::array();
            for (const Member* m : p.members) names.push_back(m->key);
            entry["members"] = names;
            entry["width"] = p.carrier->pageWidth;
            entry["height"] = p.carrier->pageHeight;
            Json files = Json::array();
            std::vector<std::string> fileNames;
            for (const LibraryTexture& t : p.textures) fileNames.push_back(pathToUtf8(t.file.filename()));
            std::sort(fileNames.begin(), fileNames.end());
            for (const std::string& f : fileNames) files.push_back(f);
            entry["files"] = files;
            pages.push_back(std::move(entry));
            picturesAfter += static_cast<long long>(p.textures.size());
            pixelsAfter += static_cast<long long>(p.carrier->pageWidth) * p.carrier->pageHeight * static_cast<long long>(p.textures.size());
        }
        std::erase_if(scene.materials, [&](const NativeMaterial& m) { return gone.count(m.key) != 0; });
    }
    report["pages"] = pages;
    Json list = Json::array();
    std::sort(skipped.begin(), skipped.end(), [](const Skipped& a, const Skipped& b) { return a.material < b.material; });
    for (const Skipped& s : skipped) list.push_back(Json{{"material", s.material}, {"reason", s.reason}});
    report["skipped"] = list;
    report["materials_after"] = static_cast<long long>(scene.materials.size());
    report["pictures_before"] = picturesBefore;
    report["pictures_after"] = picturesAfter;
    report["pixels_before"] = pixelsBefore;
    report["pixels_after"] = pixelsAfter;
    if (atlasMode && state->link) report["note"] = "Library parts of an engine link are sent as their own files, so none was put on a page.";
    state->sheets[name] = std::move(report);
    return {};
}

class TrimSheetStep : public NativeStep {
public:
    std::string_view id() const override { return "trim_sheet"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return kTrimOrder; }
    Status run(NativeBuildContext& context) const override { return runSheets(context, false); }
};

class AtlasStep : public NativeStep {
public:
    std::string_view id() const override { return "atlas"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return kAtlasOrder; }
    Status run(NativeBuildContext& context) const override { return runSheets(context, true); }
};

const NativeStepRegistrar trimRegistrar(std::make_unique<TrimSheetStep>());
const NativeStepRegistrar atlasRegistrar(std::make_unique<AtlasStep>());

}

}
