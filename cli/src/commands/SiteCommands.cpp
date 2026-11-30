#include "../CatalogCommon.h"
#include "../Common.h"

#include <plynth/core/Railings.h>
#include <plynth/core/Site.h>
#include <plynth/core/commands/SiteCommands.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plynth::cli {

namespace {

struct GroundOptions {
    std::string project;
    std::string library;
    std::optional<double> margin;
    std::string material;
};

struct FoundationOptions {
    std::string project;
    std::string library;
    std::optional<double> height;
    std::optional<double> stepOut;
    std::string material;
};

struct SurfaceOptions {
    std::string project;
    std::string library;
    std::string id;
    std::vector<std::string> points;
    std::string kind;
    std::optional<double> thickness;
    std::string material;
};

struct BoundaryOptions {
    std::string project;
    std::string library;
    std::string id;
    std::vector<std::string> points;
    std::string closed;
    std::optional<double> height;
    std::optional<double> thickness;
    std::string style;
    std::string kind;
    std::string material;
};

struct GateOptions {
    std::string project;
    std::string library;
    std::string id;
    std::string boundary;
    std::optional<double> offset;
    std::optional<double> width;
    std::string kind;
    std::string material;
};

struct RemoveOptions {
    std::string project;
    std::string id;
};

struct ListOptions {
    std::string project;
};

// Reads one whole number such as 2, -4.5 or +3 from text. False when anything else is there.
bool parseNumber(std::string_view text, double& value) {
    if (!text.empty() && text.front() == '+') {
        text.remove_prefix(1);
    }
    if (text.empty()) {
        return false;
    }
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc() && end == text.data() + text.size() && std::isfinite(value);
}

// Reads one point written as x,y in metres.
bool parsePoint(std::string_view text, PlanXY& point) {
    const std::size_t comma = text.find(',');
    if (comma == std::string_view::npos) {
        return false;
    }
    return parseNumber(text.substr(0, comma), point.x) && parseNumber(text.substr(comma + 1), point.y);
}

// Turns the words typed after --points into plan points. Each point is x,y, and points are apart by spaces or
// semicolons, so "1,1 4,1" and 1,1 4,1 are the same. A word that is not a point is bad_arguments.
bool parsePoints(const std::string& command, const std::vector<std::string>& typed, std::vector<PlanXY>& points,
                 Answer& failed) {
    points.clear();
    for (const std::string& text : typed) {
        std::size_t start = 0;
        while (start <= text.size()) {
            const std::size_t end = text.find_first_of(" ;\t", start);
            const std::string piece = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
            if (!piece.empty()) {
                PlanXY point;
                if (!parsePoint(piece, point)) {
                    failed = badArguments(command, "bad_arguments",
                                          "The point '" + piece + "' is not written as x,y in metres, such as 2,-1.5.");
                    return false;
                }
                points.push_back(point);
            }
            if (end == std::string::npos) {
                break;
            }
            start = end + 1;
        }
    }
    return true;
}

// Checks a material id typed after --material against the library, as stair add does. Nothing given and none
// need no library.
bool checkMaterial(const std::string& command, const RunContext& context, const std::string& library,
                   const std::string& material, Answer& failed) {
    if (material.empty() || material == "none") {
        return true;
    }
    if (!checkIdArgument(command, material, failed)) {
        return false;
    }
    OpenedMaterialCatalog opened;
    if (!openMaterialCatalog(command, context, library, opened, failed)) {
        return false;
    }
    const MaterialForUse usable = materialForUse(*opened.catalog, material);
    if (!usable.status.ok()) {
        failed = failure(command, usable.status);
        return false;
    }
    return true;
}

// Puts a typed material into a value: none clears it, nothing typed leaves it as it is.
void applyMaterial(const std::string& typed, std::optional<std::string>& material) {
    if (typed == "none") {
        material.reset();
    } else if (!typed.empty()) {
        material = typed;
    }
}

// A material for an answer: its id, or null for the project default.
Json materialJson(const std::optional<std::string>& material) {
    return material ? Json(*material) : Json(nullptr);
}

// A list of plan points for an answer, each as x and y.
Json pointsJson(const std::vector<PlanXY>& points) {
    Json list = Json::array();
    for (const PlanXY& point : points) {
        Json entry = Json::object();
        entry["x"] = point.x;
        entry["y"] = point.y;
        list.push_back(std::move(entry));
    }
    return list;
}

// The gate entry: id, its fence or wall, where its centre is along the line, its width, whether it slides and
// its material.
Json gateEntry(const SiteBoundary& boundary, const Gate& gate) {
    Json entry = Json::object();
    entry["id"] = gate.id;
    entry["boundary"] = boundary.id;
    entry["offset"] = gate.offset;
    entry["width"] = gate.width;
    entry["kind"] = gate.sliding ? "slide" : "swing";
    entry["sliding"] = gate.sliding;
    entry["material"] = materialJson(gate.material);
    return entry;
}

// The fence or boundary wall entry: id, kind, line, whether it is closed, sizes, style (null for a wall),
// material, the length of its line and its gates.
Json boundaryEntry(const SiteBoundary& boundary) {
    Json entry = Json::object();
    entry["id"] = boundary.id;
    entry["kind"] = std::string(boundaryKindName(boundary.kind));
    entry["points"] = pointsJson(boundary.points);
    entry["closed"] = boundary.closed;
    entry["height"] = boundary.height;
    entry["thickness"] = boundary.thickness;
    entry["style"] = boundary.kind == BoundaryKind::Fence ? Json(boundary.style) : Json(nullptr);
    entry["material"] = materialJson(boundary.material);
    entry["length"] = boundaryLength(boundary);
    Json gates = Json::array();
    for (const Gate& gate : boundary.gates) {
        gates.push_back(gateEntry(boundary, gate));
    }
    entry["gates"] = std::move(gates);
    return entry;
}

// The site surface entry: id, kind, outline, thickness and material.
Json surfaceEntry(const SiteSurface& surface) {
    Json entry = Json::object();
    entry["id"] = surface.id;
    entry["kind"] = std::string(siteSurfaceKindName(surface.kind));
    entry["outline"] = pointsJson(surface.outline);
    entry["thickness"] = surface.thickness;
    entry["material"] = materialJson(surface.material);
    return entry;
}

// The ground entry: whether it is built, its margin and its material.
Json groundEntry(const SiteGround& ground) {
    Json entry = Json::object();
    entry["enabled"] = ground.enabled;
    entry["margin"] = ground.margin;
    entry["material"] = materialJson(ground.material);
    return entry;
}

// The foundation band entry: whether it is built, its height, how far it stands out and its material.
Json foundationEntry(const Foundation& foundation) {
    Json entry = Json::object();
    entry["enabled"] = foundation.enabled;
    entry["height"] = foundation.height;
    entry["step_out"] = foundation.stepOut;
    entry["material"] = materialJson(foundation.material);
    return entry;
}

// The word for a boundary kind in command names and sentences.
std::string kindWord(BoundaryKind kind) {
    return std::string(boundaryKindName(kind));
}

// The boundary with this id when it is of the kind the command works on. Null with failed filled otherwise:
// not_found for no boundary, invalid_value for one of the other kind.
const SiteBoundary* boundaryOfKind(const std::string& command, const Plan& plan, const Id& id, BoundaryKind kind,
                                   Answer& failed) {
    const SiteBoundary* boundary = findBoundary(plan, id);
    if (boundary == nullptr) {
        failed = failure(command, fail(ErrorCode::NotFound, "There is no fence or boundary wall " + id + "."));
        return nullptr;
    }
    if (boundary->kind != kind) {
        const std::string what = boundary->kind == BoundaryKind::Wall ? "boundary wall" : "fence";
        const std::string action = command.substr(command.rfind(' ') + 1);
        failed = failure(command, fail(ErrorCode::InvalidValue, id + " is a " + what + ". Use site " +
                                                                    kindWord(boundary->kind) + " " + action + "."));
        return nullptr;
    }
    return boundary;
}

// Turns the ground on, with a new margin or material when given.
Answer groundSet(const RunContext& context, const GroundOptions& options) {
    const std::string command = "site ground set";
    Answer failed;
    if (!checkMaterial(command, context, options.library, options.material, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        SiteGround ground = document.plan().site.ground;
        ground.enabled = true;
        if (options.margin) {
            ground.margin = *options.margin;
        }
        applyMaterial(options.material, ground.material);
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetSiteGroundCommand>(ground), refused)) {
            return refused;
        }
        return success(command, groundEntry(document.plan().site.ground));
    });
}

// Turns the ground off. Its margin and material stay for the next site ground set.
Answer groundClear(const RunContext& context, const ListOptions& options) {
    const std::string command = "site ground clear";
    return editProject(command, context, options.project, [&](Document& document) {
        SiteGround ground = document.plan().site.ground;
        ground.enabled = false;
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetSiteGroundCommand>(ground), refused)) {
            return refused;
        }
        return success(command, groundEntry(document.plan().site.ground));
    });
}

// Adds a path, driveway, paving or lawn from an outline.
Answer surfaceAdd(const RunContext& context, const SurfaceOptions& options) {
    const std::string command = "site surface add";
    Answer failed;
    SiteSurface surface;
    if (!parsePoints(command, options.points, surface.outline, failed) ||
        !checkMaterial(command, context, options.library, options.material, failed)) {
        return failed;
    }
    surface.kind = siteSurfaceKindFromName(options.kind).value_or(SiteSurfaceKind::Path);
    if (options.thickness) {
        surface.thickness = *options.thickness;
    }
    applyMaterial(options.material, surface.material);
    return editProject(command, context, options.project, [&](Document& document) {
        auto add = std::make_unique<AddSiteSurfaceCommand>(surface);
        const AddSiteSurfaceCommand* raw = add.get();
        Answer refused;
        if (!runCommand(command, document, std::move(add), refused)) {
            return refused;
        }
        return success(command, surfaceEntry(*findSiteSurface(document.plan(), raw->newSurfaceId())));
    });
}

// Changes the outline, kind, thickness or material of a site surface, as one step. What is left out stays.
Answer surfaceSet(const RunContext& context, const SurfaceOptions& options) {
    const std::string command = "site surface set";
    if (options.points.empty() && options.kind.empty() && !options.thickness && options.material.empty()) {
        return badArguments(command, "bad_arguments", "Give at least one of --points, --kind, --thickness and --material.");
    }
    Answer failed;
    std::vector<PlanXY> outline;
    if (!parsePoints(command, options.points, outline, failed) ||
        !checkMaterial(command, context, options.library, options.material, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const SiteSurface* current = findSiteSurface(document.plan(), options.id);
        if (current == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no site surface " + options.id + "."));
        }
        SiteSurface values = *current;
        if (!options.points.empty()) {
            values.outline = outline;
        }
        if (!options.kind.empty()) {
            values.kind = siteSurfaceKindFromName(options.kind).value_or(values.kind);
        }
        if (options.thickness) {
            values.thickness = *options.thickness;
        }
        applyMaterial(options.material, values.material);
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetSiteSurfaceCommand>(options.id, values), refused)) {
            return refused;
        }
        return success(command, surfaceEntry(*findSiteSurface(document.plan(), options.id)));
    });
}

// Removes a site surface.
Answer surfaceRemove(const RunContext& context, const RemoveOptions& options) {
    return edit(
        "site surface remove", context, options.project,
        [&](const Plan&) { return std::make_unique<RemoveSiteSurfaceCommand>(options.id); },
        [&](const Plan&, const RemoveSiteSurfaceCommand&) {
            Json result = Json::object();
            result["removed"] = options.id;
            return result;
        });
}

// Puts the boundary options that were given into a boundary.
void applyBoundaryOptions(const BoundaryOptions& options, const std::vector<PlanXY>& points, SiteBoundary& boundary) {
    if (!options.points.empty()) {
        boundary.points = points;
    }
    if (!options.closed.empty()) {
        boundary.closed = options.closed == "on";
    }
    if (options.height) {
        boundary.height = *options.height;
    }
    if (options.thickness) {
        boundary.thickness = *options.thickness;
    }
    if (!options.style.empty()) {
        boundary.style = options.style;
    }
    applyMaterial(options.material, boundary.material);
}

// Adds a fence or a boundary wall along a line.
Answer boundaryAdd(const RunContext& context, const BoundaryOptions& options, BoundaryKind kind) {
    const std::string command = "site " + kindWord(kind) + " add";
    Answer failed;
    std::vector<PlanXY> points;
    if (!parsePoints(command, options.points, points, failed) ||
        !checkMaterial(command, context, options.library, options.material, failed)) {
        return failed;
    }
    SiteBoundary boundary;
    boundary.kind = kind;
    if (!options.kind.empty()) {
        boundary.kind = options.kind == "wall" ? BoundaryKind::Wall : BoundaryKind::Fence;
    }
    if (boundary.kind == BoundaryKind::Wall && !options.style.empty()) {
        return badArguments(command, "bad_arguments", "A boundary wall has no --style.");
    }
    applyBoundaryOptions(options, points, boundary);
    return editProject(command, context, options.project, [&](Document& document) {
        auto add = std::make_unique<AddBoundaryCommand>(boundary);
        const AddBoundaryCommand* raw = add.get();
        Answer refused;
        if (!runCommand(command, document, std::move(add), refused)) {
            return refused;
        }
        return success(command, boundaryEntry(*findBoundary(document.plan(), raw->newBoundaryId())));
    });
}

// Changes the line, sizes, style or material of a fence or boundary wall, as one step. What is left out stays,
// gates too.
Answer boundarySet(const RunContext& context, const BoundaryOptions& options, BoundaryKind kind) {
    const std::string command = "site " + kindWord(kind) + " set";
    if (options.points.empty() && options.closed.empty() && !options.height && !options.thickness &&
        options.style.empty() && options.kind.empty() && options.material.empty()) {
        return badArguments(command, "bad_arguments",
                            "Give at least one of --points, --closed, --height, --thickness, --style, --kind and "
                            "--material.");
    }
    Answer failed;
    std::vector<PlanXY> points;
    if (!parsePoints(command, options.points, points, failed) ||
        !checkMaterial(command, context, options.library, options.material, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Answer refused;
        const SiteBoundary* current = nullptr;
        if (options.kind.empty()) {
            current = boundaryOfKind(command, document.plan(), options.id, kind, refused);
        } else {
            current = findBoundary(document.plan(), options.id);
            if (current == nullptr) {
                return failure(command, fail(ErrorCode::NotFound, "There is no fence or boundary wall " + options.id + "."));
            }
        }
        if (current == nullptr) {
            return refused;
        }
        SiteBoundary values = *current;
        const BoundaryKind finalKind = options.kind.empty() ? current->kind
                                       : options.kind == "wall" ? BoundaryKind::Wall
                                                                : BoundaryKind::Fence;
        if (finalKind == BoundaryKind::Wall && !options.style.empty()) {
            return badArguments(command, "bad_arguments", "A boundary wall has no --style.");
        }
        values.kind = finalKind;
        applyBoundaryOptions(options, points, values);
        if (finalKind == BoundaryKind::Fence && current->kind == BoundaryKind::Wall && !options.height) {
            if (const RailingStyle* style = findRailingStyle(values.style)) {
                values.height = std::clamp(values.height, style->minHeight(), style->maxHeight());
            }
        }
        if (!runCommand(command, document, std::make_unique<SetBoundaryCommand>(options.id, values), refused)) {
            return refused;
        }
        return success(command, boundaryEntry(*findBoundary(document.plan(), options.id)));
    });
}

// Removes a fence or boundary wall with its gates.
Answer boundaryRemove(const RunContext& context, const RemoveOptions& options, BoundaryKind kind) {
    const std::string command = "site " + kindWord(kind) + " remove";
    return editProject(command, context, options.project, [&](Document& document) {
        Answer refused;
        const SiteBoundary* current = boundaryOfKind(command, document.plan(), options.id, kind, refused);
        if (current == nullptr) {
            return refused;
        }
        Json gates = Json::array();
        for (const Gate& gate : current->gates) {
            gates.push_back(gate.id);
        }
        if (!runCommand(command, document, std::make_unique<RemoveBoundaryCommand>(options.id), refused)) {
            return refused;
        }
        Json result = Json::object();
        result["removed"] = options.id;
        result["gates"] = std::move(gates);
        return success(command, std::move(result));
    });
}

// Puts the gate options that were given into a gate.
void applyGateOptions(const GateOptions& options, Gate& gate) {
    if (options.offset) {
        gate.offset = *options.offset;
    }
    if (options.width) {
        gate.width = *options.width;
    }
    if (!options.kind.empty()) {
        gate.sliding = options.kind == "slide";
    }
    applyMaterial(options.material, gate.material);
}

// Adds a gate to a fence or boundary wall. It changes the boundary as one step.
Answer gateAdd(const RunContext& context, const GateOptions& options) {
    const std::string command = "site gate add";
    Answer failed;
    if (!checkMaterial(command, context, options.library, options.material, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const SiteBoundary* current = findBoundary(document.plan(), options.boundary);
        if (current == nullptr) {
            return failure(command,
                           fail(ErrorCode::NotFound, "There is no fence or boundary wall " + options.boundary + "."));
        }
        std::vector<Id> before;
        for (const Gate& gate : current->gates) {
            before.push_back(gate.id);
        }
        SiteBoundary values = *current;
        Gate gate;
        applyGateOptions(options, gate);
        values.gates.push_back(gate);
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetBoundaryCommand>(options.boundary, values), refused)) {
            return refused;
        }
        const SiteBoundary& changed = *findBoundary(document.plan(), options.boundary);
        for (const Gate& made : changed.gates) {
            if (std::ranges::find(before, made.id) == before.end()) {
                return success(command, gateEntry(changed, made));
            }
        }
        return success(command, boundaryEntry(changed));
    });
}

// Moves a gate along its line, or changes its width, kind or material, as one step. What is left out stays.
Answer gateSet(const RunContext& context, const GateOptions& options) {
    const std::string command = "site gate set";
    if (!options.offset && !options.width && options.kind.empty() && options.material.empty()) {
        return badArguments(command, "bad_arguments", "Give at least one of --offset, --width, --kind and --material.");
    }
    Answer failed;
    if (!checkMaterial(command, context, options.library, options.material, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        const SiteBoundary* owner = nullptr;
        if (findGate(document.plan(), options.id, &owner) == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no gate " + options.id + "."));
        }
        const Id boundaryId = owner->id;
        SiteBoundary values = *owner;
        for (Gate& gate : values.gates) {
            if (gate.id == options.id) {
                applyGateOptions(options, gate);
            }
        }
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetBoundaryCommand>(boundaryId, values), refused)) {
            return refused;
        }
        const SiteBoundary* changed = nullptr;
        const Gate* gate = findGate(document.plan(), options.id, &changed);
        return success(command, gateEntry(*changed, *gate));
    });
}

// Removes a gate. Its fence or wall closes over the gap.
Answer gateRemove(const RunContext& context, const RemoveOptions& options) {
    const std::string command = "site gate remove";
    return editProject(command, context, options.project, [&](Document& document) {
        const SiteBoundary* owner = nullptr;
        if (findGate(document.plan(), options.id, &owner) == nullptr) {
            return failure(command, fail(ErrorCode::NotFound, "There is no gate " + options.id + "."));
        }
        const Id boundaryId = owner->id;
        SiteBoundary values = *owner;
        std::erase_if(values.gates, [&](const Gate& gate) { return gate.id == options.id; });
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetBoundaryCommand>(boundaryId, values), refused)) {
            return refused;
        }
        Json result = Json::object();
        result["removed"] = options.id;
        result["boundary"] = boundaryId;
        return success(command, std::move(result));
    });
}

// Turns the foundation band on, with a new height, step out or material when given.
Answer foundationSet(const RunContext& context, const FoundationOptions& options) {
    const std::string command = "foundation set";
    Answer failed;
    if (!checkMaterial(command, context, options.library, options.material, failed)) {
        return failed;
    }
    return editProject(command, context, options.project, [&](Document& document) {
        Foundation foundation = document.plan().foundation;
        foundation.enabled = true;
        if (options.height) {
            foundation.height = *options.height;
        }
        if (options.stepOut) {
            foundation.stepOut = *options.stepOut;
        }
        applyMaterial(options.material, foundation.material);
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetFoundationCommand>(foundation), refused)) {
            return refused;
        }
        return success(command, foundationEntry(document.plan().foundation));
    });
}

// Turns the foundation band off. Its sizes and material stay for the next foundation set.
Answer foundationClear(const RunContext& context, const ListOptions& options) {
    const std::string command = "foundation clear";
    return editProject(command, context, options.project, [&](Document& document) {
        Foundation foundation = document.plan().foundation;
        foundation.enabled = false;
        Answer refused;
        if (!runCommand(command, document, std::make_unique<SetFoundationCommand>(foundation), refused)) {
            return refused;
        }
        return success(command, foundationEntry(document.plan().foundation));
    });
}

// Lists the ground, the foundation band, the fences and boundary walls with their gates, and the site surfaces.
Answer siteList(const RunContext& context, const ListOptions& options) {
    const std::string command = "site list";
    Document document;
    Answer failed;
    if (!openProject(command, resolveProjectFolder(context, options.project), document, failed, true)) {
        return failed;
    }
    const Plan& plan = document.plan();
    Json boundaries = Json::array();
    for (const SiteBoundary& boundary : plan.site.boundaries) {
        boundaries.push_back(boundaryEntry(boundary));
    }
    Json surfaces = Json::array();
    for (const SiteSurface& surface : plan.site.surfaces) {
        surfaces.push_back(surfaceEntry(surface));
    }
    Json result = Json::object();
    result["ground"] = groundEntry(plan.site.ground);
    result["foundation"] = foundationEntry(plan.foundation);
    result["boundaries"] = std::move(boundaries);
    result["surfaces"] = std::move(surfaces);
    return success(command, std::move(result));
}

// The railing style ids, joined with "|", for the help of --style.
std::string styleNames() {
    std::string names;
    for (const RailingStyle* style : allRailingStyles()) {
        names += (names.empty() ? "" : "|") + std::string(style->id());
    }
    return names;
}

// The help text of an option, with its default added for an add command.
std::string described(const std::string& text, bool adding, const std::string& value) {
    return adding ? text + " Default: " + value + "." : text;
}

// Adds --material and --library to a command.
void addMaterialOptions(CLI::App& sub, std::string& material, std::string& library, const std::string& what) {
    sub.add_option("--material", material, "Material id for " + what + ", or none for the project default.")
        ->type_name("id|none");
    addLibraryOption(sub, library);
}

// Adds the options site surface add and site surface set share.
void addSurfaceOptions(CLI::App& sub, SurfaceOptions& options, bool adding) {
    addProjectOption(sub, options.project);
    auto* points = sub.add_option("--points", options.points,
                                  "The outline as x,y points in metres, at least three, such as 6,1 9,1 9,3.")
                       ->type_name("x,y ...");
    if (adding) {
        points->required();
    }
    sub.add_option("--kind", options.kind, adding ? "Surface kind. Default: path." : "New surface kind.")
        ->type_name("path|driveway|paving|lawn")
        ->check(CLI::IsMember({"path", "driveway", "paving", "lawn"}));
    sub.add_option("--thickness", options.thickness,
                   described("Height above the ground in metres, from 0 to 0.5. 0 lays a flat face.", adding, "0.05"))
        ->type_name("metres");
    addMaterialOptions(sub, options.material, options.library, "the surface");
}

// Adds the options the fence and boundary wall commands share.
void addBoundaryOptions(CLI::App& sub, BoundaryOptions& options, BoundaryKind kind, bool adding) {
    addProjectOption(sub, options.project);
    auto* points = sub.add_option("--points", options.points,
                                  "The line as x,y points in metres, at least two, such as 6,-2 10,-2 10,-8.")
                       ->type_name("x,y ...");
    if (adding) {
        points->required();
    }
    sub.add_option("--closed", options.closed,
                   described("Whether the line also runs from its last point back to its first.", adding, "off"))
        ->type_name("on|off")
        ->check(CLI::IsMember({"on", "off"}));
    sub.add_option("--height", options.height, described("Height in metres, from 0.3 to 4.", adding, "1.2"))
        ->type_name("metres");
    sub.add_option("--thickness", options.thickness, described("Thickness in metres, from 0.02 to 1.", adding, "0.1"))
        ->type_name("metres");
    if (kind == BoundaryKind::Fence || !adding) {
        sub.add_option("--style", options.style,
                       kind == BoundaryKind::Fence ? described("Railing style.", adding, "posts_rails")
                                                   : "Railing style. Only for a fence, so give --kind fence with it.")
            ->type_name(styleNames());
    }
    sub.add_option("--kind", options.kind,
                   adding ? "Make this a fence or a boundary wall, whatever the command word. Default: the command's own kind."
                          : "Turn this into a fence or a boundary wall. The line, gates and id stay. Any id of either kind is accepted.")
        ->type_name("fence|wall")
        ->check(CLI::IsMember({"fence", "wall"}));
    addMaterialOptions(sub, options.material, options.library,
                       kind == BoundaryKind::Fence ? "the fence" : "the boundary wall");
}

// Adds the options site gate add and site gate set share.
void addGateOptions(CLI::App& sub, GateOptions& options, bool adding) {
    addProjectOption(sub, options.project);
    auto* offset = sub.add_option("--offset", options.offset,
                                  "Distance along the line from its first point to the gate's centre, in metres.")
                       ->type_name("metres");
    if (adding) {
        offset->required();
    }
    sub.add_option("--width", options.width, described("Width in metres, from 0.5 to 6.", adding, "1"))
        ->type_name("metres");
    sub.add_option("--kind", options.kind, adding ? "How the gate opens. Default: swing." : "How the gate opens.")
        ->type_name("swing|slide")
        ->check(CLI::IsMember({"swing", "slide"}));
    addMaterialOptions(sub, options.material, options.library, "the gate");
}

// The add, set and remove commands of one boundary kind.
std::vector<CommandSpec> boundaryCommands(BoundaryKind kind) {
    const std::string word = kindWord(kind);
    const std::string thing = kind == BoundaryKind::Fence ? "fence" : "boundary wall";

    CommandSpec add;
    add.words = {"site", word, "add"};
    add.description = kind == BoundaryKind::Fence ? "Add a fence in a railing style along a line round the site."
                                                  : "Add a solid boundary wall with a coping along a line round the site.";
    add.setup = [kind](CLI::App& sub) -> Handler {
        auto options = std::make_shared<BoundaryOptions>();
        addBoundaryOptions(sub, *options, kind, true);
        return [options, kind](const RunContext& context) { return boundaryAdd(context, *options, kind); };
    };

    CommandSpec set;
    set.words = {"site", word, "set"};
    set.description = "Change the line, sizes, style, kind or material of a " + thing + ". Its gates stay.";
    set.setup = [kind, thing](CLI::App& sub) -> Handler {
        auto options = std::make_shared<BoundaryOptions>();
        sub.add_option("id", options->id, "Id of the " + thing + ".")->type_name("id")->required();
        addBoundaryOptions(sub, *options, kind, false);
        return [options, kind](const RunContext& context) { return boundarySet(context, *options, kind); };
    };

    CommandSpec remove;
    remove.words = {"site", word, "remove"};
    remove.description = "Remove a " + thing + " with its gates.";
    remove.setup = [kind, thing](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the " + thing + ".")->type_name("id")->required();
        return [options, kind](const RunContext& context) { return boundaryRemove(context, *options, kind); };
    };

    return {add, set, remove};
}

}

std::vector<CommandSpec> siteCommands() {
    std::vector<CommandSpec> all;

    CommandSpec list;
    list.words = {"site", "list"};
    list.description = "List the ground, the foundation band, the fences, boundary walls, gates and site surfaces.";
    list.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        return [options](const RunContext& context) { return siteList(context, *options); };
    };
    all.push_back(list);

    CommandSpec groundSetSpec;
    groundSetSpec.words = {"site", "ground", "set"};
    groundSetSpec.description = "Build the ground round the building, with its margin and material.";
    groundSetSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<GroundOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--margin", options->margin,
                       "How far the ground reaches past everything built, in metres, from 0 to 500. Default: 10.")
            ->type_name("metres");
        addMaterialOptions(sub, options->material, options->library, "the ground");
        return [options](const RunContext& context) { return groundSet(context, *options); };
    };
    all.push_back(groundSetSpec);

    CommandSpec groundClearSpec;
    groundClearSpec.words = {"site", "ground", "clear"};
    groundClearSpec.description = "Stop building the ground. Its margin and material are kept.";
    groundClearSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        return [options](const RunContext& context) { return groundClear(context, *options); };
    };
    all.push_back(groundClearSpec);

    CommandSpec surfaceAddSpec;
    surfaceAddSpec.words = {"site", "surface", "add"};
    surfaceAddSpec.description = "Add a path, driveway, paving or lawn from an outline.";
    surfaceAddSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SurfaceOptions>();
        options->kind = "path";
        addSurfaceOptions(sub, *options, true);
        return [options](const RunContext& context) { return surfaceAdd(context, *options); };
    };
    all.push_back(surfaceAddSpec);

    CommandSpec surfaceSetSpec;
    surfaceSetSpec.words = {"site", "surface", "set"};
    surfaceSetSpec.description = "Change the outline, kind, thickness or material of a site surface.";
    surfaceSetSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<SurfaceOptions>();
        sub.add_option("id", options->id, "Id of the site surface.")->type_name("id")->required();
        addSurfaceOptions(sub, *options, false);
        return [options](const RunContext& context) { return surfaceSet(context, *options); };
    };
    all.push_back(surfaceSetSpec);

    CommandSpec surfaceRemoveSpec;
    surfaceRemoveSpec.words = {"site", "surface", "remove"};
    surfaceRemoveSpec.description = "Remove a path, driveway, paving or lawn.";
    surfaceRemoveSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the site surface.")->type_name("id")->required();
        return [options](const RunContext& context) { return surfaceRemove(context, *options); };
    };
    all.push_back(surfaceRemoveSpec);

    for (const BoundaryKind kind : {BoundaryKind::Fence, BoundaryKind::Wall}) {
        for (CommandSpec& spec : boundaryCommands(kind)) {
            all.push_back(std::move(spec));
        }
    }

    CommandSpec gateAddSpec;
    gateAddSpec.words = {"site", "gate", "add"};
    gateAddSpec.description = "Add a swinging or sliding gate to a fence or boundary wall.";
    gateAddSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<GateOptions>();
        sub.add_option("--boundary", options->boundary, "Id of the fence or boundary wall.")
            ->type_name("id")
            ->required();
        addGateOptions(sub, *options, true);
        return [options](const RunContext& context) { return gateAdd(context, *options); };
    };
    all.push_back(gateAddSpec);

    CommandSpec gateSetSpec;
    gateSetSpec.words = {"site", "gate", "set"};
    gateSetSpec.description = "Move a gate along its line, or change its width, kind or material.";
    gateSetSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<GateOptions>();
        sub.add_option("id", options->id, "Id of the gate.")->type_name("id")->required();
        addGateOptions(sub, *options, false);
        return [options](const RunContext& context) { return gateSet(context, *options); };
    };
    all.push_back(gateSetSpec);

    CommandSpec gateRemoveSpec;
    gateRemoveSpec.words = {"site", "gate", "remove"};
    gateRemoveSpec.description = "Remove a gate. The fence or wall closes over the gap.";
    gateRemoveSpec.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<RemoveOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("id", options->id, "Id of the gate.")->type_name("id")->required();
        return [options](const RunContext& context) { return gateRemove(context, *options); };
    };
    all.push_back(gateRemoveSpec);

    return all;
}

std::vector<CommandSpec> foundationCommands() {
    CommandSpec set;
    set.words = {"foundation", "set"};
    set.description = "Build the foundation band round the outer walls of the ground floor.";
    set.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<FoundationOptions>();
        addProjectOption(sub, options->project);
        sub.add_option("--height", options->height,
                       "Height above ground level in metres, from 0.05 to 2. Default: 0.45.")
            ->type_name("metres");
        sub.add_option("--step-out", options->stepOut,
                       "How far it stands out from the outer wall faces, in metres, from 0 to 0.3. Default: 0.03.")
            ->type_name("metres");
        addMaterialOptions(sub, options->material, options->library, "the band");
        return [options](const RunContext& context) { return foundationSet(context, *options); };
    };

    CommandSpec clear;
    clear.words = {"foundation", "clear"};
    clear.description = "Stop building the foundation band. Its sizes and material are kept.";
    clear.setup = [](CLI::App& sub) -> Handler {
        auto options = std::make_shared<ListOptions>();
        addProjectOption(sub, options->project);
        return [options](const RunContext& context) { return foundationClear(context, *options); };
    };

    return {set, clear};
}

}
