#include <plynth/core/LiveLink.h>

#include "LinkShaping.h"
#include "LivePaint.h"

#include "../FileIo.h"
#include "../Sha1.h"
#include "../export/AssemblyTransforms.h"
#include "../native/NativeLiveFloors.h"
#include "../native/steps/BuildingGlass.h"

#include <plynth/core/Build.h>
#include <plynth/core/ProjectFiles.h>
#include <plynth/core/ProjectJson.h>
#include <plynth/core/QualityTargets.h>
#include <plynth/core/native/GlbReader.h>
#include <plynth/core/native/LinkBundle.h>
#include <plynth/core/native/SceneMaterials.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace plynth {

namespace {

namespace fs = std::filesystem;

// Floors on each side of a changed one that are made with it, so its slabs, glass and hidden faces come out as they do in
// the whole building.
constexpr std::size_t kFloorsRound = 2;
// With more floors than this a live change would be no quicker than a build.
constexpr std::size_t kMostFloors = 12;
// How far apart two numbers of a placement's matrix may be and still be the same place: the sent file rounds them.
constexpr double kSamePlace = 2e-4;
// The folder of the files of a live change, inside the link's live folder.
constexpr std::string_view kFloorsFolder = "floors";

constexpr std::string_view kWaitsElsewhere =
    "Walls, windows and doors show live only while the number of floors, their heights, the stairs, the roof and the site stay as they were sent.";
constexpr std::string_view kWaitsSettings = "The project's settings changed, so walls, windows and doors show after the next build and sync.";
constexpr std::string_view kWaitsPicked = "Variation picks materials in this project, so walls, windows and doors show after the next build and sync.";
constexpr std::string_view kWaitsExport = "The export options split the building or bake pictures for it, so walls, windows and doors show after the next build and sync.";
constexpr std::string_view kWaitsMany = "The change touches too many floors to show at once, so it shows after the next build and sync.";
constexpr std::string_view kWaitsSent = "The building in Unreal was made a little differently, so this change shows after the next build and sync.";
constexpr std::string_view kWaitsSpread = "The change reaches farther than the floors round it, so it shows after the next build and sync.";
constexpr std::string_view kWaitsLibrary = "Walls, windows and doors need the library folder to show live.";
constexpr std::string_view kWaitsNew = "The change needs a part that was not sent yet, so it shows after the next build and sync.";
constexpr std::string_view kWaitsProblem = "Something in the changed plan cannot be built as it is drawn. Build to see what.";

// Ends the work on a change that only a build and a send can show. An empty sentence says nothing to the user.
struct Waits {
    std::string why;
};

// The form material keys have in the materials file: letters, digits and underscores, one for each other character.
std::string fileKey(const std::string& text)
{
    std::string out;
    for (const char c : text) {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (byte >= 0x80 && byte < 0xC0) continue;
        out.push_back(byte < 0x80 && (std::isalnum(byte) || c == '_') ? c : '_');
    }
    return out.empty() ? std::string("Material") : out;
}

// The transform of a placement.
AssemblyTransform transformOf(const NativeMatrix& m)
{
    std::array<double, 16> rows{};
    for (std::size_t row = 0; row < 4; ++row) {
        for (std::size_t col = 0; col < 4; ++col) rows[row * 4 + col] = m[col * 4 + row];
    }
    return transformOfMatrix(rows);
}

// Says whether two placements are the same place.
bool samePlace(const NativeMatrix& a, const NativeMatrix& b)
{
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::abs(a[i] - b[i]) > kSamePlace) return false;
    }
    return true;
}

// The settings as text without the export mode, which a send chooses, and without the default materials, which may be paint.
std::string plainSettings(ProjectSettings settings)
{
    settings.exportMode = ExportMode::Single;
    settings.materials = {};
    return settingsToJson(settings).dump();
}

// A project without furniture, which goes live on its own, and with the light markers that were sent.
Project bare(Project project, const Plan& sent)
{
    for (std::size_t i = 0; i < project.plan.floors.size(); ++i) {
        project.plan.floors[i].items.clear();
        project.plan.floors[i].lights = sent.floors[i].lights;
    }
    return project;
}

// Says whether two plans differ only in what stands on their floors.
bool sameFrame(const Plan& a, const Plan& b)
{
    if (a.floors.size() != b.floors.size()) return false;
    for (std::size_t i = 0; i < a.floors.size(); ++i) {
        const Floor& x = a.floors[i];
        const Floor& y = b.floors[i];
        if (x.id != y.id || x.ceilingHeight != y.ceilingHeight || x.slabThickness != y.slabThickness || !(x.stairs == y.stairs)) return false;
    }
    Plan other = b;
    other.floors = a.floors;
    return a == other;
}

// The floors to make, and the ones at the edge of them where nothing may differ.
struct Window {
    std::set<std::size_t> made;
    std::set<Id> edge;
};

// Adds the floors a bay window runs through when one of them is made, since it stands on the lowest and cuts the walls of all.
void addBays(const Plan& plan, Window& window)
{
    for (bool grew = true; grew;) {
        grew = false;
        for (std::size_t i = 0; i < plan.floors.size(); ++i) {
            for (const BayWindow& bay : plan.floors[i].bayWindows) {
                const std::size_t top = bay.toFloor ? floorIndex(plan, *bay.toFloor).value_or(i) : i;
                const auto made = window.made.lower_bound(i);
                if (made == window.made.end() || *made > top) continue;
                for (std::size_t j = i; j <= top; ++j) {
                    if (!window.made.insert(j).second) continue;
                    window.edge.insert(plan.floors[j].id);
                    grew = true;
                }
            }
        }
    }
}

// The floors round every floor that differs.
Window windowOf(const Plan& was, const Plan& now)
{
    std::set<std::size_t> near;
    Window out;
    const std::size_t count = now.floors.size();
    for (std::size_t i = 0; i < count; ++i) {
        if (was.floors[i] == now.floors[i]) continue;
        for (std::size_t j = i >= kFloorsRound ? i - kFloorsRound : 0; j < std::min(count, i + kFloorsRound + 1); ++j) {
            out.made.insert(j);
            if (j + kFloorsRound != i && j != i + kFloorsRound) near.insert(j);
        }
    }
    for (const std::size_t i : out.made) {
        if (!near.count(i)) out.edge.insert(now.floors[i].id);
    }
    addBays(was, out);
    addBays(now, out);
    return out;
}

// Moves a stair that climbs through many floors to the first made floor it stands on, and ends it above the last one.
void keepFlights(Plan& plan, const Window& window)
{
    if (window.made.empty()) return;
    const std::size_t last = *window.made.rbegin();
    for (std::size_t i = 0; i < plan.floors.size(); ++i) {
        std::vector<Stair> staying;
        for (Stair& stair : plan.floors[i].stairs) {
            const std::optional<std::size_t> to = stair.toFloor && !stair.rise && !stair.down ? floorIndex(plan, *stair.toFloor) : std::nullopt;
            const auto first = window.made.lower_bound(i);
            if (!to || first == window.made.end() || *first >= *to) {
                staying.push_back(std::move(stair));
                continue;
            }
            if (*to > last + 1) stair.toFloor = plan.floors[last + 1].id;
            if (*first == i) staying.push_back(std::move(stair));
            else plan.floors[*first].stairs.push_back(std::move(stair));
        }
        plan.floors[i].stairs = std::move(staying);
    }
}

// A project with nothing on the floors outside the window. They keep their heights, so the others stay at theirs, and their
// voids, which open the floors above too.
Project cutTo(Project project, const Window& window)
{
    keepFlights(project.plan, window);
    for (std::size_t i = 0; i < project.plan.floors.size(); ++i) {
        if (window.made.count(i)) continue;
        const Floor& old = project.plan.floors[i];
        Floor empty;
        empty.id = old.id;
        empty.name = old.name;
        empty.ceilingHeight = old.ceilingHeight;
        empty.slabThickness = old.slabThickness;
        empty.voids = old.voids;
        project.plan.floors[i] = std::move(empty);
    }
    return project;
}

// A placed mesh of one of the two versions, with the material each of its slots shows.
struct Placed {
    const NativeInstance* instance = nullptr;
    const NativeMesh* mesh = nullptr;
    std::vector<std::string> keys;
    std::string look; // everything but the mesh and the place
};

// Everything a version places but its glass, and the glass.
struct Version {
    const livefloors::FloorsMade* made = nullptr;
    std::vector<Placed> parts;
    std::map<std::pair<Id, int>, Placed> leaves; // by opening and the number of the leaf in it
    const NativeInstance* glass = nullptr;
};

// Lists what a version places on the floors that were made. What stands on the emptied ones is not how the building has it.
Version versionOf(const livefloors::FloorsMade& made, const Plan& plan, const Window& window)
{
    std::set<Id> emptied;
    for (std::size_t i = 0; i < plan.floors.size(); ++i) {
        if (!window.made.count(i)) emptied.insert(plan.floors[i].id);
    }
    Version out;
    out.made = &made;
    const NativeScene& scene = made.scene;
    const SceneMaterials shown(scene);
    std::map<Id, int> leafOf;
    for (const NativeInstance& inst : scene.instances) {
        if (inst.mesh >= scene.meshes.size() || inst.group == "far" || inst.group == "exterior" || emptied.count(inst.floor)) continue;
        if (inst.kind == "glass" && inst.object.ends_with(nativeglass::kGlassWord)) {
            out.glass = &inst;
            continue;
        }
        Placed p;
        p.instance = &inst;
        p.mesh = &scene.meshes[inst.mesh];
        for (std::size_t s = 0; s < p.mesh->submeshes.size(); ++s) {
            const std::size_t at = shown.ofInstance(inst, *p.mesh, s);
            p.keys.push_back(at == SceneMaterials::kNone ? std::string() : scene.materials[at].key);
            p.look += p.keys.back() + "\n";
        }
        p.look += inst.group + "\n" + std::to_string(inst.minDistance) + " " + std::to_string(inst.maxDistance) + "\n";
        for (const std::string& tag : inst.tags) p.look += tag + "\n";
        for (const double v : inst.customData) p.look += std::to_string(v) + " ";
        if (inst.opening) out.leaves.emplace(std::pair(inst.opening->opening, leafOf[inst.opening->opening]++), std::move(p));
        else out.parts.push_back(std::move(p));
    }
    return out;
}

// A placement of the last full send.
struct SentPlace {
    const AssemblyComponent* component = nullptr;
    const AssemblyMesh* mesh = nullptr;
    AssemblyTransform at;
    NativeMatrix matrix{};
};

// Finds the placements of the last full send by the content of their mesh.
class Sent {
public:
    explicit Sent(const LiveBase& base)
    {
        std::map<std::string, const AssemblyMesh*> byId;
        for (const AssemblyMesh& mesh : base.meshes) byId.emplace(mesh.id, &mesh);
        for (const AssemblyComponent& c : base.components) {
            const bool leaf = c.kind == AssemblyComponentKind::Door || c.kind == AssemblyComponentKind::Window;
            const auto mesh = byId.find(leaf ? c.leafMesh : c.mesh);
            if (mesh == byId.end()) continue;
            std::vector<SentPlace>& list = (leaf ? leaves_ : places_)[mesh->second->hash];
            if (c.kind != AssemblyComponentKind::Instanced) {
                list.push_back({&c, mesh->second, c.transform, nativeMatrix(c.transform)});
                continue;
            }
            for (const AssemblyInstance& i : c.instances) list.push_back({&c, mesh->second, i.transform, nativeMatrix(i.transform)});
        }
        for (const AssemblyMesh& mesh : base.meshes) {
            if (mesh.asset.ends_with(nativeglass::kGlassWord) && places_.count(mesh.hash)) glass_ = &places_.at(mesh.hash).front();
        }
    }

    // Where a part was sent. Ends the change when it was not: then the floors came out unlike the whole building.
    const SentPlace& part(const Placed& p) const { return find(places_, p); }

    // Where a door leaf or window sash was sent.
    const SentPlace& leaf(const Placed& p) const { return find(leaves_, p); }

    // The building's glass, or null.
    const SentPlace* glass() const { return glass_; }

private:
    using Places = std::map<std::string, std::vector<SentPlace>>;

    const SentPlace& find(const Places& places, const Placed& p) const
    {
        const auto list = places.find(p.mesh->hash);
        if (list != places.end()) {
            for (const SentPlace& place : list->second) {
                if (samePlace(place.matrix, p.instance->transform) && (!p.instance->opening || place.component->opening == p.instance->opening->opening)) return place;
            }
        }
        throw Waits{std::string(kWaitsSent)};
    }

    Places places_;
    Places leaves_;
    const SentPlace* glass_ = nullptr;
};

// Says which material of the last full send, or of an earlier one, a material of the new version is.
class Looks {
public:
    Looks(const LiveBase& base, const NativeScene& before, const NativeScene& after, LiveFloors& out) : base_(base), out_(out)
    {
        for (const NativeMaterial& m : before.materials) before_.emplace(m.key, &m);
        for (const NativeMaterial& m : after.materials) after_.emplace(m.key, &m);
    }

    // The keys as the editor knows them. Ends the change for a material no send brought over.
    std::vector<std::string> named(const std::vector<std::string>& keys)
    {
        std::vector<std::string> out;
        for (const std::string& key : keys) out.push_back(key.empty() ? std::string() : one(key));
        return out;
    }

private:
    std::string one(const std::string& key)
    {
        const std::string name = fileKey(key);
        if (done_.count(key)) return name;
        const auto now = after_.find(key);
        if (now == after_.end()) throw Waits{std::string(kWaitsNew)};
        const NativeMaterial& material = *now->second;
        const auto look = material.library.empty() ? base_.paint.looks.end() : base_.paint.looks.find(material.library);
        const bool usable = look != base_.paint.looks.end() && sameFiles(look->second);
        if (!sentAs(name, material, usable)) {
            const nlohmann::ordered_json entry = usable ? entryFor(look->second, name) : nlohmann::ordered_json();
            if (!entry.is_object()) {
                throw Waits{"The material " + (material.library.empty() ? name : material.library) + " shows after the next build and sync."};
            }
            out_.looks.push_back({name, material.library, entry.dump(), look->second.tile, look->second.tile});
        }
        done_.insert(key);
        return name;
    }

    // Says whether the last send has the same material under the same key.
    bool sentAs(const std::string& name, const NativeMaterial& material, bool usable) const
    {
        if (!base_.materials.count(material.key) && !base_.materials.count(name)) return false;
        const auto was = before_.find(material.key);
        if (was != before_.end()) return was->second->hash == material.hash;
        const auto shown = base_.paint.shown.find(name);
        return usable && shown != base_.paint.shown.end() && shown->second == material.library;
    }

    const LiveBase& base_;
    LiveFloors& out_;
    std::map<std::string, const NativeMaterial*> before_;
    std::map<std::string, const NativeMaterial*> after_;
    std::set<std::string> done_;
};

// The new meshes of a change.
class Meshes {
public:
    explicit Meshes(LiveFloors& out) : out_(out) {}

    // Adds a mesh as an asset of its own, named after the one it stands in for and what it shows. Returns the asset's name.
    std::string add(const NativeMesh& mesh, const std::string& like, const std::vector<std::string>& keys, bool panes = false)
    {
        std::string content = mesh.hash;
        for (const std::string& key : keys) content += "\n" + key;
        // The engine side knows the building's glass by the end of its name.
        std::string stem = like;
        const bool glass = stem.ends_with(nativeglass::kGlassWord);
        if (glass) stem.resize(stem.size() - nativeglass::kGlassWord.size());
        const std::string name = stem + "_Live_" + sha1Hex(content).substr(0, 8) + (glass ? std::string(nativeglass::kGlassWord) : std::string());
        if (!names_.insert(name).second) return name;
        NativeInstance placed;
        placed.mesh = scene_.meshes.size();
        placed.object = name;
        placed.kind = "walls";
        placed.group = "shell";
        scene_.meshes.push_back(mesh);
        scene_.meshes.back().name = name;
        scene_.instances.push_back(std::move(placed));
        out_.meshes.push_back({name, mesh.hash, meshSlotNames(mesh), mesh.translucent, panes});
        return name;
    }

    // Writes the meshes with the bundle the editor's plugin builds them from, and takes out the files of earlier changes.
    void write(const fs::path& folder, const LiveBase& base)
    {
        if (scene_.meshes.empty()) return;
        scene_.building = base.contentPath.substr(base.contentPath.rfind('/') + 1);
        LinkBundleSettings settings;
        // A mesh shows several times sooner without Nanite, and the next send replaces it.
        settings.nanite = false;
        settings.contentRoot = base.contentPath;
        settings.lightmapUvs = std::any_of(scene_.meshes.begin(), scene_.meshes.end(), [](const NativeMesh& m) { return !m.translucent && m.uvs.size() > 1; });
        LinkBundleMade made = makeLinkBundle(scene_, folder, nullptr, {}, settings);
        if (!made.status.ok()) throw Waits{made.status.message};
        if (made.bundle.meshes.size() != scene_.meshes.size()) throw Waits{std::string(kWaitsSent)};
        // Meshes of equal content share a file and would share a name, but each is an asset of its own here.
        std::set<std::string> files;
        for (std::size_t i = 0; i < scene_.meshes.size(); ++i) {
            made.bundle.meshes[i].asset = scene_.meshes[i].name;
            files.insert(pathToUtf8(made.bundle.meshes[i].file.filename()));
        }
        std::error_code ec;
        for (fs::directory_iterator it(folder / pathFromUtf8(kLinkMeshesFolder), ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code removed;
            if (!files.count(pathToUtf8(it->path().filename()))) fs::remove(it->path(), removed);
        }
        const fs::path file = folder / pathFromUtf8("change" + std::string(kLinkBundleSuffix));
        if (const Status written = writeLinkBundle(file, made.bundle); !written.ok()) throw Waits{written.message};
        out_.bundle = file;
    }

private:
    LiveFloors& out_;
    NativeScene scene_;
    std::set<std::string> names_;
};

// What differs between the floors as they were sent and as they are now.
class Difference {
public:
    Difference(const LiveBase& base, const Window& window, const Version& before, const Version& after)
        : base_(base), window_(window), before_(before), after_(after), sent_(base), looks_(base, before.made->scene, after.made->scene, out.floors), meshes_(out.floors)
    {
    }

    LiveChange out;

    // Works out all of it. outFolder is the last send's, where its meshes are.
    void run(const fs::path& outFolder)
    {
        parts();
        leaves();
        glass(outFolder);
    }

    // Writes the new meshes.
    void write(const fs::path& folder) { meshes_.write(folder, base_); }

private:
    // Nothing at the edge of the window may differ, since what lies beyond it was not made.
    void inside(const Placed& p) const
    {
        if (window_.edge.count(p.instance->floor)) throw Waits{std::string(kWaitsSpread)};
    }

    // Compares everything that stands still.
    void parts()
    {
        std::multimap<std::string, const Placed*> old;
        for (const Placed& p : before_.parts) old.emplace(p.mesh->hash + "\n" + p.look, &p);
        std::vector<const Placed*> added;
        for (const Placed& p : after_.parts) {
            const auto [first, last] = old.equal_range(p.mesh->hash + "\n" + p.look);
            const auto same = std::find_if(first, last, [&](const auto& o) { return samePlace(o.second->instance->transform, p.instance->transform); });
            if (same == last) added.push_back(&p);
            else old.erase(same);
        }
        std::vector<const Placed*> gone;
        for (const auto& [key, p] : old) gone.push_back(p);
        for (const Placed* p : gone) inside(*p);
        for (const Placed* p : added) inside(*p);

        // A mesh of the same name in both versions is one part that changed.
        std::vector<const Placed*> fresh;
        for (const Placed* p : added) {
            const auto was = std::find_if(gone.begin(), gone.end(), [&](const Placed* g) {
                return g->mesh->name == p->mesh->name && g->instance->group == p->instance->group &&
                       sent_.part(*g).component->kind == AssemblyComponentKind::Mesh;
            });
            if (was == gone.end()) {
                fresh.push_back(p);
                continue;
            }
            swap(**was, *p);
            gone.erase(was);
        }
        for (const Placed* p : gone) {
            const SentPlace& place = sent_.part(*p);
            out.parts.push_back({place.mesh->asset, place.at, std::nullopt});
        }
        for (const Placed* p : fresh) add(*p);
    }

    // Changes one part: its mesh, its place, its materials or all of them.
    void swap(const Placed& was, const Placed& now)
    {
        const SentPlace& place = sent_.part(was);
        LiveSwap s;
        s.mesh = place.mesh->asset;
        s.wasSlots = place.mesh->slotNames;
        s.from = place.at;
        s.to = samePlace(was.instance->transform, now.instance->transform) ? place.at : transformOf(now.instance->transform);
        s.keys = looks_.named(now.keys);
        if (was.mesh->hash != now.mesh->hash) {
            s.made = meshes_.add(*now.mesh, place.mesh->asset, s.keys);
        } else {
            for (std::size_t i = 0; i < s.keys.size() && i < was.keys.size(); ++i) {
                if (now.keys[i] == was.keys[i]) s.keys[i].clear();
            }
        }
        out.floors.swaps.push_back(std::move(s));
    }

    // Puts one more part in: a copy of one that was sent, or a new mesh drawn like one that was sent.
    void add(const Placed& p)
    {
        const Placed* like = nullptr;
        for (const Placed& other : before_.parts) {
            if (other.mesh->hash == p.mesh->hash && other.look == p.look) like = &other;
        }
        if (like) {
            out.copies.push_back({sent_.part(*like).mesh->asset, sent_.part(*like).at, transformOf(p.instance->transform)});
            return;
        }
        if (p.instance->library || p.instance->kind == "kit") throw Waits{std::string(kWaitsNew)};
        for (const Placed& other : before_.parts) {
            const NativeInstance& a = *other.instance;
            const NativeInstance& b = *p.instance;
            if (!a.library && a.kind == b.kind && a.group == b.group && a.tags == b.tags && a.customData == b.customData) like = &other;
        }
        // The first part of its kind borrows from another plain part of the same group and brings its own tags.
        for (const Placed& other : before_.parts) {
            const NativeInstance& a = *other.instance;
            const NativeInstance& b = *p.instance;
            if (like) break;
            if (!a.library && a.kind != "kit" && a.group == b.group && a.minDistance == b.minDistance && a.maxDistance == b.maxDistance &&
                a.customData == b.customData) like = &other;
        }
        if (!like) throw Waits{std::string(kWaitsNew)};
        const SentPlace& place = sent_.part(*like);
        LiveAdded a;
        if (like->instance->tags != p.instance->tags) {
            a.likeTags = place.component->tags;
            a.tags = p.instance->tags;
        }
        a.likeMesh = place.mesh->asset;
        a.like = place.at;
        a.to = transformOf(p.instance->transform);
        a.keys = looks_.named(p.keys);
        a.made = meshes_.add(*p.mesh, fileKey(p.mesh->name), a.keys);
        a.name = "Live_" + a.made.substr(a.made.rfind('_') + 1) + "_" + std::to_string(out.floors.added.size());
        out.floors.added.push_back(std::move(a));
    }

    // The mesh the editor shows for a closed door or window: the leaf without its glass, or the leaf itself.
    const NativeMesh& stillOf(const Version& version, const Placed& p) const
    {
        const auto still = version.made->openings.stillOf.find(p.instance->mesh);
        return still == version.made->openings.stillOf.end() ? *p.mesh : version.made->scene.meshes[still->second];
    }

    // The material of each slot of a still leaf.
    std::vector<std::string> stillKeys(const NativeMesh& still, const Placed& p) const
    {
        std::vector<std::string> keys;
        for (const NativeSubmesh& sub : still.submeshes) {
            std::string key;
            for (std::size_t s = 0; s < p.mesh->submeshes.size(); ++s) {
                if (p.mesh->submeshes[s].slot == sub.slot) key = p.keys[s];
            }
            keys.push_back(std::move(key));
        }
        return keys;
    }

    // Compares the door leaves and window sashes that swing.
    void leaves()
    {
        for (const auto& [id, was] : before_.leaves) {
            if (after_.leaves.count(id)) continue;
            inside(was);
            const SentPlace& place = sent_.leaf(was);
            LiveLeaf leaf;
            leaf.name = place.component->name;
            leaf.from = place.at;
            out.floors.leaves.push_back(std::move(leaf));
        }
        for (const auto& [id, now] : after_.leaves) {
            const auto was = before_.leaves.find(id);
            const bool known = was != before_.leaves.end();
            const bool sameMesh = known && was->second.mesh->hash == now.mesh->hash && was->second.keys == now.keys;
            if (sameMesh && samePlace(was->second.instance->transform, now.instance->transform)) continue;
            inside(now);
            LiveLeaf leaf;
            leaf.to = transformOf(now.instance->transform);
            leaf.glassOnly = after_.made->openings.glassOnly.count(now.instance->mesh) > 0;
            if (known) {
                const SentPlace& place = sent_.leaf(was->second);
                leaf.name = place.component->name;
                leaf.from = place.at;
                if (!sameMesh) make(leaf, now, place.mesh->asset);
                out.floors.leaves.push_back(std::move(leaf));
                continue;
            }
            // A new one is made like one that was sent: of the same mesh if there is one, else with the same kind of look.
            const Placed* like = nullptr;
            bool same = false;
            for (const auto& [other, p] : before_.leaves) {
                const bool equal = p.mesh->hash == now.mesh->hash && p.keys == now.keys;
                if (same && !equal) continue;
                if (!equal && (p.instance->library.has_value() != now.instance->library.has_value() ||
                               (before_.made->openings.glassOnly.count(p.instance->mesh) > 0) != leaf.glassOnly)) continue;
                like = &p;
                same = equal;
            }
            if (!like || (!same && now.instance->library)) throw Waits{std::string(kWaitsNew)};
            const SentPlace& place = sent_.leaf(*like);
            leaf.name = (now.instance->opening->door ? "Door_" : "Window_") + id.first + (id.second ? "_" + std::to_string(id.second + 1) : std::string());
            leaf.like = place.component->name;
            if (!same) make(leaf, now, place.mesh->asset);
            out.floors.leaves.push_back(std::move(leaf));
        }
    }

    // Gives a leaf a new mesh.
    void make(LiveLeaf& leaf, const Placed& now, const std::string& like)
    {
        if (now.instance->library) throw Waits{std::string(kWaitsNew)};
        const NativeMesh& still = stillOf(after_, now);
        leaf.keys = looks_.named(stillKeys(still, now));
        leaf.made = meshes_.add(still, like, leaf.keys);
    }

    // Puts the changed panes into the building's one glass mesh.
    void glass(const fs::path& outFolder)
    {
        const auto meshOf = [](const Version& v) { return v.glass ? &v.made->scene.meshes[v.glass->mesh] : nullptr; };
        const NativeMesh* was = meshOf(before_);
        const NativeMesh* now = meshOf(after_);
        if (!was && !now) return;
        const SentPlace* place = sent_.glass();
        if (!place) throw Waits{std::string(kWaitsNew)};
        const fs::path file = outFolder / pathFromUtf8(kLinkMeshesFolder) / (place->mesh->hash + ".glb");
        if (was && now && was->hash == now->hash && keysOf(after_) == keysOf(before_)) return;
        GlbRead read = readGlb(file);
        if (!read.status.ok() || read.scene.meshes.size() != 1) throw Waits{std::string(kWaitsSent)};
        NativeMesh whole = std::move(read.scene.meshes.front());
        nativeglass::GlassSwap swapped = nativeglass::swapGlass(whole, was, now);
        if (!swapped.changed) return;
        if (!swapped.mesh) throw Waits{std::string(kWaitsSent)};
        // Only the panes of the changed slots go over when they can, since the whole glass takes the editor seconds to make.
        const bool few = !swapped.slots.empty();
        LiveSwap s;
        s.mesh = place->mesh->asset;
        s.wasSlots = place->mesh->slotNames;
        s.from = place->at;
        s.to = place->at;
        if (few) {
            for (const std::string& slot : swapped.slots) {
                if (std::find(s.wasSlots.begin(), s.wasSlots.end(), slot) != s.wasSlots.end()) s.hidden.push_back(slot);
            }
            if (!swapped.part) {
                out.floors.swaps.push_back(std::move(s));
                return;
            }
        }
        NativeMesh& mesh = few ? *swapped.part : *swapped.mesh;
        mesh.translucent = true;
        if (mesh.indices.empty()) throw Waits{std::string(kWaitsNew)};
        // A slot of a floor that was not made keeps what it shows.
        std::map<std::string, std::string> keyOf;
        if (now) {
            const std::vector<std::string> raw = keysOf(after_);
            for (std::size_t s = 0; s < now->submeshes.size(); ++s) keyOf[now->submeshes[s].slot] = raw[s];
        }
        std::vector<std::string> shown;
        for (const NativeSubmesh& sub : mesh.submeshes) shown.push_back(keyOf.count(sub.slot) ? keyOf[sub.slot] : std::string());
        s.keys = looks_.named(shown);
        s.made = meshes_.add(mesh, place->mesh->asset, s.keys, true);
        out.floors.swaps.push_back(std::move(s));
    }

    // The material of each slot of a version's glass.
    static std::vector<std::string> keysOf(const Version& version)
    {
        std::vector<std::string> keys;
        if (!version.glass) return keys;
        const NativeScene& scene = version.made->scene;
        const SceneMaterials shown(scene);
        const NativeMesh& mesh = scene.meshes[version.glass->mesh];
        for (std::size_t s = 0; s < mesh.submeshes.size(); ++s) {
            const std::size_t at = shown.ofInstance(*version.glass, mesh, s);
            keys.push_back(at == SceneMaterials::kNone ? std::string() : scene.materials[at].key);
        }
        return keys;
    }

    const LiveBase& base_;
    const Window& window_;
    const Version& before_;
    const Version& after_;
    Sent sent_;
    Looks looks_;
    Meshes meshes_;
};

// What was worked out for the last live changes of a building, so the next one starts from it.
struct Kept {
    fs::path folder;
    std::string job;
    std::string options;
    std::shared_ptr<const livefloors::WholeNames> names;
    std::set<std::size_t> window;
    std::shared_ptr<const livefloors::FloorsMade> before;
    std::optional<Project> now; // what the change below was made for
    LiveChange change;
    std::string waits;
};

// The choices of a link and a project that decide how the meshes are made, as text.
std::string optionsText(const ExportRequest& request)
{
    const ExportShaping& s = request.settings.shaping;
    std::string out;
    for (const bool b : {request.kit, s.mergeParts, s.nanite}) out += b ? '1' : '0';
    return out + (request.library ? pathToUtf8(request.library->root) : std::string());
}

// Only one live change is worked out at a time, and what the last one made is kept.
std::mutex g_lock;
Kept g_kept;

// The export a send of the sent building makes, or nothing when its options cannot be read.
std::optional<ExportRequest> requestOf(const fs::path& projectFolder, std::string_view linkId, const LibraryPaths& library, const Project& project)
{
    const EngineLink* link = findEngineLink(linkId);
    const ExportOptionsRead options = readExportOptions(projectFolder);
    if (!link || !options.status.ok()) return std::nullopt;
    ExportRequest request;
    request.projectFolder = projectFolder;
    request.library = library;
    applyLinkOptions(request, *link, engineLinkOptions(options.options, std::string(linkId)), options.options.shared);
    ExportShaping shaping = request.settings.shaping;
    applyProjectQualityTarget(shaping, project.settings);
    if (shaping.atlas || shaping.trimSheet || shaping.bakeWear || shaping.splitInterior || shaping.exteriorOnly || shaping.shellOnly ||
        setsFloorsApart(shaping, project.plan.floors.size())) {
        throw Waits{std::string(kWaitsExport)};
    }
    return request;
}

// What was kept for this send, emptied when it was for another one. Call it with the lock held.
Kept& keptFor(const LiveBase& base, const fs::path& folder, const ExportRequest& request)
{
    const std::string choices = optionsText(request);
    if (g_kept.folder != folder || g_kept.job != base.jobId || g_kept.options != choices) {
        g_kept = Kept{};
        g_kept.folder = folder;
        g_kept.job = base.jobId;
        g_kept.options = choices;
    }
    return g_kept;
}

// Makes both versions of the floors and compares them. Throws Waits for what cannot go live.
LiveChange floorsChange(const LiveBase& base, const fs::path& liveFolder, const Project& sent, const Project& now, const Window& window,
                        ExportRequest request, Kept& kept, std::stop_token stop)
{
    if (!kept.names) kept.names = std::make_shared<livefloors::WholeNames>(livefloors::wholeNames(sent, request.library));
    livefloors::FloorsRequest ask;
    ask.names = kept.names.get();
    const fs::path folder = liveFolder / pathFromUtf8(kFloorsFolder);
    for (const AssemblyMesh& mesh : base.meshes) {
        if (!mesh.asset.ends_with(nativeglass::kGlassWord) || !mesh.translucent) continue;
        ask.glass = nativeglass::keptGlassFrame(buildFolder(request.projectFolder) / pathFromUtf8(kExportWorkFolder) / "kept" / "glass_frame.bin", mesh.hash);
        if (ask.glass) break;
    }
    const auto make = [&](const Project& project, const char* name) {
        livefloors::FloorsRequest one = ask;
        one.send = request;
        one.send.project = cutTo(project, window);
        one.work = folder / name;
        return livefloors::makeFloors(one, stop);
    };
    std::future<livefloors::FloorsMade> before;
    if (!kept.before || kept.window != window.made) {
        kept.before.reset();
        before = std::async(std::launch::async, [&] { return make(bare(sent, base.plan), "sent"); });
    }
    const livefloors::FloorsMade after = make(now, "now");
    if (before.valid()) {
        kept.before = std::make_shared<livefloors::FloorsMade>(before.get());
        kept.window = window.made;
    }
    if (stop.stop_requested()) {
        kept.before.reset(); // it may be half made
        throw Waits{};
    }
    if (!kept.before->status.ok()) {
        kept.before.reset();
        throw Waits{std::string(kWaitsSent)};
    }
    if (!after.status.ok()) throw Waits{std::string(kWaitsProblem)};
    if (!std::includes(kept.before->problems.begin(), kept.before->problems.end(), after.problems.begin(), after.problems.end())) throw Waits{std::string(kWaitsProblem)};
    if (kept.before->kit != after.kit) throw Waits{std::string(kWaitsSent)};

    const Version was = versionOf(*kept.before, sent.plan, window);
    const Version is = versionOf(after, now.plan, window);
    if ((was.glass || is.glass) && !ask.glass) throw Waits{std::string(kWaitsSent)};
    Difference difference(base, window, was, is);
    difference.run(liveFolder.parent_path() / pathFromUtf8(kLinkOutputFolder));
    difference.write(folder);
    return std::move(difference.out);
}

// Adds the parts of one change to another.
void join(LiveChange& change, const LiveChange& floors)
{
    change.parts.insert(change.parts.end(), floors.parts.begin(), floors.parts.end());
    change.copies.insert(change.copies.end(), floors.copies.begin(), floors.copies.end());
    change.floors = floors.floors;
    change.floors.moved = static_cast<int>(floors.parts.size());
    change.floors.copied = static_cast<int>(floors.copies.size());
}

}

// Works out the names of the whole building, which the first change of a wall would wait for. What keeps a change from going
// live is said when there is one.
void warmLiveFloors(const LiveBase& base, const fs::path& projectFolder, std::string_view linkId, const Project& project, const LibraryPaths& library)
{
    const SettingsRead settings = settingsFromJson(Json::parse(base.settings, nullptr, false));
    if (!settings.status.ok()) return;
    Project sent{settings.settings, base.plan};
    sent.settings.exportMode = project.settings.exportMode;
    try {
        const std::optional<ExportRequest> request = requestOf(projectFolder, linkId, library, project);
        if (!request) return;
        const std::lock_guard<std::mutex> guard(g_lock);
        Kept& kept = keptFor(base, linkFolder(projectFolder, linkId) / pathFromUtf8(kLiveFolder), *request);
        if (!kept.names) kept.names = std::make_shared<livefloors::WholeNames>(livefloors::wholeNames(sent, request->library));
    } catch (const Waits&) {
    } catch (const std::exception&) {
    }
}

// One change is worked out at a time. What the last one made is kept, so moving a chair after a wall costs nothing extra.
void liveFloors(const LiveBase& base, const fs::path& projectFolder, std::string_view linkId, const Project& project,
                const std::optional<LibraryPaths>& library, LiveChange& change, std::stop_token stop)
{
    const SettingsRead settings = settingsFromJson(Json::parse(base.settings, nullptr, false));
    if (!settings.status.ok()) return;
    Project sent{settings.settings, base.plan};
    sent.settings.exportMode = project.settings.exportMode;
    try {
        const std::optional<Project> unpainted = withoutShownPaint(base, sent, project, change);
        if (!unpainted) throw Waits{std::string(kWaitsSent)};
        if (unpainted->plan.floors.size() != base.plan.floors.size()) throw Waits{std::string(kWaitsElsewhere)};
        const Project was = bare(sent, base.plan);
        Project now = bare(*unpainted, base.plan);
        // The sent settings went through a file, the ones of the app did not.
        if (settingsToJson(was.settings) == settingsToJson(now.settings)) now.settings = was.settings;
        if (was == now) return;
        change.needsBuild = true;
        change.onlyFar = false;
        if (plainSettings(was.settings) != plainSettings(now.settings)) throw Waits{std::string(kWaitsSettings)};
        if (was.plan.ruin || now.plan.ruin || !sameFrame(was.plan, now.plan)) throw Waits{std::string(kWaitsElsewhere)};
        if (picksMaterials(project.settings.variation)) throw Waits{std::string(kWaitsPicked)};
        if (!library) throw Waits{std::string(kWaitsLibrary)};

        const std::optional<ExportRequest> asked = requestOf(projectFolder, linkId, *library, project);
        if (!asked) return;
        const ExportRequest& request = *asked;

        Window window = windowOf(was.plan, now.plan);
        // Another default material may show on any floor.
        if (!(was.settings.materials == now.settings.materials)) {
            window.edge.clear();
            for (std::size_t i = 0; i < now.plan.floors.size(); ++i) window.made.insert(i);
        }
        if (window.made.size() > kMostFloors) throw Waits{std::string(kWaitsMany)};

        const std::lock_guard<std::mutex> guard(g_lock);
        const fs::path folder = linkFolder(projectFolder, linkId) / pathFromUtf8(kLiveFolder);
        Kept& kept = keptFor(base, folder, request);
        std::error_code ec;
        const bool there = kept.now && *kept.now == now && (kept.change.floors.bundle.empty() || fs::is_regular_file(kept.change.floors.bundle, ec));
        if (!there) {
            kept.now.reset();
            kept.waits.clear();
            kept.change = {};
            try {
                kept.change = floorsChange(base, folder, sent, now, window, request, kept, stop);
            } catch (const Waits& waits) {
                if (waits.why.empty()) return;
                kept.waits = waits.why;
            }
            kept.now = now;
        }
        if (!kept.waits.empty()) throw Waits{kept.waits};
        join(change, kept.change);
        // With the building's own change shown, a build is left for the far version unless an item or a light waits too.
        Plan furnished = base.plan;
        for (std::size_t i = 0; i < furnished.floors.size(); ++i) {
            furnished.floors[i].items = project.plan.floors[i].items;
            furnished.floors[i].lights = project.plan.floors[i].lights;
        }
        change.onlyFar = !liveChange(base, furnished).needsBuild;
    } catch (const Waits& waits) {
        change.waits = waits.why;
    } catch (const std::exception&) {
        change.waits = std::string(kWaitsSent);
    }
}

}
