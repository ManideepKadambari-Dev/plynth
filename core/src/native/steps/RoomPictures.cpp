#include "RoomPictures.h"

#include "ExportState.h"
#include "FarBake.h"

#include "plynth/core/Exporter.h"
#include "plynth/core/ProjectFiles.h"
#include "plynth/core/native/NativeBuild.h"

#include "../../FileIo.h"

#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>

namespace plynth {

namespace fs = std::filesystem;

namespace nativerooms {

std::vector<RoomBox> roomBoxes(const NativeScene& scene)
{
    std::map<std::string, RoomBox> floors;
    std::map<std::string, double> ceilings;
    for (const NativeInstance& inst : scene.instances) {
        const bool floor = inst.kind == "floor";
        if ((!floor && inst.kind != "ceiling") || inst.id.empty() || inst.mesh >= scene.meshes.size()) continue;
        const NativeMesh& mesh = scene.meshes[inst.mesh];
        if (mesh.positions.empty()) continue;
        std::array<double, 3> low{1e300, 1e300, 1e300};
        std::array<double, 3> high{-1e300, -1e300, -1e300};
        for (const Float3& p : mesh.positions) {
            for (std::size_t k = 0; k < 3; ++k) {
                const NativeMatrix& m = inst.transform;
                const double at = m[k] * p.x + m[4 + k] * p.y + m[8 + k] * p.z + m[12 + k];
                low[k] = std::min(low[k], at);
                high[k] = std::max(high[k], at);
            }
        }
        const std::string key = inst.floor + "/" + inst.id;
        if (floor) {
            floors[key] = RoomBox{inst.id, {low[0], low[1], high[2]}, high, std::nullopt};
        } else {
            ceilings[key] = low[2];
        }
    }
    std::vector<RoomBox> rooms;
    for (auto& [key, room] : floors) {
        if (const auto found = ceilings.find(key); found != ceilings.end()) room.ceiling = found->second;
        rooms.push_back(std::move(room));
    }
    return rooms;
}

std::vector<RoomBox> pickRooms(std::vector<RoomBox> rooms)
{
    const auto side = [](const RoomBox& room, std::size_t axis) { return room.high[axis] - room.low[axis]; };
    std::erase_if(rooms, [&](const RoomBox& room) { return std::min(side(room, 0), side(room, 1)) < kMinSide; });
    std::stable_sort(rooms.begin(), rooms.end(), [&](const RoomBox& a, const RoomBox& b) {
        const double areaA = side(a, 0) * side(a, 1);
        const double areaB = side(b, 0) * side(b, 1);
        return areaA != areaB ? areaA > areaB : a.id < b.id;
    });
    if (rooms.size() > static_cast<std::size_t>(kMaxRooms)) rooms.resize(static_cast<std::size_t>(kMaxRooms));
    return rooms;
}

RoomView viewOf(const RoomBox& room)
{
    const double floor = room.low[2];
    const double ceiling = room.ceiling && *room.ceiling > floor + 0.5 ? *room.ceiling : floor + kDefaultHeight;
    const double sizeX = room.high[0] - room.low[0];
    const double sizeY = room.high[1] - room.low[1];
    RoomView view;
    view.id = room.id;
    view.height = ceiling - floor;
    const double middle = floor + view.height / 2.0;
    const bool alongX = sizeX >= sizeY;
    view.width = alongX ? sizeX : sizeY;
    view.depth = alongX ? sizeY : sizeX;
    view.distance = view.depth / kFarFraction - view.depth;
    if (alongX) {
        view.camera = {room.low[0] + sizeX / 2.0, room.low[1] - view.distance, middle};
        view.direction = {0.0, 1.0, 0.0};
    } else {
        view.camera = {room.low[0] - view.distance, room.low[1] + sizeY / 2.0, middle};
        view.direction = {1.0, 0.0, 0.0};
    }
    return view;
}

std::pair<int, int> renderSize(const RoomView& view, int cell)
{
    const auto shorter = [&](double part, double whole) { return std::max(16, static_cast<int>(std::nearbyint(cell * part / whole))); };
    if (view.width >= view.height) return {cell, shorter(view.height, view.width)};
    return {shorter(view.width, view.height), cell};
}

std::pair<int, int> gridOf(int count)
{
    const int columns = std::max(1, std::min(kColumns, count));
    return {columns, (count + columns - 1) / columns};
}

Picture toCell(const Picture& picture, int size)
{
    Picture out;
    out.width = size;
    out.height = size;
    out.rgb.assign(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 3, 0.0f);
    const bool grows = picture.width <= size && picture.height <= size;
    // The pixels of the picture that go into place i of a side: from the first up to but not including the second.
    const auto range = [&](int i, int length) -> std::pair<int, int> {
        if (grows) {
            const int nearest = std::clamp(static_cast<int>((i + 0.5) * length / size), 0, length - 1);
            return {nearest, nearest + 1};
        }
        const int from = std::min(static_cast<int>(static_cast<long long>(i) * length / size), length - 1);
        const int to = static_cast<int>(static_cast<long long>(i + 1) * length / size);
        return {from, std::max(to, from + 1)};
    };
    for (int y = 0; y < size; ++y) {
        const std::pair<int, int> rows = range(y, picture.height);
        for (int x = 0; x < size; ++x) {
            const std::pair<int, int> columns = range(x, picture.width);
            double sum[3] = {0.0, 0.0, 0.0};
            for (int j = rows.first; j < rows.second; ++j) {
                const float* p = &picture.rgb[(static_cast<std::size_t>(j) * static_cast<std::size_t>(picture.width) + static_cast<std::size_t>(columns.first)) * 3];
                for (int i = columns.first; i < columns.second; ++i, p += 3) {
                    for (int k = 0; k < 3; ++k) sum[k] += p[k];
                }
            }
            const double count = static_cast<double>(rows.second - rows.first) * (columns.second - columns.first);
            float* q = &out.rgb[(static_cast<std::size_t>(y) * static_cast<std::size_t>(size) + static_cast<std::size_t>(x)) * 3];
            for (int k = 0; k < 3; ++k) q[k] = static_cast<float>(sum[k] / count);
        }
    }
    return out;
}

Picture atlasOf(const std::vector<Picture>& cells, int cell)
{
    Picture out;
    if (cells.empty()) return out;
    const auto [columns, rows] = gridOf(static_cast<int>(cells.size()));
    out.width = columns * cell;
    out.height = rows * cell;
    out.rgb.resize(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * 3);
    const std::size_t line = static_cast<std::size_t>(cell) * 3;
    for (int index = 0; index < columns * rows; ++index) {
        const Picture& picture = index < static_cast<int>(cells.size()) ? cells[static_cast<std::size_t>(index)] : cells.front();
        const std::size_t left = static_cast<std::size_t>(index % columns) * line;
        const std::size_t top = static_cast<std::size_t>(index / columns) * static_cast<std::size_t>(cell);
        for (std::size_t y = 0; y < static_cast<std::size_t>(cell); ++y) {
            const auto from = picture.rgb.begin() + static_cast<std::ptrdiff_t>(y * line);
            const std::size_t to = (top + y) * static_cast<std::size_t>(out.width) * 3 + left;
            std::copy(from, from + static_cast<std::ptrdiff_t>(line), out.rgb.begin() + static_cast<std::ptrdiff_t>(to));
        }
    }
    return out;
}

std::array<double, 3> roomSize(const std::vector<RoomView>& views)
{
    if (views.empty()) return {4.0, kDefaultHeight, 4.0};
    const auto middle = [&](double RoomView::*side) {
        std::vector<double> values;
        for (const RoomView& view : views) values.push_back(view.*side);
        std::sort(values.begin(), values.end());
        return std::round(values[values.size() / 2] * 1000.0) / 1000.0;
    };
    return {middle(&RoomView::width), middle(&RoomView::height), middle(&RoomView::depth)};
}

nlohmann::ordered_json interiorsDoc(const std::string& atlasFile, const std::array<double, 3>& size, const std::vector<PictureSource>& pictures)
{
    const int count = static_cast<int>(pictures.size());
    const auto [columns, rows] = gridOf(count);
    nlohmann::ordered_json doc = nlohmann::ordered_json::object();
    doc["format"] = "plynth-interiors";
    doc["version"] = 1;
    doc["atlas"] = atlasFile;
    doc["columns"] = columns;
    doc["rows"] = rows;
    doc["rooms"] = count;
    doc["room_size"] = size;
    doc["far_fraction"] = kFarFraction;
    doc["pictures"] = nlohmann::ordered_json::array();
    for (const PictureSource& picture : pictures) {
        nlohmann::ordered_json entry = nlohmann::ordered_json::object();
        entry["source"] = picture.file.empty() ? "room" : "folder";
        if (picture.file.empty()) entry["room"] = picture.room;
        else entry["file"] = picture.file;
        doc["pictures"].push_back(std::move(entry));
    }
    return doc;
}

}

namespace {

using namespace nativerooms;

// The PNG and JPEG pictures of a folder, in name order and at most kMaxRooms.
Status folderPictures(const fs::path& folder, std::vector<fs::path>& out)
{
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) {
        return fail(ErrorCode::NotFound, "The room pictures folder " + pathToUtf8(folder) + " does not exist.");
    }
    std::map<std::string, fs::path> byName;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::string ending = pathToUtf8(it->path().extension());
        for (char& c : ending) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (ending == ".png" || ending == ".jpg" || ending == ".jpeg") byName.emplace(pathToUtf8(it->path().filename()), it->path());
    }
    if (byName.empty()) {
        return fail(ErrorCode::NotFound, "The room pictures folder " + pathToUtf8(folder) + " has no PNG or JPEG pictures.");
    }
    for (const auto& [name, file] : byName) {
        if (out.size() < static_cast<std::size_t>(kMaxRooms)) out.push_back(file);
    }
    return {};
}

// Reads a picture file as a screen shows it. Empty when it cannot be read.
Picture readPicture(const fs::path& file)
{
    Picture out;
    std::ifstream in(file, std::ios::binary);
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty()) return out;
    cv::Mat image = cv::imdecode(bytes, cv::IMREAD_UNCHANGED);
    if (image.empty()) return out;
    const double top = image.depth() == CV_16U ? 65535.0 : (image.depth() == CV_8U ? 255.0 : 1.0);
    image.convertTo(image, CV_32F, 1.0 / top);
    const int channels = image.channels();
    out.width = image.cols;
    out.height = image.rows;
    out.rgb.reserve(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * 3);
    for (int y = 0; y < image.rows; ++y) {
        const float* p = image.ptr<float>(y);
        for (int x = 0; x < image.cols; ++x, p += channels) {
            // OpenCV keeps blue, green and red in that order; a grey picture has one channel.
            for (int k = 2; k >= 0; --k) out.rgb.push_back(channels >= 3 ? p[k] : p[0]);
        }
    }
    return out;
}

// Writes a picture as an 8 bit PNG.
Status writePicture(const fs::path& file, const Picture& picture)
{
    cv::Mat image(picture.height, picture.width, CV_8UC3);
    for (int y = 0; y < picture.height; ++y) {
        const float* from = &picture.rgb[static_cast<std::size_t>(y) * static_cast<std::size_t>(picture.width) * 3];
        std::uint8_t* to = image.ptr<std::uint8_t>(y);
        for (int x = 0; x < picture.width; ++x, from += 3, to += 3) {
            for (int k = 0; k < 3; ++k) to[2 - k] = static_cast<std::uint8_t>(std::clamp(std::nearbyint(from[k] * 255.0f), 0.0f, 255.0f));
        }
    }
    std::vector<unsigned char> encoded;
    if (!cv::imencode(".png", image, encoded)) return fail(ErrorCode::CannotWrite, "The room pictures could not be made into a PNG.");
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
    out.close();
    if (!out) return fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(file) + " could not be written.");
    return {};
}

// The mean linear colour of some room pictures, which is how a window with rooms behind it looks from far away.
std::array<float, 3> meanColour(const std::vector<Picture>& pictures)
{
    std::array<double, 3> sum{};
    std::size_t count = 0;
    for (const Picture& picture : pictures) {
        for (std::size_t i = 0; i + 2 < picture.rgb.size(); i += 3) {
            for (std::size_t c = 0; c < 3; ++c) sum[c] += nativefar::decodeSrgb(static_cast<std::uint8_t>(std::clamp(std::nearbyint(picture.rgb[i + c] * 255.0f), 0.0f, 255.0f)));
            ++count;
        }
    }
    if (count == 0) return {};
    return {static_cast<float>(sum[0] / count), static_cast<float>(sum[1] / count), static_cast<float>(sum[2] / count)};
}

// How many pixels across a room is pictured when only its colour is wanted.
constexpr int kColourCell = 32;
// How much of their colour rooms show through glass by day, beside walls in the sun: daylight reaches them through the glass
// and leaves through it again. Measured in Unreal against the see-through glass.
constexpr float kThroughGlass = 0.45f;

// The building without its furniture and set dressing, which cost much time to picture and change the mean colour little.
NativeScene emptyRooms(const NativeScene& scene)
{
    NativeScene out;
    out.building = scene.building;
    out.materials = scene.materials;
    out.floors = scene.floors;
    out.others = scene.others;
    out.lighting = scene.lighting;
    std::map<std::size_t, std::size_t> places;
    for (const NativeInstance& inst : scene.instances) {
        if (inst.kind == "item" || inst.kind == "dressing" || inst.mesh >= scene.meshes.size()) continue;
        const auto [place, fresh] = places.emplace(inst.mesh, out.meshes.size());
        if (fresh) out.meshes.push_back(scene.meshes[inst.mesh]);
        out.instances.push_back(inst);
        out.instances.back().mesh = place->second;
    }
    return out;
}

// Finds the mean colour of the largest rooms, without writing a picture.
Status findRoomColour(const NativeBuildContext& context, nativeexport::State& state)
{
    std::vector<Picture> cells;
    std::vector<RoomView> views;
    double pixel = 1e300;
    const NativeScene scene = emptyRooms(context.scene);
    for (const RoomBox& room : pickRooms(roomBoxes(scene))) {
        views.push_back(viewOf(room));
        pixel = std::min(pixel, std::max(views.back().width, views.back().height) / kColourCell);
    }
    if (views.empty()) return {};
    const RoomRenderer renderer(scene, pixel);
    for (const RoomView& view : views) {
        const Picture picture = renderer.render(view, kColourCell, context.stop);
        if (picture.rgb.empty()) return fail(ErrorCode::Cancelled, "The export was stopped.");
        cells.push_back(toCell(picture, kColourCell));
    }
    std::array<float, 3> colour = meanColour(cells);
    for (float& part : colour) part *= kThroughGlass;
    state.roomColour = colour;
    return {};
}

// Makes the fake interiors when the export asks for them: a one point picture of each of the largest rooms, seen from
// outside its long wall with that wall left out, or the pictures of a library folder, side by side in one atlas
// T_<Stem>_Interiors.png in the Textures folder, with <Stem>_interiors.json saying how the engine reads it. It runs on the
// building as it was built, before any step cuts, joins or moves its objects, and changes nothing in the scene.
class RoomPicturesStep : public NativeStep {
public:
    std::string_view id() const override { return "fake_interiors"; }
    NativePhase phase() const override { return NativePhase::Export; }
    int order() const override { return 12; }

    Status run(NativeBuildContext& context) const override
    {
        nativeexport::State* state = nativeexport::g_state;
        if (state && state->wantsRoomColour) return findRoomColour(context, *state);
        if (!state || !state->fakeInteriors) return {};
        const int cell = std::max(16, state->interiorsCell);
        std::vector<Picture> cells;
        std::vector<PictureSource> sources;
        std::vector<RoomView> views;
        if (!state->interiorsFolder.empty()) {
            std::vector<fs::path> files;
            if (const Status found = folderPictures(pathFromUtf8(state->interiorsFolder), files); !found.ok()) return found;
            for (const fs::path& file : files) {
                const Picture picture = readPicture(file);
                if (picture.rgb.empty()) return fail(ErrorCode::BadFile, "The room picture " + pathToUtf8(file) + " could not be read.");
                cells.push_back(toCell(picture, cell));
                sources.push_back(PictureSource{{}, pathToUtf8(file.filename())});
            }
        } else {
            double pixel = 1e300;
            for (const RoomBox& room : pickRooms(roomBoxes(context.scene))) {
                views.push_back(viewOf(room));
                pixel = std::min(pixel, std::max(views.back().width, views.back().height) / cell);
            }
            if (!views.empty()) {
                const RoomRenderer renderer(context.scene, pixel);
                for (const RoomView& view : views) {
                    const Picture picture = renderer.render(view, cell, context.stop);
                    if (picture.rgb.empty()) return fail(ErrorCode::Cancelled, "The export was stopped.");
                    cells.push_back(toCell(picture, cell));
                    sources.push_back(PictureSource{view.id, {}});
                }
            }
        }
        ExportInteriors made;
        if (cells.empty()) {
            state->interiors = made;
            return {};
        }
        const std::string stem = context.input && context.input->project ? exportFileStem(context.input->project->settings.name) : context.scene.building;
        const std::string atlasName = "T_" + stem + "_Interiors.png";
        const fs::path textures = state->staging / pathFromUtf8(kExportTexturesFolder);
        std::error_code ec;
        fs::create_directories(textures, ec);
        if (const Status written = writePicture(textures / pathFromUtf8(atlasName), atlasOf(cells, cell)); !written.ok()) return written;
        state->roomColour = meanColour(cells);
        const auto [columns, rows] = gridOf(static_cast<int>(cells.size()));
        made.rooms = static_cast<int>(cells.size());
        made.atlas = std::string(kExportTexturesFolder) + "/" + atlasName;
        made.columns = columns;
        made.rows = rows;
        made.roomSize = roomSize(views);
        made.file = pathFromUtf8(stem + std::string(kInteriorsFileSuffix));
        const std::string text = interiorsDoc(made.atlas, made.roomSize, sources).dump(2, ' ', false, nlohmann::ordered_json::error_handler_t::replace) + "\n";
        if (const Status written = fileio::writeAtomic(state->staging / made.file, text); !written.ok()) return written;
        state->interiors = std::move(made);
        return {};
    }
};

const NativeStepRegistrar registrar(std::make_unique<RoomPicturesStep>());

}

}
