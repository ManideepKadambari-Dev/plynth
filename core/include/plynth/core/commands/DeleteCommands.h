#pragma once

#include "../Command.h"

#include <memory>
#include <span>
#include <vector>

namespace plynth {

// What a delete would remove, by kind, in the order the command removes them.
struct DeleteSet {
    std::vector<Id> items;     // items named in the list, removed
    std::vector<Id> detached;  // wall items on a removed wall, taken off it and kept where they are
    std::vector<Id> openings;
    std::vector<Id> rooms;
    std::vector<Id> walls;
    std::vector<Id> points;
    std::vector<Id> stairs;    // stairs named in the list, removed first (RemoveStairCommand)
    std::vector<Id> lights;    // light markers named in the list, removed with them (RemoveLightCommand)
    std::vector<Id> canopies;  // canopies named in the list, removed with them (RemoveCanopyCommand)
    std::vector<Id> lightStrips; // light strips named in the list, removed before the stairs (RemoveLightStripCommand)
    std::vector<Id> decks;     // decks named in the list, removed after the lights (RemoveDeckCommand); railings
                               // on them stay and stand on their base
    std::vector<Id> railings;  // drawn railings named in the list, removed with them (RemoveRailingCommand)
    std::vector<Id> dormers;   // dormers named in the list, removed with them (RemoveDormerCommand)
    std::vector<Id> site;      // gates, then fences and boundary walls, then site surfaces named in the list
    std::vector<Id> cladding;  // cladding zones named in the list whose wall stays (RemoveCladdingCommand)
    std::vector<Id> slatScreens; // slat screens named in the list or standing before a removed wall (RemoveSlatScreenCommand)
    std::vector<Id> columns;   // columns named in the list (RemoveColumnCommand)
    std::vector<Id> pergolas;  // pergolas named in the list (RemovePergolaCommand)
    std::vector<Id> awnings;   // awnings named in the list or on a removed wall (RemoveAwningCommand)
    std::vector<Id> bands;     // bands and cornices named in the list (RemoveBandCommand); a band that lists a removed wall stays
    std::vector<Id> lightWells; // light wells named in the list (RemoveLightWellCommand)
    std::vector<Id> bayWindows; // bay windows named in the list or on a removed wall (RemoveBayWindowCommand)
    std::vector<Id> voids;     // floor voids named in the list (RemoveFloorVoidCommand)
    std::vector<Id> fixtureSets; // ceiling fixture sets named in the list or in a removed room (RemoveFixtureSetCommand)
    std::vector<Id> decals;    // decals named in the list or on a removed wall (RemoveDecalCommand)
    std::vector<Id> shells;    // shells named in the list (RemoveShellCommand)
    std::vector<Id> flats;     // flats named in the list, removed (RemoveFlatCommand)
    std::vector<Id> flatsEdited; // flats that lose a removed room or front door and stay (SetFlatCommand)
};

// A delete command ready to run, or the reason it cannot be built.
struct DeleteBuild {
    Status status;
    std::unique_ptr<Command> command; // a CommandGroup named "Delete", null on error
    DeleteSet removes;
};

// Builds one undo step that removes the named items, openings, points, walls and rooms and everything that
// would be left pointing at nothing: the walls at a removed point, the openings on a removed wall, the rooms
// that list a removed wall, and the end points of removed walls that no other wall uses any more. Items are
// never removed unless named: a wall item on a removed wall is taken off it (SetItemWallCommand with no wall)
// and keeps its place and height, and items in a removed room lose their room (RemoveRoomCommand does that).
// Points that had no wall to begin with stay unless named. Inside the group, named items go first
// (RemoveItemCommand), then detached items, then openings (RemoveOpeningCommand), then cladding zones
// (RemoveCladdingCommand, in wall and zone order; a zone on a removed wall goes with its wall), then rooms, then
// walls, then points, each in the floor's list order. Build it on the plan it will run on and run it at once.
// A slat screen goes with its wall. Named light strips are removed first, then named stairs (with the step strips that name them). Named lights,
// decks, canopies, railings and dormers follow the stairs; removing walls or a deck never removes a stair, a deck,
// a canopy, a railing or a dormer. The build reports a dormer left with no roof under it.
// Named flats are removed (their rooms stay). A flat that lists a removed room or has a removed door as its front
// door stays and loses that room or door (SetFlatCommand), just before the openings go.
// Site ids (Site.h) may be named alone or with the ids of one floor; they go last: each gate is taken out of its
// boundary (SetBoundaryCommand, one per boundary) unless that boundary is named too, then the boundaries with
// their gates (RemoveBoundaryCommand), then the surfaces (RemoveSiteSurfaceCommand), each in the site's list order.
// InvalidValue for an empty list or ids on different floors, NotFound for an unknown id or one that is not an
// item, opening, point, wall, room, stair, light, light strip, canopy, deck, railing, dormer, cladding zone, slat screen
// or site element (a flat id is accepted too).
DeleteBuild makeDeleteCommand(const Plan& plan, std::span<const Id> ids);

}
