#include "plynth/core/catalog/AssetMount.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <tuple>

namespace plynth {

namespace {

using Matrix = std::array<std::array<int, 3>, 3>;
using Direction = std::array<int, 3>;

// The cosine and sine of a quarter turn in degrees, as whole numbers.
std::pair<int, int> quarterCosSin(int degrees)
{
    switch (((degrees % 360) + 360) % 360) {
    case 90: return {0, 1};
    case 180: return {-1, 0};
    case 270: return {0, -1};
    default: return {1, 0};
    }
}

// The product of two matrices.
Matrix times(const Matrix& a, const Matrix& b)
{
    Matrix out{};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            int sum = 0;
            for (int k = 0; k < 3; ++k) sum += a[r][k] * b[k][c];
            out[r][c] = sum;
        }
    }
    return out;
}

// The matrix that turns about X, then Y, then Z, the same as the cleanup job's user_matrix.
Matrix turnMatrix(const QuarterTurns& turns)
{
    const auto [cx, sx] = quarterCosSin(turns[0]);
    const auto [cy, sy] = quarterCosSin(turns[1]);
    const auto [cz, sz] = quarterCosSin(turns[2]);
    const Matrix x{{{1, 0, 0}, {0, cx, -sx}, {0, sx, cx}}};
    const Matrix y{{{cy, 0, sy}, {0, 1, 0}, {-sy, 0, cy}}};
    const Matrix z{{{cz, -sz, 0}, {sz, cz, 0}, {0, 0, 1}}};
    return times(z, times(y, x));
}

// A direction turned by a matrix.
Direction turnBy(const Matrix& m, const Direction& d)
{
    Direction out{};
    for (int r = 0; r < 3; ++r) out[r] = m[r][0] * d[0] + m[r][1] * d[1] + m[r][2] * d[2];
    return out;
}

// The unit direction a face points along.
Direction faceDirection(MountFace face)
{
    switch (face) {
    case MountFace::Top: return {0, 0, 1};
    case MountFace::Bottom: return {0, 0, -1};
    case MountFace::Back: return {0, 1, 0};
    case MountFace::Front: return {0, -1, 0};
    case MountFace::Left: return {-1, 0, 0};
    case MountFace::Right: return {1, 0, 0};
    }
    return {0, 0, 1};
}

// The face that points along a unit direction.
MountFace faceAlong(const Direction& d)
{
    for (MountFace face : {MountFace::Top, MountFace::Bottom, MountFace::Back, MountFace::Front, MountFace::Left, MountFace::Right}) {
        if (faceDirection(face) == d) return face;
    }
    return MountFace::Top;
}

// The lower case words of a text: runs of letters and digits.
std::set<std::string> wordsOf(std::string_view text)
{
    std::set<std::string> words;
    std::string word;
    for (char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (std::isalnum(c)) {
            word += static_cast<char>(std::tolower(c));
        } else if (!word.empty()) {
            words.insert(word);
            word.clear();
        }
    }
    if (!word.empty()) words.insert(word);
    return words;
}

// Says whether any of the words is in the set.
bool hasAny(const std::set<std::string>& words, std::initializer_list<const char*> wanted)
{
    return std::any_of(wanted.begin(), wanted.end(), [&](const char* w) { return words.count(w) > 0; });
}

// The kind one text names, Unknown when it names none or more than one.
MountKind kindOfText(std::string_view text)
{
    const std::set<std::string> words = wordsOf(text);
    const bool light = hasAny(words, {"lamp", "lamps", "light", "lights", "lighting", "luminaire", "fixture", "bulb", "led"});
    const bool ceiling = hasAny(words, {"pendant", "pendants", "chandelier", "ceiling", "suspension", "hanging"});
    const bool wall = hasAny(words, {"sconce", "sconces"}) ||
                      (words.count("wall") > 0 && (light || hasAny(words, {"mirror", "clock", "picture", "painting"})));
    const bool stand = hasAny(words, {"torchiere", "bollard", "bollards"}) || (light && hasAny(words, {"floor", "table", "desk", "bedside", "standing"}));
    const int named = int(ceiling) + int(wall) + int(stand);
    if (named != 1) return MountKind::Unknown;
    return ceiling ? MountKind::Ceiling : wall ? MountKind::Wall : MountKind::Stand;
}

// A whole number triple read from JSON: three quarter turns.
bool turnsFrom(const Json& json, QuarterTurns& out)
{
    if (!json.is_array() || json.size() != 3) return false;
    for (std::size_t i = 0; i < 3; ++i) {
        if (!json[i].is_number_integer()) return false;
        const int v = json[i].get<int>();
        if (v != 0 && v != 90 && v != 180 && v != 270) return false;
        out[i] = v;
    }
    return true;
}

}

// The file name of a mount kind.
std::string_view mountKindName(MountKind kind)
{
    switch (kind) {
    case MountKind::Unknown: return "unknown";
    case MountKind::Ceiling: return "ceiling";
    case MountKind::Wall: return "wall";
    case MountKind::Stand: return "stand";
    }
    return "unknown";
}

// The mount kind with this file name.
std::optional<MountKind> mountKindFromName(std::string_view name)
{
    for (MountKind kind : {MountKind::Unknown, MountKind::Ceiling, MountKind::Wall, MountKind::Stand}) {
        if (mountKindName(kind) == name) return kind;
    }
    return std::nullopt;
}

// The file name of a face.
std::string_view mountFaceName(MountFace face)
{
    switch (face) {
    case MountFace::Top: return "top";
    case MountFace::Bottom: return "bottom";
    case MountFace::Back: return "back";
    case MountFace::Front: return "front";
    case MountFace::Left: return "left";
    case MountFace::Right: return "right";
    }
    return "top";
}

// The face with this file name.
std::optional<MountFace> mountFaceFromName(std::string_view name)
{
    for (MountFace face : {MountFace::Top, MountFace::Bottom, MountFace::Back, MountFace::Front, MountFace::Left, MountFace::Right}) {
        if (mountFaceName(face) == name) return face;
    }
    return std::nullopt;
}

// The face a kind is fixed by.
std::optional<MountFace> expectedMountFace(MountKind kind)
{
    switch (kind) {
    case MountKind::Ceiling: return MountFace::Top;
    case MountKind::Wall: return MountFace::Back;
    case MountKind::Stand: return MountFace::Bottom;
    case MountKind::Unknown: break;
    }
    return std::nullopt;
}

// Works out the kind from the store category, categories, tags and name, in that order.
MountKind mountKindFromWords(std::string_view storeCategory, const std::vector<std::string>& categories,
                             const std::vector<std::string>& tags, std::string_view name)
{
    std::string joinedCategories;
    for (const std::string& c : categories) joinedCategories += c + " ";
    std::string joinedTags;
    for (const std::string& t : tags) joinedTags += t + " ";
    for (std::string_view text : {storeCategory, std::string_view(joinedCategories), std::string_view(joinedTags), name}) {
        if (const MountKind kind = kindOfText(text); kind != MountKind::Unknown) return kind;
    }
    return MountKind::Unknown;
}

// Turns a vector by quarter turns.
std::array<double, 3> turnVector(const std::array<double, 3>& v, const QuarterTurns& turns)
{
    const Matrix m = turnMatrix(turns);
    std::array<double, 3> out{};
    for (int r = 0; r < 3; ++r) out[r] = m[r][0] * v[0] + m[r][1] * v[1] + m[r][2] * v[2];
    return out;
}

// The face after the turns.
MountFace turnedFace(MountFace face, const QuarterTurns& turns)
{
    return faceAlong(turnBy(turnMatrix(turns), faceDirection(face)));
}

// The fewest quarter turns that bring a face where its kind needs it.
QuarterTurns mountTurns(MountFace face, MountKind kind)
{
    const std::optional<MountFace> target = expectedMountFace(kind);
    if (!target || *target == face) return {0, 0, 0};
    const Direction from = faceDirection(face);
    const Direction to = faceDirection(*target);
    const Direction kept = kind == MountKind::Wall ? Direction{0, 0, 1} : Direction{0, -1, 0};
    QuarterTurns best{0, 0, 0};
    std::tuple<int, int, int> bestCost{1 << 30, 0, 0};
    for (int x : {0, 90, 180, 270}) {
        for (int y : {0, 90, 180, 270}) {
            for (int z : {0, 90, 180, 270}) {
                const QuarterTurns turns{x, y, z};
                const Matrix m = turnMatrix(turns);
                if (turnBy(m, from) != to) continue;
                const int moved = turnBy(m, kept) == kept ? 0 : 1;
                const int count = int(x != 0) + int(y != 0) + int(z != 0);
                const std::tuple<int, int, int> cost{moved, count, x + y + z};
                if (cost < bestCost) {
                    bestCost = cost;
                    best = turns;
                }
            }
        }
    }
    return best;
}

// The fewest quarter turns that make one side the front and another the top.
std::optional<QuarterTurns> turnsForFrontAndTop(MountFace front, MountFace top)
{
    const Direction f = faceDirection(front);
    const Direction t = faceDirection(top);
    const int dot = f[0] * t[0] + f[1] * t[1] + f[2] * t[2];
    if (dot != 0) return std::nullopt;
    const Direction wantFront = faceDirection(MountFace::Front);
    const Direction wantTop = faceDirection(MountFace::Top);
    std::optional<QuarterTurns> best;
    std::tuple<int, int> bestCost{1 << 30, 0};
    for (int x : {0, 90, 180, 270}) {
        for (int y : {0, 90, 180, 270}) {
            for (int z : {0, 90, 180, 270}) {
                const QuarterTurns turns{x, y, z};
                const Matrix m = turnMatrix(turns);
                if (turnBy(m, f) != wantFront || turnBy(m, t) != wantTop) continue;
                const std::tuple<int, int> cost{int(x != 0) + int(y != 0) + int(z != 0), x + y + z};
                if (cost < bestCost) {
                    bestCost = cost;
                    best = turns;
                }
            }
        }
    }
    return best;
}

// Says whether the mount was found somewhere other than where its kind needs it.
bool mountProposesTurn(const AssetMount& mount)
{
    const std::optional<MountFace> target = expectedMountFace(mount.kind);
    return mount.face && target && *mount.face != *target;
}

// Says whether the proposed turn is sure enough to count.
bool mountNeedsTurn(const AssetMount& mount)
{
    return mountProposesTurn(mount) && mount.confidence >= kMountApplyConfidence;
}

// Says whether the proposed turn is too unsure to count.
bool mountUnsure(const AssetMount& mount)
{
    return mountProposesTurn(mount) && mount.confidence < kMountApplyConfidence;
}

// The info.json form of a mount.
Json mountToJson(const AssetMount& mount)
{
    Json json = Json::object();
    json["kind"] = std::string(mountKindName(mount.kind));
    json["face"] = mount.face ? Json(std::string(mountFaceName(*mount.face))) : Json(nullptr);
    json["confidence"] = mount.confidence;
    json["turns"] = Json::array({mount.turns[0], mount.turns[1], mount.turns[2]});
    json["applied"] = Json::array({mount.applied[0], mount.applied[1], mount.applied[2]});
    json["reason"] = mount.reason;
    return json;
}

// Reads a mount from its file form.
Status mountFromJson(const Json& json, const std::string& where, AssetMount& mount)
{
    if (!json.is_object()) return fail(ErrorCode::BadFile, "Must be an object.", where);
    static const std::set<std::string> known{"kind", "face", "confidence", "turns", "applied", "reason"};
    for (auto it = json.begin(); it != json.end(); ++it) {
        const std::string key = it.key();
        if (!known.count(key)) return fail(ErrorCode::BadFile, "Unknown field \"" + key + "\".", where + "/" + key);
    }
    AssetMount out;
    if (!json.contains("kind") || !json.at("kind").is_string()) return fail(ErrorCode::BadFile, "Must be text.", where + "/kind");
    const std::optional<MountKind> kind = mountKindFromName(json.at("kind").get<std::string>());
    if (!kind) return fail(ErrorCode::BadFile, "Must be unknown, ceiling, wall or stand.", where + "/kind");
    out.kind = *kind;
    if (json.contains("face") && !json.at("face").is_null()) {
        const Json& face = json.at("face");
        const std::optional<MountFace> found = face.is_string() ? mountFaceFromName(face.get<std::string>()) : std::nullopt;
        if (!found) return fail(ErrorCode::BadFile, "Must be top, bottom, back, front, left, right or null.", where + "/face");
        out.face = *found;
    }
    if (json.contains("confidence")) {
        const Json& c = json.at("confidence");
        if (!c.is_number() || !std::isfinite(c.get<double>()) || c.get<double>() < 0.0 || c.get<double>() > 1.0) {
            return fail(ErrorCode::BadFile, "Must be a number from 0 to 1.", where + "/confidence");
        }
        out.confidence = c.get<double>();
    }
    const std::array<std::pair<const char*, QuarterTurns*>, 2> turnFields{{{"turns", &out.turns}, {"applied", &out.applied}}};
    for (const auto& [key, target] : turnFields) {
        if (json.contains(key) && !turnsFrom(json.at(key), *target)) {
            return fail(ErrorCode::BadFile, "Must be three turns of 0, 90, 180 or 270.", where + "/" + key);
        }
    }
    if (json.contains("reason")) {
        if (!json.at("reason").is_string()) return fail(ErrorCode::BadFile, "Must be text.", where + "/reason");
        out.reason = json.at("reason").get<std::string>();
    }
    mount = std::move(out);
    return {};
}

// The mount after the asset was turned.
AssetMount turnedMount(const AssetMount& mount, const QuarterTurns& turns)
{
    AssetMount out = mount;
    if (out.face) {
        out.face = turnedFace(*out.face, turns);
        out.turns = mountTurns(*out.face, out.kind);
    }
    return out;
}

// A light turned with its asset.
AssetLight turnedLight(const AssetLight& light, const QuarterTurns& turns, double oldHeight, double newHeight)
{
    AssetLight out = light;
    const std::array<double, 3> fromCentre{light.offset[0], light.offset[1], light.offset[2] - oldHeight / 2.0};
    const std::array<double, 3> turned = turnVector(fromCentre, turns);
    out.offset = {turned[0], turned[1], turned[2] + newHeight / 2.0};
    out.facing = turnVector(light.facing, turns);
    return out;
}

// A measured piece turned with its asset.
AssetPiece turnedPiece(const AssetPiece& piece, const QuarterTurns& turns, double oldHeight, double newHeight)
{
    AssetPiece out = piece;
    const std::array<double, 3> fromCentre{piece.centre[0], piece.centre[1], piece.centre[2] - oldHeight / 2.0};
    const std::array<double, 3> turned = turnVector(fromCentre, turns);
    out.centre = {turned[0], turned[1], turned[2] + newHeight / 2.0};
    const std::array<double, 3> size = turnVector(piece.size, turns);
    out.size = {std::abs(size[0]), std::abs(size[1]), std::abs(size[2])};
    return out;
}

}
