## Changes

- Exports remove more faces nobody can see: the undersides of furniture standing on a floor and the backs of items flush on a wall. The faces where two kit pieces meet stay, because they seal hairline cracks at the seams. Only fully covered faces go, so nothing visible changes. The export report lists the faces and triangles removed.
- New **Keep faces nobody can see** box in the export options and `plynth export --keep-hidden-faces` for files that are edited in another program.

## Fixes

- Removing faces nobody can see did nothing on buildings made with Blender 5, because every opaque material was read as see-through. It works again.
