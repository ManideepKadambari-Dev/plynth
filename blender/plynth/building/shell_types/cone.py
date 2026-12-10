from . import ShellKind
from ._revolved import revolved_solid
from ...registry import SHELL_TYPES

RINGS = 6


# The height of a cone: a straight slope from the foot to the point.
def profile(t):
    return 1.0 - t


# Builds the cone solid.
def build(recipe):
    return revolved_solid(recipe, profile, RINGS)


SHELL_TYPES.register("cone", ShellKind(build, "polar", profile))
