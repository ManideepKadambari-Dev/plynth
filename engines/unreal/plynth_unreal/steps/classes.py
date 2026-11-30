import unreal

from .. import ue
from ..errors import LinkError
from ..instance_plan import CLASS_PREFIX, class_instance_name
from ..registry import step


# Makes one class instance for each class a material uses, on the parent of its blend, when it is missing. A class
# instance that exists is never changed, so what the user sets on it stays. Those of classes no material uses
# now are kept as well.
@step("classes", 65, "material_failed", applies=lambda ctx: ctx.pack)
def run(ctx):
    ue.make_folder(ctx.materials_folder)
    wanted = {}
    for entry in ctx.doc["materials"]:
        wanted.setdefault(class_instance_name(entry), entry["blend"])
    for name in sorted(wanted):
        path = ctx.materials_folder + "/" + name
        instance = ue.load(path)
        if instance is None:
            instance = make(ctx, name, wanted[name])
            ctx.claim(instance, path, "created")
        else:
            ctx.claim(instance, path, "unchanged")
        ctx.class_instances[name] = instance
    for path in ue.list_folder(ctx.materials_folder, False):
        if path.rsplit("/", 1)[-1].startswith(CLASS_PREFIX) and path not in ctx.expected:
            asset = ue.load(path)
            if asset is not None and ue.get_tag(asset, ue.TAG_BUILDING) == ctx.building:
                ctx.claim(asset, path, "unchanged")


# Makes a class instance on the parent of a blend.
def make(ctx, name, blend):
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    instance = tools.create_asset(name, ctx.materials_folder, unreal.MaterialInstanceConstant,
                                  unreal.MaterialInstanceConstantFactoryNew())
    if not isinstance(instance, unreal.MaterialInstanceConstant):
        raise LinkError("material_failed", "Unreal Engine could not make the class instance %s." % name)
    library = unreal.MaterialEditingLibrary
    library.set_material_instance_parent(instance, ctx.parents[blend])
    library.update_material_instance(instance)
    return instance
