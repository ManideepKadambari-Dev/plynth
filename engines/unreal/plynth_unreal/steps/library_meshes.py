import os

from .. import importing, library_manifest, mesh_settings, ue
from ..errors import LinkError
from ..registry import step

SOURCE_PREFIX = "asset:"


# Returns the folder of a library asset: Library/Assets/<AssetPascal>.
def asset_folder(ctx, item):
    return ctx.library_assets_folder + "/" + library_manifest.pascal(item["id"])


# Imports the mesh file of each library asset variant once, over the same path when its content key changed, so every
# building that uses it shows the new one. A mesh of an unchanged key is not imported again. Nothing is deleted.
@step("library_meshes", 52, "import_failed", applies=lambda ctx: ctx.job["library"] is not None and ctx.send_parts())
def run(ctx):
    ue.make_folder(ctx.library_assets_folder)
    for item in ctx.library["assets"]:
        folder = asset_folder(ctx, item)
        ue.make_folder(folder)
        names = [mesh["name"] for mesh in item["meshes"]]
        filename = os.path.join(item["folder"], item["mesh_file"])
        if not os.path.isfile(filename):
            raise LinkError("import_failed", "The mesh file %s of the library asset %s is missing." % (filename, item["id"]))
        paths = [folder + "/" + name for name in names]
        source = SOURCE_PREFIX + item["key"]
        before = [ue.load(path) for path in paths]
        if not all(asset is not None and ue.get_tag(asset, ue.TAG_SOURCE) == source for asset in before):
            importing.import_fbx(filename, folder, names[0] if len(names) == 1 else None, names)
            for asset, path in zip(before, paths):
                mesh = ue.load(path)
                ue.set_tag(mesh, library_manifest.TAG_LIBRARY, SOURCE_PREFIX + item["id"])
                ue.set_tag(mesh, ue.TAG_SOURCE, source)
                ctx.result.asset(path, ue.kind_of(mesh), "created" if asset is None else "updated")
        else:
            for asset, path in zip(before, paths):
                ctx.result.asset(path, ue.kind_of(asset), "unchanged")
        for mesh_entry, path in zip(item["meshes"], paths):
            mesh = ue.load(path)
            mesh_settings.set_nanite(mesh, mesh_settings.wants_nanite(ctx, mesh, mesh_entry["translucent"]))
            ctx.library_meshes[(item["id"], item["variant"], mesh_entry["name"])] = path
