## Changes

- The quality check warns about material values real materials cannot have: a base colour too dark or too bright, a metallic value between metal and non-metal, and a roughness of 0. It checks plain values only, not texture averages.
- The Unreal Engine link keeps one master material and a fixed list of static switches, each with a written reason. The link report shows how many shader permutations a send uses (`shader_permutations`), and the self check `shader_budget` fails when a switch or a master is added without a reason. No material looks different.
- A performance report for each building and each floor: triangles, draw calls, texture memory, lights and lights that cast shadows. It is on the Export page, in the Unreal Engine link section and from `plynth export performance`.
- The report counts library asset placements and kit pieces as they are placed, marking numbers it could not measure as partial.
- The game budget can limit draw calls, texture memory, lights and shadow lights. Going over a limit warns in the Game budget check. Set the limits with `plynth export budget set`.
- Ceiling items: **Mount on ceiling** and **Take off ceiling** in the inspector, the Edit menu and the CLI (`item mount-ceiling`, `item unmount-ceiling`, `place --ceiling`). The item's top goes to the underside of its room's ceiling, false ceiling included, and it follows when the ceiling height or the false ceiling changes. A ceiling item that no longer touches its ceiling is reported as `off_ceiling`.
- Tilt: any item can lean about its own left to right and front to back axes (two tilt handles on the plan, inspector fields, `item tilt`, `place --tilt-x --tilt-y`); a tilted item is drawn as its outline seen from above. Blender, the 3D view, FBX, glTF and the Unreal link all use it.
- Place wall items and ceiling items from the plan: the Furniture tool has a Floor, Wall or Ceiling choice in the inspector (Alt and Alt+Shift still work for one click).
- Lamp assets carry a real light (point, spot or rect, with colour and power) at their bulb: `assets light`, or the Light section of the Assets window. It shows in the 3D view, renders, exports and Unreal (point, spot and rect lights that move with the building), and turns with the item and its tilt.
- The bulb, tube or diffuser material of a lamp asset glows with the light's colour, and so does the lens of Plynth's own downlights and bare bulbs. In Unreal the glow uses the master material's existing emissive switch.
- A light marker can be swapped for a lamp asset (inspector button, or `light set --asset`, which checks the library), and ceiling fixture sets keep their power and move their light to the swapped asset's bulb. Plynth's own fixture is the fallback.
- Plan format 15 (older plans open unchanged: items upright, walls upright, rooms at their floor's level).
- The data for split levels, jali screens, leaning walls, shell buildings and decals is in the plan, with commands that set and clear each value from the CLI (`room level`, `floor steps`, `opening jali`, `wall lean`, `shell`, `decal`). The buildings they draw arrive with their own features; plans that use none build exactly as before.
- Texture sizes for small parts, your choice: a largest texture side for each kind of part (items, dressing, doors, windows, railings, stairs, other parts), hero materials that always keep full size, and mipmaps and streaming on import in Unreal. Off by default, so every texture keeps its size. In the Export details and with `plynth budget parts`.
- Light budget, your choice: lights send without shadows unless you say otherwise, each range is fitted to its room, a room keeps at most the shadow lights you allow, and each light can have its own choice. The lights that lost their shadows are listed in the report. Off by default. `plynth budget lights` and `plynth budget light`.
- Cull distance for small props, your choice: tiny, small and medium props stop drawing beyond a distance you set, on the instanced pieces in Unreal and as the property `plynth_cull_distance` in FBX and GLB. Off by default. `plynth budget cull`.
- A far version of each building, your choice: one merged, simplified mesh with one baked texture next to the full building, for long distances and for the Blueprint to swap to in Unreal. Off by default. `plynth budget far`.
- `plynth budget show` lists the four choices and what the last export did with them. Picking a quality target keeps them.
- Exports remove more faces nobody can see: the undersides of furniture standing on a floor and the backs of items flush on a wall. The faces where two kit pieces meet stay, because they seal hairline cracks at the seams. Only fully covered faces go, so nothing visible changes. The export report lists the faces and triangles removed.
- New **Keep faces nobody can see** box in the export options and `plynth export --keep-hidden-faces` for files that are edited in another program.

## Fixes

- A project without a plan image, such as one built from the command line, now shows its plan. It is drawn on a blank sheet at 100 pixels per metre, on every floor, and the tools, zoom, fit and the inspector work on it as on a traced plan.
- Importing a model with the surface bake no longer stops on a list entry left behind by an earlier removed object, as happened to a modern wardrobe and a multi-stem tree.
- A flat panel that arrives lying on its back, such as a picture, now gets a warning that names the asset and the turn that stands it up.
- A fabric or other asset material with subsurface scattering no longer shows Unreal's grey checker: the master material's default texture for the subsurface radius map now has the settings that map's sampler needs.
- Ceilings in Unreal are no longer black: Plynth meshes now build their distance field as if two sided, so Lumen brings bounced light to the floors and ceilings, which are single faces.
- The Unreal self check now names a material that does not compile, a master default texture that does not match its sampler, each surface model feature that does not compile, a ceiling that faces up, and a mesh whose ceilings get no bounced light.
- Removing faces nobody can see did nothing on buildings made with Blender 5, because every opaque material was read as see-through. It works again.
