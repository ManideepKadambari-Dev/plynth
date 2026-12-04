FRAME_WIDTH = 0.05
FRAME_DEPTHS = {"window": 0.07, "fixed_window": 0.07, "shop_front": 0.1, "glass_wall": 0.09}
DEFAULT_FRAME_DEPTH = 0.07
GLASS_THICKNESS = 0.006
MIN_SPAN = 1e-3
ROLE = "corner_post"


# Returns the depth of the frame rails a fill uses, across the wall.
def frame_depth_of(opening):
    return FRAME_DEPTHS.get(opening.get("fill") or opening.get("type"), DEFAULT_FRAME_DEPTH)


# Returns the glass thickness a fill uses.
def glass_of(opening):
    return 0.01 if opening.get("fill") == "glass_wall" else GLASS_THICKNESS


# Returns the function giving u from w where the light of a jamb stops against a post: the face of the post on
# the side of the opening. side is "start" or "end".
def post_stop(side, corner_u, post):
    u = corner_u + post / 2.0 if side == "start" else corner_u - post / 2.0
    return lambda w: u


# Says whether this opening builds the post of its pair: the one with the lower id, when a post is asked for and
# neither opening of the pair has a catalog asset for it. part_assets is the floor's list, or None.
def builds_post(opening_id, other_id, post, part_assets):
    if not post or post <= 0.0:
        return False
    for entry in part_assets or []:
        if entry.get("role") == ROLE and entry.get("part") in (opening_id, other_id):
            return False
    return other_id is None or str(opening_id) < str(other_id)


# Returns the box of the post as (u0, u1, v0, v1, w0, w1): square, standing on the corner point, from the sill to
# the head. offset moves it across the wall, for an opening built off the wall's centre line.
def post_box(corner_u, post, v0, v1, offset=0.0):
    half = post / 2.0
    return corner_u - half, corner_u + half, v0, v1, -half - offset, half - offset


# Returns the pieces of the corner light of one jamb as dictionaries with the keys slot, u0, u1, v0, v1, w0, w1,
# start and end (a joint function or None). jamb_u is the u of the opening's own jamb (the box edge), box is
# (v0, v1) of the opening's outline, joint gives the end at the corner and is used as it is when no post stands
# there. The pieces are the head and sill rails and the pane; an empty list when the corner is not out past the
# jamb.
def light_pieces(side, jamb_u, box, corner_u, joint, frame_depth, glass, post=0.0):
    gap = jamb_u - corner_u if side == "start" else corner_u - jamb_u
    if gap <= MIN_SPAN:
        return []
    end = post_stop(side, corner_u, post) if post else joint
    if post and gap - post / 2.0 <= MIN_SPAN:
        return []
    v0, v1 = box
    low, high = v0 + FRAME_WIDTH, v1 - FRAME_WIDTH
    frame, pane = frame_depth / 2.0, glass / 2.0
    rails = [("frame", v1 - FRAME_WIDTH, v1), ("frame", v0, v0 + FRAME_WIDTH)]
    parts = [(slot, a, b, -frame, frame) for slot, a, b in rails] + [("glass", low, high, -pane, pane)]
    pieces = []
    for slot, a, b, w0, w1 in parts:
        if b - a <= 1e-6:
            continue
        piece = {"slot": slot, "v0": a, "v1": b, "w0": w0, "w1": w1, "start": None, "end": None}
        if side == "start":
            piece.update(u0=end(0.0), u1=jamb_u, start=end)
        else:
            piece.update(u0=jamb_u, u1=end(0.0), end=end)
        pieces.append(piece)
    return pieces
