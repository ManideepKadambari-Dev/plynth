import time

from . import library_manifest, shared_content, ue, usage
from .errors import LinkError

# The kinds of shared asset a clean may delete, in the order it deletes them: an instance holds on to its textures, so
# the instances go first.
PHASES = ("material_instance", "texture")


# Runs a clean_shared job (issue 220): finds the shared material instances and textures that no Plynth building
# Blueprint and no other asset uses, with the editor's own reference lookup, and lists them (a dry run) or deletes
# them. A shared asset that something outside the shared folder uses is kept, and so is every shared asset a kept one
# needs. Nothing but Plynth's own shared assets is ever touched, and no building is. A clean that deletes is refused
# while a level or asset has unsaved changes, whose references the lookup cannot see; a dry run then says its list may
# be too long.
def run(ctx):
    started = time.monotonic()
    dry_run = ctx.job["clean"]["dry_run"]
    unsaved = usage.unsaved_packages()
    if unsaved and not dry_run:
        raise LinkError("level_failed", "%d levels or assets have unsaved changes (%s), and what they use cannot be "
                        "looked up until they are saved. Save or discard them in Unreal, then clean again." % (
                            len(unsaved), ", ".join(usage.short_level(item) for item in unsaved[:5])))
    if unsaved:
        ctx.result.note("%d levels or assets have unsaved changes, so shared assets only they use are listed too. Save "
                        "them before a clean that deletes." % len(unsaved))
    entries = shared_assets()
    users = {path: usage.referencers_in_memory(path) for path in entries}
    live = kept_assets(entries, users)
    unused = sorted(path for path in entries if path not in live)
    deleted = []
    if not dry_run:
        # A list from a dry run limits the deletion to what the user confirmed. What is not on it stays, with what it
        # needs, and an asset that was on it but is used by now stays too.
        only = ctx.job["clean"].get("only")
        if only is not None:
            live = set(live) | (set(entries) - set(only))
        deleted = delete_unused(entries, users, live)
    for path in sorted(entries, key=lambda item: (PHASES.index(entries[item]), item)):
        kind = entries[path]
        if path in deleted:
            ctx.result.asset(path, kind, "removed")
        elif path in unused and dry_run:
            ctx.result.asset(path, kind, "would_remove")
        else:
            ctx.result.asset(path, kind, "unchanged")
    for folder in (shared_content.MATERIALS_FOLDER, shared_content.TEXTURES_FOLDER):
        if deleted:
            try:
                ue.delete_folder_if_empty(folder)
            except Exception as error:
                ue.warn("could not remove the empty folder %s: %s" % (folder, error))
    kept = len(entries) - len(unused)
    seconds = time.monotonic() - started
    if dry_run:
        ctx.result.note("Shared materials: %d of %d shared assets are used by nothing and would be deleted, %d are kept "
                        "(%.1f s)." % (len(unused), len(entries), kept, seconds))
    else:
        ctx.result.note("Shared materials: %d of %d shared assets deleted, %d kept (%.1f s)." % (
            len(deleted), len(entries), len(entries) - len(deleted), seconds))


# Returns the shared material instances and textures Plynth made, as package path to kind. Anything else in the shared
# folder, such as an asset the user put there, is left out, so it is never deleted.
def shared_assets():
    found = {}
    for path in ue.list_folder(shared_content.SHARED_PATH):
        asset = ue.load(path)
        if asset is None:
            continue
        if ue.get_tag(asset, library_manifest.TAG_LIBRARY) != shared_content.TAG:
            ue.log("%s is in the shared folder but was not made by Plynth, so it is kept" % path)
            continue
        kind = ue.kind_of(asset)
        del asset
        if kind in PHASES:
            found[path] = kind
    return found


# Returns the shared assets to keep: those something outside the shared assets uses (or that could not be asked about),
# and every shared asset a kept one uses, until nothing more is added.
def kept_assets(entries, users, forced=()):
    live = set(forced)
    for path in entries:
        if any(user == "?" or user not in entries for user in users[path] if user != path):
            live.add(path)
    changed = True
    while changed:
        changed = False
        for path in entries:
            if path not in live and any(user in live for user in users[path] if user != path):
                live.add(path)
                changed = True
    return live


# Deletes the unused assets kind by kind and returns the paths deleted. An asset that cannot be deleted stays, and so
# does everything it needs.
def delete_unused(entries, users, live):
    deleted = []
    failed = set()
    for kind in PHASES:
        live = kept_assets(entries, users, set(live) | failed)
        unused = [path for path in sorted(entries) if entries[path] == kind and path not in live and path not in deleted]
        gone = ue.delete_all(unused)
        for path in unused:
            if path in gone:
                deleted.append(path)
            else:
                ue.warn("could not delete the shared asset %s" % path)
                failed.add(path)
    return deleted

