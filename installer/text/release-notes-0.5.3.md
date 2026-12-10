## Changes

- Each building now arrives in Unreal as one Blueprint, `BP_<Building>`, whose components hold the floor meshes, the repeated meshes as instanced components, the doors and windows as child actors and the lights. A send updates the Blueprint in place, so every placed copy in every level shows the change and stays where you put it. Components you add to the Blueprint yourself are never touched.
- Each door leaf and window sash has its own small Blueprint with its hinge, held by the building's Blueprint. The shared `BP_<Building>_HingedPiece` is no longer made.
- A shell send no longer places empty slots; the parts arrive in the same Blueprint with the parts send.
