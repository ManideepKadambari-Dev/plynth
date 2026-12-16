#pragma once

#include "Command.h"
#include "CommandStack.h"
#include "Project.h"
#include "ProjectFiles.h"
#include "Status.h"

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace plynth {

// What changed in a document, sent to every listener.
struct DocumentEvent {
    unsigned changes = 0; // Change flags
    Id floorId;           // the floor that changed, or empty when several or none did
};

using DocumentListener = std::function<void(const DocumentEvent& event)>;

// The open project: the single source of truth that every view and the CLI work on.
// It owns the project, the folder it belongs to and the undo history. The only way to change the
// project is execute, undo, redo, replace, or a save that copies images into plans/.
// Listeners are plain functions called right after each change, on the calling thread. A listener
// must not change the document from inside the call.
class Document {
public:
    // An untitled document holding makeNewProject(), with no folder.
    Document();
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;

    const Project& project() const;
    const Plan& plan() const;

    // The project folder. Empty while the project has never been saved.
    const std::filesystem::path& folder() const;
    bool hasFolder() const;

    // Swaps in another project and folder, forgets the undo history and tells listeners Everything changed.
    // modified true marks it as having unsaved changes, as after recovering an autosave.
    // Also makes the document editable again (see setReadOnly).
    void replace(Project project, std::filesystem::path folder, bool modified = false);

    // Reads project.json and plan.json again from the document's folder, for example after the CLI changed
    // them. When they equal what the document holds, nothing happens and no listener is called. Otherwise
    // the document takes them as saved (no unsaved changes, undo history cleared) and listeners get the
    // flags of the parts that differ, plus History. Works while read only. Unsaved changes are lost, so the
    // caller asks first. InvalidValue without a folder; load errors leave the document unchanged.
    Status reload();

    // Blocks or allows edits, for the edit lock (DESIGN.md section 7.19c). While read only, execute, redo,
    // save and saveAs refuse with Locked and reason as the message, undo does nothing, canUndo and canRedo
    // are false and autosave writes nothing. Listeners get ReadOnly when the state changes.
    void setReadOnly(bool readOnly, std::string reason = {});
    bool isReadOnly() const;

    // Opens a project folder with loadProject and replaces the document with it. On error the
    // document is unchanged.
    Status open(const std::filesystem::path& folder);

    // Runs a command through the undo history and tells listeners what it changed.
    // On error nothing changes and no listener is called.
    Status execute(std::unique_ptr<Command> command);

    bool canUndo() const;
    bool canRedo() const;

    // Names of the commands undo and redo would run, empty when there is none.
    std::string undoName() const;
    std::string redoName() const;

    void undo();
    Status redo();

    // Forgets the last command without undoing it, for a command whose changes were already taken back by the
    // commands merged into it, such as a cancelled number drag. Listeners get History. Does nothing and returns
    // false when read only, when there is no command or when an undone command waits to be redone.
    bool dropLastUndo();

    // Says whether there are changes that are not saved to the project folder.
    bool isModified() const;

    // Saves to the current folder with saveProject, then removes the autosave.
    // InvalidValue when the document has no folder yet: use saveAs.
    // A floor image that cannot be found does not stop the save; it is listed in report, when given.
    Status save(SaveReport* report = nullptr);

    // Saves to another folder and makes it the document's folder. AlreadyExists when that folder holds
    // a different project or already has an export-options.json. Images and export-options.json are copied
    // from the old folder into the new one.
    // Unlike save, a floor image that cannot be found is NotFound, as for a new project.
    Status saveAs(const std::filesystem::path& folder, SaveReport* report = nullptr);

    // Says whether there are changes that the last autosave does not have. False without a folder.
    bool needsAutosave() const;

    // Writes the autosave with writeAutosave when needsAutosave is true.
    Status autosave();

    // Removes the autosave, for example when the user closes without saving.
    Status discardAutosave();

    // Adds a listener and returns a number to remove it with.
    int subscribe(DocumentListener listener);
    void unsubscribe(int listenerId);

private:
    void notify(const DocumentEvent& event);

    Project project_;
    std::filesystem::path folder_;
    CommandStack history_;
    std::map<int, DocumentListener> listeners_;
    int nextListenerId_ = 1;
    unsigned long long editCount_ = 0;
    unsigned long long autosavedEditCount_ = 0;
    bool autosaveWritten_ = false; // an autosave file from this session may exist
    bool readOnly_ = false;
    std::string readOnlyReason_;
};

}
