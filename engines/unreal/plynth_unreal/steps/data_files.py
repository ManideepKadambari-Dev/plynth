import os
import shutil

from .. import ue
from ..errors import LinkError
from ..registry import step


# Copies the gameplay data and license files as they are into Plynth/<building>/Data/ in the project folder, beside
# Content and not in it, so the editor never offers to import them as assets, and removes files there that the
# job no longer lists. Copies an older send left in Content/Plynth/<building>/Data/ are removed.
@step("data_files", 90, "import_failed")
def run(ctx):
    relative = ctx.content_path[len("/Game/"):]
    folder = ue.project_folder_on_disk() + "/" + relative + "/Data"
    listed = set()
    for name in ctx.job["data_files"]:
        source = ctx.source(name)
        if not os.path.isfile(source):
            raise LinkError("import_failed", "The data file %s is missing." % source)
        os.makedirs(folder, exist_ok=True)
        target = folder + "/" + name
        listed.add(name.lower())
        if not os.path.isfile(target):
            action = "created"
        elif same_bytes(source, target):
            action = "unchanged"
        else:
            action = "updated"
        if action != "unchanged":
            shutil.copyfile(source, target)
        ctx.result.asset(relative + "/Data/" + name, "file", action)
    if os.path.isdir(folder):
        for name in sorted(os.listdir(folder)):
            target = folder + "/" + name
            if os.path.isfile(target) and name.lower() not in listed:
                os.remove(target)
                ctx.result.asset(relative + "/Data/" + name, "file", "removed")
    remove_old_copies(ctx)


# Removes the data files an older version copied into Content/Plynth/<building>/Data/, and the folder when it is
# then empty.
def remove_old_copies(ctx):
    old = ue.disk_path(ctx.data_folder)
    if not os.path.isdir(old):
        return
    for name in sorted(os.listdir(old)):
        target = old + "/" + name
        if os.path.isfile(target):
            os.remove(target)
            ctx.result.asset(ctx.data_folder + "/" + name, "file", "removed")
    if not os.listdir(old):
        os.rmdir(old)


# Returns True when two files hold the same bytes.
def same_bytes(first, second):
    if os.path.getsize(first) != os.path.getsize(second):
        return False
    with open(first, "rb") as one, open(second, "rb") as two:
        while True:
            a = one.read(1 << 20)
            b = two.read(1 << 20)
            if a != b:
                return False
            if not a:
                return True
