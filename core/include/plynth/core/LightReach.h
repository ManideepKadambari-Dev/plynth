#pragma once

#include "GameplayData.h"

#include <optional>

namespace plynth {

// Issues 281 and 288. How far the light of one light piece reaches in an engine export, and which way a lamp on an
// outside wall shines. A light in a room reaches no further than the room's far corner (LightOutput.h lightRange). A
// light outside every room reaches at most kOutdoorLightReach, and no further than just past the nearest wall face in
// front of it, so a garden or wall lamp lights a patch of the wall instead of the whole wall. The wall faces are the
// outline edges of the rooms (GameplayRoom polygons) whose floor to ceiling span holds the light, within
// kRoomHeightSlack.

inline constexpr double kOutdoorLightReach = 4.0;   // metres
inline constexpr double kWallWashMargin = 0.3;      // past the wall face, so the wall's outer face is lit
inline constexpr double kWallMountDistance = 0.4;   // a lamp this close to a wall face hangs on it
inline constexpr double kRoomHeightSlack = 0.5;

// The attenuation range in metres of a light piece of so many lumens at a place, in a room or in none. facing is the
// way a spot, rect or strip light shines; empty for a point light, which shines every way, so its nearest wall face
// caps it.
double pieceRange(const GameplayData& data, const std::optional<Id>& room, const Vec3& at, const std::optional<Vec3>& facing,
                  double lumens);

// The way a lamp at a place outside every room shines when it hangs on a wall: level and straight away from the
// nearest wall face within kWallMountDistance, as a unit vector. Empty when no wall face is that close.
std::optional<Vec3> awayFromWall(const GameplayData& data, const Vec3& at);

}
