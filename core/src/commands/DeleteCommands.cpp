#include "plynth/core/commands/DeleteCommands.h"

#include "plynth/core/commands/CanopyCommands.h"
#include "plynth/core/commands/DeckCommands.h"
#include "plynth/core/commands/DormerCommands.h"
#include "plynth/core/commands/FacadeCommands.h"
#include "plynth/core/commands/ItemCommands.h"
#include "plynth/core/commands/OpeningCommands.h"
#include "plynth/core/commands/PointCommands.h"
#include "plynth/core/commands/RailingCommands.h"
#include "plynth/core/commands/RoomCommands.h"
#include "plynth/core/commands/FlatCommands.h"
#include "plynth/core/commands/RemoveObjectCommands.h"
#include "plynth/core/commands/ShapeCommands.h"
#include "plynth/core/commands/SlatScreenCommands.h"
#include "plynth/core/commands/SiteCommands.h"
#include "plynth/core/commands/LightCommands.h"
#include "plynth/core/commands/LightStripCommands.h"
#include "plynth/core/commands/StairCommands.h"
#include "plynth/core/commands/WallCommands.h"

#include "CommandSupport.h"

#include <algorithm>
#include <set>

namespace plynth {

namespace {

// Makes a failed build.
DeleteBuild refuse(ErrorCode code, std::string message)
{
    DeleteBuild build;
    build.status = fail(code, std::move(message));
    return build;
}

// The objects of one floor named to go, and what must go with them once worked out.
struct FloorRemovals {
    std::set<Id> items;
    std::set<Id> openings;
    std::set<Id> points;
    std::set<Id> walls;
    std::set<Id> rooms;
    std::set<Id> stairs;
    std::set<Id> lights;
    std::set<Id> strips;
    std::set<Id> canopies;
    std::set<Id> decks;
    std::set<Id> railings;
    std::set<Id> dormers;
    std::set<Id> cladding;
    std::set<Id> slatScreens;
    std::set<Id> columns;
    std::set<Id> pergolas;
    std::set<Id> awnings;
    std::set<Id> bands;
    std::set<Id> lightWells;
    std::set<Id> bayWindows;
    std::set<Id> voids;
    std::set<Id> decals;
    std::set<Id> shells;
    std::set<Id> fixtureSets;
    std::set<Id> flats;
};

// Works out what goes with the named objects of one floor and adds their removals to the group in order.
void addFloorRemovals(const Floor& floor, FloorRemovals& named, DeleteSet& removes, CommandGroup& group)
{
    for (const Wall& w : floor.walls) {
        if (named.points.count(w.from) || named.points.count(w.to)) named.walls.insert(w.id);
    }
    for (const Opening& o : floor.openings) {
        if (named.walls.count(o.wall)) named.openings.insert(o.id);
    }
    for (const Room& r : floor.rooms) {
        for (const Id& w : r.walls) {
            if (named.walls.count(w)) {
                named.rooms.insert(r.id);
                break;
            }
        }
    }
    for (const Wall& w : floor.walls) {
        if (!named.walls.count(w.id)) continue;
        for (const Id& end : {w.from, w.to}) {
            const bool stillUsed = std::any_of(floor.walls.begin(), floor.walls.end(), [&](const Wall& other) {
                return !named.walls.count(other.id) && (other.from == end || other.to == end);
            });
            if (!stillUsed) named.points.insert(end);
        }
    }

    for (const LightStrip& l : floor.lightStrips) {
        if (!named.strips.count(l.id)) continue;
        removes.lightStrips.push_back(l.id);
        group.add(std::make_unique<RemoveLightStripCommand>(l.id));
    }
    for (const Stair& s : floor.stairs) {
        if (!named.stairs.count(s.id)) continue;
        removes.stairs.push_back(s.id);
        group.add(std::make_unique<RemoveStairCommand>(s.id));
    }
    for (const LightMarker& l : floor.lights) {
        if (!named.lights.count(l.id)) continue;
        removes.lights.push_back(l.id);
        group.add(std::make_unique<RemoveLightCommand>(l.id));
    }
    for (const SlatScreen& s : floor.slatScreens) {
        if (!named.slatScreens.count(s.id) && !named.walls.count(s.wall)) continue;
        removes.slatScreens.push_back(s.id);
        group.add(std::make_unique<RemoveSlatScreenCommand>(s.id));
    }
    for (const Awning& a : floor.awnings) {
        if (!named.awnings.count(a.id) && !named.walls.count(a.wall)) continue;
        removes.awnings.push_back(a.id);
        group.add(std::make_unique<RemoveAwningCommand>(a.id));
    }
    for (const BayWindow& b : floor.bayWindows) {
        if (!named.bayWindows.count(b.id) && !named.walls.count(b.wall)) continue;
        removes.bayWindows.push_back(b.id);
        group.add(std::make_unique<RemoveBayWindowCommand>(b.id));
    }
    for (const FacadeBand& b : floor.bands) {
        if (!named.bands.count(b.id)) continue;
        removes.bands.push_back(b.id);
        group.add(std::make_unique<RemoveBandCommand>(b.id));
    }
    for (const Column& c : floor.columns) {
        if (!named.columns.count(c.id)) continue;
        removes.columns.push_back(c.id);
        group.add(std::make_unique<RemoveColumnCommand>(c.id));
    }
    for (const Pergola& p : floor.pergolas) {
        if (!named.pergolas.count(p.id)) continue;
        removes.pergolas.push_back(p.id);
        group.add(std::make_unique<RemovePergolaCommand>(p.id));
    }
    for (const LightWell& w : floor.lightWells) {
        if (!named.lightWells.count(w.id)) continue;
        removes.lightWells.push_back(w.id);
        group.add(std::make_unique<RemoveLightWellCommand>(w.id));
    }
    for (const FloorVoid& v : floor.voids) {
        if (!named.voids.count(v.id)) continue;
        removes.voids.push_back(v.id);
        group.add(std::make_unique<RemoveFloorVoidCommand>(v.id));
    }
    for (const Decal& d : floor.decals) {
        if (!named.decals.count(d.id) && !(d.wall && named.walls.count(*d.wall))) continue;
        removes.decals.push_back(d.id);
        group.add(std::make_unique<RemoveDecalCommand>(d.id));
    }
    for (const Shell& sh : floor.shells) {
        if (!named.shells.count(sh.id)) continue;
        removes.shells.push_back(sh.id);
        group.add(std::make_unique<RemoveShellCommand>(sh.id));
    }
    for (const FixtureSet& f : floor.fixtures) {
        if (!named.fixtureSets.count(f.id) && !named.rooms.count(f.room)) continue;
        removes.fixtureSets.push_back(f.id);
        group.add(std::make_unique<RemoveFixtureSetCommand>(f.id));
    }
    for (const Canopy& c : floor.canopies) {
        if (!named.canopies.count(c.id)) continue;
        removes.canopies.push_back(c.id);
        group.add(std::make_unique<RemoveCanopyCommand>(c.id));
    }
    for (const Deck& d : floor.decks) {
        if (!named.decks.count(d.id)) continue;
        removes.decks.push_back(d.id);
        group.add(std::make_unique<RemoveDeckCommand>(d.id));
    }
    for (const Railing& r : floor.railings) {
        if (!named.railings.count(r.id)) continue;
        removes.railings.push_back(r.id);
        group.add(std::make_unique<RemoveRailingCommand>(r.id));
    }
    for (const Dormer& d : floor.dormers) {
        if (!named.dormers.count(d.id)) continue;
        removes.dormers.push_back(d.id);
        group.add(std::make_unique<RemoveDormerCommand>(d.id));
    }
    for (const Item& i : floor.items) {
        if (!named.items.count(i.id)) continue;
        removes.items.push_back(i.id);
        group.add(std::make_unique<RemoveItemCommand>(i.id));
    }
    for (const Item& i : floor.items) {
        if (named.items.count(i.id) || !i.wall || !named.walls.count(*i.wall)) continue;
        removes.detached.push_back(i.id);
        group.add(std::make_unique<SetItemWallCommand>(i.id, std::nullopt));
    }
    for (const Flat& f : floor.flats) {
        if (named.flats.count(f.id)) {
            removes.flats.push_back(f.id);
            group.add(std::make_unique<RemoveFlatCommand>(f.id));
            continue;
        }
        Flat values = f;
        std::erase_if(values.rooms, [&](const Id& r) { return named.rooms.count(r) != 0; });
        if (values.frontDoor && named.openings.count(*values.frontDoor)) values.frontDoor.reset();
        if (values == f) continue;
        removes.flatsEdited.push_back(f.id);
        group.add(std::make_unique<SetFlatCommand>(f.id, std::move(values)));
    }
    for (const Opening& o : floor.openings) {
        if (!named.openings.count(o.id)) continue;
        removes.openings.push_back(o.id);
        group.add(std::make_unique<RemoveOpeningCommand>(o.id));
    }
    for (const Wall& w : floor.walls) {
        if (named.walls.count(w.id)) continue;
        for (const CladdingZone& z : w.cladding) {
            if (!named.cladding.count(z.id)) continue;
            removes.cladding.push_back(z.id);
            group.add(std::make_unique<RemoveCladdingCommand>(z.id));
        }
    }
    for (const Room& r : floor.rooms) {
        if (!named.rooms.count(r.id)) continue;
        removes.rooms.push_back(r.id);
        group.add(std::make_unique<RemoveRoomCommand>(r.id));
    }
    for (const Wall& w : floor.walls) {
        if (!named.walls.count(w.id)) continue;
        removes.walls.push_back(w.id);
        group.add(std::make_unique<RemoveWallCommand>(w.id));
    }
    for (const Point& p : floor.points) {
        if (!named.points.count(p.id)) continue;
        removes.points.push_back(p.id);
        group.add(std::make_unique<RemovePointCommand>(p.id));
    }
}

// Adds the removals of the named gates, boundaries and site surfaces to the group, in the site's list order.
void addSiteRemovals(const Plan& plan, const std::set<Id>& boundaries, const std::set<Id>& gates,
                     const std::set<Id>& surfaces, DeleteSet& removes, CommandGroup& group)
{
    for (const SiteBoundary& b : plan.site.boundaries) {
        if (boundaries.count(b.id)) continue;
        SiteBoundary values = b;
        std::erase_if(values.gates, [&](const Gate& g) { return gates.count(g.id) != 0; });
        if (values.gates.size() == b.gates.size()) continue;
        for (const Gate& g : b.gates) {
            if (gates.count(g.id)) removes.site.push_back(g.id);
        }
        group.add(std::make_unique<SetBoundaryCommand>(b.id, std::move(values)));
    }
    for (const SiteBoundary& b : plan.site.boundaries) {
        if (!boundaries.count(b.id)) continue;
        removes.site.push_back(b.id);
        group.add(std::make_unique<RemoveBoundaryCommand>(b.id));
    }
    for (const SiteSurface& surface : plan.site.surfaces) {
        if (!surfaces.count(surface.id)) continue;
        removes.site.push_back(surface.id);
        group.add(std::make_unique<RemoveSiteSurfaceCommand>(surface.id));
    }
}

}

// Works out everything that has to go with the named items, then builds the group.
DeleteBuild makeDeleteCommand(const Plan& plan, std::span<const Id> ids)
{
    if (ids.empty()) return refuse(ErrorCode::InvalidValue, "Nothing was named to delete.");

    const Floor* floor = nullptr;
    FloorRemovals named;
    std::set<Id> boundaries;
    std::set<Id> gates;
    std::set<Id> surfaces;
    for (const Id& id : ids) {
        if (findBoundary(plan, id)) {
            boundaries.insert(id);
            continue;
        }
        if (findGate(plan, id)) {
            gates.insert(id);
            continue;
        }
        if (findSiteSurface(plan, id)) {
            surfaces.insert(id);
            continue;
        }
        const Floor* found = findFloorContaining(plan, id);
        if (!found)
            return refuse(ErrorCode::NotFound, "There is no point, wall, room, opening, item, stair, light, light strip, "
                                               "canopy, deck, railing, dormer, cladding zone, slat screen or site element " + id + ".");
        if (floor && floor != found) return refuse(ErrorCode::InvalidValue, "The items are on different floors.");
        floor = found;
        if (findPoint(*found, id)) {
            named.points.insert(id);
        } else if (findWall(*found, id)) {
            named.walls.insert(id);
        } else if (findRoom(*found, id)) {
            named.rooms.insert(id);
        } else if (findOpening(*found, id)) {
            named.openings.insert(id);
        } else if (findItem(*found, id)) {
            named.items.insert(id);
        } else if (findStair(*found, id)) {
            named.stairs.insert(id);
        } else if (findLight(*found, id)) {
            named.lights.insert(id);
        } else if (findLightStrip(*found, id)) {
            named.strips.insert(id);
        } else if (findCanopy(*found, id)) {
            named.canopies.insert(id);
        } else if (findDeck(*found, id)) {
            named.decks.insert(id);
        } else if (findRailing(*found, id)) {
            named.railings.insert(id);
        } else if (findDormer(*found, id)) {
            named.dormers.insert(id);
        } else if (findCladding(*found, id)) {
            named.cladding.insert(id);
        } else if (findSlatScreen(*found, id)) {
            named.slatScreens.insert(id);
        } else if (findFlat(*found, id)) {
            named.flats.insert(id);
        } else if (findColumn(*found, id)) {
            named.columns.insert(id);
        } else if (findPergola(*found, id)) {
            named.pergolas.insert(id);
        } else if (findAwning(*found, id)) {
            named.awnings.insert(id);
        } else if (findBand(*found, id)) {
            named.bands.insert(id);
        } else if (findLightWell(*found, id)) {
            named.lightWells.insert(id);
        } else if (findBayWindow(*found, id)) {
            named.bayWindows.insert(id);
        } else if (findFloorVoid(*found, id)) {
            named.voids.insert(id);
        } else if (findFixtureSet(*found, id)) {
            named.fixtureSets.insert(id);
        } else if (findDecal(*found, id)) {
            named.decals.insert(id);
        } else if (findShell(*found, id)) {
            named.shells.insert(id);
        } else {
            return refuse(ErrorCode::NotFound, "The id " + id +
                                                   " is not a point, wall, room, opening, item, stair, light, light strip, "
                                                   "canopy, deck, railing, dormer, cladding zone, slat screen, column, pergola, awning, band, light well, bay window or site element.");
        }
    }

    DeleteBuild build;
    auto group = std::make_unique<CommandGroup>("Delete");
    if (floor) addFloorRemovals(*floor, named, build.removes, *group);
    addSiteRemovals(plan, boundaries, gates, surfaces, build.removes, *group);
    build.command = std::move(group);
    return build;
}

}
