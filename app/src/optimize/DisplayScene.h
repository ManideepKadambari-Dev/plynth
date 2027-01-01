#pragma once

#include <plynth/core/native/ViewScene.h>

#include <filesystem>
#include <stop_token>

namespace plynth::app {

// The most triangles one asset view draws. Above this, turning the model and handing it to the graphics card is no
// longer smooth, so the view gets a reduced version and has to say so.
inline constexpr long long kMostShownTriangles = 1500000;

// A model that cannot get simpler and still has more than this is not drawn, since handing it over would hold the window.
inline constexpr long long kMostDrawnTriangles = 6000000;

// The compare window draws the real original up to here, since a reduced one could show flaws the original does not have.
inline constexpr long long kMostComparedTriangles = 20000000;

struct DisplayOptions {
    std::filesystem::path textureCache;
    long long graphicsMemory = 0; // what the card can give in bytes, 0 when not known
    long long mostTriangles = kMostShownTriangles;
};

// An asset model ready for the 3D view.
struct DisplayLoad {
    plynth::Status status;
    plynth::ViewScene view;
    long long triangles = 0;      // in the file
    long long shownTriangles = 0; // in the view
    plynth::Float3 low;           // the box of the model, metres, Plynth axes
    plynth::Float3 high;

    bool reduced() const { return shownTriangles < triangles; }
};

// Makes the meshes of a scene simpler until it has at most this many triangles, or cannot get simpler. For display only.
void reduceForDisplay(plynth::NativeScene& scene, long long mostTriangles, std::stop_token stop = {});

// Reads a library GLB and makes it ready to show. Slow on a heavy asset, so it runs on a worker thread. The file is
// never changed.
DisplayLoad loadDisplayScene(const std::filesystem::path& glb, const DisplayOptions& options, std::stop_token stop = {});

// Where the scaled pictures of library assets are kept: <library>/cache/view_textures, from the folder of an asset.
std::filesystem::path assetViewCache(const std::filesystem::path& assetFolder);

}
