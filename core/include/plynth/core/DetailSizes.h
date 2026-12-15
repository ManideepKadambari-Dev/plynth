#pragma once

namespace plynth {

// Real sizes of architectural details (issue 298), in metres, from building practice. They are the defaults of the
// detail settings (Plan.h PlanDetails), the sample styles and the new trim profiles. Sources are listed in the user
// guide's Details section.

// Skirting boards: 120 mm is the usual modern height, 145 mm a taller traditional one, 18 mm the usual thickness.
inline constexpr double kSkirtingModernHeight = 0.12;
inline constexpr double kSkirtingClassicHeight = 0.145;
inline constexpr double kSkirtingThickness = 0.018;

// A plaster cove at the ceiling: about 90 mm down the wall and 80 mm out along the ceiling.
inline constexpr double kCoveDrop = 0.09;
inline constexpr double kCoveProjection = 0.08;

// A shadow gap: a 15 mm dark channel where a 12.5 mm plasterboard lining stops short of the ceiling or floor.
inline constexpr double kShadowGapWidth = 0.015;
inline constexpr double kShadowGapBoard = 0.0125;
// The thin bead left at the back of the channel, so the profile still touches its box.
inline constexpr double kShadowGapBead = 0.002;

// Architraves (door casings): 69 mm wide, about 20 mm thick.
inline constexpr double kArchitraveWidth = 0.069;
inline constexpr double kArchitraveThickness = 0.02;

// Window sills: an outside sill reaches 40 to 50 mm past the wall face and falls about 10 degrees to shed water.
inline constexpr double kSillProjection = 0.045;
inline constexpr double kSillSlopeDegrees = 10.0;

// Parapet copings: 50 mm thick, reaching 50 mm past each face of the parapet (at least 40 mm), so rain drips clear.
inline constexpr double kCopingThickness = 0.05;
inline constexpr double kCopingOverhang = 0.05;
inline constexpr double kMinCopingOverhang = 0.0;
inline constexpr double kMaxCopingOverhang = 0.3;
inline constexpr double kMinCopingThickness = 0.02;
inline constexpr double kMaxCopingThickness = 0.3;
// How far a coping sits down over the top of its parapet, so no seam shows.
inline constexpr double kCopingEmbed = 0.005;

// A slab edge band: a band at each floor line, about the slab's depth tall, standing 25 mm proud of the wall.
inline constexpr double kSlabEdgeHeight = 0.25;
inline constexpr double kSlabEdgeDepth = 0.025;
inline constexpr double kMinSlabEdgeHeight = 0.05;
inline constexpr double kMaxSlabEdgeHeight = 1.0;
inline constexpr double kMinSlabEdgeDepth = 0.005;
inline constexpr double kMaxSlabEdgeDepth = 0.3;

// Edge rounding (bevel or arris) by material: metal and glass stay almost sharp, timber and plaster get a few
// millimetres, stone and concrete a pencil round of about 5 mm.
inline constexpr double kMetalBevel = 0.0005;
inline constexpr double kGlassBevel = 0.0003;
inline constexpr double kTimberBevel = 0.002;
inline constexpr double kPlasterBevel = 0.003;
inline constexpr double kBrickBevel = 0.003;
inline constexpr double kTileBevel = 0.001;
inline constexpr double kStoneBevel = 0.005;
inline constexpr double kConcreteBevel = 0.005;
inline constexpr double kOtherBevel = 0.002;
// The largest rounding a trim profile gets, since its parts are only a few millimetres to centimetres across.
inline constexpr double kMaxTrimBevel = 0.003;

}
