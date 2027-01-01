from .. import ue
from ..parameters import OLD_CLASS_PREFIX, OLD_DEFAULT_PREFIX, OLD_PARENTS
from ..registry import step


# Removes this building's per building parents, class instances and default textures of 0.4.3 and earlier, once every instance has
# the master as its parent. They are kept when an instance the user changed may still use them. Assets without this
# building's tag are never touched.
@step("old_parents", 75, "material_failed", applies=lambda ctx: ctx.pack)
def run(ctx):
    names = set(OLD_PARENTS)
    old = []
    for path in ue.list_folder(ctx.materials_folder, False):
        name = path.rsplit("/", 1)[-1]
        if name in names or name.startswith(OLD_CLASS_PREFIX) or name.startswith(OLD_DEFAULT_PREFIX):
            old.append(path)
    if not old:
        return
    if ctx.edited:
        ue.warn("%d old parents, class instances and default textures are kept, because instances changed in the editor may use them"
                % len(old))
        for path in old:
            ctx.expected.add(path)
        return
    replaced = {}
    for path in old:
        asset = ue.load(path)
        if asset is None or ue.get_tag(asset, ue.TAG_BUILDING) != ctx.building:
            continue
        replaced[path] = ue.kind_of(asset)
    asset = None
    gone = ue.delete_all(sorted(replaced))
    for path, kind in sorted(replaced.items()):
        if path in gone:
            ctx.result.asset(path, kind, "removed")
        else:
            ue.warn("could not delete %s, which the master material replaced" % path)
