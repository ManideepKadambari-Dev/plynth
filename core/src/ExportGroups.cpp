#include "plynth/core/ExportGroups.h"

#include "BuiltPlan.h"
#include "FileIo.h"
#include "IdSource.h"
#include "NewerFile.h"

#include "plynth/core/BudgetChoices.h"
#include "plynth/core/Kit.h"
#include "plynth/core/MaterialSlots.h"
#include "plynth/core/ProjectFiles.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>

namespace plynth {

namespace fs = std::filesystem;

namespace {

struct RuleRegistry {
    std::mutex mutex;
    std::vector<std::unique_ptr<ExportGroupRule>> rules;
};

// The one rule registry, made on first use so registrars in any file can use it while the program starts.
RuleRegistry& ruleRegistry()
{
    static RuleRegistry instance;
    return instance;
}

// Says whether an id is a lower case name: a letter, then letters, digits or "_".
bool isWellFormedRuleId(std::string_view id)
{
    if (id.empty() || !(id[0] >= 'a' && id[0] <= 'z')) return false;
    for (const char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

// Lower case copy of ASCII text.
std::string lowerCase(std::string_view text)
{
    std::string out(text);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// Trims spaces at both ends.
std::string trimmed(std::string_view text)
{
    std::size_t start = 0;
    std::size_t end = text.size();
    while (start < end && text[start] == ' ') ++start;
    while (end > start && text[end - 1] == ' ') --end;
    return std::string(text.substr(start, end - start));
}

// Says whether a name is allowed: after trimming 1 to 64 characters, only A to Z, a to z, 0 to 9, spaces,
// hyphens and underscores, with at least one letter or digit. Names are English only (owner decision).
bool isValidGroupName(std::string_view name)
{
    const std::string clean = trimmed(name);
    if (clean.empty() || clean.size() > kMaxExportGroupName) return false;
    bool alnum = false;
    for (const char c : clean) {
        const bool letterOrDigit = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (!letterOrDigit && c != ' ' && c != '-' && c != '_') return false;
        alnum = alnum || letterOrDigit;
    }
    return alnum;
}

// The plain sentence for a refused name.
const char* groupNameRule()
{
    return "A group name uses only the letters A to Z, the digits 0 to 9, spaces, hyphens and underscores, "
           "with at least one letter or digit, and is 1 to 64 characters long.";
}

// The message for a refused name.
Status badNameStatus()
{
    return fail(ErrorCode::InvalidValue, groupNameRule());
}

// Finds a group by id. Null when there is none.
ExportGroup* findGroup(std::vector<ExportGroup>& groups, std::string_view id)
{
    for (ExportGroup& g : groups) {
        if (g.id == id) return &g;
    }
    return nullptr;
}

// The same for a list that may not be changed.
const ExportGroup* findGroup(const std::vector<ExportGroup>& groups, std::string_view id)
{
    for (const ExportGroup& g : groups) {
        if (g.id == id) return &g;
    }
    return nullptr;
}

// Says whether a group holds this exact member.
bool holdsMember(const ExportGroup& group, const ExportMember& member)
{
    return std::find(group.members.begin(), group.members.end(), member) != group.members.end();
}

// The group that holds this exact member. Null when none does.
template <typename Groups>
auto findHolder(Groups& groups, const ExportMember& member) -> decltype(&groups.front())
{
    for (auto& g : groups) {
        if (holdsMember(g, member)) return &g;
    }
    return nullptr;
}

// "kind:id", or "kind:*" for the member of a whole kind.
std::string memberText(const ExportMember& member)
{
    return member.kind + (member.id.empty() ? ":*" : ":" + member.id);
}

// The room with this id on any floor. Null when there is none.
const Room* findRoomAnywhere(const Plan& plan, std::string_view id)
{
    for (const Floor& floor : plan.floors) {
        if (const Room* room = findRoom(floor, id)) return room;
    }
    return nullptr;
}

// "Label id" for a room, as in "Kitchen r3".
std::string roomLabelWithId(const Room& room)
{
    return roomSlotLabel(room) + " " + room.id;
}

}

// Adds a rule unless its id is taken or badly formed.
bool registerExportGroupRule(std::unique_ptr<ExportGroupRule> rule)
{
    if (!rule) return false;
    const std::string id(rule->id());
    if (!isWellFormedRuleId(id)) return false;
    RuleRegistry& r = ruleRegistry();
    std::lock_guard lock(r.mutex);
    for (const auto& existing : r.rules) {
        if (existing->id() == id) return false;
    }
    r.rules.push_back(std::move(rule));
    return true;
}

// Adds the rule to the registry when the program starts.
ExportGroupRuleRegistrar::ExportGroupRuleRegistrar(std::unique_ptr<ExportGroupRule> rule)
{
    registerExportGroupRule(std::move(rule));
}

// Lists the rules by order, then id.
std::vector<const ExportGroupRule*> allExportGroupRules()
{
    RuleRegistry& r = ruleRegistry();
    std::lock_guard lock(r.mutex);
    std::vector<const ExportGroupRule*> out;
    for (const auto& rule : r.rules) out.push_back(rule.get());
    std::sort(out.begin(), out.end(), [](const ExportGroupRule* a, const ExportGroupRule* b) {
        if (a->order() != b->order()) return a->order() < b->order();
        return a->id() < b->id();
    });
    return out;
}

// Asks every rule for its groups, then takes out members two groups claim and groups left empty.
std::vector<ExportGroup> automaticExportGroups(const Project& project)
{
    std::vector<ExportGroup> out;
    std::set<ExportMember> taken;
    std::set<std::string> ids;
    for (const ExportGroupRule* rule : allExportGroupRules()) {
        std::vector<ExportGroup> made;
        rule->addGroups(project, made);
        for (ExportGroup& group : made) {
            if (ids.count(group.id) != 0) continue;
            const bool hadMembers = !group.members.empty();
            std::vector<ExportMember> kept;
            for (ExportMember& m : group.members) {
                if (taken.insert(m).second) kept.push_back(std::move(m));
            }
            group.members = std::move(kept);
            if (hadMembers && group.members.empty()) continue;
            ids.insert(group.id);
            out.push_back(std::move(group));
        }
    }
    bool anyRest = false;
    for (ExportGroup& g : out) {
        if (!g.rest) continue;
        if (anyRest) g.rest = false;
        anyRest = true;
    }
    if (!anyRest && !out.empty()) out.front().rest = true;
    return out;
}

// Gives each group a file name from the project name and its own name, unique without regard to case.
void nameExportGroupFiles(std::vector<ExportGroup>& groups, std::string_view projectName)
{
    const std::string project = exportFileStem(projectName);
    // "_Kit" is the name of the modular kit, so no group may have it.
    std::set<std::string> used{lowerCase(project + "_Kit.glb")};
    for (ExportGroup& group : groups) {
        const std::string stem = project + "_" + exportFileStem(group.name.empty() ? group.id : group.name);
        std::string file = stem + ".glb";
        for (int n = 2; !used.insert(lowerCase(file)).second; ++n) file = stem + "_" + std::to_string(n) + ".glb";
        group.file = std::move(file);
    }
}

// Describes a member in plain words for the review list.
std::string exportMemberLabel(const Plan& plan, const ExportMember& member)
{
    if (member.id.empty()) return "Every " + member.kind;
    const std::string pair = member.kind + " " + member.id;
    if (member.kind == kKindWalls || member.kind == kKindThresholds || member.kind == kKindTrim) {
        const Floor* floor = findFloor(plan, member.id);
        if (!floor) return pair;
        const char* what = member.kind == kKindWalls ? "Walls" : (member.kind == kKindTrim ? "Trim" : "Thresholds");
        return std::string(what) + ", " + floor->name;
    }
    if (member.kind == kKindRailing) {
        const Floor* floor = findFloorContaining(plan, member.id);
        if (floor && findRailing(*floor, member.id)) return "Railing " + member.id;
    }
    if (member.kind == kKindRailing || member.kind == kKindGuard) {
        return std::string(member.kind == kKindRailing ? "Railing of stair " : "Guard of stair ") + member.id;
    }
    if (member.kind == kKindFloor || member.kind == kKindCeiling) {
        const Room* room = findRoomAnywhere(plan, member.id);
        if (!room) return pair;
        return std::string(member.kind == kKindFloor ? "Floor of " : "Ceiling of ") + roomLabelWithId(*room);
    }
    if (member.kind == kKindDoor) return "Door " + member.id;
    if (member.kind == kKindWindow) return "Window " + member.id;
    if (member.kind == kKindItem || member.kind == kKindGenerator) {
        for (const Floor& floor : plan.floors) {
            if (const Item* item = findItem(floor, member.id)) {
                return (item->generator ? item->generator->name : item->asset) + " " + member.id;
            }
        }
    }
    return pair;
}

// Whether no edit of any kind is stored.
bool ExportGroupEdits::empty() const
{
    return added.empty() && renames.empty() && merges.empty() && moves.empty();
}

// Applies the edits in the fixed order: added groups, merges, moves, renames.
ExportGroupsApplied applyExportGroupEdits(const std::vector<ExportGroup>& automatic, const ExportGroupEdits& edits,
                                          std::string_view projectName)
{
    ExportGroupsApplied out;
    out.groups = automatic;
    std::vector<ExportGroup>& groups = out.groups;

    for (const ExportGroupNew& added : edits.added) {
        if (findGroup(groups, added.id)) {
            out.notes.push_back("Group " + added.id + " could not be added because that id is already used.");
            continue;
        }
        ExportGroup group;
        group.id = added.id;
        group.name = added.name;
        groups.push_back(std::move(group));
    }

    // Where a group that was merged away went.
    std::map<std::string, std::string> wentTo;
    const auto resolve = [&](std::string id) {
        for (std::size_t guard = 0; guard <= wentTo.size(); ++guard) {
            const auto it = wentTo.find(id);
            if (it == wentTo.end()) break;
            id = it->second;
        }
        return id;
    };

    for (const ExportGroupMerge& merge : edits.merges) {
        const ExportGroup* from = findGroup(groups, merge.group);
        if (!from) {
            out.notes.push_back("Group " + merge.group + " is gone, so it was not merged into " + merge.into + ".");
            continue;
        }
        const std::string intoId = resolve(merge.into);
        ExportGroup* into = findGroup(groups, intoId);
        if (!into) {
            out.notes.push_back("Group " + merge.into + " is gone, so " + merge.group + " was not merged into it.");
            continue;
        }
        if (into == from) {
            out.notes.push_back("Group " + merge.group + " could not be merged into itself.");
            continue;
        }
        const ExportGroup moved = *from;
        into->members.insert(into->members.end(), moved.members.begin(), moved.members.end());
        if (into->members.empty()) {
            into->kinds.insert(into->kinds.end(), moved.kinds.begin(), moved.kinds.end());
            into->ids.insert(into->ids.end(), moved.ids.begin(), moved.ids.end());
        }
        into->rest = into->rest || moved.rest;
        wentTo[moved.id] = intoId;
        groups.erase(std::remove_if(groups.begin(), groups.end(), [&](const ExportGroup& g) { return g.id == moved.id; }),
                     groups.end());
    }

    for (const ExportMemberMove& move : edits.moves) {
        ExportGroup* source = findHolder(groups, move.member);
        if (!source) {
            out.notes.push_back("The member " + memberText(move.member) + " is not in any group, so it was not moved.");
            continue;
        }
        ExportGroup* target = findGroup(groups, resolve(move.to));
        if (!target) {
            out.notes.push_back("Group " + move.to + " is gone, so " + memberText(move.member) + " was not moved to it.");
            continue;
        }
        if (source == target) continue;
        source->members.erase(std::find(source->members.begin(), source->members.end(), move.member));
        target->members.push_back(move.member);
    }

    for (const ExportGroupRename& rename : edits.renames) {
        ExportGroup* group = findGroup(groups, rename.group);
        if (!group) {
            out.notes.push_back("Group " + rename.group + " is gone, so its new name was not used.");
            continue;
        }
        group->name = rename.name;
    }

    nameExportGroupFiles(groups, projectName);
    return out;
}

// Renames a group.
Status renameExportGroup(ExportGroupEdits& edits, const std::vector<ExportGroup>& current, std::string_view group,
                         std::string_view name)
{
    if (!findGroup(current, group)) return fail(ErrorCode::NotFound, "There is no group " + std::string(group) + ".");
    if (!isValidGroupName(name)) return badNameStatus();
    const std::string clean = trimmed(name);
    const std::string key = lowerCase(clean);
    for (const ExportGroup& other : current) {
        if (other.id != group && lowerCase(other.name) == key) {
            return fail(ErrorCode::AlreadyExists, "There is already a group named " + other.name + ".");
        }
    }
    for (ExportGroupRename& rename : edits.renames) {
        if (rename.group == group) {
            rename.name = clean;
            return {};
        }
    }
    edits.renames.push_back({std::string(group), clean});
    return {};
}

// Adds a merge of one group into another.
Status mergeExportGroups(ExportGroupEdits& edits, const std::vector<ExportGroup>& current, std::string_view group,
                         std::string_view into)
{
    if (!findGroup(current, group)) return fail(ErrorCode::NotFound, "There is no group " + std::string(group) + ".");
    if (!findGroup(current, into)) return fail(ErrorCode::NotFound, "There is no group " + std::string(into) + ".");
    if (group == into) return fail(ErrorCode::InvalidValue, "A group cannot be merged into itself.");
    // A rename of a group that goes away would only leave a note at every export.
    const std::string removed(group);
    edits.renames.erase(std::remove_if(edits.renames.begin(), edits.renames.end(),
                                       [&](const ExportGroupRename& r) { return r.group == removed; }),
                        edits.renames.end());
    edits.merges.push_back({removed, std::string(into)});
    return {};
}

// Adds a move of one member to a group.
Status moveExportMember(ExportGroupEdits& edits, const std::vector<ExportGroup>& current, const ExportMember& member,
                        std::string_view to)
{
    const ExportGroup* source = findHolder(current, member);
    if (!source) return fail(ErrorCode::NotFound, "There is no member " + memberText(member) + ".");
    if (!findGroup(current, to)) return fail(ErrorCode::NotFound, "There is no group " + std::string(to) + ".");
    if (source->id == to) return {};
    edits.moves.erase(std::remove_if(edits.moves.begin(), edits.moves.end(),
                                     [&](const ExportMemberMove& m) { return m.member == member; }),
                      edits.moves.end());
    edits.moves.push_back({member, std::string(to)});
    return {};
}

// Adds an empty group with a new id that no group and no stored edit names.
Status addExportGroup(ExportGroupEdits& edits, const std::vector<ExportGroup>& current, std::string_view name,
                      std::string& newId)
{
    if (!isValidGroupName(name)) return badNameStatus();
    const std::string clean = trimmed(name);
    const std::string key = lowerCase(clean);
    for (const ExportGroup& other : current) {
        if (lowerCase(other.name) == key) return fail(ErrorCode::AlreadyExists, "There is already a group named " + other.name + ".");
    }
    const auto taken = [&](std::string_view id) {
        if (findGroup(current, id)) return true;
        const auto same = [&](const std::string& other) { return other == id; };
        if (std::any_of(edits.added.begin(), edits.added.end(), [&](const ExportGroupNew& a) { return same(a.id); })) return true;
        if (std::any_of(edits.renames.begin(), edits.renames.end(), [&](const ExportGroupRename& r) { return same(r.group); })) return true;
        if (std::any_of(edits.merges.begin(), edits.merges.end(),
                        [&](const ExportGroupMerge& m) { return same(m.group) || same(m.into); })) {
            return true;
        }
        return std::any_of(edits.moves.begin(), edits.moves.end(), [&](const ExportMemberMove& m) { return same(m.to); });
    };
    std::string id;
    if (!detail::countedIds()) {
        const std::string part = detail::newIdPart([&](std::string_view p) { return taken("group_" + std::string(p)); });
        if (!part.empty()) id = "group_" + part;
    }
    if (id.empty()) {
        int n = 1;
        while (taken("group_" + std::to_string(n))) ++n;
        id = "group_" + std::to_string(n);
    }
    newId = id;
    edits.added.push_back({newId, clean});
    return {};
}

namespace {

// Reads a plain string field. False when it is missing or not text.
bool readText(const Json& object, const char* key, std::string& out)
{
    const auto it = object.find(key);
    if (it == object.end() || !it->is_string()) return false;
    out = it->get<std::string>();
    return true;
}

// Says whether a group id is well formed: the schema's pattern.
bool isGroupIdText(std::string_view id)
{
    return isWellFormedRuleId(id) && id.size() <= 80;
}

// Says whether an id is "group_" and either a number from 1 or a digit and seven characters of kIdAlphabet.
bool isAddedGroupId(std::string_view id)
{
    if (id.size() < 7 || id.substr(0, 6) != "group_") return false;
    const std::string_view rest = id.substr(6);
    const auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
    if (rest[0] != '0' && std::all_of(rest.begin(), rest.end(), isDigit)) return true;
    if (rest.size() != kNewIdLength || !isDigit(rest[0])) return false;
    return std::all_of(rest.begin(), rest.end(), [](char c) { return kIdAlphabet.find(c) != std::string_view::npos; });
}

// Checks that an object has only the listed fields.
Status checkFields(const Json& object, std::initializer_list<const char*> allowed, const std::string& where)
{
    for (const auto& item : object.items()) {
        const bool known = std::any_of(allowed.begin(), allowed.end(), [&](const char* k) { return item.key() == k; });
        if (!known) return fail(ErrorCode::BadFile, "Unknown field \"" + item.key() + "\".", where + "/" + item.key());
    }
    return {};
}

// Reads the list at key, or nothing when it is missing. The reader gets each entry and where it is.
template <typename Reader>
Status readList(const Json& parent, const char* key, const std::string& where, Reader reader)
{
    const auto it = parent.find(key);
    if (it == parent.end()) return {};
    const std::string at = where + "/" + key;
    if (!it->is_array()) return fail(ErrorCode::BadFile, std::string("\"") + key + "\" must be a list.", at);
    for (std::size_t i = 0; i < it->size(); ++i) {
        const Json& item = (*it)[i];
        const std::string itemAt = at + "/" + std::to_string(i);
        if (!item.is_object()) return fail(ErrorCode::BadFile, "Each entry must be an object.", itemAt);
        if (Status s = reader(item, itemAt); !s.ok()) return s;
    }
    return {};
}

// Reads a group id field.
Status readGroupId(const Json& item, const char* key, const std::string& where, std::string& out)
{
    if (!readText(item, key, out) || !isGroupIdText(out)) {
        return fail(ErrorCode::BadFile, std::string("\"") + key + "\" must be a group id.", where + "/" + key);
    }
    return {};
}

// Reads a group name field.
Status readGroupName(const Json& item, const std::string& where, std::string& out)
{
    if (!readText(item, "name", out) || !isValidGroupName(out)) {
        return fail(ErrorCode::BadFile, std::string(groupNameRule()) + " Fix this name in the file or remove the edit.", where + "/name");
    }
    return {};
}

// Reads an optional true or false field into out; a missing field leaves out as it is.
Status readFlag(const Json& object, const char* key, const std::string& where, bool& out)
{
    const auto it = object.find(key);
    if (it == object.end()) return {};
    if (!it->is_boolean()) return fail(ErrorCode::BadFile, std::string("\"") + key + "\" must be true or false.", where + "/" + key);
    out = it->get<bool>();
    return {};
}

// Reads an old style switch, {"enabled": true}, into out.
Status readSwitch(const Json& json, const char* key, bool& out)
{
    const auto it = json.find(key);
    if (it == json.end()) return {};
    const std::string where = std::string("/") + key;
    if (!it->is_object()) return fail(ErrorCode::BadFile, std::string("\"") + key + "\" must be an object.", where);
    if (Status s = checkFields(*it, {"enabled"}, where); !s.ok()) return s;
    return readFlag(*it, "enabled", where, out);
}

// Reads the plain export's file settings, {"format", "embed_textures", "lods"}.
Status readPlainOptions(const Json& json, PlainExportOptions& out)
{
    const std::string where = "/plain";
    if (!json.is_object()) return fail(ErrorCode::BadFile, "\"plain\" must be an object.", where);
    if (Status s = checkFields(json, {"format", "embed_textures", "lods"}, where); !s.ok()) return s;
    PlainExportOptions plain;
    if (json.contains("format")) {
        if (!readText(json, "format", plain.format) || !isWellFormedRuleId(plain.format)) {
            return fail(ErrorCode::BadFile, "\"format\" must be a file format id such as fbx or glb.", where + "/format");
        }
    }
    if (Status s = readFlag(json, "embed_textures", where, plain.embedTextures); !s.ok()) return s;
    if (Status s = readFlag(json, "lods", where, plain.lods); !s.ok()) return s;
    out = std::move(plain);
    return {};
}

// True for an Unreal content path such as "/Game/Plynth/BP_Door": a slash, then letters, digits and "_", "-", "." or "/".
bool isContentPath(const std::string& text)
{
    if (text.size() < 2 || text.size() > 250 || text[0] != '/') return false;
    return std::all_of(text.begin(), text.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.' || c == '/';
    });
}

}

// True for an Unreal content path such as "/Game/Gameplay/BP_MyDoor".
bool isUnrealContentPath(std::string_view text)
{
    return isContentPath(std::string(text));
}

// True for a building type: 1 to 40 letters, digits, spaces, "_" or "-", starting with a letter or digit.
bool isBuildingType(std::string_view text)
{
    if (text.empty() || text.size() > 40 || !std::isalnum(static_cast<unsigned char>(text[0]))) return false;
    return std::all_of(text.begin(), text.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '_' || c == '-';
    });
}

namespace {

// Reads an optional content path field that is text, null or missing; empty text and null both read as none.
Status readContentPath(const Json& json, const char* key, const std::string& where, std::string& out)
{
    const auto it = json.find(key);
    if (it == json.end() || it->is_null()) return {};
    if (!it->is_string()) return fail(ErrorCode::BadFile, std::string("\"") + key + "\" must be an Unreal path or null.", where + "/" + key);
    const std::string text = it->get<std::string>();
    if (!text.empty() && !isContentPath(text)) {
        return fail(ErrorCode::BadFile, std::string("\"") + key + "\" must look like /Game/Folder/Name.", where + "/" + key);
    }
    out = text;
    return {};
}

// The five shared export choices as the file keeps them.
struct SharedKey {
    const char* key;
    bool SharedExportOptions::*member;
};
constexpr SharedKey kSharedKeys[] = {{"atlas", &SharedExportOptions::atlas},
                                     {"trim_sheets", &SharedExportOptions::trimSheets},
                                     {"bake_wear", &SharedExportOptions::bakeWear},
                                     {"split_interior", &SharedExportOptions::splitInterior},
                                     {"exterior_version", &SharedExportOptions::exteriorVersion}};

// Reads the five shared choices from an object (the version 7 "shared" object, or links.unreal of a version 6 file).
Status readSharedFlags(const Json& json, const std::string& where, SharedExportOptions& out)
{
    for (const SharedKey& entry : kSharedKeys) {
        if (Status s = readFlag(json, entry.key, where, out.*entry.member); !s.ok()) return s;
    }
    return {};
}

// Shell only came with version 7, so a version 6 link never has it.
constexpr const char* kShellOnlyKey = "shell_only";

// Reads the version 7 "shared" object.
Status readShared(const Json& json, SharedExportOptions& out)
{
    const std::string where = "/shared";
    if (!json.is_object()) return fail(ErrorCode::BadFile, "\"shared\" must be an object.", where);
    if (Status s = checkFields(json, {"atlas", "trim_sheets", "bake_wear", "split_interior", "exterior_version", kShellOnlyKey}, where); !s.ok()) return s;
    SharedExportOptions shared;
    if (Status s = readSharedFlags(json, where, shared); !s.ok()) return s;
    if (Status s = readFlag(json, kShellOnlyKey, where, shared.shellOnly); !s.ok()) return s;
    out = shared;
    return {};
}

// Reads the options of one engine link. A version 6 file still keeps the shared choices in the link; pass legacyShared
// to read them into it. Without it those keys are unknown fields.
Status readEngineLink(const Json& json, const std::string& where, EngineLinkOptions& out, SharedExportOptions* legacyShared = nullptr)
{
    if (!json.is_object()) return fail(ErrorCode::BadFile, "The options of a link must be an object.", where);
    if (legacyShared) {
        if (Status s = readSharedFlags(json, where, *legacyShared); !s.ok()) return s;
    }
    const auto known = [&](const char* key) {
        return legacyShared && std::any_of(std::begin(kSharedKeys), std::end(kSharedKeys), [&](const SharedKey& k) { return std::string_view(k.key) == key; });
    };
    for (const auto& item : json.items()) {
        if (known(item.key().c_str())) continue;
        static constexpr const char* kLinkKeys[] = {
            "pack_materials", "grouped", "kit", "gameplay", "starter_level", "sync_after_build", "live_sync", "target",
            "send", "door_class", "window_class", "light_class", "spatially_loaded", "hlod_layer", "building_type",
            "variation", "copy_variations", "far_glass_distance", "fake_interiors", "interiors_folder",
            "nanite", "lods", "light_distance", "openings", "openings_radius",
            "cheap_small_props", "packed_level", "light_scale", "merge_parts", "shadows_per_room", "light_shadows", "interior_floors"};
        if (std::none_of(std::begin(kLinkKeys), std::end(kLinkKeys), [&](const char* k) { return item.key() == k; })) {
            return fail(ErrorCode::BadFile, "Unknown field \"" + item.key() + "\".", where + "/" + item.key());
        }
    }
    EngineLinkOptions link;
    if (Status s = readFlag(json, "pack_materials", where, link.packMaterials); !s.ok()) return s;
    if (const auto grouped = json.find("grouped"); grouped != json.end() && !grouped->is_null()) {
        if (!grouped->is_boolean()) return fail(ErrorCode::BadFile, "\"grouped\" must be true, false or null.", where + "/grouped");
        link.grouped = grouped->get<bool>();
    }
    if (Status s = readFlag(json, "kit", where, link.kit); !s.ok()) return s;
    if (Status s = readFlag(json, "gameplay", where, link.gameplay); !s.ok()) return s;
    if (Status s = readFlag(json, "starter_level", where, link.starterLevel); !s.ok()) return s;
    if (Status s = readFlag(json, "sync_after_build", where, link.syncAfterBuild); !s.ok()) return s;
    if (Status s = readFlag(json, "live_sync", where, link.liveSync); !s.ok()) return s;
    if (const auto send = json.find("send"); send != json.end()) {
        if (!send->is_array()) return fail(ErrorCode::BadFile, "\"send\" must be a list of names.", where + "/send");
        std::vector<std::string> names;
        for (const Json& name : *send) {
            if (!name.is_string()) return fail(ErrorCode::BadFile, "\"send\" must be a list of names.", where + "/send");
            names.push_back(name.get<std::string>());
        }
        const std::optional<EngineSendSet> set = engineSendSetFromNames(names);
        if (!set) return fail(ErrorCode::BadFile, "\"send\" must list at least one of shell, openings and props, each once.", where + "/send");
        link.send = *set;
    }
    if (Status s = readContentPath(json, "door_class", where, link.doorClass); !s.ok()) return s;
    if (Status s = readContentPath(json, "window_class", where, link.windowClass); !s.ok()) return s;
    if (Status s = readContentPath(json, "light_class", where, link.lightClass); !s.ok()) return s;
    if (Status s = readFlag(json, "spatially_loaded", where, link.spatiallyLoaded); !s.ok()) return s;
    if (Status s = readContentPath(json, "hlod_layer", where, link.hlodLayer); !s.ok()) return s;
    if (const auto type = json.find("building_type"); type != json.end() && !type->is_null()) {
        if (!type->is_string() || (!type->get<std::string>().empty() && !isBuildingType(type->get<std::string>()))) {
            return fail(ErrorCode::BadFile, "\"building_type\" must be up to 40 letters, digits, spaces, \"_\" or \"-\", or null.",
                        where + "/building_type");
        }
        link.buildingType = type->get<std::string>();
    }
    if (const auto variation = json.find("variation"); variation != json.end()) {
        if (Status s = engineVariationFromJson(*variation, where + "/variation", link.variation); !s.ok()) return s;
    }
    if (const auto copies = json.find("copy_variations"); copies != json.end()) {
        if (!copies->is_object()) return fail(ErrorCode::BadFile, "\"copy_variations\" must be an object of copy names.", where + "/copy_variations");
        for (const auto& item : copies->items()) {
            if (item.key().empty() || item.key().size() > 255) {
                return fail(ErrorCode::BadFile, "A copy name must be 1 to 255 characters.", where + "/copy_variations");
            }
            EngineVariation found;
            if (Status s = engineVariationFromJson(item.value(), where + "/copy_variations/" + item.key(), found); !s.ok()) return s;
            link.copyVariations[item.key()] = found;
        }
    }
    if (const auto farGlass = json.find("far_glass_distance"); farGlass != json.end()) {
        if (!farGlass->is_number() || farGlass->get<double>() < 0.0) {
            return fail(ErrorCode::BadFile, "\"far_glass_distance\" must be a distance in metres, 0 or more.", where + "/far_glass_distance");
        }
        link.farGlassDistance = farGlass->get<double>();
    }
    if (Status s = readFlag(json, "fake_interiors", where, link.fakeInteriors); !s.ok()) return s;
    if (Status s = readFlag(json, "nanite", where, link.nanite); !s.ok()) return s;
    if (Status s = readFlag(json, "lods", where, link.lods); !s.ok()) return s;
    if (Status s = readFlag(json, "cheap_small_props", where, link.cheapSmallProps); !s.ok()) return s;
    if (Status s = readFlag(json, "merge_parts", where, link.mergeParts); !s.ok()) return s;
    if (Status s = readFlag(json, "interior_floors", where, link.interiorFloors); !s.ok()) return s;
    if (const auto lightDistance = json.find("light_distance"); lightDistance != json.end()) {
        if (!lightDistance->is_number() || lightDistance->get<double>() < 0.0 || lightDistance->get<double>() > kMaxLightDistance) {
            return fail(ErrorCode::BadFile, "\"light_distance\" must be a distance in metres from 0 to 10000.", where + "/light_distance");
        }
        link.lightDistance = lightDistance->get<double>();
    }
    if (const auto openings = json.find("openings"); openings != json.end()) {
        if (!openings->is_string() || (*openings != "near" && *openings != "always")) {
            return fail(ErrorCode::BadFile, "\"openings\" must be near or always.", where + "/openings");
        }
        link.openingsNear = *openings == "near";
    }
    if (const auto radius = json.find("openings_radius"); radius != json.end()) {
        if (!radius->is_number() || radius->get<double>() <= 0.0 || radius->get<double>() > kMaxOpeningsRadius) {
            return fail(ErrorCode::BadFile, "\"openings_radius\" must be a distance in metres above 0 and up to 10000.",
                        where + "/openings_radius");
        }
        link.openingsRadius = radius->get<double>();
    }
    if (const auto packed = json.find("packed_level"); packed != json.end()) {
        if (!packed->is_boolean()) return fail(ErrorCode::BadFile, "\"packed_level\" must be true or false.", where + "/packed_level");
        link.packedLevel = packed->get<bool>();
    }
    if (const auto scale = json.find("light_scale"); scale != json.end()) {
        if (scale->is_string() && *scale == "auto") {
            link.lightScale.reset();
        } else if (scale->is_number() && scale->get<double>() > 0.0 && scale->get<double>() <= kMaxLightScale) {
            link.lightScale = scale->get<double>();
        } else {
            return fail(ErrorCode::BadFile, "\"light_scale\" must be auto or a number above 0 and up to 100.", where + "/light_scale");
        }
    }
    if (const auto shadows = json.find("shadows_per_room"); shadows != json.end()) {
        if (!shadows->is_number_integer() || shadows->get<long long>() < 0 || shadows->get<long long>() > kMaxShadowsPerRoom) {
            return fail(ErrorCode::BadFile, "\"shadows_per_room\" must be a whole number from 0 to 16.", where + "/shadows_per_room");
        }
        link.shadowsPerRoom = static_cast<int>(shadows->get<long long>());
    }
    if (const auto shadows = json.find("light_shadows"); shadows != json.end()) {
        if (!shadows->is_string() || (*shadows != "room" && *shadows != "all")) {
            return fail(ErrorCode::BadFile, "\"light_shadows\" must be room or all.", where + "/light_shadows");
        }
        link.allShadows = *shadows == "all";
    }
    if (const auto folder = json.find("interiors_folder"); folder != json.end() && !folder->is_null()) {
        if (!folder->is_string()) return fail(ErrorCode::BadFile, "\"interiors_folder\" must be a folder path or null.", where + "/interiors_folder");
        link.interiorsFolder = folder->get<std::string>();
    }
    if (const auto target = json.find("target"); target != json.end() && !target->is_null()) {
        const std::string at = where + "/target";
        if (!target->is_object()) return fail(ErrorCode::BadFile, "\"target\" must be an object or null.", at);
        if (Status s = checkFields(*target, {"project_name", "project_root", "engine_version"}, at); !s.ok()) return s;
        EngineTarget found;
        std::string root;
        if (!readText(*target, "project_name", found.projectName) || found.projectName.empty()) {
            return fail(ErrorCode::BadFile, "\"project_name\" must be text that is not empty.", at + "/project_name");
        }
        if (!readText(*target, "project_root", root) || root.empty()) {
            return fail(ErrorCode::BadFile, "\"project_root\" must be text that is not empty.", at + "/project_root");
        }
        if (!readText(*target, "engine_version", found.engineVersion)) {
            return fail(ErrorCode::BadFile, "\"engine_version\" must be text.", at + "/engine_version");
        }
        found.projectRoot = pathFromUtf8(root);
        link.target = std::move(found);
    }
    out = std::move(link);
    return {};
}

// The options of one engine link in their file form.
Json engineLinkToJson(const EngineLinkOptions& link)
{
    Json json = Json::object();
    json["pack_materials"] = link.packMaterials;
    json["grouped"] = link.grouped ? Json(*link.grouped) : Json(nullptr);
    json["kit"] = link.kit;
    json["gameplay"] = link.gameplay;
    json["starter_level"] = link.starterLevel;
    json["sync_after_build"] = link.syncAfterBuild;
    if (!link.liveSync) json["live_sync"] = false;
    if (link.send != EngineSendSet{}) json["send"] = engineSendSetNames(link.send);
    if (!link.doorClass.empty()) json["door_class"] = link.doorClass;
    if (!link.windowClass.empty()) json["window_class"] = link.windowClass;
    if (!link.lightClass.empty()) json["light_class"] = link.lightClass;
    if (!link.spatiallyLoaded) json["spatially_loaded"] = false;
    if (!link.hlodLayer.empty()) json["hlod_layer"] = link.hlodLayer;
    if (!link.buildingType.empty()) json["building_type"] = link.buildingType;
    if (link.variation != EngineVariation{}) json["variation"] = engineVariationToJson(link.variation);
    if (!link.copyVariations.empty()) {
        Json copies = Json::object();
        for (const auto& [label, variation] : link.copyVariations) copies[label] = engineVariationToJson(variation);
        json["copy_variations"] = std::move(copies);
    }
    if (link.farGlassDistance != kDefaultFarGlassDistance) json["far_glass_distance"] = link.farGlassDistance;
    if (link.fakeInteriors) json["fake_interiors"] = true;
    if (!link.interiorsFolder.empty()) json["interiors_folder"] = link.interiorsFolder;
    if (!link.nanite) json["nanite"] = false;
    if (!link.lods) json["lods"] = false;
    if (!link.cheapSmallProps) json["cheap_small_props"] = false;
    if (!link.mergeParts) json["merge_parts"] = false;
    if (link.lightDistance != kDefaultLightDistance) json["light_distance"] = link.lightDistance;
    if (!link.openingsNear) json["openings"] = "always";
    if (link.openingsRadius != kDefaultOpeningsRadius) json["openings_radius"] = link.openingsRadius;
    if (link.packedLevel) json["packed_level"] = true;
    if (link.interiorFloors) json["interior_floors"] = true;
    if (link.lightScale) json["light_scale"] = *link.lightScale;
    if (link.shadowsPerRoom != kDefaultShadowsPerRoom) json["shadows_per_room"] = link.shadowsPerRoom;
    if (link.allShadows) json["light_shadows"] = "all";
    if (link.target) {
        Json target = Json::object();
        target["project_name"] = link.target->projectName;
        target["project_root"] = pathToUtf8(link.target->projectRoot);
        target["engine_version"] = link.target->engineVersion;
        json["target"] = std::move(target);
    } else {
        json["target"] = nullptr;
    }
    return json;
}

// The options as the file keeps them: links with only default settings left out, and the old kit and gameplay
// fields, which are never written, at their defaults.
ExportOptions storedOptions(const ExportOptions& options)
{
    ExportOptions stored;
    stored.groups = options.groups;
    stored.licenses = options.licenses;
    stored.plain = options.plain;
    stored.shared = options.shared;
    for (const auto& [id, link] : options.links) {
        if (link != EngineLinkOptions{}) stored.links.emplace(id, link);
    }
    return stored;
}

}

// The variation in its file form.
Json engineVariationToJson(const EngineVariation& variation)
{
    Json json = Json::object();
    json["tint"] = Json::array({variation.tint[0], variation.tint[1], variation.tint[2]});
    json["wear"] = variation.wear;
    json["dirt"] = variation.dirt;
    json["random"] = variation.random;
    return json;
}

// Reads a variation: an object with tint (three numbers from 0 to kEngineTintLimit) and wear, dirt and random (each
// from 0 to 1). A missing field keeps its default.
Status engineVariationFromJson(const Json& json, const std::string& where, EngineVariation& out)
{
    if (!json.is_object()) return fail(ErrorCode::BadFile, "A variation must be an object.", where);
    for (const auto& item : json.items()) {
        if (item.key() != "tint" && item.key() != "wear" && item.key() != "dirt" && item.key() != "random") {
            return fail(ErrorCode::BadFile, "A variation has no field \"" + item.key() + "\".", where + "/" + item.key());
        }
    }
    EngineVariation found;
    if (const auto tint = json.find("tint"); tint != json.end()) {
        if (!tint->is_array() || tint->size() != 3) {
            return fail(ErrorCode::BadFile, "\"tint\" must be three numbers.", where + "/tint");
        }
        for (std::size_t i = 0; i < 3; ++i) {
            const Json& part = (*tint)[i];
            if (!part.is_number() || part.get<double>() < 0.0 || part.get<double>() > kEngineTintLimit) {
                return fail(ErrorCode::BadFile, "Each part of \"tint\" must be a number from 0 to 4.", where + "/tint");
            }
            found.tint[i] = part.get<double>();
        }
    }
    for (const auto& [key, field] : {std::pair<const char*, double*>{"wear", &found.wear},
                                     std::pair<const char*, double*>{"dirt", &found.dirt},
                                     std::pair<const char*, double*>{"random", &found.random}}) {
        const auto it = json.find(key);
        if (it == json.end()) continue;
        if (!it->is_number() || it->get<double>() < 0.0 || it->get<double>() > 1.0) {
            return fail(ErrorCode::BadFile, std::string("\"") + key + "\" must be a number from 0 to 1.", where + "/" + key);
        }
        *field = it->get<double>();
    }
    out = found;
    return {};
}

// The names of the parts a send set has on.
std::vector<std::string> engineSendSetNames(const EngineSendSet& set)
{
    std::vector<std::string> names;
    if (set.shell) names.emplace_back(kSendShell);
    if (set.openings) names.emplace_back(kSendOpenings);
    if (set.props) names.emplace_back(kSendProps);
    return names;
}

// The send set a list of names stands for.
std::optional<EngineSendSet> engineSendSetFromNames(const std::vector<std::string>& names)
{
    if (names.empty()) return std::nullopt;
    EngineSendSet set{false, false, false};
    for (const std::string& name : names) {
        bool* flag = name == kSendShell ? &set.shell : name == kSendOpenings ? &set.openings : name == kSendProps ? &set.props : nullptr;
        if (!flag || *flag) return std::nullopt;
        *flag = true;
    }
    return set;
}

// Splits "shell, props" into its names.
std::vector<std::string> splitSendNames(std::string_view list)
{
    std::vector<std::string> names;
    std::string current;
    const auto flush = [&]() {
        const auto first = current.find_first_not_of(" \t");
        if (first != std::string::npos) names.push_back(current.substr(first, current.find_last_not_of(" \t") - first + 1));
        current.clear();
    };
    for (const char c : list) {
        if (c == ',') flush();
        else current.push_back(c);
    }
    flush();
    return names;
}

// The options of one link, or the defaults.
EngineLinkOptions engineLinkOptions(const ExportOptions& options, std::string_view linkId)
{
    const auto it = options.links.find(std::string(linkId));
    return it == options.links.end() ? EngineLinkOptions{} : it->second;
}

// Switches on in the shaping every choice the project saved as shared.
void applySharedExportOptions(ExportShaping& shaping, const SharedExportOptions& shared)
{
    shaping.atlas = shaping.atlas || shared.atlas;
    shaping.trimSheet = shaping.trimSheet || shared.trimSheets;
    shaping.bakeWear = shaping.bakeWear || shared.bakeWear;
    shaping.splitInterior = shaping.splitInterior || shared.splitInterior;
    shaping.exteriorOnly = shaping.exteriorOnly || shared.exteriorVersion;
    shaping.shellOnly = shaping.shellOnly || shared.shellOnly;
}

// Whether a link sends the grouped export.
bool linkGrouped(const EngineLinkOptions& options, const Project& project)
{
    if (options.grouped) return *options.grouped;
    return project.settings.exportMode == ExportMode::Grouped;
}

// Writes the options in their file form, every list always present.
Json exportOptionsToJson(const ExportOptions& options)
{
    Json json = Json::object();
    json["format"] = std::string(kExportOptionsFormat);
    json["version"] = kExportOptionsVersion;

    Json added = Json::array();
    for (const ExportGroupNew& a : options.groups.added) added.push_back({{"id", a.id}, {"name", a.name}});
    Json renames = Json::array();
    for (const ExportGroupRename& r : options.groups.renames) renames.push_back({{"group", r.group}, {"name", r.name}});
    Json merges = Json::array();
    for (const ExportGroupMerge& m : options.groups.merges) merges.push_back({{"group", m.group}, {"into", m.into}});
    Json moves = Json::array();
    for (const ExportMemberMove& m : options.groups.moves) {
        Json entry = Json::object();
        entry["kind"] = m.member.kind;
        entry["id"] = m.member.id.empty() ? Json(nullptr) : Json(m.member.id);
        entry["to"] = m.to;
        moves.push_back(std::move(entry));
    }
    Json groups = Json::object();
    groups["added"] = std::move(added);
    groups["renames"] = std::move(renames);
    groups["merges"] = std::move(merges);
    groups["moves"] = std::move(moves);
    json["groups"] = std::move(groups);
    Json licenses = Json::object();
    licenses["enabled"] = options.licenses.enabled;
    json["licenses"] = std::move(licenses);
    Json links = Json::object();
    for (const auto& [id, link] : options.links) {
        if (link != EngineLinkOptions{}) links[id] = engineLinkToJson(link);
    }
    json["links"] = std::move(links);
    if (options.shared != SharedExportOptions{}) {
        Json shared = Json::object();
        for (const SharedKey& entry : kSharedKeys) {
            if (options.shared.*entry.member) shared[entry.key] = true;
        }
        if (options.shared.shellOnly) shared[kShellOnlyKey] = true;
        json["shared"] = std::move(shared);
    }
    if (options.plain != PlainExportOptions{}) {
        const PlainExportOptions defaults;
        Json plain = Json::object();
        if (options.plain.format != defaults.format) plain["format"] = options.plain.format;
        if (options.plain.embedTextures) plain["embed_textures"] = true;
        if (!options.plain.lods) plain["lods"] = false;
        json["plain"] = std::move(plain);
    }
    return json;
}

// Reads the options from their file form.
ExportOptionsRead exportOptionsFromJson(const Json& json)
{
    ExportOptionsRead result;
    const auto bad = [&](Status status) {
        result.status = std::move(status);
        result.options = {};
        return result;
    };
    if (!json.is_object()) return bad(fail(ErrorCode::BadFile, "The export options must be a JSON object."));
    const auto format = json.find("format");
    if (format == json.end() || !format->is_string() || format->get<std::string>() != kExportOptionsFormat) {
        return bad(fail(ErrorCode::BadFile, "This is not an export options file.", "/format"));
    }
    const auto version = json.find("version");
    if (version == json.end() || !version->is_number_integer()) {
        return bad(fail(ErrorCode::BadFile, "The export options have no version number.", "/version"));
    }
    const long long fileVersion = version->get<long long>();
    if (fileVersion > kExportOptionsVersion) {
        return bad(fail(ErrorCode::UnsupportedVersion, newerFileMessage(kExportOptionsFileName, fileVersion), "/version"));
    }
    if (fileVersion < 1) return bad(fail(ErrorCode::BadFile, "The export options version is not valid.", "/version"));
    // Version 1 had no gameplay switch and versions 1 and 2 no license switch, so they may not carry one.
    // Version 4 moved the kit and gameplay switches into links.unreal.
    if (fileVersion == 1) {
        if (Status s = checkFields(json, {"format", "version", "groups", "kit"}, ""); !s.ok()) return bad(s);
    } else if (fileVersion == 2) {
        if (Status s = checkFields(json, {"format", "version", "groups", "kit", "gameplay"}, ""); !s.ok()) return bad(s);
    } else if (fileVersion == 3) {
        if (Status s = checkFields(json, {"format", "version", "groups", "kit", "gameplay", "licenses"}, ""); !s.ok()) return bad(s);
    } else if (fileVersion == 4) {
        if (Status s = checkFields(json, {"format", "version", "groups", "licenses", "links"}, ""); !s.ok()) return bad(s);
    } else if (fileVersion <= 6) {
        if (Status s = checkFields(json, {"format", "version", "groups", "licenses", "links", "plain"}, ""); !s.ok()) return bad(s);
    } else if (Status s = checkFields(json, {"format", "version", "groups", "licenses", "links", "plain", "shared"}, ""); !s.ok()) {
        return bad(s);
    }

    ExportOptions options;
    if (const auto groups = json.find("groups"); groups != json.end()) {
        if (!groups->is_object()) return bad(fail(ErrorCode::BadFile, "\"groups\" must be an object.", "/groups"));
        if (Status s = checkFields(*groups, {"added", "renames", "merges", "moves"}, "/groups"); !s.ok()) return bad(s);
        Status s = readList(*groups, "added", "/groups", [&](const Json& item, const std::string& at) -> Status {
            if (Status f = checkFields(item, {"id", "name"}, at); !f.ok()) return f;
            ExportGroupNew entry;
            if (!readText(item, "id", entry.id) || !isAddedGroupId(entry.id)) {
                return fail(ErrorCode::BadFile, "\"id\" must look like group_3vk8m2qa or group_1.", at + "/id");
            }
            if (Status n = readGroupName(item, at, entry.name); !n.ok()) return n;
            options.groups.added.push_back(std::move(entry));
            return {};
        });
        if (!s.ok()) return bad(s);
        s = readList(*groups, "renames", "/groups", [&](const Json& item, const std::string& at) -> Status {
            if (Status f = checkFields(item, {"group", "name"}, at); !f.ok()) return f;
            ExportGroupRename entry;
            if (Status g = readGroupId(item, "group", at, entry.group); !g.ok()) return g;
            if (Status n = readGroupName(item, at, entry.name); !n.ok()) return n;
            options.groups.renames.push_back(std::move(entry));
            return {};
        });
        if (!s.ok()) return bad(s);
        s = readList(*groups, "merges", "/groups", [&](const Json& item, const std::string& at) -> Status {
            if (Status f = checkFields(item, {"group", "into"}, at); !f.ok()) return f;
            ExportGroupMerge entry;
            if (Status g = readGroupId(item, "group", at, entry.group); !g.ok()) return g;
            if (Status g = readGroupId(item, "into", at, entry.into); !g.ok()) return g;
            options.groups.merges.push_back(std::move(entry));
            return {};
        });
        if (!s.ok()) return bad(s);
        s = readList(*groups, "moves", "/groups", [&](const Json& item, const std::string& at) -> Status {
            if (Status f = checkFields(item, {"kind", "id", "to"}, at); !f.ok()) return f;
            ExportMemberMove entry;
            if (!readText(item, "kind", entry.member.kind) || !isWellFormedRuleId(entry.member.kind)) {
                return fail(ErrorCode::BadFile, "\"kind\" must be a kind name.", at + "/kind");
            }
            // Set dressing was removed in 0.6.0, so a saved move of its members has nothing to move and is dropped.
            if (entry.member.kind == kRemovedDressingKind) return {};
            const auto id = item.find("id");
            if (id == item.end()) return fail(ErrorCode::BadFile, "\"id\" is missing.", at + "/id");
            if (!id->is_null()) {
                if (!id->is_string() || !isValidId(id->get<std::string>())) {
                    return fail(ErrorCode::BadFile, "\"id\" must be a plan id or null.", at + "/id");
                }
                entry.member.id = id->get<std::string>();
            }
            if (Status g = readGroupId(item, "to", at, entry.to); !g.ok()) return g;
            options.groups.moves.push_back(std::move(entry));
            return {};
        });
        if (!s.ok()) return bad(s);
    }
    // The kit and gameplay switches of a version 3 or older file belong to the Unreal link now.
    EngineLinkOptions unreal;
    if (Status s = readSwitch(json, "kit", unreal.kit); !s.ok()) return bad(s);
    if (Status s = readSwitch(json, "gameplay", unreal.gameplay); !s.ok()) return bad(s);
    if (unreal != EngineLinkOptions{}) options.links[std::string(kUnrealLinkId)] = unreal;
    if (const auto licenses = json.find("licenses"); licenses != json.end()) {
        if (!licenses->is_object()) return bad(fail(ErrorCode::BadFile, "\"licenses\" must be an object.", "/licenses"));
        if (Status s = checkFields(*licenses, {"enabled"}, "/licenses"); !s.ok()) return bad(s);
        if (const auto enabled = licenses->find("enabled"); enabled != licenses->end()) {
            if (!enabled->is_boolean()) {
                return bad(fail(ErrorCode::BadFile, "\"enabled\" must be true or false.", "/licenses/enabled"));
            }
            options.licenses.enabled = enabled->get<bool>();
        }
    }
    if (const auto links = json.find("links"); links != json.end()) {
        if (!links->is_object()) return bad(fail(ErrorCode::BadFile, "\"links\" must be an object.", "/links"));
        if (Status s = checkFields(*links, {"unreal"}, "/links"); !s.ok()) return bad(s);
        for (const auto& item : links->items()) {
            EngineLinkOptions link;
            // A version 6 file keeps the shared choices in its link; they become the shared choices of version 7.
            if (Status s = readEngineLink(item.value(), "/links/" + item.key(), link, fileVersion <= 6 ? &options.shared : nullptr); !s.ok()) {
                return bad(s);
            }
            if (link != EngineLinkOptions{}) options.links[item.key()] = std::move(link);
        }
    }
    if (const auto shared = json.find("shared"); shared != json.end()) {
        if (Status s = readShared(*shared, options.shared); !s.ok()) return bad(s);
    }
    if (const auto plain = json.find("plain"); plain != json.end()) {
        if (Status s = readPlainOptions(*plain, options.plain); !s.ok()) return bad(s);
    }
    result.options = std::move(options);
    return result;
}

// Reads the options file of a project.
ExportOptionsRead readExportOptions(const fs::path& projectFolder)
{
    ExportOptionsRead result;
    const fs::path file = projectFolder / pathFromUtf8(kExportOptionsFileName);
    std::error_code ec;
    if (!fs::exists(file, ec)) return result;
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        result.status = fail(ErrorCode::CannotRead, "The file " + pathToUtf8(file) + " could not be read.");
        return result;
    }
    const Json json = Json::parse(in, nullptr, false);
    if (json.is_discarded()) {
        result.status = fail(ErrorCode::BadFile, std::string(kExportOptionsFileName) + " is not valid JSON.");
        return result;
    }
    result = exportOptionsFromJson(json);
    if (!result.status.ok()) {
        // The sentence for a newer file already names the file.
        if (result.status.code != ErrorCode::UnsupportedVersion) {
            result.status.message = std::string(kExportOptionsFileName) + ": " + result.status.message;
        }
        return result;
    }
    result.found = true;
    return result;
}

// Writes the options file, or removes it when the options are the defaults.
Status writeExportOptions(const fs::path& projectFolder, const ExportOptions& options)
{
    const fs::path file = projectFolder / pathFromUtf8(kExportOptionsFileName);
    if (Status s = backUpOlderFiles(projectFolder); !s.ok()) return s;
    if (storedOptions(options) == ExportOptions{}) {
        std::error_code ec;
        fs::remove(file, ec);
        if (ec && fs::exists(file)) {
            return fail(ErrorCode::CannotWrite, "The file " + pathToUtf8(file) + " could not be removed.");
        }
        return {};
    }
    const std::string text = exportOptionsToJson(options).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
    return fileio::writeAtomic(file, text);
}

// Replaces a bad options file with the defaults, keeping the kit, gameplay and license switches and a copy of the old file.
ExportOptionsRepair repairExportOptions(const fs::path& projectFolder)
{
    ExportOptionsRepair repair;
    const ExportOptionsRead read = readExportOptions(projectFolder);
    repair.options = read.options;
    if (read.status.ok() || read.status.code == ErrorCode::UnsupportedVersion || read.status.code == ErrorCode::CannotRead) {
        repair.status = read.status;
        return repair;
    }

    const fs::path file = projectFolder / pathFromUtf8(kExportOptionsFileName);
    ExportOptions fresh;
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    in.close();
    const Json json = Json::parse(text.str(), nullptr, false);
    if (json.is_object()) {
        // The kit and gameplay switches at the top (version 3 and older), then the Unreal link of version 4.
        EngineLinkOptions unreal;
        const auto kit = json.find("kit");
        if (kit != json.end() && kit->is_object()) {
            const auto enabled = kit->find("enabled");
            if (enabled != kit->end() && enabled->is_boolean()) unreal.kit = enabled->get<bool>();
        }
        const auto gameplay = json.find("gameplay");
        if (gameplay != json.end() && gameplay->is_object()) {
            const auto enabled = gameplay->find("enabled");
            if (enabled != gameplay->end() && enabled->is_boolean()) unreal.gameplay = enabled->get<bool>();
        }
        const auto links = json.find("links");
        if (links != json.end() && links->is_object()) {
            const auto saved = links->find(std::string(kUnrealLinkId));
            EngineLinkOptions link;
            SharedExportOptions legacy;
            if (saved != links->end() && readEngineLink(*saved, "/links/unreal", link, &legacy).ok()) {
                unreal = link;
                fresh.shared = legacy;
            }
        }
        const auto shared = json.find("shared");
        SharedExportOptions savedShared;
        if (shared != json.end() && readShared(*shared, savedShared).ok()) fresh.shared = savedShared;
        if (unreal != EngineLinkOptions{}) fresh.links[std::string(kUnrealLinkId)] = unreal;
        const auto licenses = json.find("licenses");
        if (licenses != json.end() && licenses->is_object()) {
            const auto enabled = licenses->find("enabled");
            if (enabled != licenses->end() && enabled->is_boolean()) fresh.licenses.enabled = enabled->get<bool>();
        }
    }
    const fs::path backup = projectFolder / pathFromUtf8(std::string(kExportOptionsFileName) + ".bad");
    if (Status s = fileio::writeAtomic(backup, text.str()); !s.ok()) {
        repair.status = s;
        return repair;
    }
    if (Status s = writeExportOptions(projectFolder, fresh); !s.ok()) {
        repair.status = s;
        return repair;
    }
    repair.options = fresh;
    repair.repaired = true;
    return repair;
}

// Works out the groups of a project for review and export.
ExportGroupReview reviewExportGroups(const fs::path& projectFolder, const Project& project)
{
    ExportGroupReview review;
    review.plan = project.plan;
    const Exporter* exporter = findExporter(exportModeName(project.settings.exportMode));
    if (!exporter) {
        review.status = fail(ErrorCode::InvalidValue, "There is no exporter for the export mode " +
                                                          std::string(exportModeName(project.settings.exportMode)) + ".");
        return review;
    }
    review.exporter = std::string(exporter->id());
    review.reviewable = exporter->reviewable();

    ExportOptionsRead read = readExportOptions(projectFolder);
    review.options = read.options;
    if (!read.status.ok()) {
        review.status = read.status;
        return review;
    }

    Project source = project;
    if (std::optional<BuiltPlan> built = readBuiltPlan(projectFolder)) {
        source.plan = std::move(built->plan);
        review.fromBuild = true;
    }
    review.plan = source.plan;
    if (Status s = exporter->groups(source, review.automatic); !s.ok()) {
        review.status = s;
        return review;
    }
    if (review.reviewable) {
        ExportGroupsApplied applied = applyExportGroupEdits(review.automatic, review.options.groups, project.settings.name);
        review.groups = std::move(applied.groups);
        review.notes = std::move(applied.notes);
    } else {
        review.groups = review.automatic;
    }
    return review;
}

}
