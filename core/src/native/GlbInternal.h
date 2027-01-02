#pragma once

#include "../Sha1.h"

#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/GlbReader.h"
#include "plynth/core/native/GlbWriter.h"
#include "plynth/core/native/NativeScene.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// Helpers shared by the GLB writer and reader, the link bundle and the converters. Not a public header.
namespace plynth::glbi {

namespace fs = std::filesystem;

// Plynth world to glTF: (x, y, z) becomes (x, z, -y). Column major.
inline constexpr NativeMatrix kToGltf{1, 0, 0, 0, 0, 0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1};
inline constexpr NativeMatrix kFromGltf{1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1};

// a times b, column major.
inline NativeMatrix multiply(const NativeMatrix& a, const NativeMatrix& b)
{
    NativeMatrix out{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            double sum = 0.0;
            for (int k = 0; k < 4; ++k) sum += a[static_cast<std::size_t>(k * 4 + row)] * b[static_cast<std::size_t>(col * 4 + k)];
            out[static_cast<std::size_t>(col * 4 + row)] = sum;
        }
    }
    return out;
}

// A node matrix in glTF axes from a placement in Plynth axes.
inline NativeMatrix matrixToGltf(const NativeMatrix& plynth) { return multiply(multiply(kToGltf, plynth), kFromGltf); }

// A placement in Plynth axes from a node matrix in glTF axes.
inline NativeMatrix matrixFromGltf(const NativeMatrix& gltf) { return multiply(multiply(kFromGltf, gltf), kToGltf); }

// A point of a matrix.
inline std::array<double, 3> transformPoint(const NativeMatrix& m, double x, double y, double z)
{
    return {m[0] * x + m[4] * y + m[8] * z + m[12], m[1] * x + m[5] * y + m[9] * z + m[13],
            m[2] * x + m[6] * y + m[10] * z + m[14]};
}

// A matrix from translation, rotation quaternion (x, y, z, w) and scale, as glTF defines TRS.
inline NativeMatrix matrixFromTrs(const std::array<double, 3>& t, const std::array<double, 4>& q, const std::array<double, 3>& s)
{
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    NativeMatrix m{};
    m[0] = (1 - 2 * (y * y + z * z)) * s[0];
    m[1] = (2 * (x * y + z * w)) * s[0];
    m[2] = (2 * (x * z - y * w)) * s[0];
    m[4] = (2 * (x * y - z * w)) * s[1];
    m[5] = (1 - 2 * (x * x + z * z)) * s[1];
    m[6] = (2 * (y * z + x * w)) * s[1];
    m[8] = (2 * (x * z + y * w)) * s[2];
    m[9] = (2 * (y * z - x * w)) * s[2];
    m[10] = (1 - 2 * (x * x + y * y)) * s[2];
    m[12] = t[0];
    m[13] = t[1];
    m[14] = t[2];
    m[15] = 1.0;
    return m;
}

// Splits a matrix into translation, rotation quaternion and scale (no shear).
inline void decomposeMatrix(const NativeMatrix& m, std::array<double, 3>& t, std::array<double, 4>& q, std::array<double, 3>& s)
{
    t = {m[12], m[13], m[14]};
    s = {std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]), std::sqrt(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]),
         std::sqrt(m[8] * m[8] + m[9] * m[9] + m[10] * m[10])};
    for (double& v : s) {
        if (v == 0.0) v = 1.0;
    }
    const double r00 = m[0] / s[0], r10 = m[1] / s[0], r20 = m[2] / s[0];
    const double r01 = m[4] / s[1], r11 = m[5] / s[1], r21 = m[6] / s[1];
    const double r02 = m[8] / s[2], r12 = m[9] / s[2], r22 = m[10] / s[2];
    const double trace = r00 + r11 + r22;
    if (trace > 0.0) {
        const double k = std::sqrt(trace + 1.0) * 2.0;
        q = {(r21 - r12) / k, (r02 - r20) / k, (r10 - r01) / k, 0.25 * k};
    } else if (r00 > r11 && r00 > r22) {
        const double k = std::sqrt(1.0 + r00 - r11 - r22) * 2.0;
        q = {0.25 * k, (r01 + r10) / k, (r02 + r20) / k, (r21 - r12) / k};
    } else if (r11 > r22) {
        const double k = std::sqrt(1.0 + r11 - r00 - r22) * 2.0;
        q = {(r01 + r10) / k, 0.25 * k, (r12 + r21) / k, (r02 - r20) / k};
    } else {
        const double k = std::sqrt(1.0 + r22 - r00 - r11) * 2.0;
        q = {(r02 + r20) / k, (r12 + r21) / k, 0.25 * k, (r10 - r01) / k};
    }
}

// What buildMeshGlb gives for a mesh and the size of its file, without putting the file's bytes together.
GlbMeshFile planMeshGlb(const NativeMesh& mesh, std::uint64_t& size);

// Reads a GLB file as readGlb does. The hashes it had to work out from texture files go into made, by file.
GlbRead readGlbNotingHashes(const std::filesystem::path& file, const GlbReadOptions& options, std::map<std::string, std::string>& made);

// Base64 of bytes.
inline std::string base64Encode(const unsigned char* data, std::size_t size)
{
    static constexpr char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((size + 2) / 3 * 4);
    for (std::size_t i = 0; i < size; i += 3) {
        const std::uint32_t a = data[i];
        const std::uint32_t b = i + 1 < size ? data[i + 1] : 0;
        const std::uint32_t c = i + 2 < size ? data[i + 2] : 0;
        const std::uint32_t triple = (a << 16) | (b << 8) | c;
        out.push_back(digits[(triple >> 18) & 63]);
        out.push_back(digits[(triple >> 12) & 63]);
        out.push_back(i + 1 < size ? digits[(triple >> 6) & 63] : '=');
        out.push_back(i + 2 < size ? digits[triple & 63] : '=');
    }
    return out;
}

// Bytes of base64 text. False when a character is not base64.
inline bool base64Decode(std::string_view text, std::vector<std::byte>& out)
{
    std::uint32_t buffer = 0;
    int bits = 0;
    for (const char c : text) {
        int value = -1;
        if (c >= 'A' && c <= 'Z') value = c - 'A';
        else if (c >= 'a' && c <= 'z') value = c - 'a' + 26;
        else if (c >= '0' && c <= '9') value = c - '0' + 52;
        else if (c == '+' || c == '-') value = 62;
        else if (c == '/' || c == '_') value = 63;
        else if (c == '=' || c == '\r' || c == '\n') continue;
        if (value < 0) return false;
        buffer = (buffer << 6) | static_cast<std::uint32_t>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<std::byte>((buffer >> bits) & 0xff));
        }
    }
    return true;
}

// A file path as a glTF URI: forward slashes, with the characters a URI does not allow written as %XX.
inline std::string uriFromPath(const fs::path& path)
{
    const std::string text = pathToUtf8(path);
    std::string out;
    for (const char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        const bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                           c == '.' || c == '/' || c == '~' || c == ':' || c >= 0x80;
        if (plain) {
            out.push_back(ch);
        } else {
            char buffer[4];
            std::snprintf(buffer, sizeof buffer, "%%%02X", c);
            out += buffer;
        }
    }
    return out;
}

// The path a glTF URI names, with %XX turned back.
inline fs::path pathFromUri(std::string_view uri)
{
    std::string out;
    for (std::size_t i = 0; i < uri.size(); ++i) {
        if (uri[i] == '%' && i + 2 < uri.size() && std::isxdigit(static_cast<unsigned char>(uri[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(uri[i + 2]))) {
            out.push_back(static_cast<char>(std::stoi(std::string(uri.substr(i + 1, 2)), nullptr, 16)));
            i += 2;
        } else {
            out.push_back(uri[i]);
        }
    }
    return pathFromUtf8(out);
}

// A path relative to a folder when it can be written that way without leaving the drive, otherwise the path itself.
// Purely by the text of the paths, so reading it back with resolvePath gives the same path.
inline std::string relativeText(const fs::path& file, const fs::path& folder)
{
    const fs::path relative = file.lexically_relative(folder);
    if (relative.empty() || file.is_relative()) return uriFromPath(file.lexically_normal());
    return uriFromPath(relative);
}

// A path written by relativeText, resolved against the folder.
inline fs::path resolvePath(std::string_view text, const fs::path& folder)
{
    const fs::path path = pathFromUri(text);
    if (path.is_absolute()) return path.lexically_normal();
    return (folder / path).lexically_normal();
}

// A path as plain text: relative to the folder when it can be written so by the text of the paths, else absolute.
inline std::string plainPathText(const fs::path& file, const fs::path& folder)
{
    if (!folder.empty() && file.is_absolute()) {
        const fs::path relative = file.lexically_relative(folder);
        if (!relative.empty()) return pathToUtf8(relative);
    }
    return pathToUtf8(file);
}

// A path written by plainPathText, resolved against the folder.
inline fs::path resolvePlainPath(std::string_view text, const fs::path& folder)
{
    const fs::path path = pathFromUtf8(std::string(text));
    if (path.is_absolute() || folder.empty()) return path.lexically_normal();
    return (folder / path).lexically_normal();
}

// The 16 hex digits of a number.
inline std::string hex16(std::uint64_t value)
{
    char out[17];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(value));
    return std::string(out, 16);
}

// The size and bit depth of a PNG or JPEG file, from its header. Zero for another format.
struct ImageFacts {
    int width = 0;
    int height = 0;
    int bits = 8;
};

inline ImageFacts imageFactsOf(const fs::path& file)
{
    ImageFacts facts;
    std::ifstream in(file, std::ios::binary);
    if (!in) return facts;
    unsigned char head[26] = {};
    in.read(reinterpret_cast<char*>(head), sizeof head);
    const auto big = [&](int at) { return (head[at] << 24) | (head[at + 1] << 16) | (head[at + 2] << 8) | head[at + 3]; };
    if (in.gcount() >= 25 && head[0] == 0x89 && head[1] == 'P' && head[2] == 'N' && head[3] == 'G') {
        facts.width = big(16);
        facts.height = big(20);
        facts.bits = head[24] == 16 ? 16 : 8;
        return facts;
    }
    if (head[0] == 0xFF && head[1] == 0xD8) {
        in.clear();
        in.seekg(2);
        for (int guard = 0; guard < 200 && in; ++guard) {
            int marker = in.get();
            while (marker == 0xFF && in) marker = in.get();
            if (!in) break;
            unsigned char len[2];
            in.read(reinterpret_cast<char*>(len), 2);
            const int size = (len[0] << 8) | len[1];
            if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
                unsigned char frame[5];
                in.read(reinterpret_cast<char*>(frame), 5);
                facts.height = (frame[1] << 8) | frame[2];
                facts.width = (frame[3] << 8) | frame[4];
                return facts;
            }
            in.seekg(size - 2, std::ios::cur);
        }
    }
    return facts;
}

// The lower case extension of a path, with the dot.
inline std::string lowerExtension(const fs::path& path)
{
    std::string ext = pathToUtf8(path.extension());
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

// The MIME type of a picture glTF may hold, empty for any other file.
inline std::string imageMime(const fs::path& path)
{
    const std::string ext = lowerExtension(path);
    if (ext == ".png") return "image/png";
    if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
    return {};
}

// The 40 hex digits that stand for a material's values and texture hashes, for a material read from a file that
// did not carry its own.
inline std::string materialHashOf(const NativeMaterial& m)
{
    Sha1 sha;
    char number[40];
    const auto add = [&](double value) {
        std::snprintf(number, sizeof number, "%.9g|", value);
        sha.add(std::string_view(number));
    };
    sha.add(m.key + "|" + m.slot + "|" + m.library + "|");
    for (const float c : m.baseColour) add(c);
    add(m.metallic);
    add(m.roughness);
    for (const float c : m.emission) add(c);
    add(m.emissionStrength);
    add(static_cast<int>(m.alpha));
    add(m.alphaCutoff);
    add(m.doubleSided ? 1 : 0);
    add(m.tileSize);
    for (const LibraryTexture& t : m.textures) sha.add(t.role + "=" + t.hash + "|" + t.colourSpace + "|");
    return sha.finish();
}

}

namespace plynth {

// The streams and, when bytes is given, the bytes of one mesh's GLB, without touching the disk.
GlbMeshFile buildMeshGlb(const NativeMesh& mesh, std::string* bytes);

}
