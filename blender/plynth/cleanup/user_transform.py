import math

from mathutils import Matrix

from . import Step, keep_collision
from .. import scene
from ..registry import CLEANUP_STEPS

ORDER = 30


# Returns the matrix that turns about X, then Y, then Z (degrees, world axes) and then scales.
def user_matrix(factor, turn_x, turn_y, turn_z):
    scale = Matrix.Diagonal((factor, factor, factor, 1.0))
    about_x = Matrix.Rotation(math.radians(turn_x), 4, "X")
    about_y = Matrix.Rotation(math.radians(turn_y), 4, "Y")
    about_z = Matrix.Rotation(math.radians(turn_z), 4, "Z")
    return scale @ about_z @ about_y @ about_x


# Scales and turns every object around the world origin by the amounts the user chose. The turns about X and
# Y come first, for a model that lies on its back, then the turn about Z.
def run(ctx):
    factor = float(ctx.params.get("scale", 1.0))
    turns = [int(ctx.params.get(key, 0)) for key in ("rotate_x", "rotate_y", "rotate_z")]
    if factor == 1.0 and turns == [0, 0, 0]:
        return
    change = user_matrix(factor, *turns)
    for obj in scene.scene_objects():
        obj.matrix_world = change @ obj.matrix_world
    keep_collision.move(ctx, change)


CLEANUP_STEPS.register("user_transform", Step(ORDER, "Applying scale and rotation", run))
