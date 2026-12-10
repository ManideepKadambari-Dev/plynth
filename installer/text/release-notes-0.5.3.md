## Changes

- Ceiling items: **Mount on ceiling** and **Take off ceiling** in the inspector, the Edit menu and the CLI (`item mount-ceiling`, `item unmount-ceiling`, `place --ceiling`). The item's top goes to the underside of its room's ceiling, false ceiling included, and it follows when the ceiling height or the false ceiling changes. A ceiling item that no longer touches its ceiling is reported as `off_ceiling`.
- Tilt: any item can lean about its own left to right and front to back axes (inspector fields, `item tilt`, `place --tilt-x --tilt-y`). Blender, the 3D view, FBX, glTF and the Unreal link all use it.
- Place wall items and ceiling items from the plan: hold Alt while picking an asset with the Furniture tool to hang it on the nearest wall, Alt and Shift to hang it from the ceiling.
- Lamp assets carry a real light (point, spot or rect, with colour and power) at their bulb: `assets light`. It shows in the 3D view, renders, exports and Unreal (point, spot and rect lights that move with the building), and turns with the item and its tilt.
- The bulb, tube or diffuser material of a lamp asset glows with the light's colour, and so does the lens of Plynth's own downlights and bare bulbs. In Unreal the glow uses the master material's existing emissive switch.
- A light marker can be swapped for a lamp asset (`light set --asset`), and ceiling fixture sets keep their power and move their light to the swapped asset's bulb. Plynth's own fixture is the fallback.
- Plan format 14 (older plans open unchanged, items upright).
