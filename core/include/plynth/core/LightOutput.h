#pragma once

#include "FinishSettings.h"

#include <cstddef>
#include <optional>

namespace plynth {

// Issue 280. How bright each Plynth light is, in lumens, and how far its light reaches. The build, the export
// assembly and the gameplay file all take their values from here, so Blender and the engines agree.
//
// Figures: an LED gives about 100 lm per electrical watt (US DOE LED lighting facts); a household bulb gives 800 to
// 1600 lm; LED strip datasheets give 300 to 1000 lm per metre, cove and facade strips sit at the low end and step
// lights lower still; downlights are planned at about 150 lm per square metre of room, near 100 lux.

// Plan watts (light strips per metre, ceiling fixtures each) are LED watts.
inline constexpr double kLumensPerWatt = 100.0;

// Light markers: a ceiling light grows with its room's floor area within a household bulb's range.
inline constexpr double kCeilingLumensPerSquareMetre = 50.0;
inline constexpr double kMinCeilingLumens = 800.0;
inline constexpr double kMaxCeilingLumens = 1600.0;
inline constexpr double kWallLumens = 400.0;
inline constexpr double kStandingLumens = 800.0;

// Light strips: the most each kind gives per metre, whatever its watts.
inline constexpr double kCoveLumensPerMetre = 300.0;
inline constexpr double kSoffitLumensPerMetre = 300.0;
inline constexpr double kEdgeLumensPerMetre = 300.0;
inline constexpr double kStepLumensPerMetre = 100.0;

// Ceiling fixtures: the room's share for each fixture, never below the least and never above the most.
inline constexpr double kFixtureLumensPerSquareMetre = 150.0;
inline constexpr double kMinFixtureLumens = 200.0;
inline constexpr double kMaxFixtureLumens = 1600.0;

// Blender light power: an 800 lm ceiling light looked right at 60 W in the build's renders, so every light gets the
// same ratio. A Blender watt is radiant power (about 380 lm, Blender manual, Light Objects), which would need a
// camera exposure the build does not set.
inline constexpr double kBlenderWattsAt = 60.0;
inline constexpr double kBlenderLumensAt = 800.0;

// Reach: as far as a light still gives this many lux straight in front, within these limits in metres.
inline constexpr double kReachLux = 5.0;
inline constexpr double kMinLightReach = 1.0;
inline constexpr double kMaxLightReach = 15.0;

// The lumens of a lamp asset's light (AssetLight::power) of so many LED watts, the same unit as light strips and
// ceiling fixtures.
double assetLightLumens(double ledWatts);

// The lumens of a light marker of a kind in a room of so many square metres (0 when it stands in no room).
double markerLumens(LightKind kind, double roomArea);

// The lumens for each metre of a light strip of a kind at so many watts per metre.
double stripLumensPerMetre(LightStripKind kind, double wattsPerMetre);

// The most lumens a metre of a strip of a kind gives, and the watts a metre that reaches it takes. More watts give no
// more light, so a front end limits its power box to the second and shows the first.
double stripMaxLumensPerMetre(LightStripKind kind);
double stripMaxWattsPerMetre(LightStripKind kind);

// The most watts one ceiling fixture gives light for, whatever its room. The room's share can cut it lower.
inline constexpr double kMaxFixtureWatts = kMaxFixtureLumens / kLumensPerWatt;

// The lumens of each of count ceiling fixtures of so many watts in a room of so many square metres (0 when unknown).
double fixtureLumens(double watts, double roomArea, std::size_t count);

// Blender light power in watts for so many lumens, and back.
double blenderWatts(double lumens);
double lumensOfBlenderWatts(double watts);

// How far the light of so many lumens reaches, in metres, by kReachLux.
double lightReach(double lumens);

// The attenuation range of a light in metres: its reach, and for a light in a room no further than the room's far
// corner (roomReach) so its light stays in the room, never below kMinLightReach.
double lightRange(double lumens, std::optional<double> roomReach);

// Issue 295. The luminance in candela per square metre (nits) a glowing face of so many square metres needs to give
// so many lumens to its side, as an even (Lambertian) emitter: lumens / (pi * area). 0 for no area.
double glowNits(double lumens, double area);

// Whether the pieces of a strip of a kind cast shadows. Cove, soffit and edge strips run along walls and slab edges,
// so a range alone cannot keep their light on their own side; step strips are small and reach little.
bool stripCastsShadows(LightStripKind kind);

}
