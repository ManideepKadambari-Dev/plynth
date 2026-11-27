#pragma once

#include <plynth/core/Addons.h>
#include <plynth/core/Generators.h>
#include <plynth/core/Plan.h>
#include <plynth/core/Project.h>
#include <plynth/core/catalog/AssetCatalog.h>
#include <plynth/core/catalog/MaterialCatalog.h>

#include <QPolygonF>
#include <QString>
#include <QVector>

#include <optional>
#include <string>

namespace plynth::app {

// One opening on the wall face. Outline points are (u, v) in metres: u along the wall's centre line from its
// from point, v up from the floor.
struct WallViewOpening {
    QString id;
    int type = 0; // 0 plain, 1 door, 2 window
    double offset = 0.0;
    double width = 0.0;
    double sill = 0.0;
    double height = 0.0;
    QPolygonF outline;
    bool problem = false;
    QString fill;              // the name of the fill Plynth builds, such as "Glass wall"; empty for the type's own
    bool cornerGlass = false;  // one of its jambs meets another glass wall at a corner with no post
};

// A cladding zone on the face shown, from start to end along the wall and from bottom to top. name is the
// material's name, or its id when the library lacks it. problem marks a zone that reaches past the wall and is
// cut to fit, or lies wholly off it.
struct WallViewCladding {
    QString id;
    double start = 0.0;
    double end = 0.0;
    double bottom = 0.0;
    double top = 0.0;
    QString name;
    bool selected = false;
    bool problem = false;
};

// An item mounted on the wall face: its front box, from the offset minus half its width to the offset plus
// half, and from its bottom z up by its height. problem marks a warning from itemProblems. missing marks a gone
// asset or generator, or a generator whose add-on is off, and missingText is written instead of the name.
struct WallViewItem {
    QString id;
    QString name;
    QPolygonF outline;
    double offset = 0.0;
    double z = 0.0;
    double width = 0.0;
    double height = 0.0;
    double centreHeight = 0.0;
    bool selected = false;
    bool problem = false;
    bool missing = false;
    QString missingText;
};

// Everything the wall view draws, in metres on the wall face. The view reads this and nothing else.
struct WallViewData {
    bool valid = false;
    QString wallId;
    double length = 0.0;         // along the centre line
    double height = 0.0;         // the wall's own height, or the ceiling height
    double ceilingHeight = 0.0;  // the floor's ceiling height
    bool curved = false;
    bool seenFromRight = true;   // the face seen from the right side of the wall; false mirrors u
    bool hasSpan = false;
    double spanStart = 0.0;      // the free part of the wall: openings go between these two u values
    double spanEnd = 0.0;
    QString selectedOpening;
    QString selectedCladding;
    QVector<WallViewCladding> cladding;
    QVector<WallViewOpening> openings;
    QVector<WallViewItem> items;
};

// Builds the data for one wall of a floor, as seen from a side. selectedOpening and selectedItem are the ids to
// show as selected, or empty. With a catalog the asset items are named and checked against it. With a generator
// library the generator items are named by their generator and checked against it and the add-on cache.
// selectedCladding is the zone to show as selected; with a material catalog the zones are named by their material.
WallViewData buildWallViewData(const plynth::Floor& floor, const plynth::Wall& wall, plynth::WallSide side,
                               const QString& selectedOpening, const QString& selectedItem = QString(),
                               const plynth::AssetCatalog* catalog = nullptr,
                               const plynth::GeneratorLibrary* generators = nullptr,
                               const std::optional<plynth::AddonCache>& addons = std::nullopt,
                               const QString& selectedCladding = QString(),
                               const plynth::MaterialCatalog* materials = nullptr);

// A new cladding zone for the widest stretch of a wall face that no zone on that side covers yet, the full
// height of the wall, with a material. Empty when no stretch of at least 0.1 m is free.
std::optional<plynth::CladdingZone> freeCladdingZone(const plynth::Floor& floor, const plynth::Wall& wall,
                                                     plynth::WallSide side, const std::string& material);

// The material a new cladding zone starts with: the material the wall's outside face shows now, otherwise the
// first material of the library. Empty when there is neither.
std::optional<std::string> startingCladdingMaterial(const plynth::Project& project, const plynth::Wall& wall,
                                                    const plynth::MaterialCatalog* materials);

}
