import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402,F401
from plynth_unreal import accent_glow, light_scale  # noqa: E402


class Ctx:
    # Holds what the glow reads: the assembly's glow entries and the job, which may set a fixed light scale.
    def __init__(self, glow=None, **job):
        self.glow = glow or []
        self.job = job


# Returns a planned instance with nothing switched on.
def wanted():
    return {"switches": {}, "scalars": {}, "vectors": {}, "textures": {}}


class AccentGlowTests(unittest.TestCase):
    # Each material takes the brightest strip that shows it; entries without a material or a number are skipped.
    def test_glow_by_material(self):
        entries = [{"light": "ls1", "material": "Strip", "nits": 1000.0}, {"light": "ls2", "material": "Strip", "nits": 4775.0},
                   {"light": "ls3", "material": None, "nits": 50.0}, {"light": "ls4", "material": "Other", "nits": True}]
        self.assertEqual(accent_glow.glow_by_material(entries), {"Strip": 4775.0})
        self.assertEqual(accent_glow.glow_by_material(None), {})

    # The strength is the luminance times the light scale, never above the cap that keeps Lumen calm.
    def test_strength(self):
        self.assertAlmostEqual(accent_glow.strength(4775.0, 0.16), 764.0)
        self.assertAlmostEqual(accent_glow.strength(4775.0, 1.0), accent_glow.MAX_STRENGTH)
        self.assertAlmostEqual(accent_glow.strength(0.0, 0.5), 0.0)

    # A fixed light scale sets the glow of the strip's material and turns its glow on; other materials stay as planned.
    def test_apply_with_a_fixed_scale(self):
        ctx = Ctx([{"light": "ls1", "material": "Strip", "nits": 4000.0}], light_scale=0.01)
        plan = wanted()
        self.assertTrue(accent_glow.apply(ctx, {"key": "Strip"}, plan))
        self.assertEqual(plan["switches"], {"UseEmissive": True})
        self.assertAlmostEqual(plan["scalars"]["EmissiveStrength"], 40.0)
        other = wanted()
        self.assertFalse(accent_glow.apply(ctx, {"key": "Plaster"}, other))
        self.assertEqual(other, wanted())

    # Without a fixed scale the glow follows the level's sun, as the lights do, and the scale is worked out once.
    def test_apply_follows_the_sun(self):
        ctx = Ctx([{"light": "ls1", "material": "Strip", "nits": 2000.0}])
        with mock.patch.object(light_scale, "level_sun_lux", return_value=20.0) as sun:
            plan = wanted()
            accent_glow.apply(ctx, {"key": "Strip"}, plan)
            accent_glow.apply(ctx, {"key": "Strip"}, wanted())
        self.assertEqual(sun.call_count, 1)
        self.assertAlmostEqual(plan["scalars"]["EmissiveStrength"], 2000.0 * light_scale.scale_for(20.0))

    # A job without an assembly file has no glow and reads nothing.
    def test_no_assembly_no_glow(self):
        ctx = Ctx()
        self.assertEqual(accent_glow.glow_entries(ctx), [])
        plan = wanted()
        self.assertFalse(accent_glow.apply(ctx, {"key": "Strip"}, plan))


if __name__ == "__main__":
    unittest.main()
