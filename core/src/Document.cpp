#include "plynth/core/Document.h"

#include "plynth/core/ExportGroups.h"
#include "plynth/core/ProjectFiles.h"

#include <system_error>
#include <utility>
#include <vector>

namespace plynth {

namespace fs = std::filesystem;

namespace {

// Makes a folder path absolute and tidy, without a trailing separator.
fs::path normalizeFolder(const fs::path& folder)
{
    std::error_code ec;
    fs::path result = fs::absolute(folder, ec);
    if (ec) result = folder;
    result = result.lexically_normal();
    if (!result.has_filename() && result.has_parent_path() && result != result.root_path()) result = result.parent_path();
    return result;
}

// Copies the export options to the folder of a Save As and sets copy to the new file. An options entry already
// there is refused, so no project takes over the edits of another.
Status copyExportOptions(const fs::path& from, const fs::path& to, fs::path& copy)
{
    const fs::path name = pathFromUtf8(kExportOptionsFileName);
    const fs::path target = to / name;
    std::error_code ec;
    const fs::file_status there = fs::symlink_status(target, ec);
    if (fs::exists(there)) {
        return fail(ErrorCode::AlreadyExists, "The folder " + pathToUtf8(to) + " already has an " +
                                                  std::string(kExportOptionsFileName) + ". Remove it or choose another folder.");
    }
    if (there.type() != fs::file_type::not_found) {
        return fail(ErrorCode::CannotRead, "The folder " + pathToUtf8(to) + " could not be read.");
    }
    // Without a folder of its own the bare file name would be looked up in the working folder.
    if (from.empty()) return {};
    const fs::path source = from / name;
    if (fs::status(source, ec).type() == fs::file_type::not_found) return {};
    fs::create_directories(to, ec);
    fs::copy_file(source, target, fs::copy_options::none, ec);
    if (ec) return fail(ErrorCode::CannotWrite, "The export options could not be copied to " + pathToUtf8(target) + ".");
    copy = target;
    return {};
}

// The refusal sent while the document is read only.
Status readOnlyStatus(const std::string& reason)
{
    return fail(ErrorCode::Locked, reason.empty() ? std::string("The project is read only.") : reason);
}

// Which content flags say how two versions of one floor differ. Every member of a floor maps to a flag; the floor is
// then compared whole, with the mapped members made equal, and anything left that still differs is a member without a
// flag, which counts as every part of the content. A member added to Floor later is therefore never missed.
unsigned floorDifference(const Floor& a, const Floor& b)
{
    unsigned flags = 0;
    if (a.id != b.id || a.name != b.name || a.ceilingHeight != b.ceilingHeight || a.slabThickness != b.slabThickness) flags |= Change::Floors;
    if (a.image != b.image || a.imageOffset != b.imageOffset) flags |= Change::FloorImage;
    if (a.stairs != b.stairs) flags |= Change::Stairs;
    if (a.points != b.points) flags |= Change::Points;
    if (a.walls != b.walls) flags |= Change::Walls;
    if (a.rooms != b.rooms) flags |= Change::Rooms;
    if (a.openings != b.openings) flags |= Change::Openings;
    if (a.items != b.items) flags |= Change::Items;
    if (a.lights != b.lights || a.lightStrips != b.lightStrips) flags |= Change::Lights;
    if (a.decks != b.decks || a.railings != b.railings || a.canopies != b.canopies) flags |= Change::Outdoor;
    if (a.dormers != b.dormers) flags |= Change::Roofs;

    Floor rest = a;
    rest.id = b.id;
    rest.name = b.name;
    rest.ceilingHeight = b.ceilingHeight;
    rest.slabThickness = b.slabThickness;
    rest.image = b.image;
    rest.imageOffset = b.imageOffset;
    rest.stairs = b.stairs;
    rest.points = b.points;
    rest.walls = b.walls;
    rest.rooms = b.rooms;
    rest.openings = b.openings;
    rest.items = b.items;
    rest.lights = b.lights;
    rest.lightStrips = b.lightStrips;
    rest.decks = b.decks;
    rest.railings = b.railings;
    rest.canopies = b.canopies;
    rest.dormers = b.dormers;
    if (rest != b) flags |= Change::Content;
    return flags;
}

// Compares two projects and returns the Change flags of what differs. onlyFloor receives the id of the one
// floor that changed, or stays empty when several floors or none changed.
unsigned projectDifference(const Project& before, const Project& after, Id& onlyFloor)
{
    unsigned flags = 0;
    if (before.settings != after.settings) flags |= Change::Settings;
    if (before.plan.scale != after.plan.scale) flags |= Change::Scale;
    if (before.plan.roof != after.plan.roof || before.plan.roofSections != after.plan.roofSections ||
        before.plan.ruin != after.plan.ruin) {
        flags |= Change::Roofs;
    }
    if (before.plan.site != after.plan.site || before.plan.foundation != after.plan.foundation) flags |= Change::Outdoor;
    if (before.plan.stairCores != after.plan.stairCores) flags |= Change::Stairs;
    if (before.plan.groundFloor != after.plan.groundFloor) flags |= Change::Floors;
    {
        Plan rest = before.plan;
        rest.scale = after.plan.scale;
        rest.floors = after.plan.floors;
        rest.roof = after.plan.roof;
        rest.roofSections = after.plan.roofSections;
        rest.ruin = after.plan.ruin;
        rest.site = after.plan.site;
        rest.foundation = after.plan.foundation;
        rest.stairCores = after.plan.stairCores;
        rest.groundFloor = after.plan.groundFloor;
        if (rest != after.plan) flags |= Change::Content;
    }

    const auto& a = before.plan.floors;
    const auto& b = after.plan.floors;
    bool sameFloors = a.size() == b.size();
    for (std::size_t i = 0; sameFloors && i < a.size(); ++i) {
        sameFloors = a[i].id == b[i].id && a[i].name == b[i].name && a[i].ceilingHeight == b[i].ceilingHeight &&
                     a[i].slabThickness == b[i].slabThickness;
    }
    if (!sameFloors) flags |= Change::Floors;

    const Floor none;
    int changedFloors = 0;
    Id changedId;
    for (const Floor& old : a) {
        const Floor* now = findFloor(after.plan, old.id);
        const unsigned diff = floorDifference(old, now ? *now : none);
        if (diff != 0 || !now) {
            flags |= diff;
            ++changedFloors;
            changedId = old.id;
        }
    }
    for (const Floor& added : b) {
        if (findFloor(before.plan, added.id)) continue;
        flags |= floorDifference(none, added);
        ++changedFloors;
        changedId = added.id;
    }
    if (changedFloors == 1 && sameFloors) onlyFloor = changedId;
    return flags;
}

// The image paths of every floor, in order.
std::vector<std::optional<std::string>> imagePaths(const Plan& plan)
{
    std::vector<std::optional<std::string>> images;
    for (const Floor& f : plan.floors) images.push_back(f.image);
    return images;
}

}

Document::Document() : project_(makeNewProject()) {}

const Project& Document::project() const
{
    return project_;
}

const Plan& Document::plan() const
{
    return project_.plan;
}

const fs::path& Document::folder() const
{
    return folder_;
}

bool Document::hasFolder() const
{
    return !folder_.empty();
}

// Swaps in another project and folder and forgets the undo history.
void Document::replace(Project project, fs::path folder, bool modified)
{
    project_ = std::move(project);
    folder_ = folder.empty() ? fs::path{} : normalizeFolder(folder);
    history_.clear();
    if (modified) history_.markNeverSaved();
    ++editCount_;
    autosavedEditCount_ = editCount_;
    autosaveWritten_ = false;
    readOnly_ = false;
    readOnlyReason_.clear();
    notify({Change::Everything, {}});
}

// Reads the project files again and takes them as the saved state when they differ from memory.
Status Document::reload()
{
    if (!hasFolder()) return fail(ErrorCode::InvalidValue, "This project has no folder yet, so there is nothing to reload.");
    ProjectLoad loaded = loadProject(folder_);
    if (!loaded.status.ok()) return loaded.status;
    if (loaded.project == project_) return {};

    DocumentEvent event;
    unsigned changes = projectDifference(project_, loaded.project, event.floorId);
    if (changes == 0) changes = Change::Content;
    event.changes = changes | Change::History;
    project_ = std::move(loaded.project);
    history_.clear();
    ++editCount_;
    notify(event);
    return {};
}

// Blocks or allows edits, for the edit lock.
void Document::setReadOnly(bool readOnly, std::string reason)
{
    readOnlyReason_ = readOnly ? std::move(reason) : std::string();
    if (readOnly == readOnly_) return;
    readOnly_ = readOnly;
    notify({Change::ReadOnly, {}});
}

// Says whether edits are blocked.
bool Document::isReadOnly() const
{
    return readOnly_;
}

// Opens a project folder and replaces the document with it.
Status Document::open(const fs::path& folder)
{
    ProjectLoad loaded = loadProject(folder);
    if (!loaded.status.ok()) return loaded.status;
    replace(std::move(loaded.project), folder, false);
    return {};
}

// Runs a command through the undo history and tells listeners.
Status Document::execute(std::unique_ptr<Command> command)
{
    if (readOnly_) return readOnlyStatus(readOnlyReason_);
    if (Status s = history_.push(std::move(command), project_); !s.ok()) return s;
    // After a merge the new command is gone, but the one it merged into is the last one and is on the same thing.
    const Command* last = history_.nextUndo();
    DocumentEvent event;
    event.changes = last->changes() | Change::History;
    event.floorId = last->floorId();
    ++editCount_;
    notify(event);
    return {};
}

bool Document::canUndo() const
{
    return !readOnly_ && history_.canUndo();
}

bool Document::canRedo() const
{
    return !readOnly_ && history_.canRedo();
}

// The name of the command undo would run.
std::string Document::undoName() const
{
    const Command* c = history_.nextUndo();
    return c ? c->name() : std::string();
}

// The name of the command redo would run.
std::string Document::redoName() const
{
    const Command* c = history_.nextRedo();
    return c ? c->name() : std::string();
}

// Undoes the last command and tells listeners.
void Document::undo()
{
    if (readOnly_) return;
    const Command* c = history_.nextUndo();
    if (!c) return;
    DocumentEvent event;
    event.changes = c->changes() | Change::History;
    event.floorId = c->floorId();
    history_.undo(project_);
    ++editCount_;
    notify(event);
}

// Forgets the last command without undoing it and tells listeners.
bool Document::dropLastUndo()
{
    if (readOnly_ || !history_.dropLast()) return false;
    ++editCount_;
    notify({Change::History, {}});
    return true;
}

// Applies the next undone command again and tells listeners.
Status Document::redo()
{
    if (readOnly_) return readOnlyStatus(readOnlyReason_);
    const Command* c = history_.nextRedo();
    if (!c) return {};
    DocumentEvent event;
    event.changes = c->changes() | Change::History;
    event.floorId = c->floorId();
    Status s = history_.redo(project_);
    if (!s.ok()) {
        notify({Change::History, {}});
        return s;
    }
    ++editCount_;
    notify(event);
    return s;
}

// Says whether there are unsaved changes.
bool Document::isModified() const
{
    return !history_.isAtSaved();
}

// Saves to the current folder and removes the autosave.
Status Document::save(SaveReport* report)
{
    if (readOnly_) return readOnlyStatus(readOnlyReason_);
    if (!hasFolder()) return fail(ErrorCode::InvalidValue, "This project has no folder yet. Use Save as.");
    const auto before = imagePaths(project_.plan);
    if (Status s = saveProject(project_, folder_, folder_, report); !s.ok()) return s;
    history_.markSaved();
    removeAutosave(folder_);
    autosaveWritten_ = false;
    DocumentEvent event;
    event.changes = Change::History;
    if (imagePaths(project_.plan) != before) event.changes |= Change::FloorImage;
    notify(event);
    return {};
}

// Saves to another folder and makes it the document's folder.
Status Document::saveAs(const fs::path& folder, SaveReport* report)
{
    if (readOnly_) return readOnlyStatus(readOnlyReason_);
    const fs::path target = normalizeFolder(folder);
    std::error_code ec;
    if (hasFolder() && fs::equivalent(target, folder_, ec)) return save(report);
    if (isProjectFolder(target)) {
        return fail(ErrorCode::AlreadyExists, "The folder " + pathToUtf8(target) + " already holds a project.");
    }
    const bool newFolder = fs::symlink_status(target, ec).type() == fs::file_type::not_found;
    fs::path optionsCopy;
    if (Status s = copyExportOptions(folder_, target, optionsCopy); !s.ok()) {
        if (newFolder) fs::remove(target, ec);
        return s;
    }
    Project copy = project_;
    if (Status s = createProject(copy, target, folder_); !s.ok()) {
        if (!optionsCopy.empty()) fs::remove(optionsCopy, ec);
        if (newFolder) fs::remove(target, ec); // only goes when it is empty
        return s;
    }

    DocumentEvent event;
    event.changes = Change::History | Change::Folder;
    if (imagePaths(copy.plan) != imagePaths(project_.plan)) event.changes |= Change::FloorImage;
    project_ = std::move(copy);
    folder_ = target;
    history_.markSaved();
    removeAutosave(folder_);
    autosaveWritten_ = false;
    ++editCount_;
    autosavedEditCount_ = editCount_;
    notify(event);
    return {};
}

// Says whether the last autosave lacks some changes.
bool Document::needsAutosave() const
{
    if (!hasFolder() || editCount_ == autosavedEditCount_) return false;
    return isModified() || autosaveWritten_;
}

// Writes the autosave, or removes a stale one when the document is back at its saved state.
Status Document::autosave()
{
    if (readOnly_ || !needsAutosave()) return {};
    if (!isModified()) {
        Status s = removeAutosave(folder_);
        if (s.ok()) {
            autosaveWritten_ = false;
            autosavedEditCount_ = editCount_;
        }
        return s;
    }
    Status s = writeAutosave(project_, folder_);
    if (s.ok()) {
        autosaveWritten_ = true;
        autosavedEditCount_ = editCount_;
    }
    return s;
}

// Removes the autosave.
Status Document::discardAutosave()
{
    if (!hasFolder()) return {};
    autosaveWritten_ = false;
    return removeAutosave(folder_);
}

// Adds a listener.
int Document::subscribe(DocumentListener listener)
{
    const int id = nextListenerId_++;
    listeners_[id] = std::move(listener);
    return id;
}

// Removes a listener.
void Document::unsubscribe(int listenerId)
{
    listeners_.erase(listenerId);
}

// Calls every listener with the event.
void Document::notify(const DocumentEvent& event)
{
    const auto listeners = listeners_;
    for (const auto& entry : listeners) {
        if (entry.second) entry.second(event);
    }
}

}
