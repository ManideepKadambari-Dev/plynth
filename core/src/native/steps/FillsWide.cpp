#include "FillKit.h"

namespace plynth {

namespace {

using nativefill::addBlock;
using nativefill::Bounds;
using nativefill::FillInput;
using nativefill::UV;

constexpr double kGlass = 0.008;
constexpr double kStile = 0.05;

double frameDepth(const OpeningBuild& o, double wanted) { return std::min(wanted, o.thickness + 0.01); }

bool boxy(const OpeningBuild& o) { return nativefill::isBox(o.outline) && nativefill::isBox(o.innerOutline); }

// The head, the two jambs and a sill under the inner outline when it does not reach the bottom.
void addFrame(FillInput& in, const UV& outline, const UV& inner, double depth) {
    const Bounds o = nativefill::boundsOf(outline);
    const Bounds i = nativefill::boundsOf(inner);
    const double half = depth / 2.0;
    const std::string& slot = in.slots.frame;
    addBlock(in, o.u0, o.u1, i.v1, o.v1, -half, half, slot);
    addBlock(in, o.u0, i.u0, o.v0, i.v1, -half, half, slot);
    addBlock(in, i.u1, o.u1, o.v0, i.v1, -half, half, slot);
    addBlock(in, i.u0, i.u1, o.v0, i.v0, -half, half, slot);
}

// Not built from boxes: the frame band round the inner outline and glass or panels across it.
void fallback(FillInput& in, const std::string& panelSlot, double depth, double most) {
    nativefill::MullionSizes sizes;
    sizes.frameDepth = depth;
    sizes.mullionWidth = kStile;
    sizes.mullionDepth = depth * 0.5;
    sizes.glass = kGlass;
    sizes.most = most;
    nativefill::addMullioned(in, in.opening->outline, in.opening->innerOutline, in.slots.frame, panelSlot, sizes);
}

// One framed leaf centred on w: two stiles and two rails round a glass pane.
void addLeaf(FillInput& in, double u0, double u1, double v0, double v1, double w, double thickness,
             const std::string& frameSlot, const std::string& glassSlot, double stileWidth = kStile) {
    const double half = thickness / 2.0;
    const double stile = std::min({stileWidth, (u1 - u0) / 3.0, (v1 - v0) / 3.0});
    addBlock(in, u0, u0 + stile, v0, v1, w - half, w + half, frameSlot);
    addBlock(in, u1 - stile, u1, v0, v1, w - half, w + half, frameSlot);
    addBlock(in, u0 + stile, u1 - stile, v0, v0 + stile, w - half, w + half, frameSlot);
    addBlock(in, u0 + stile, u1 - stile, v1 - stile, v1, w - half, w + half, frameSlot);
    const double glass = kGlass / 2.0;
    addBlock(in, u0 + stile, u1 - stile, v0 + stile, v1 - stile, w - glass, w + glass, glassSlot);
}

// A small block on both faces of a leaf, kept inside the frame's depth: a pull, a lock or a hinge.
void addFitting(FillInput& in, double u, double v, double width, double height, double thickness, double depth,
                const std::string& slot, double reach = 0.025) {
    const double room = depth / 2.0 - thickness / 2.0;
    reach = std::min(reach, room);
    if (reach <= nativefill::kEpsilon) {
        return;
    }
    const double half = thickness / 2.0;
    const double u0 = u - width / 2.0;
    const double u1 = u + width / 2.0;
    const double v0 = v - height / 2.0;
    const double v1 = v + height / 2.0;
    addBlock(in, u0, u1, v0, v1, half, half + reach, slot);
    addBlock(in, u0, u1, v0, v1, -half - reach, -half, slot);
}

int countFor(double span, double most) {
    return std::max(1, static_cast<int>(std::ceil(span / most - nativefill::kEpsilon)));
}

// ----- double door -----

bool buildDoubleDoor(FillInput& in) {
    constexpr double frameDepthWanted = 0.12;
    constexpr double leafThickness = 0.045;
    constexpr double panelThickness = 0.025;
    constexpr double meeting = 0.01;
    constexpr double stileW = 0.1;
    constexpr double railW = 0.12;
    constexpr double middleRail = 0.14;
    constexpr double lowerShare = 0.4;
    constexpr double pullWidth = 0.02;
    constexpr double pullHeight = 0.3;
    constexpr double pullV = 1.0;
    constexpr double pullInset = 0.04;
    const OpeningBuild& o = *in.opening;
    const double depth = frameDepth(o, frameDepthWanted);
    in.suffix = "Door";
    in.kind = "door";
    if (!boxy(o)) {
        fallback(in, in.slots.glass, depth, 1.6);
        return true;
    }
    addFrame(in, o.outline, o.innerOutline, depth);
    const Bounds b = nativefill::boundsOf(o.innerOutline);
    const double thickness = std::min(leafThickness, depth - 0.01);
    const double middle = (b.u0 + b.u1) / 2.0;
    auto leaf = [&](double u0, double u1) {
        const double half = thickness / 2.0;
        const double stile = std::min(stileW, (u1 - u0) / 3.0);
        const double rail = std::min(railW, (b.v1 - b.v0) / 6.0);
        const double mid = b.v0 + (b.v1 - b.v0) * lowerShare;
        const double midRail = std::min(middleRail, (b.v1 - b.v0) / 6.0);
        const std::string& d = in.slots.door;
        addBlock(in, u0, u0 + stile, b.v0, b.v1, -half, half, d);
        addBlock(in, u1 - stile, u1, b.v0, b.v1, -half, half, d);
        addBlock(in, u0 + stile, u1 - stile, b.v0, b.v0 + rail, -half, half, d);
        addBlock(in, u0 + stile, u1 - stile, b.v1 - rail, b.v1, -half, half, d);
        addBlock(in, u0 + stile, u1 - stile, mid - midRail / 2.0, mid + midRail / 2.0, -half, half, d);
        const double panel = std::min(panelThickness, thickness) / 2.0;
        addBlock(in, u0 + stile, u1 - stile, b.v0 + rail, mid - midRail / 2.0, -panel, panel, d);
        const double glass = kGlass / 2.0;
        addBlock(in, u0 + stile, u1 - stile, mid + midRail / 2.0, b.v1 - rail, -glass, glass, in.slots.glass);
    };
    leaf(b.u0, middle - meeting / 2.0);
    leaf(middle + meeting / 2.0, b.u1);
    const double height = std::min(std::max(pullV, b.v0 + pullHeight), b.v1 - pullHeight);
    for (double u : {middle - meeting / 2.0 - pullInset, middle + meeting / 2.0 + pullInset}) {
        addFitting(in, u, height, pullWidth, pullHeight, thickness, depth, in.slots.handle);
    }
    return true;
}

// ----- sliding door -----

bool buildSlidingDoor(FillInput& in) {
    constexpr double frameDepthWanted = 0.12;
    constexpr double trackHeight = 0.02;
    constexpr double railHeight = 0.01;
    constexpr double railWidth = 0.008;
    constexpr double panelFrame = 0.05;
    constexpr double panelThickness = 0.035;
    constexpr double panelMost = 1.5;
    constexpr double overlapW = 0.05;
    constexpr double handleWidth = 0.02;
    constexpr double handleLength = 0.3;
    constexpr double handleV = 1.0;
    constexpr double handleInset = 0.025;
    const OpeningBuild& o = *in.opening;
    const double depth = std::min(frameDepthWanted, o.thickness + 0.01);
    in.suffix = "Door";
    in.kind = "door";
    if (!boxy(o)) {
        nativefill::MullionSizes sizes;
        sizes.frameDepth = depth;
        sizes.mullionWidth = panelFrame;
        sizes.mullionDepth = panelThickness;
        sizes.glass = kGlass;
        sizes.most = panelMost;
        nativefill::addMullioned(in, o.outline, o.innerOutline, in.slots.frame, in.slots.glass, sizes);
        return true;
    }
    const Bounds ob = nativefill::boundsOf(o.outline);
    Bounds b = nativefill::boundsOf(o.innerOutline);
    const double half = depth / 2.0;
    const std::string& frame = in.slots.frame;
    addBlock(in, ob.u0, ob.u1, b.v1, ob.v1, -half, half, frame);
    addBlock(in, ob.u0, b.u0, ob.v0, b.v1, -half, half, frame);
    addBlock(in, b.u1, ob.u1, ob.v0, b.v1, -half, half, frame);
    addBlock(in, b.u0, b.u1, ob.v0, b.v0, -half, half, frame);
    addBlock(in, b.u0, b.u1, b.v0, b.v0 + trackHeight, -half, half, frame);
    const double rail = b.v0 + trackHeight;
    const double sidePos = depth / 4.0;
    for (double w : {sidePos, -sidePos}) {
        addBlock(in, b.u0, b.u1, rail, rail + railHeight, w - railWidth / 2.0, w + railWidth / 2.0, frame);
    }
    const bool hingeEnd = o.hinge == HingeEnd::End;
    const bool swingRight = o.swing == WallSide::Right;
    const double bottom = b.v0 + trackHeight + railHeight;
    const int count = std::max(2, static_cast<int>(std::ceil((b.u1 - b.u0 + overlapW) / panelMost - nativefill::kEpsilon)));
    const double width = (b.u1 - b.u0 + overlapW * (count - 1)) / count;
    const double thickness = std::min(panelThickness, depth / 2.0 - 0.005);
    const double sliding = swingRight ? depth / 4.0 : -depth / 4.0;
    const double fixed = -sliding;
    auto leaf = [&](double u0, double u1, double w) {
        const double h = thickness / 2.0;
        const double f = std::min({panelFrame, (u1 - u0) / 3.0, (b.v1 - bottom) / 3.0});
        const std::string& d = in.slots.door;
        addBlock(in, u0, u0 + f, bottom, b.v1, w - h, w + h, d);
        addBlock(in, u1 - f, u1, bottom, b.v1, w - h, w + h, d);
        addBlock(in, u0 + f, u1 - f, bottom, bottom + f, w - h, w + h, d);
        addBlock(in, u0 + f, u1 - f, b.v1 - f, b.v1, w - h, w + h, d);
        const double g = kGlass / 2.0;
        addBlock(in, u0 + f, u1 - f, bottom + f, b.v1 - f, w - g, w + g, in.slots.glass);
    };
    for (int k = 0; k < count; ++k) {
        const double left = hingeEnd ? b.u1 - width - k * (width - overlapW) : b.u0 + k * (width - overlapW);
        leaf(left, left + width, k % 2 == 0 ? fixed : sliding);
    }
    const double far = hingeEnd ? b.u0 + panelFrame / 2.0 : b.u1 - panelFrame / 2.0;
    const double last = (count - 1) % 2 == 0 ? fixed : sliding;
    const double middle = std::min(std::max(handleV, bottom + handleLength), b.v1 - handleLength);
    const double v0 = middle - handleLength / 2.0;
    const double v1 = middle + handleLength / 2.0;
    if (!(v0 < bottom || v1 > b.v1)) {
        const double reach = std::min(handleInset, depth / 2.0 - std::abs(last) - thickness / 2.0);
        if (reach > nativefill::kEpsilon) {
            const double h = thickness / 2.0;
            addBlock(in, far - handleWidth / 2.0, far + handleWidth / 2.0, v0, v1, last + h, last + h + reach,
                     in.slots.handle);
            addBlock(in, far - handleWidth / 2.0, far + handleWidth / 2.0, v0, v1, last - h - reach, last - h,
                     in.slots.handle);
        }
    }
    return true;
}

// ----- garage door -----

bool buildGarageDoor(FillInput& in) {
    constexpr double frameDepthWanted = 0.12;
    constexpr double section = 0.5;
    constexpr double gap = 0.01;
    constexpr double thicknessWanted = 0.04;
    constexpr double windowWidth = 1.8;
    constexpr double handleWidth = 0.3;
    constexpr double handleHeight = 0.03;
    const OpeningBuild& o = *in.opening;
    const double depth = frameDepth(o, frameDepthWanted);
    in.suffix = "Door";
    in.kind = "door";
    if (!boxy(o)) {
        fallback(in, in.slots.door, depth, 2.4);
        return true;
    }
    addFrame(in, o.outline, o.innerOutline, depth);
    const Bounds b = nativefill::boundsOf(o.innerOutline);
    const double thickness = std::min(thicknessWanted, depth / 2.0);
    const int count = std::max(2, static_cast<int>(std::lround((b.v1 - b.v0) / section)));
    const double height = ((b.v1 - b.v0) - gap * (count - 1)) / count;
    for (int k = 0; k < count; ++k) {
        const double v0 = b.v0 + k * (height + gap);
        const double v1 = v0 + height;
        if (k == count - 1 && b.u1 - b.u0 >= windowWidth && height >= 0.3) {
            addLeaf(in, b.u0, b.u1, v0, v1, 0.0, thickness, in.slots.door, in.slots.glass, 0.06);
        } else {
            addBlock(in, b.u0, b.u1, v0, v1, -thickness / 2.0, thickness / 2.0, in.slots.door);
        }
    }
    addFitting(in, (b.u0 + b.u1) / 2.0, b.v0 + height / 2.0, handleWidth, handleHeight, thickness, depth,
               in.slots.handle);
    return true;
}

// ----- roller shutter -----

bool buildRollerShutter(FillInput& in) {
    constexpr double frameDepthWanted = 0.14;
    constexpr double boxHeight = 0.3;
    constexpr double boxShare = 0.2;
    constexpr double guideWidth = 0.05;
    constexpr double slatH = 0.055;
    constexpr double slatGap = 0.005;
    constexpr double slatThickness = 0.02;
    constexpr double barHeight = 0.07;
    constexpr double barThickness = 0.04;
    constexpr double lockWidth = 0.1;
    constexpr double lockHeight = 0.05;
    const OpeningBuild& o = *in.opening;
    const double depth = frameDepth(o, frameDepthWanted);
    in.suffix = "Door";
    in.kind = "door";
    if (!boxy(o)) {
        fallback(in, in.slots.door, depth, 2.4);
        return true;
    }
    addFrame(in, o.outline, o.innerOutline, depth);
    const Bounds b = nativefill::boundsOf(o.innerOutline);
    const double half = depth / 2.0;
    const double box = std::min(boxHeight, (b.v1 - b.v0) * boxShare);
    const double guide = std::min(guideWidth, (b.u1 - b.u0) / 4.0);
    addBlock(in, b.u0, b.u1, b.v1 - box, b.v1, -half, half, in.slots.frame);
    addBlock(in, b.u0, b.u0 + guide, b.v0, b.v1 - box, -half, half, in.slots.frame);
    addBlock(in, b.u1 - guide, b.u1, b.v0, b.v1 - box, -half, half, in.slots.frame);
    const double bar = std::min(barHeight, (b.v1 - b.v0) / 4.0);
    const double thick = std::min(barThickness, depth - 0.01);
    addBlock(in, b.u0 + guide, b.u1 - guide, b.v0, b.v0 + bar, -thick / 2.0, thick / 2.0, in.slots.door);
    const double low = b.v0 + bar;
    const double high = b.v1 - box;
    const int count = std::max(1, static_cast<int>((high - low) / (slatH + slatGap)));
    const double pitch = (high - low) / count;
    const double slat = pitch - slatGap;
    const double thin = std::min(slatThickness, depth - 0.01);
    for (int k = 0; k < count; ++k) {
        const double v0 = low + k * pitch + slatGap / 2.0;
        addBlock(in, b.u0 + guide, b.u1 - guide, v0, v0 + slat, -thin / 2.0, thin / 2.0, in.slots.door);
    }
    addFitting(in, (b.u0 + b.u1) / 2.0, b.v0 + bar / 2.0, lockWidth, lockHeight, thick, depth, in.slots.handle, 0.02);
    return true;
}

// ----- bifold door -----

bool buildBifoldDoor(FillInput& in) {
    constexpr double frameDepthWanted = 0.12;
    constexpr double panelMost = 0.9;
    constexpr double panelThicknessWanted = 0.045;
    constexpr double panelGap = 0.006;
    constexpr double hingeWidth = 0.025;
    constexpr double hingeHeight = 0.12;
    constexpr int hinges = 3;
    constexpr double pullWidth = 0.02;
    constexpr double pullHeight = 0.3;
    constexpr double pullV = 1.0;
    const OpeningBuild& o = *in.opening;
    const double depth = frameDepth(o, frameDepthWanted);
    in.suffix = "Door";
    in.kind = "door";
    if (!boxy(o)) {
        fallback(in, in.slots.glass, depth, panelMost);
        return true;
    }
    addFrame(in, o.outline, o.innerOutline, depth);
    const Bounds b = nativefill::boundsOf(o.innerOutline);
    const double thickness = std::min(panelThicknessWanted, depth - 0.01);
    const int count = std::max(2, 2 * countFor((b.u1 - b.u0) / 2.0, panelMost));
    const double width = (b.u1 - b.u0 - panelGap * (count - 1)) / count;
    const bool hingeEnd = o.hinge == HingeEnd::End;
    for (int k = 0; k < count; ++k) {
        const double left = hingeEnd ? b.u1 - (k + 1) * width - k * panelGap : b.u0 + k * (width + panelGap);
        addLeaf(in, left, left + width, b.v0, b.v1, 0.0, thickness, in.slots.door, in.slots.glass);
    }
    const double span = b.v1 - b.v0;
    for (int k = 1; k < count; ++k) {
        const double joint = hingeEnd ? (b.u1 - k * (width + panelGap) + panelGap / 2.0)
                                      : (b.u0 + k * (width + panelGap) - panelGap / 2.0);
        for (int h = 0; h < hinges; ++h) {
            const double v = b.v0 + span * (h + 0.5) / hinges;
            addFitting(in, joint, v, hingeWidth, hingeHeight, thickness, depth, in.slots.handle, 0.01);
        }
    }
    const double far = hingeEnd ? b.u0 + kStile / 2.0 : b.u1 - kStile / 2.0;
    const double middle = std::min(std::max(pullV, b.v0 + pullHeight), b.v1 - pullHeight);
    addFitting(in, far, middle, pullWidth, pullHeight, thickness, depth, in.slots.handle);
    return true;
}

// ----- shop front -----

bool buildShopFront(FillInput& in) {
    constexpr double frameWidth = 0.06;
    constexpr double frameDepthV = 0.1;
    constexpr double mullionWidth = 0.05;
    constexpr double glassThickness = 0.012;
    constexpr double spacing = 1.5;
    constexpr double riser = 0.45;
    constexpr double riserMinHeight = 1.4;
    constexpr double transomFrom = 2.4;
    constexpr double transomBelowTop = 0.55;
    constexpr double transomWidth = 0.05;
    const OpeningBuild& o = *in.opening;
    in.suffix = "Window";
    in.kind = "window";
    if (!nativefill::isBox(o.outline)) {
        nativefill::MullionSizes sizes;
        sizes.frameDepth = frameDepthV;
        sizes.mullionWidth = mullionWidth;
        sizes.mullionDepth = frameDepthV;
        sizes.glass = glassThickness;
        sizes.most = spacing;
        nativefill::addMullioned(in, o.outline, o.innerOutline, in.slots.frame, in.slots.glass, sizes);
        return true;
    }
    const Bounds b = nativefill::boundsOf(o.outline);
    const double half = frameDepthV / 2.0;
    const std::string& frame = in.slots.frame;
    addBlock(in, b.u0, b.u1, b.v1 - frameWidth, b.v1, -half, half, frame);
    addBlock(in, b.u0, b.u1, b.v0, b.v0 + frameWidth, -half, half, frame);
    const double low = b.v0 + frameWidth;
    const double high = b.v1 - frameWidth;
    addBlock(in, b.u0, b.u0 + frameWidth, low, high, -half, half, frame);
    addBlock(in, b.u1 - frameWidth, b.u1, low, high, -half, half, frame);
    const double a = b.u0 + frameWidth;
    const double c = b.u1 - frameWidth;
    double glassLow = low;
    if (high - low >= riserMinHeight) {
        addBlock(in, a, c, low, low + riser, -half, half, frame);
        glassLow = low + riser;
    }
    std::vector<std::pair<double, double>> bands{{glassLow, high}};
    if (b.v1 - b.v0 >= transomFrom) {
        const double at = high - transomBelowTop;
        const double bar = transomWidth / 2.0;
        addBlock(in, a, c, at - bar, at + bar, -half, half, frame);
        bands = {{glassLow, at - bar}, {at + bar, high}};
    }
    const std::vector<double> lines = nativefill::divisions(a, c, nativefill::partCount(c - a, spacing));
    const double bar = mullionWidth / 2.0;
    for (double u : lines) {
        for (const auto& [bottom, top] : bands) {
            addBlock(in, u - bar, u + bar, bottom, top, -half, half, frame);
        }
    }
    std::vector<double> edges{a};
    edges.insert(edges.end(), lines.begin(), lines.end());
    edges.push_back(c);
    const double glass = glassThickness / 2.0;
    for (std::size_t k = 0; k + 1 < edges.size(); ++k) {
        const double left = edges[k] + (k > 0 ? bar : 0.0);
        const double right = edges[k + 1] - (k + 1 < edges.size() - 1 ? bar : 0.0);
        for (const auto& [bottom, top] : bands) {
            addBlock(in, left, right, bottom, top, -glass, glass, in.slots.glass);
        }
    }
    return true;
}

const nativefill::FillRegistrar kDouble("double_door", {}, buildDoubleDoor);
const nativefill::FillRegistrar kSliding("sliding_door", {}, buildSlidingDoor);
const nativefill::FillRegistrar kGarage("garage_door", {}, buildGarageDoor);
const nativefill::FillRegistrar kRoller("roller_shutter", {}, buildRollerShutter);
const nativefill::FillRegistrar kBifold("bifold_door", {}, buildBifoldDoor);
const nativefill::FillRegistrar kShop("shop_front", {}, buildShopFront);

}

}
