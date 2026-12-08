# Issue 173. Reads a written FBX file without importing it into Blender, for the file checks.


# Returns one dict per mesh object of the FBX file at filepath, {"name", "kind", "id", "min", "max",
# "triangles"}, or None when it cannot read the file, so the caller imports it the old way. Not made yet: always
# None.
def inspect(filepath):
    return None
