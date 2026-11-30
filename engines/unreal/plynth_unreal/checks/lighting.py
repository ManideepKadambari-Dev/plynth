from .. import ue
from ..registry import check
from ..steps import starter_level


# Checks the starter level, when the job asked for it: it is there, or was left alone because it already existed
# or the open level had unsaved changes. Warns, never fails, since the level is only a starting point.
@check("lighting", 80)
def run(ctx):
    if not starter_level.wanted(ctx):
        return "pass", "The job did not ask for the starter level."
    path = starter_level.level_path(ctx)
    if ue.exists(path):
        return "pass", "The starter level %s is there." % path
    return "warning", "The starter level %s was not made. See the output log." % path
