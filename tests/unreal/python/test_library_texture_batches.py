import os
import sys
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import fake_engine  # noqa: E402,F401
from plynth_unreal import link, registry  # noqa: E402
from plynth_unreal.errors import LinkError  # noqa: E402
from plynth_unreal.steps import library_textures  # noqa: E402

MB = 1024 * 1024


def entry(name, size=MB):
    return {"import": True, "path": "/Game/Plynth/Library/Textures/" + name, "kind": None, "action": "created",
            "file": "C:/lib/" + name + ".png", "name": name, "role": "base_color", "content": "a" * 16,
            "source": "texture:" + "a" * 16 + ":base_color", "bytes": size}


class FakePlugin:
    def __init__(self, fits=True):
        self.fits = fits
        self.waited = []
        self.finished = []

    def wait_for_memory(self, estimate):
        self.waited.append(estimate)
        return self.fits

    def finish_texture_batch(self, paths):
        self.finished.append(list(paths))
        return "%d textures" % len(paths)


class FakeResult:
    def __init__(self):
        self.notes = []
        self.assets = []

    def note(self, text):
        self.notes.append(text)

    def asset(self, path, kind, action):
        self.assets.append((path, kind, action))


class FakeCtx:
    library_textures_folder = "/Game/Plynth/Library/Textures"

    def __init__(self):
        self.result = FakeResult()


class LibraryTextureBatchTests(unittest.TestCase):
    def test_a_texture_is_estimated_at_width_height_four_bytes_and_a_half_more(self):
        self.assertEqual(library_textures.estimate_bytes({"width": 1024, "height": 1024}), int(1024 * 1024 * 4 * 1.5))
        self.assertEqual(library_textures.estimate_bytes(None), int(4096 * 4096 * 4 * 1.5))

    def test_batches_stop_at_the_file_count_and_the_memory_limit(self):
        many = [entry("T%d" % number) for number in range(70)]
        sizes = [len(batch) for batch in library_textures.split_batches(many)]
        self.assertEqual(sizes, [32, 32, 6])
        big = [entry("A", 600 * MB), entry("B", 600 * MB), entry("C", 2000 * MB), entry("D", MB)]
        batches = library_textures.split_batches(big)
        self.assertEqual([[item["name"] for item in batch] for batch in batches], [["A"], ["B"], ["C"], ["D"]])

    def test_every_batch_waits_for_memory_and_is_finished_with_the_plugin(self):
        plugin = FakePlugin()
        ctx = FakeCtx()
        plan = [entry("T%d" % number) for number in range(40)]
        textures = lambda folder, files: [mock.Mock() for _ in files]  # noqa: E731
        with mock.patch.object(library_textures.link_bundle, "plugin_library", return_value=plugin), \
                mock.patch.object(library_textures.importing, "import_textures", side_effect=textures), \
                mock.patch.object(library_textures.texture_settings, "apply"), \
                mock.patch.object(library_textures.ue, "set_tag"), \
                mock.patch.object(library_textures.ue, "kind_of", return_value="texture"):
            library_textures.finish(ctx, plan)
        self.assertEqual(len(plugin.waited), 2)
        self.assertEqual([len(paths) for paths in plugin.finished], [32, 8])
        self.assertEqual(len(ctx.result.notes), 2)
        self.assertEqual(len(ctx.result.assets), 40)

    def test_not_enough_memory_stops_before_the_batch_starts(self):
        plugin = FakePlugin(fits=False)
        ctx = FakeCtx()
        with mock.patch.object(library_textures.link_bundle, "plugin_library", return_value=plugin), \
                mock.patch.object(library_textures.importing, "import_textures") as imported:
            with self.assertRaises(LinkError):
                library_textures.finish(ctx, [entry("T1")])
        imported.assert_not_called()

    def test_the_next_batches_are_read_ahead_until_one_has_no_room(self):
        plugin = FakePlugin()
        asked = []
        plugin.read_textures_ahead = lambda files, size: asked.append((files, size)) or len(asked) < 2
        batches = [[entry("A", 5)], [entry("B", 6), entry("C", 7)], [entry("D", 8)]]
        library_textures.read_ahead(plugin, batches)
        self.assertEqual(asked, [(["C:/lib/A.png"], 5), (["C:/lib/B.png", "C:/lib/C.png"], 13)])
        library_textures.read_ahead(FakePlugin(), batches)
        library_textures.read_ahead(None, batches)


class StoppedSendTests(unittest.TestCase):
    # Pictures read ahead for a send that stopped must be let go, or the next send could take them.
    def test_a_step_that_fails_releases_the_memory(self):
        for error in (LinkError("material_failed", "no"), ValueError("no")):
            step = mock.Mock(code="material_failed")
            step.name = "library_textures"
            step.applies.return_value = True
            step.run.side_effect = error
            ctx = mock.Mock()
            order = []
            with mock.patch.object(registry.STEPS, "ordered", return_value=[step]), \
                    mock.patch.object(library_textures.link_bundle, "bundle_job", return_value=False), \
                    mock.patch.object(link, "release_memory", lambda result: order.append("release")), \
                    mock.patch.object(link, "finish", lambda *_: order.append("finish")):
                link.deliver_steps(ctx, {"action": "send"}, mock.Mock(), "result.json", 0.0)
            self.assertEqual(order, ["release", "finish"])


if __name__ == "__main__":
    unittest.main()
