#pragma once

#include "plynth/core/native/NativeScene.h"

#include <nlohmann/json.hpp>

#include <array>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

// The fake interiors of issue 257, made with no Blender: which rooms become pictures, the one point view of a room, how the
// pictures sit in one atlas, and the renderer that takes them on the CPU. RoomPictures.cpp holds the rules and the export
// step, RoomRender.cpp the renderer.
namespace plynth::nativerooms {

// The most room pictures an atlas holds, and the columns of its grid.
inline constexpr int kMaxRooms = 8;
inline constexpr int kColumns = 4;
// The part of a picture the back wall takes. The camera stands as far in front of the room as the room is deep, so the
// back wall is always half the picture, whatever the room's size.
inline constexpr double kFarFraction = 0.5;
// The smallest room that makes a picture, in metres, and the height used when a room has no ceiling.
inline constexpr double kMinSide = 1.2;
inline constexpr double kDefaultHeight = 2.7;

// The floor of a room: the box round it, its low corner at the height of the floor, and the height of its ceiling.
struct RoomBox {
    std::string id;
    std::array<double, 3> low{};
    std::array<double, 3> high{};
    std::optional<double> ceiling;
};

// The one point view of a room: the window wall is a long side and the camera looks across the short side.
struct RoomView {
    std::string id;
    std::array<double, 3> camera{};
    std::array<double, 3> direction{};
    double width = 0.0;    // of the window wall
    double height = 0.0;
    double depth = 0.0;
    double distance = 0.0; // from the camera to the window wall
};

// Red, green and blue from 0 to 1 as a screen shows them, rows from the top.
struct Picture {
    int width = 0;
    int height = 0;
    std::vector<float> rgb;
};

// Where a picture of the atlas came from: a room id, or a file name of the library folder.
struct PictureSource {
    std::string room;
    std::string file;
};

// The floor box of every room of the building, from its floors and ceilings.
std::vector<RoomBox> roomBoxes(const NativeScene& scene);

// The rooms to picture: the largest floor first and at most kMaxRooms. A room less than kMinSide across is left out.
std::vector<RoomBox> pickRooms(std::vector<RoomBox> rooms);

// The view of a room.
RoomView viewOf(const RoomBox& room);

// The width and height in pixels a view is rendered at: cell pixels across the longer side of the window wall.
std::pair<int, int> renderSize(const RoomView& view, int cell);

// The columns and rows of an atlas of so many pictures.
std::pair<int, int> gridOf(int count);

// A picture scaled to size by size pixels, by averaging when it shrinks and by the nearest pixel when it grows, so no
// picture is made blurrier than it has to be.
Picture toCell(const Picture& picture, int size);

// The atlas of pictures already cut to cells, row by row from the top. A place without a picture repeats the first one,
// so every place the engine picks shows a room.
Picture atlasOf(const std::vector<Picture>& cells, int cell);

// The room size the engine uses for every room of the atlas, in metres: the middle width, height and depth of the views,
// or a default room for pictures from a folder.
std::array<double, 3> roomSize(const std::vector<RoomView>& views);

// The interiors file the engine reads.
nlohmann::ordered_json interiorsDoc(const std::string& atlasFile, const std::array<double, 3>& size, const std::vector<PictureSource>& pictures);

// Takes pictures of the rooms of a scene, which must outlive it. pixel is the size in metres of the smallest pixel the
// pictures will have, which says how finely the material pictures are read. The same scene and view always give the same
// picture.
class RoomRenderer {
public:
    RoomRenderer(const NativeScene& scene, double pixel);
    ~RoomRenderer();
    RoomRenderer(const RoomRenderer&) = delete;
    RoomRenderer& operator=(const RoomRenderer&) = delete;

    // The picture of a view with cell pixels across its longer side, without the wall the camera looks through. Empty
    // when stopped.
    Picture render(const RoomView& view, int cell, std::stop_token stop = {}) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
