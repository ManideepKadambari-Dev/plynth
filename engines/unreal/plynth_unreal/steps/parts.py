from .. import ue
from ..registry import step
from .meshes import bring_in, note_counts


# Brings the Plynth-made parts of each group (the _Parts files) into Meshes/ when this run sends the parts. A
# shell send brings nothing and claims the parts meshes already there as unchanged, so the cleanup keeps them.
@step("parts", 31, "import_failed", applies=lambda ctx: ctx.job.get("parts") is not None)
def run(ctx):
    counts = [0, 0]
    for mesh in ctx.job["parts"]["meshes"]:
        names = [asset["asset"] for asset in mesh["assets"]]
        if ctx.send_parts():
            translucent = set(asset["asset"] for asset in mesh["assets"] if asset["translucent"])
            bring_in(ctx, mesh["file"], names, translucent, counts=counts)
            continue
        for name in names:
            path = ctx.mesh_path(name)
            asset = ue.load(path)
            if asset is not None:
                ctx.claim(asset, path, "unchanged")
                ctx.mesh_assets[name] = path
    note_counts(ctx, "parts", counts)
