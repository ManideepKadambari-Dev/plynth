#include "plynth/core/ArchDetails.h"
#include "plynth/core/BuildParts.h"
#include "plynth/core/Materials.h"
#include "plynth/core/PartAssets.h"
#include "plynth/core/Roofs.h"

#include "parts/PartAssetBoxes.h"
#include "roofs/RoofParts.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace plynth {

namespace {

// An id as it may stand in an object name: "-" becomes "_".
std::string plain(const Id& id)
{
    std::string out = id;
    for (char& c : out) {
        if (c == '-') c = '_';
    }
    return out;
}

// Says whether a roof setting has a parapet its type builds.
bool hasParapet(const RoofSettings& settings)
{
    const RoofType* type = findRoofType(settings.type);
    return type && type->usesParapet() && settings.parapet > 0.0;
}

// Says whether a face is flat and looks up.
bool flatUp(const RoofFace& face)
{
    if (face.outline.size() < 3) return false;
    double area = 0.0;
    for (std::size_t i = 0; i < face.outline.size(); ++i) {
        const Vec3& a = face.outline[i];
        const Vec3& b = face.outline[(i + 1) % face.outline.size()];
        if (std::fabs(a.z - face.outline[0].z) > 1e-6) return false;
        area += a.x * b.y - b.x * a.y;
    }
    return area > 1e-12;
}

// The plan shape of a flat face.
WorldPolygon planOf(const RoofFace& face)
{
    WorldPolygon out;
    for (const Vec3& p : face.outline) out.outline.push_back({p.x, p.y});
    for (const std::vector<Vec3>& hole : face.holes) {
        std::vector<Vec2> ring;
        for (const Vec3& p : hole) ring.push_back({p.x, p.y});
        out.holes.push_back(std::move(ring));
    }
    return out;
}

// Says whether a point lies inside a ring, by the even odd rule.
bool inRing(Vec2 p, const std::vector<Vec2>& ring)
{
    bool inside = false;
    for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
        const Vec2& a = ring[i];
        const Vec2& b = ring[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) inside = !inside;
    }
    return inside;
}

// Says whether a point lies in any of the polygons, inside its outline and in none of its holes.
bool inPolygons(Vec2 p, const std::vector<WorldPolygon>& polygons)
{
    for (const WorldPolygon& polygon : polygons) {
        if (polygon.outline.size() < 3 || !inRing(p, polygon.outline)) continue;
        bool inHole = false;
        for (const std::vector<Vec2>& hole : polygon.holes) inHole = inHole || (hole.size() >= 3 && inRing(p, hole));
        if (!inHole) return true;
    }
    return false;
}

// The number of a roof section as two digits, from 01.
std::string twoDigits(int index)
{
    char text[16];
    std::snprintf(text, sizeof text, "%02d", index + 1);
    return text;
}

// The boxes a coping asset fills: one along each side of the roof section that has a parapet, as wide as the coping
// and as long as the side, its front looking out.
std::vector<PartAssetTarget> copingBoxes(const RoofFace& covering, const std::vector<WorldPolygon>& band, double bottom,
                                         const CopingDetail& coping)
{
    std::vector<PartAssetTarget> out;
    const double half = kParapetThickness / 2.0;
    std::vector<std::vector<Vec2>> rings;
    rings.push_back(planOf(covering).outline);
    for (const std::vector<Vec2>& hole : planOf(covering).holes) rings.push_back(hole);
    for (const std::vector<Vec2>& ring : rings) {
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const Vec2 a = ring[i];
            const Vec2 b = ring[(i + 1) % ring.size()];
            const double length = std::hypot(b.x - a.x, b.y - a.y);
            if (length < 1e-6) continue;
            // Into the roof: the left of an outline running anticlockwise, and of a hole running clockwise.
            const Vec2 in{-(b.y - a.y) / length, (b.x - a.x) / length};
            const Vec2 middle{(a.x + b.x) / 2.0 + in.x * half, (a.y + b.y) / 2.0 + in.y * half};
            if (!inPolygons(middle, band)) continue;
            const double out1 = -coping.overhang;
            const double out2 = kParapetThickness + coping.overhang;
            std::vector<Vec3> points;
            for (const Vec2& end : {a, b}) {
                for (double reach : {out1, out2}) {
                    points.push_back({end.x + in.x * reach, end.y + in.y * reach, bottom});
                    points.push_back({end.x + in.x * reach, end.y + in.y * reach, bottom + coping.thickness + kCopingEmbed});
                }
            }
            out.push_back(partassets::boxAround(points, {-in.x, -in.y}));
        }
    }
    return out;
}

// Puts a coping on the parapet of every flat roof section of a floor (issue 298): the parapet's top grown by the
// overhang on every side, so the corners are mitred, raised by the coping's thickness, one closed part per section.
class CopingParts final : public PartMaker {
public:
    std::string_view id() const override { return "copings"; }
    int order() const override { return 17; }
    std::vector<std::string> kinds() const override { return {"coping"}; }
    std::string_view exportGroup() const override { return "structure"; }

    // Listed when copings are on and some roof has a parapet.
    bool listedFor(const Project& project) const override
    {
        if (!project.plan.details.coping.enabled) return false;
        if (hasParapet(project.plan.roof)) return true;
        for (const RoofSection& section : project.plan.roofSections) {
            if (hasParapet(section.settings)) return true;
        }
        return false;
    }

    // One part for each roof section of the floor whose parapet has a top face.
    PartOutput floorParts(const PartInput& input) const override
    {
        PartOutput out;
        if (!input.floor || !input.project || !input.floors || input.floorIndex >= input.floors->size()) return out;
        const CopingDetail& coping = input.project->plan.details.coping;
        if (!coping.enabled) return out;
        const Floor& floor = *input.floor;
        const FloorBuild& build = (*input.floors)[input.floorIndex];
        const std::optional<std::string> material =
            coping.material ? coping.material : surfaceDefaultMaterial(*input.project, Surface::WallOutside).material;
        for (const RoofBuild& roof : build.roofs) {
            std::vector<WorldPolygon> band;
            const RoofFace* covering = nullptr;
            double top = -1e300;
            for (const RoofFace& face : roof.faces) {
                if (!flatUp(face)) continue;
                if (face.part == RoofPart::Covering && !covering) covering = &face;
                if (face.part != RoofPart::Parapet) continue;
                top = std::max(top, face.outline[0].z);
            }
            for (const RoofFace& face : roof.faces) {
                if (face.part == RoofPart::Parapet && flatUp(face) && std::fabs(face.outline[0].z - top) < 1e-6) {
                    band.push_back(planOf(face));
                }
            }
            if (band.empty()) continue;
            const std::vector<WorldPolygon> grown = roofparts::inset(roofparts::united(band), -coping.overhang);
            if (grown.empty()) continue;
            const double bottom = top - kCopingEmbed;
            const Id part = roof.section.empty() ? floor.id : roof.section;

            if (input.project->plan.details.copingAsset && covering) {
                const std::vector<PartAssetTarget> boxes = copingBoxes(*covering, band, bottom, coping);
                if (!partassets::takeFit(fitPartAsset(input, part, "coping", kCopingRole,
                                                      input.project->plan.details.copingAsset, PartAssetFit::Run, boxes),
                                         out)) {
                    continue;
                }
            }

            BuildPart made;
            made.object = plain(floor.id) + "_Roof" + twoDigits(roof.index) + "_Coping";
            made.kind = "coping";
            made.id = part;
            made.bevel = true;
            made.bevelWidth = materialBevel(bevelClassOf(material.value_or(std::string())));
            made.uv = PartUv::World;
            const std::string slot = partSlot("Coping", "Wall_Outside", material).slot;
            for (const WorldPolygon& polygon : grown) {
                PartPrism prism;
                prism.outline = polygon.outline;
                prism.holes = polygon.holes;
                prism.bottom = bottom;
                prism.top = top + coping.thickness;
                prism.slot = slot;
                made.prisms.push_back(std::move(prism));
            }
            out.parts.push_back(std::move(made));
        }
        return out;
    }
};

const PartMakerRegistrar registrar(std::make_unique<CopingParts>());

}

}
