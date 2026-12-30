#include "ExportGroupOf.h"

#include <algorithm>
#include <cstddef>

namespace plynth {

int exportGroupOf(const std::vector<ExportGroup>& groups, const NativeInstance& inst)
{
    if (inst.kind == "kit") return -1;
    for (std::size_t g = 0; g < groups.size(); ++g) {
        for (const ExportMember& m : groups[g].members) {
            if (m.kind == inst.kind && m.id == inst.id && !m.id.empty()) return static_cast<int>(g);
        }
    }
    for (std::size_t g = 0; g < groups.size(); ++g) {
        for (const ExportMember& m : groups[g].members) {
            if (m.kind == inst.kind && m.id.empty()) return static_cast<int>(g);
        }
    }
    const bool anyRest = std::any_of(groups.begin(), groups.end(), [](const ExportGroup& g) { return g.rest; });
    for (std::size_t g = 0; g < groups.size(); ++g) {
        const ExportGroup& group = groups[g];
        if (!group.members.empty()) continue;
        const bool open = group.kinds.empty() && group.ids.empty();
        if (open && anyRest) continue;
        const bool kindOk = group.kinds.empty() || std::find(group.kinds.begin(), group.kinds.end(), inst.kind) != group.kinds.end();
        const bool idOk = group.ids.empty() || std::find(group.ids.begin(), group.ids.end(), inst.id) != group.ids.end();
        if (kindOk && idOk) return static_cast<int>(g);
    }
    for (std::size_t g = 0; g < groups.size(); ++g) {
        if (groups[g].rest) return static_cast<int>(g);
    }
    return -1;
}

}
