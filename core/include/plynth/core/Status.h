#pragma once

#include <span>
#include <string>
#include <string_view>

namespace plynth {

// Why an operation was refused. None means it worked.
// Each code has a stable lower case name (see errorCodeName) that the CLI prints in its answers.
enum class ErrorCode {
    None,
    InvalidValue,       // "invalid_value": a number or name is out of range or malformed
    NotFound,           // "not_found": a floor, point, wall, room, opening or file does not exist
    AlreadyExists,      // "already_exists": the thing to create is already there
    InUse,              // "in_use": removing it would leave something pointing at nothing
    NotAProject,        // "not_a_project": the folder has no project.json
    CannotRead,         // "cannot_read": a file or folder could not be opened
    CannotWrite,        // "cannot_write": a file or folder could not be written
    BadFile,            // "bad_file": a project file is not valid JSON or breaks the format rules
    UnsupportedVersion, // "unsupported_version": the file was written by a newer Plynth
    ImageError,         // "image_error": the plan image was refused by the image check
    Locked,             // "locked": the project is read only, or the app has it open and no session is active
    UnsavedChanges,     // "unsaved_changes": the app has unsaved changes, so a session cannot begin
    NoLibrary,          // "no_library": no library folder is set, or the folder is not a library
    BlenderNotFound,    // "blender_not_found": no Blender is set or found, or the one set is too old
    BlenderFailed,      // "blender_failed": Blender ran but the job failed, crashed or ran out of time
    Cancelled,          // "cancelled": the user or the caller stopped the work
    DatabaseError,      // "database_error": a catalog index could not be read or written
    QualityFailed,      // "quality_failed": a quality check failed, so the export was not written (Export.h)
    GraphicsUnavailable, // "graphics_unavailable": there is no graphics device, or the 3D view cannot start
    RenderFailed,       // "render_failed": the 3D view started but gave no usable picture
    UpdateNotAvailable, // "update_not_available": this installed copy has no public key built in, so it cannot update
    UpdateNotInstalled, // "update_not_installed": this copy was not installed, so it cannot check or update
    UpdateBlocked,      // "update_blocked": something running now stops the update; the message says what
    UpdateInProgress,   // "update_in_progress": Plynth is being installed or updated right now
    SignatureInvalid,   // "signature_invalid": a download failed the signature check and was not used
    NetworkFailed,      // "network_failed": the release server could not be reached or gave a bad answer
    EngineNotFound,     // "engine_not_found": no running game engine editor answered, or not the one asked for
    EngineFailed,       // "engine_failed": the editor ran the link's import and it failed; the message is its reason
    ChecksumFailed,     // "checksum_failed": a download did not match its published checksum and was deleted
    PathTooLong,        // "path_too_long": a file Plynth would write has a path over the 260 character limit
    EnginePluginMissing, // "engine_plugin_missing": the engine project lacks Plynth's plugin, has an older one, or the
                         // editor has not loaded it yet; the message says to install it or restart the editor
};

// The outcome of an operation: ok, or an error code with one plain sentence saying why.
struct Status {
    ErrorCode code = ErrorCode::None;
    std::string message;
    // For file errors, a JSON pointer to the bad value, for example "/floors/0/walls/2/to". Empty otherwise.
    std::string where;

    bool ok() const { return code == ErrorCode::None; }
};

// Makes a failed status.
Status fail(ErrorCode code, std::string message, std::string where = {});

// The stable lower case name of an error code, for example "not_found". "ok" for None.
std::string_view errorCodeName(ErrorCode code);

// One plain sentence saying when a code is given, for the CLI's help and the guides.
std::string_view errorCodeDescription(ErrorCode code);

// Every error code once, in the order of the enum, None left out.
std::span<const ErrorCode> allErrorCodes();

}
