#include "plynth/core/ExportGroups.h"
#include "plynth/core/Flats.h"

#include <set>

namespace plynth {

namespace {

// A group id part: lower case, anything other than a to z, 0 to 9 and "_" turned into "_".
std::string idPart(const std::string& id)
{
    std::string out;
    for (const char c : id) {
        const char lower = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        const bool ok = (lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9') || lower == '_';
        out.push_back(ok ? lower : '_');
    }
    return out;
}

// "Flat " and the flat's name cut down to the characters group names allow, or its id when nothing is left.
std::string groupName(const Flat& flat)
{
    std::string kept;
    bool anyAlnum = false;
    for (const char c : flat.name) {
        const bool alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (alnum) anyAlnum = true;
        if (alnum || c == ' ' || c == '-' || c == '_') kept.push_back(c);
    }
    const std::string prefix = "Flat ";
    std::string name = anyAlnum ? kept : flat.id;
    if (prefix.size() + name.size() > kMaxExportGroupName) name = name.substr(0, kMaxExportGroupName - prefix.size());
    return prefix + name;
}

// One group for each flat: its rooms' floors and ceilings, the items in those rooms, their set dressing and the
// front door. It comes before the other rules so its members are not taken by them.
class FlatsRule final : public ExportGroupRule {
public:
    std::string_view id() const override { return "flats"; }
    int order() const override { return 5; }

    // Flats in plan order. A room that is gone adds nothing.
    void addGroups(const Project& project, std::vector<ExportGroup>& out) const override
    {
        std::set<std::string> usedIds;
        for (const Floor& floor : project.plan.floors) {
            for (const Flat& flat : floor.flats) {
                ExportGroup group;
                std::string id = "flat_" + idPart(flat.id);
                for (int n = 2; !usedIds.insert(id).second; ++n) id = "flat_" + idPart(flat.id) + "_" + std::to_string(n);
                group.id = id;
                group.name = groupName(flat);
                for (const Id& roomId : flat.rooms) {
                    const Room* room = findRoom(floor, roomId);
                    if (!room) continue;
                    group.members.push_back({std::string(kKindFloor), room->id});
                    group.members.push_back({std::string(kKindCeiling), room->id});
                    for (const Item& item : floor.items) {
                        if (item.room && *item.room == room->id) {
                            group.members.push_back({std::string(isGeneratorItem(item) ? kKindGenerator : kKindItem), item.id});
                        }
                    }
                    if (room->dressing) group.members.push_back({std::string(kKindDressing), room->id});
                }
                if (flat.frontDoor && findOpening(floor, *flat.frontDoor)) group.members.push_back({std::string(kKindDoor), *flat.frontDoor});
                out.push_back(std::move(group));
            }
        }
    }
};

const ExportGroupRuleRegistrar registrar(std::make_unique<FlatsRule>());

}

}
