from ..registry import CHECKS

# A model counts as flat when its height is at most this share of its shorter floor side. It must also be at least
# MIN_THICKNESS metres high and its shorter side between MIN_SIDE and MAX_SIDE, so a rug, a pane of glass or a
# floor tile is not taken for a picture lying on its back.
FLAT_SHARE = 0.04
MIN_THICKNESS = 0.02
MIN_SIDE = 0.15
MAX_SIDE = 1.8


# Says whether a model of this size looks like a flat panel (a painting, a mirror, a wall light plate) that lies on
# its back: the Z extent is far smaller than both floor sides, but not as thin as a rug or a pane.
def looks_lying(width, depth, height):
    side = min(width, depth)
    return MIN_SIDE <= side <= MAX_SIDE and height >= MIN_THICKNESS and height <= FLAT_SHARE * side


# Warns when the model is a flat panel lying with its thin side up, and names the turn that stands it up. Nothing
# is changed. Nothing is said when the job already turned the model by hand, because the person chose its place.
def run(ctx):
    if any(int(ctx.params.get(key, 0)) for key in ("rotate_x", "rotate_y")):
        return
    size = ctx.state["size"]
    if looks_lying(size["width"], size["depth"], size["height"]):
        name = ctx.params.get("asset_id", "The model")
        ctx.warn("maybe_lying", "%s is a flat panel lying on its back (%.2f by %.2f m wide and only %.1f cm high). "
                 "If it should stand, turn it a quarter about X: assets orient %s --x 90 (or --rotate-x 90 on "
                 "import)." % (name, size["width"], size["depth"], size["height"] * 100.0, name))


CHECKS.register("upright", run)
