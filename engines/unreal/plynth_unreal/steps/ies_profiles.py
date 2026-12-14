from .. import ies_profiles
from ..registry import step


# Imports the IES light profiles the send's lights name before the building's Blueprint gives them to its lights.
@step("ies_profiles", 83, "import_failed", applies=lambda ctx: bool(ies_profiles.names_in(ctx.source(ies_profiles.SEND_FOLDER))))
def run(ctx):
    ctx.ies_profiles = ies_profiles.import_all(ctx)
