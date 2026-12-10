from collections import namedtuple

# What each shell type module registers: build(recipe) gives the closed solid of the shell before any opening is cut
# (a ShellSolid), uv says how the shell's two big surfaces are mapped: "polar" (round the centre, the way up in metres)
# or "facet" (each flat face on its own plane), and profile(t) is the height of the outer surface as a fraction of the
# rise at a fraction t of the way from the centre (0) to the foot (1), used to find where a door ends up and to set the
# distance along the surface for the polar UVs. The same formulas are in the core shell type of the same id.
ShellKind = namedtuple("ShellKind", "build uv profile")

# A closed solid as points and faces. Each face is (indices, role) with role "outer", "inner" or "rim".
ShellSolid = namedtuple("ShellSolid", "verts faces")
