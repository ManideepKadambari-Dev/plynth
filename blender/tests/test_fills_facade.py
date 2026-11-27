import types
import unittest

import bmesh
import bpy

import helpers  # noqa: F401
from opening_helpers import rectangle, round_arch, straight_opening
from plynth import fills as fills_package
from plynth import meshes, registry, surfaces
from plynth.building import opening_fills
from plynth.fills import glass_wall, glazing
from plynth.quality import collision
from plynth.registry import OPENING_FILLS

SLOTS = {"reveal": "Reveal", "threshold": "Threshold", "door": "Door", "frame": "Frame", "glass": "Glass",
         "handle": "Handle"}
TOP = {"centre": (2.0, 0.0), "tangent": (1.0, 0.0), "right": (0.0, -1.0)}
TOLERANCE = 1e-5


# Returns an opening of the job with slots and a fill, on the top wall unless placed elsewhere.
def opening(kind, fill, width, height, sill=0.0, outline=None, thickness=None, oid="o1", wall="w1", place=None,
            shape="rectangle"):
    found = straight_opening(oid, wall, kind, shape, outline or rectangle(width, height), width, height, sill,
                             **(place or TOP))
    found["slots"] = dict(SLOTS)
    found["fill"] = fill
    if thickness is not None:
        found["thickness"] = thickness
    return found


# Returns the islands of faces that use the material called name, each a list of faces.
def islands(obj, name):
    index = [i for i, m in enumerate(obj.data.materials) if m.name == name]
    if not index:
        return []
    bm = bmesh.new()
    bm.from_mesh(obj.data)
    wanted = {f.index for f in bm.faces if f.material_index == index[0]}
    seen = set()
    found = []
    bm.faces.ensure_lookup_table()
    for start in sorted(wanted):
        if start in seen:
            continue
        stack = [start]
        seen.add(start)
        group = []
        while stack:
            face = bm.faces[stack.pop()]
            group.append([tuple(v.co) for v in face.verts])
            for edge in face.edges:
                for other in edge.link_faces:
                    if other.index in wanted and other.index not in seen:
                        seen.add(other.index)
                        stack.append(other.index)
        found.append(group)
    bm.free()
    return found


# Returns the mean point of an island or of a list of points.
def middle(group):
    found = points_of([group]) if group and isinstance(group[0][0], (list, tuple)) else group
    return tuple(sum(p[i] for p in found) / len(found) for i in range(3))


# Returns every vertex of the islands as a list of points.
def points_of(groups):
    return [p for group in groups for face in group for p in face]


class FacadeFillTest(unittest.TestCase):
    # Starts from an empty scene with one collection for floor f1.
    def setUp(self):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        registry.discover(fills_package)
        collection = bpy.data.collections.new("f1")
        bpy.context.scene.collection.children.link(collection)
        self.ctx = types.SimpleNamespace(params={}, state={"collections": {"f1": collection}})

    # Builds a fill on a floor with these openings and returns the one made object of the first.
    def make(self, fill, openings):
        floor = {"id": "f1", "elevation": 0.0, "openings": openings}
        made = OPENING_FILLS.get(fill).build(self.ctx, floor, openings[0])
        self.assertEqual(len(made), 1)
        return made[0]

    # Checks that an object is closed, faces outward and gives every face one of its slots.
    def assert_solid(self, obj, slots):
        self.assertTrue(meshes.is_manifold(obj), obj.name)
        self.assertGreater(meshes.volume(obj), 0.0, obj.name)
        self.assertEqual([m.name for m in obj.data.materials], slots)
        used = {p.material_index for p in obj.data.polygons}
        self.assertEqual(used, set(range(len(slots))), obj.name)

    # Checks that a fill has no collision of its own and is a kind the collision check leaves alone.
    def assert_no_collision(self, obj):
        self.assertNotIn(obj.get("plynth_kind"), collision.NEEDS_COLLISION)
        self.assertFalse([o for o in bpy.data.objects if "Collision" in o.name or o.name.startswith("UCX_")])


class RegistryTests(FacadeFillTest):
    # The three fills are registered by the ids core gives and never replace a type's own fill.
    def test_registered(self):
        for fill in ("sliding_door", "fixed_window", "glass_wall"):
            entry = OPENING_FILLS.get(fill)
            self.assertIsNotNone(entry, fill)
            self.assertEqual(tuple(entry.types), ())
        self.assertIs(opening_fills.entry_for("door"), OPENING_FILLS.get("door"))
        self.assertIs(opening_fills.entry_for("window"), OPENING_FILLS.get("window"))

    # The build step fits the fill an opening names, and the type's own fill when it names none or an unknown one.
    def test_build_step_picks_fill(self):
        cases = [("sliding_door", ["Frame", "Door", "Glass", "Handle"]), (None, ["Frame", "Door", "Handle"]),
                 ("not_registered", ["Frame", "Door", "Handle"])]
        for fill, slots in cases:
            with self.subTest(fill=fill):
                self.setUp()
                found = opening("door", fill, 2.0, 2.1)
                floor = {"id": "f1", "elevation": 0.0, "openings": [found]}
                self.assertTrue(opening_fills.build_fill(self.ctx, floor, found))
                self.assertEqual(self.ctx.state["counts"]["fills"], 1)
                made = bpy.data.objects["f1_o1_Door"]
                self.assertEqual([m.name for m in made.data.materials], slots)
                self.assertEqual(len(islands(made, "Glass")), 2 if fill == "sliding_door" else 0)

    # The glass look stays see through.
    def test_glass_transparent(self):
        self.assertLess(surfaces.LOOKS["Glass"][3], 1.0)


class SlidingDoorTests(FacadeFillTest):
    # A default sliding door is closed, uses frame, door, glass and handle and has two leaves on two lanes.
    def test_default(self):
        obj = self.make("sliding_door", [opening("door", "sliding_door", 2.0, 2.1)])
        self.assert_solid(obj, ["Frame", "Door", "Glass", "Handle"])
        self.assertEqual(obj.name, "f1_o1_Door")
        self.assertEqual(obj["plynth_kind"], "door")
        self.assert_no_collision(obj)
        self.assertEqual(len(islands(obj, "Glass")), 2)
        self.assertEqual(len(islands(obj, "Handle")), 2)

    # The leaf at the hinge jamb is on the lane away from the swing side and the handle is on the other leaf.
    def test_hinge_and_swing(self):
        for hinge in ("start", "end"):
            for swing in ("left", "right"):
                with self.subTest(hinge=hinge, swing=swing):
                    self.setUp()
                    found = opening("door", "sliding_door", 2.0, 2.1)
                    found["hinge"], found["swing"] = hinge, swing
                    obj = self.make("sliding_door", [found])
                    panes = sorted(islands(obj, "Glass"), key=lambda g: middle(g)[0])
                    hinge_pane = panes[0] if hinge == "start" else panes[-1]
                    other = panes[-1] if hinge == "start" else panes[0]
                    swing_y = -1.0 if swing == "right" else 1.0
                    self.assertLess(middle(hinge_pane)[1] * swing_y, 0.0)
                    self.assertGreater(middle(other)[1] * swing_y, 0.0)
                    handle_x = middle(points_of(islands(obj, "Handle")))[0]
                    self.assertGreater(abs(handle_x - 2.0), 0.8)
                    self.assertEqual(handle_x > 2.0, hinge == "start")

    # Neighbouring panels overlap along the wall and sit on different lanes.
    def test_panels_overlap(self):
        obj = self.make("sliding_door", [opening("door", "sliding_door", 4.0, 2.2)])
        panes = sorted(islands(obj, "Glass"), key=lambda g: min(p[0] for p in points_of([g])))
        self.assertEqual(len(panes), 3)
        lanes = [middle(g)[1] for g in panes]
        for a, b in zip(lanes, lanes[1:]):
            self.assertLess(a * b, 0.0)

    # Narrow, wide, thin walled and arched sliding doors stay closed.
    def test_edges(self):
        cases = [dict(width=0.5, height=1.9), dict(width=6.0, height=2.4),
                 dict(width=1.8, height=2.1, thickness=0.05),
                 dict(width=1.2, height=2.4, outline=round_arch(1.2, 2.4), shape="round_arch")]
        for case in cases:
            with self.subTest(case=case):
                self.setUp()
                width, height = case.pop("width"), case.pop("height")
                obj = self.make("sliding_door", [opening("door", "sliding_door", width, height, **case)])
                self.assertTrue(meshes.is_manifold(obj))
                self.assertGreater(meshes.volume(obj), 0.0)
                self.assertTrue(islands(obj, "Glass"))
                self.assert_no_collision(obj)

    # The panels stay inside the frame's depth.
    def test_inside_depth(self):
        obj = self.make("sliding_door", [opening("door", "sliding_door", 2.4, 2.1)])
        ys = [v.co.y for v in obj.data.vertices]
        self.assertLessEqual(max(abs(y) for y in ys), 0.06 + TOLERANCE)


class FixedWindowTests(FacadeFillTest):
    # A small fixed window is a frame and one pane of glass.
    def test_default(self):
        obj = self.make("fixed_window", [opening("window", "fixed_window", 1.0, 1.2, sill=0.9)])
        self.assert_solid(obj, ["Frame", "Glass"])
        self.assertEqual(obj.name, "f1_o1_Window")
        self.assert_no_collision(obj)
        self.assertEqual(len(islands(obj, "Glass")), 1)

    # A wider window gets mullions so no pane is wider than 1.2 metres.
    def test_mullions_by_width(self):
        for width, panes in ((1.2, 1), (1.4, 2), (3.0, 3), (6.0, 5)):
            with self.subTest(width=width):
                self.setUp()
                obj = self.make("fixed_window", [opening("window", "fixed_window", width, 1.5, sill=0.9)])
                self.assert_solid(obj, ["Frame", "Glass"])
                found = islands(obj, "Glass")
                self.assertEqual(len(found), panes)
                for group in found:
                    xs = [p[0] for p in points_of([group])]
                    self.assertLessEqual(max(xs) - min(xs), 1.2 + TOLERANCE)

    # An arched or tiny fixed window stays closed.
    def test_edges(self):
        arch = round_arch(2.6, 2.0)
        cases = [opening("window", "fixed_window", 2.6, 2.0, sill=0.6, outline=arch, shape="round_arch"),
                 opening("window", "fixed_window", 0.2, 0.2, sill=1.0)]
        for case in cases:
            with self.subTest(shape=case["shape"], width=case["width"]):
                self.setUp()
                obj = self.make("fixed_window", [case])
                self.assertTrue(meshes.is_manifold(obj))
                self.assertGreater(meshes.volume(obj), 0.0)
                self.assertTrue(islands(obj, "Glass"))


RIGHT_WALL = {"centre": (4.0, -1.9), "tangent": (0.0, -1.0), "right": (-1.0, 0.0)}


# Returns two glass walls of 3.6 by 3 metres that meet at the corner (4, 0): o1 on the top wall ending there and
# o2 on the right wall starting there, each with the corner field core writes.
def corner_pair():
    top = opening("window", "glass_wall", 3.6, 3.0, place={"centre": (2.1, 0.0), "tangent": (1.0, 0.0),
                                                            "right": (0.0, -1.0)})
    side = opening("window", "glass_wall", 3.6, 3.0, oid="o2", wall="w2", place=RIGHT_WALL)
    top["corner"] = {"start": None, "end": {"opening": "o2", "point": "p2", "u": 1.9}}
    side["corner"] = {"start": {"opening": "o1", "point": "p2", "u": -1.9}, "end": None}
    return top, side


# Returns the frame islands a glass wall of the corner pair has: head, sill, the post at the end that has one, and
# the mullions the glass span from the start post or joint to the end post or joint needs.
def expected_frame(width, start_u, end_u):
    low = start_u if start_u is not None else -width / 2.0 + glass_wall.FRAME_WIDTH
    high = end_u if end_u is not None else width / 2.0 - glass_wall.FRAME_WIDTH
    posts = (start_u is None) + (end_u is None)
    return 2 + posts + glazing.part_count(high - low, glass_wall.SPACING) - 1


class GlassWallTests(FacadeFillTest):
    # A glass wall runs floor to ceiling with slim mullions at the spacing and glass between them.
    def test_default(self):
        obj = self.make("glass_wall", [opening("window", "glass_wall", 3.6, 3.0)])
        self.assert_solid(obj, ["Frame", "Glass"])
        self.assert_no_collision(obj)
        panes = islands(obj, "Glass")
        self.assertEqual(len(panes), 3)
        zs = [p[2] for p in points_of(panes)]
        self.assertAlmostEqual(min(zs), 0.04, delta=TOLERANCE)
        self.assertAlmostEqual(max(zs), 2.96, delta=TOLERANCE)

    # Narrow, wide and arched glass walls stay closed.
    def test_edges(self):
        cases = [opening("window", "glass_wall", 0.3, 2.4), opening("window", "glass_wall", 12.0, 3.0),
                 opening("window", "glass_wall", 2.0, 3.0, outline=round_arch(2.0, 3.0), shape="round_arch")]
        for case in cases:
            with self.subTest(width=case["width"], shape=case["shape"]):
                self.setUp()
                obj = self.make("glass_wall", [case])
                self.assertTrue(meshes.is_manifold(obj))
                self.assertGreater(meshes.volume(obj), 0.0)
                self.assertTrue(islands(obj, "Glass"))

    # Two glass walls that meet at a corner leave out the corner post and meet glass to glass on the joint.
    def test_corner_glass(self):
        top, side = corner_pair()
        alone = self.make("glass_wall", [dict(top, id="o9", corner=None)])
        self.assertEqual(len(islands(alone, "Frame")), expected_frame(3.6, None, None))
        want = expected_frame(3.6, None, 1.9)
        a = self.make("glass_wall", [top, side])
        b = self.make("glass_wall", [side, top])
        for obj in (a, b):
            self.assert_solid(obj, ["Frame", "Glass"])
        self.assertEqual(len(islands(a, "Frame")), want)
        self.assertEqual(len(islands(b, "Frame")), want)
        glass_a = points_of(islands(a, "Glass"))
        glass_b = points_of(islands(b, "Glass"))
        for x, y, _ in glass_a:
            self.assertLessEqual((x - 4.0) - y, TOLERANCE)
        for x, y, _ in glass_b:
            self.assertGreaterEqual((x - 4.0) - y, -TOLERANCE)
        self.assertGreaterEqual(max(p[0] for p in glass_a), 4.0)
        self.assertLessEqual(max(p[1] for p in glass_b), 0.005 + TOLERANCE)
        shared = {tuple(round(c, 5) for c in p) for p in glass_a} & {tuple(round(c, 5) for c in p) for p in glass_b}
        self.assertGreaterEqual(len(shared), 4)

    # Without the other opening of the pair, as in a kit piece, the corner jamb still has no post and the glass
    # ends square at the corner point.
    def test_corner_without_partner(self):
        top, _ = corner_pair()
        obj = self.make("glass_wall", [top])
        self.assert_solid(obj, ["Frame", "Glass"])
        self.assertEqual(len(islands(obj, "Frame")), expected_frame(3.6, None, 1.9))
        self.assertAlmostEqual(max(p[0] for p in points_of(islands(obj, "Glass"))), 4.0, delta=TOLERANCE)

    # An opening without a corner field keeps both posts.
    def test_no_corner(self):
        top = opening("window", "glass_wall", 2.0, 3.0)
        far = opening("window", "glass_wall", 2.0, 3.0, oid="o2", wall="w2", place=RIGHT_WALL)
        self.assertEqual(glazing.corner_ends({"openings": [top, far]}, top), (None, None))
        top["corner"] = {"start": None, "end": None}
        self.assertEqual(glazing.corner_ends({"openings": [top, far]}, top), (None, None))

    # A floor without its openings, as the kit pieces give, builds a plain glass wall.
    def test_without_floor_openings(self):
        made = OPENING_FILLS.get("glass_wall").build(self.ctx, {"id": "f1", "elevation": 0.0},
                                                     opening("window", "glass_wall", 2.4, 3.0))
        self.assertTrue(meshes.is_manifold(made[0]))


if __name__ == "__main__":
    unittest.main()
