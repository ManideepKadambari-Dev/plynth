import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "engines", "unreal"))

import fake_unreal  # noqa: E402

unreal = fake_unreal.install()

from plynth_unreal import assembly, components  # noqa: E402
from plynth_unreal import blueprint_plan as bp  # noqa: E402
from plynth_unreal.checks import far_ranges  # noqa: E402

from test_blueprint import Template  # noqa: E402


# Returns the far version spec of a building with its swap distance in centimetres.
def far_version(distance_cm=20000.0):
    return bp.spec(assembly.FAR_NAME, "instanced", "shell", mesh="/Game/Far", materials=[], slots=[],
                   instances=[bp.transform()], min_draw_cm=distance_cm, far=True, tags=["Plynth.Far"])


# Returns a far glass twin spec of the component named, drawn from its distance in centimetres.
def twin(name, start_cm, end_cm=None):
    values = {"min_distance": start_cm, "tags": ["Plynth.FarGlass"]}
    if end_cm:
        values["max_distance"] = end_cm
    return bp.spec(name + "_Far", "mesh", "shell", mesh="/Game/G", **values)


class Context:
    # The parts of a send the check reads.
    def __init__(self, items):
        self.components = items
        self.groups = list(bp.SEND_GROUPS)
        self.building = "Villa"


# Writes the templates of planned mesh components as the Blueprint step does for their distances.
def templates_of(items):
    found = {}
    for item in items:
        if item["kind"] not in ("mesh", "instanced"):
            continue
        template = Template("InstancedStaticMeshComponent" if item["kind"] == "instanced" else "StaticMeshComponent")
        if item["kind"] == "instanced":
            components.write_instances(template, item["values"].get("instances") or [])
        components.write_looks(template, item["values"], item["kind"] == "instanced")
        found[item["name"]] = template
    return found


class OverlapTests(unittest.TestCase):
    # Issue 282: a near part that still draws where the far version starts, or at every distance, overlaps it; one that
    # stops there does not. A hidden part draws nowhere.
    def test_near_parts_against_the_far_version(self):
        items = [far_version(), bp.spec("Shell_f1", "mesh", "shell", mesh="/Game/S", max_draw_cm=20000.0),
                 bp.spec("Chairs", "instanced", "props", mesh="/Game/C", instances=[], max_draw_cm=4000.0),
                 bp.spec("Blocker", "mesh", "shell", mesh="/Game/B", hidden=True)]
        self.assertEqual(far_ranges.overlaps(far_ranges.planned_ranges(items)), [])
        items[1]["values"]["max_draw_cm"] = 25000.0
        items.append(bp.spec("Lamp", "mesh", "props", mesh="/Game/L"))
        found = far_ranges.overlaps(far_ranges.planned_ranges(items))
        self.assertEqual(found, ["Shell_f1 draws to 250 m, past 200 m where the far version starts",
                                 "Lamp draws at every distance, past 200 m where the far version starts"])

    # The far version drawn from 0 draws up close, on top of the building.
    def test_far_version_up_close(self):
        items = [far_version(0.0), bp.spec("Shell_f1", "mesh", "shell", mesh="/Game/S", max_draw_cm=20000.0)]
        self.assertEqual(far_ranges.overlaps(far_ranges.planned_ranges(items)), ["FarVersion draws up close"])

    # A door or window leaf counts as a near part that ends at its leaf distance.
    def test_leaves(self):
        leaf = bp.spec("Door_o1", "child", "openings", actor_class="/Game/BP_Door", leaf_max_draw_cm=30000.0)
        found = far_ranges.overlaps(far_ranges.planned_ranges([far_version(), leaf]))
        self.assertEqual(found, ["Door_o1 draws to 300 m, past 200 m where the far version starts"])

    # Issue 283: a far glass twin starts where its component stops; one that starts at 0 or before the component
    # stops overlaps it.
    def test_far_glass_twins(self):
        glass = bp.spec("Car", "mesh", "props", mesh="/Game/Car", max_distance=6000.0)
        self.assertEqual(far_ranges.overlaps(far_ranges.planned_ranges([glass, twin("Car", 6000.0)])), [])
        self.assertEqual(far_ranges.overlaps(far_ranges.planned_ranges([glass, twin("Car", 0.0)])),
                         ["Car_Far draws up close"])
        glass["values"]["max_distance"] = 8000.0
        self.assertEqual(far_ranges.overlaps(far_ranges.planned_ranges([glass, twin("Car", 6000.0)])),
                         ["Car draws to 80 m, past 60 m where its far glass twin starts"])


class CheckTests(unittest.TestCase):
    # A send without a far version or a twin passes without reading the Blueprint.
    def test_nothing_far(self):
        ctx = Context([bp.spec("Shell_f1", "mesh", "shell", mesh="/Game/S")])
        self.assertEqual(far_ranges.run(ctx)[0], "pass")

    # The Blueprint as the components step writes it passes: the far version draws from its swap distance with its
    # switches off, the building stops there and the twin starts where its glass stops. A far version that draws up
    # close, or keeps a switch on, fails.
    def test_built_blueprint(self):
        items = [far_version(), bp.spec("Shell_f1", "mesh", "shell", mesh="/Game/S", max_draw_cm=20000.0),
                 bp.spec("Glass", "instanced", "shell", mesh="/Game/G", instances=[bp.transform(), bp.transform()],
                         max_distance=6000.0),
                 bp.spec("Glass_Far", "instanced", "shell", mesh="/Game/G", instances=[bp.transform(), bp.transform()],
                         min_distance=6000.0, max_distance=20000.0, tags=["Plynth.FarGlass"])]
        templates = templates_of(items)
        ctx = Context(items)
        with mock.patch.object(far_ranges.blueprint_check, "built", lambda c: templates):
            status, message = far_ranges.run(ctx)
            self.assertEqual(status, "pass", message)
            self.assertIn("from 200 m", message)
            far = templates[assembly.FAR_NAME]
            self.assertEqual(far.props["min_draw_distance"], 20000.0)
            self.assertIs(far.props["visible_in_ray_tracing"], False)
            far.props["affect_distance_field_lighting"] = True
            status, message = far_ranges.run(ctx)
            self.assertEqual(status, "fail")
            self.assertIn("FarVersion has affect_distance_field_lighting on", message)
            far.props["affect_distance_field_lighting"] = False
            far.props["min_draw_distance"] = 0.0
            far.props["instance_min_draw_distance"] = 0
            status, message = far_ranges.run(ctx)
            self.assertEqual(status, "fail")
            self.assertIn("FarVersion draws up close", message)

    # A missing Blueprint fails when the send has something far to check.
    def test_missing_blueprint(self):
        ctx = Context([far_version()])
        with mock.patch.object(far_ranges.blueprint_check, "built", lambda c: None):
            self.assertEqual(far_ranges.run(ctx), ("fail", "The Blueprint BP_Villa is missing."))


if __name__ == "__main__":
    unittest.main()
