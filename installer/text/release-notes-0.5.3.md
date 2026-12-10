## Changes

## Fixes

- A fabric or other asset material with subsurface scattering no longer shows Unreal's grey checker: the master material's default texture for the subsurface radius map now has the settings that map's sampler needs.
- Ceilings in Unreal are no longer black: Plynth meshes now build their distance field as if two sided, so Lumen brings bounced light to the floors and ceilings, which are single faces.
- The Unreal self check now names a material that does not compile, a master default texture that does not match its sampler, each surface model feature that does not compile, a ceiling that faces up, and a mesh whose ceilings get no bounced light.

