# Rules of the modular kit's pieces that need no Blender.


# Says whether the kit's pieces get the doors and windows of their openings. A kit that replaces the building's walls
# gets none: the building still sends every door and window itself (a Plynth part or a library asset, which can be
# swapped), so a fill in the piece too would put two frames and two panes in each opening. A kit that is only listed,
# for the user's own use, keeps them when the job asks for fills.
def pieces_get_fills(kit):
    kit = kit or {}
    return bool(kit.get("fill_openings")) and "walls" not in (kit.get("covers") or ())
