## Changes

- A performance report for each building and each floor: triangles, draw calls, texture memory, lights and lights that cast shadows. It is on the Export page, in the Unreal Engine link section and from `plynth export performance`.
- The report counts library asset placements and kit pieces as they are placed, marking numbers it could not measure as partial.
- The game budget can limit draw calls, texture memory, lights and shadow lights. Going over a limit warns in the Game budget check. Set the limits with `plynth export budget set`.
- Ceiling items: **Mount on ceiling** and **Take off ceiling** in the inspector, the Edit menu and the CLI (`item mount-ceiling`, `item unmount-ceiling`, `place --ceiling`). The item's top goes to the underside of its room's ceiling, false ceiling included, and it follows when the ceiling height or the false ceiling changes. A ceiling item that no longer touches its ceiling is reported as `off_ceiling`.
- Tilt: any item can lean about its own left to right and front to back axes (two tilt handles on the plan, inspector fields, `item tilt`, `place --tilt-x --tilt-y`); a tilted item is drawn as its outline seen from above. Blender, the 3D view, FBX, glTF and the Unreal link all use it.
- Place wall items and ceiling items from the plan: the Furniture tool has a Floor, Wall or Ceiling choice in the inspector (Alt and Alt+Shift still work for one click).
- Lamp assets carry a real light (point, spot or rect, with colour and power) at their bulb: `assets light`, or the Light section of the Assets window. It shows in the 3D view, renders, exports and Unreal (point, spot and rect lights that move with the building), and turns with the item and its tilt.
- The bulb, tube or diffuser material of a lamp asset glows with the light's colour, and so does the lens of Plynth's own downlights and bare bulbs. In Unreal the glow uses the master material's existing emissive switch.
- A light marker can be swapped for a lamp asset (inspector button, or `light set --asset`, which checks the library), and ceiling fixture sets keep their power and move their light to the swapped asset's bulb. Plynth's own fixture is the fallback.
- Plan format 14 (older plans open unchanged, items upright).
