#include "WallViewData.h"

#include <plynth/core/Facade.h>
#include <plynth/core/Items.h>
#include <plynth/core/Materials.h>
#include <plynth/core/OpeningShapes.h>
#include <plynth/core/Openings.h>
#include <plynth/core/WallGeometry.h>
#include <plynth/core/catalog/ItemAssets.h>

#include <QObject>
#include <QStringList>

#include <algorithm>
#include <utility>
#include <vector>

namespace plynth::app {

namespace {

// The words for a generator item whose add-on is off: "Needs" and the add-on names, or a plain fallback.
QString needsText(const plynth::GeneratorUse& use, const plynth::GeneratorLibrary* generators,
                  const std::optional<plynth::AddonCache>& addons)
{
    QStringList names;
    if (generators != nullptr)
        if (const plynth::GeneratorInfo* info = generators->find(use.name))
            for (const std::string& addon : plynth::generatorState(*info, addons).missingAddons)
                names << QString::fromStdString(plynth::addonDisplayName(addon));
    if (names.isEmpty())
        return QObject::tr("Add-on needed");
    return QObject::tr("Needs %1").arg(names.join(QStringLiteral(", ")));
}

}

// Builds the data for one wall of a floor, as seen from a side.
WallViewData buildWallViewData(const plynth::Floor& floor, const plynth::Wall& wall, plynth::WallSide side,
                               const QString& selectedOpening, const QString& selectedItem,
                               const plynth::AssetCatalog* catalog, const plynth::GeneratorLibrary* generators,
                               const std::optional<plynth::AddonCache>& addons, const QString& selectedCladding,
                               const plynth::MaterialCatalog* materials)
{
    WallViewData data;
    const plynth::WallCurve curve = plynth::wallCurve(floor, wall);
    if (!curve.valid)
        return data;
    data.valid = true;
    data.wallId = QString::fromStdString(wall.id);
    data.length = curve.length;
    data.height = plynth::wallHeight(floor, wall);
    data.ceilingHeight = floor.ceilingHeight;
    data.curved = curve.curved;
    data.seenFromRight = side == plynth::WallSide::Right;
    data.selectedOpening = selectedOpening;
    const plynth::WallSpan span = plynth::wallSpan(floor, wall);
    data.hasSpan = true;
    data.spanStart = span.start;
    data.spanEnd = span.end;
    std::vector<plynth::Id> problems;
    for (const plynth::OpeningProblem& problem : plynth::openingProblems(floor))
        problems.push_back(problem.opening);
    for (const plynth::BuildProblem& problem : plynth::facadeProblems(floor))
        problems.push_back(problem.object);

    data.selectedCladding = selectedCladding;
    for (const plynth::CladdingZone& zone : wall.cladding) {
        if (zone.side != side)
            continue;
        WallViewCladding entry;
        entry.id = QString::fromStdString(zone.id);
        entry.start = zone.start;
        entry.end = zone.end;
        entry.bottom = zone.bottom;
        entry.top = zone.top;
        entry.name = QString::fromStdString(zone.material);
        if (materials != nullptr)
            if (const std::optional<plynth::MaterialRecord> record = materials->material(zone.material))
                entry.name = QString::fromStdString(record->name);
        entry.selected = entry.id == selectedCladding;
        const plynth::CladdingFaces faces = plynth::claddingFaces(floor, wall, zone, 0.0);
        entry.problem = faces.cut || faces.faces.empty();
        data.cladding.append(entry);
    }

    for (const plynth::Opening& opening : floor.openings) {
        if (opening.wall != wall.id)
            continue;
        WallViewOpening entry;
        entry.id = QString::fromStdString(opening.id);
        entry.type = opening.type == plynth::OpeningType::Door ? 1 : opening.type == plynth::OpeningType::Window ? 2 : 0;
        entry.offset = opening.offset;
        entry.width = opening.width;
        entry.sill = opening.sill;
        entry.height = opening.height;
        for (const plynth::Vec2& corner : plynth::openingOutline(opening))
            entry.outline << QPointF(corner.x, corner.y);
        if (entry.outline.isEmpty()) {
            entry.outline << QPointF(opening.offset - opening.width / 2.0, opening.sill)
                          << QPointF(opening.offset + opening.width / 2.0, opening.sill)
                          << QPointF(opening.offset + opening.width / 2.0, opening.sill + opening.height)
                          << QPointF(opening.offset - opening.width / 2.0, opening.sill + opening.height);
        }
        for (const plynth::Id& id : problems)
            if (id == opening.id)
                entry.problem = true;
        if (const std::optional<std::string> fill = plynth::openingFill(opening))
            if (const plynth::OpeningFill* registered = plynth::findOpeningFill(*fill))
                entry.fill = QString::fromUtf8(registered->name().data(), static_cast<qsizetype>(registered->name().size()));
        entry.cornerGlass = plynth::openingCorner(floor, opening, plynth::HingeEnd::Start).has_value() ||
                            plynth::openingCorner(floor, opening, plynth::HingeEnd::End).has_value();
        data.openings.append(entry);
    }

    plynth::AssetLookup lookup;
    if (catalog != nullptr)
        lookup = plynth::assetLookupFor(*catalog);
    plynth::GeneratorItemLookup generatorLookup;
    if (generators != nullptr)
        generatorLookup = plynth::generatorItemLookupFor(*generators, addons);
    const std::vector<plynth::ItemProblem> itemIssues = plynth::itemProblems(floor, lookup, generatorLookup);
    for (const plynth::Item& item : floor.items) {
        if (!item.wall || *item.wall != wall.id)
            continue;
        const plynth::WallItemSpot spot = plynth::wallItemSpot(floor, item);
        if (!spot.valid || spot.side != side)
            continue;
        WallViewItem entry;
        entry.id = QString::fromStdString(item.id);
        entry.name = QString::fromStdString(item.asset);
        if (item.generator.has_value()) {
            entry.name = QString::fromStdString(item.generator->name);
            if (generators != nullptr)
                if (const plynth::GeneratorInfo* info = generators->find(item.generator->name))
                    entry.name = QString::fromStdString(info->name);
        } else if (catalog != nullptr) {
            if (const std::optional<plynth::AssetRecord> record = catalog->asset(item.asset))
                entry.name = QString::fromStdString(record->name);
        }
        entry.offset = spot.offset;
        entry.z = item.z;
        entry.width = item.size.width;
        entry.height = item.size.height;
        entry.centreHeight = plynth::itemCentreHeight(item);
        entry.selected = entry.id == selectedItem;
        for (const plynth::ItemProblem& issue : itemIssues) {
            if (issue.item != item.id)
                continue;
            entry.problem = true;
            if (issue.kind == plynth::ItemProblemKind::MissingAsset) {
                entry.missing = true;
                entry.missingText = QObject::tr("Missing asset");
            } else if (issue.kind == plynth::ItemProblemKind::MissingGenerator) {
                entry.missing = true;
                entry.missingText = QObject::tr("Missing generator");
            } else if (issue.kind == plynth::ItemProblemKind::GeneratorUnavailable && item.generator.has_value() &&
                       !entry.missing) {
                entry.missing = true;
                entry.missingText = needsText(*item.generator, generators, addons);
            }
        }
        entry.outline << QPointF(entry.offset - entry.width / 2.0, entry.z)
                      << QPointF(entry.offset + entry.width / 2.0, entry.z)
                      << QPointF(entry.offset + entry.width / 2.0, entry.z + entry.height)
                      << QPointF(entry.offset - entry.width / 2.0, entry.z + entry.height);
        data.items.append(entry);
    }
    return data;
}

// A new zone for the widest free stretch of a wall face, the full height of the wall.
std::optional<plynth::CladdingZone> freeCladdingZone(const plynth::Floor& floor, const plynth::Wall& wall,
                                                     plynth::WallSide side, const std::string& material)
{
    constexpr double kMinStretch = 0.1;
    const plynth::WallCurve curve = plynth::wallCurve(floor, wall);
    if (!curve.valid)
        return std::nullopt;
    const double length = curve.length;
    std::vector<std::pair<double, double>> taken;
    for (const plynth::CladdingZone& zone : wall.cladding)
        if (zone.side == side)
            taken.emplace_back(std::max(0.0, zone.start), std::min(length, zone.end));
    std::sort(taken.begin(), taken.end());
    double bestStart = 0.0;
    double bestEnd = 0.0;
    double from = 0.0;
    for (const auto& [start, end] : taken) {
        if (start - from > bestEnd - bestStart) {
            bestStart = from;
            bestEnd = start;
        }
        from = std::max(from, end);
    }
    if (length - from > bestEnd - bestStart) {
        bestStart = from;
        bestEnd = length;
    }
    if (bestEnd - bestStart < kMinStretch)
        return std::nullopt;
    plynth::CladdingZone zone;
    zone.side = side;
    zone.start = bestStart;
    zone.end = bestEnd;
    zone.bottom = 0.0;
    zone.top = plynth::wallHeight(floor, wall);
    zone.material = material;
    return zone;
}

// The outside face's material when it has one, otherwise the first material of the library.
std::optional<std::string> startingCladdingMaterial(const plynth::Project& project, const plynth::Wall& wall,
                                                    const plynth::MaterialCatalog* materials)
{
    plynth::MaterialTarget target;
    target.kind = plynth::MaterialTarget::Kind::Wall;
    target.object = wall.id;
    target.wallFace = plynth::WallFace::Outside;
    if (const plynth::ResolvedMaterial resolved = plynth::materialAt(project, target); resolved.material.has_value())
        return resolved.material;
    if (materials != nullptr) {
        plynth::MaterialQuery query;
        query.limit = 1;
        const std::vector<plynth::MaterialRecord> first = materials->search(query);
        if (!first.empty())
            return first.front().id;
    }
    return std::nullopt;
}

}
