## Changes


## Fixes

- A project without a plan image, such as one built from the command line, now shows its plan. It is drawn on a blank sheet at 100 pixels per metre, on every floor, and the tools, zoom, fit and the inspector work on it as on a traced plan.
- Importing a model with the surface bake no longer stops on a list entry left behind by an earlier removed object, as happened to a modern wardrobe and a multi-stem tree.
- A flat panel that arrives lying on its back, such as a picture, now gets a warning that names the asset and the turn that stands it up.
- A fabric or other asset material with subsurface scattering no longer shows Unreal's grey checker: the master material's default texture for the subsurface radius map now has the settings that map's sampler needs.
- Ceilings in Unreal are no longer black: Plynth meshes now build their distance field as if two sided, so Lumen brings bounced light to the floors and ceilings, which are single faces.
- The Unreal self check now names a material that does not compile, a master default texture that does not match its sampler, each surface model feature that does not compile, a ceiling that faces up, and a mesh whose ceilings get no bounced light.
- The quality check warns about material values real materials cannot have: a base colour too dark or too bright, a metallic value between metal and non-metal, and a roughness of 0. It checks plain values only, not texture averages.
- The Unreal Engine link keeps one master material and a fixed list of static switches, each with a written reason. The link report shows how many shader permutations a send uses (`shader_permutations`), and the self check `shader_budget` fails when a switch or a master is added without a reason. No material looks different.
- A performance report for each building and each floor: triangles, draw calls, texture memory, lights and lights that cast shadows. It is on the Export page, in the Unreal Engine link section and from `plynth export performance`.
- The report counts library asset placements and kit pieces as they are placed, marking numbers it could not measure as partial.
- The game budget can limit draw calls, texture memory, lights and shadow lights. Going over a limit warns in the Game budget check. Set the limits with `plynth export budget set`.
