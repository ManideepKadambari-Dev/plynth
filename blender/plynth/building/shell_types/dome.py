import math

from . import ShellKind
from ._revolved import revolved_solid
from ...registry import SHELL_TYPES

RINGS = 16


# The height of a dome: a half ellipse, steep at the foot and flat at the top.
def profile(t):
    return math.sqrt(max(0.0, 1.0 - t * t))


# Builds the dome solid.
def build(recipe):
    return revolved_solid(recipe, profile, RINGS)


SHELL_TYPES.register("dome", ShellKind(build, "polar", profile))
