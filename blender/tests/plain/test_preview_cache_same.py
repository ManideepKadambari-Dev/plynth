"""Tests that preview copies come out the same with no library cache, a cold one and a warm one, and that a warm one
scales nothing, in plain Python with a stand-in for Blender: python -I test_preview_cache_same.py"""
import importlib.util
import os
import struct
import sys
import tempfile
import types
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
PLYNTH = os.path.normpath(os.path.join(HERE, "..", "..", "plynth"))
PACKAGE = "plynth_preview_stub"
LIMIT = 1024


# Returns the bytes of a PNG with the size in its header and no pixels worth reading.
def png_bytes(width, height):
    def chunk(kind, body):
        block = kind + body
        return struct.pack(">I", len(body)) + block + struct.pack(">I", zlib.crc32(block) & 0xFFFFFFFF)

    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(b"\x00")) + chunk(b"IEND", b"")


class Blender:
    # Counts what the stand-in Blender is asked to do: size reads (each one a decode) and saved copies.
    def __init__(self):
        self.size_reads = 0
        self.saves = 0
        self.loaded = []


class ScaledImage:
    # A copy of an image that writes its source, size, format and colour space as its bytes, so two copies made
    # the same way are byte equal.
    def __init__(self, blender, source, colorspace):
        self.blender = blender
        self.source = source
        self.colorspace_settings = types.SimpleNamespace(name=colorspace)
        self.width = self.height = 0
        self.filepath_raw = ""
        self.file_format = ""

    # Scales the copy.
    def scale(self, width, height):
        self.width, self.height = width, height

    # Writes the copy as a PNG with the scaled size in its header and the rest as plain text.
    def save(self):
        self.blender.saves += 1
        text = "%s|%s|%s" % (os.path.basename(self.source), self.file_format, self.colorspace_settings.name)
        with open(self.filepath_raw, "wb") as handle:
            handle.write(png_bytes(self.width, self.height) + text.encode("utf-8"))


class Image:
    # An image datablock whose size, like Blender's, costs a decode on every read.
    def __init__(self, blender, path, colorspace="sRGB"):
        self.blender = blender
        self.filepath = path
        self.packed_file = None
        self.colorspace_settings = types.SimpleNamespace(name=colorspace)

    @property
    def size(self):
        self.blender.size_reads += 1
        with open(self.filepath, "rb") as handle:
            head = handle.read(24)
        return int.from_bytes(head[16:20], "big"), int.from_bytes(head[20:24], "big")

    # Makes a copy held in memory.
    def copy(self):
        return ScaledImage(self.blender, self.filepath, self.colorspace_settings.name)


class Images:
    # The bpy.data.images collection: loads remember their path, removes do nothing.
    def __init__(self, blender):
        self.blender = blender

    # Loads an image file.
    def load(self, path, check_existing=False):
        self.blender.loaded.append(path)
        return Image(self.blender, path)

    # Removes an image.
    def remove(self, image):
        pass


# Loads preview_textures.py with a stand-in bpy and the real cache, pathfit and picture header modules.
def load_previews(blender):
    fake_bpy = types.ModuleType("bpy")
    fake_bpy.data = types.SimpleNamespace(images=Images(blender))
    fake_bpy.path = types.SimpleNamespace(abspath=lambda path: path)
    fake_bpy.app = types.SimpleNamespace(version_string="5.2.0")
    package = types.ModuleType(PACKAGE)
    package.__path__ = [PLYNTH]
    building = types.ModuleType(PACKAGE + ".building")
    building.__path__ = [os.path.join(PLYNTH, "building")]
    names = ["bpy", PACKAGE, PACKAGE + ".building"] + [PACKAGE + "." + n for n in ("cache", "pathfit", "imagehead")]
    saved = {name: sys.modules.get(name) for name in names}
    sys.modules.update({"bpy": fake_bpy, PACKAGE: package, PACKAGE + ".building": building})
    try:
        for name in ("cache", "pathfit", "imagehead"):
            spec = importlib.util.spec_from_file_location(PACKAGE + "." + name, os.path.join(PLYNTH, name + ".py"))
            module = importlib.util.module_from_spec(spec)
            sys.modules[PACKAGE + "." + name] = module
            spec.loader.exec_module(module)
        spec = importlib.util.spec_from_file_location(PACKAGE + ".building.preview_textures",
                                                      os.path.join(PLYNTH, "building", "preview_textures.py"))
        previews = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(previews)
    finally:
        for name, module in saved.items():
            if module is None:
                sys.modules.pop(name, None)
            else:
                sys.modules[name] = module
    return previews


# The preview copies the way the build made them before the library cache, on the given module's helpers.
def old_make_preview_copies(p, ctx, objects):
    limit = ctx.params["preview_texture_size"]
    folder = os.path.join(ctx.params["output_folder"], ctx.params["preview_textures_folder"])
    names = p.owners(ctx)
    copies = {}
    loaded = {}
    used = set()
    done = set()
    for obj in objects:
        for mat in obj.data.materials:
            if mat is None or mat.name in done or mat.node_tree is None or mat.name not in names:
                continue
            done.add(mat.name)
            for node in mat.node_tree.nodes:
                if node.type != "TEX_IMAGE" or node.image is None or not node.image.filepath:
                    continue
                source = p.bpy.path.abspath(node.image.filepath)
                if not os.path.isfile(source) or max(node.image.size) <= limit:
                    continue
                key = p.normal_path(source)
                if key not in copies:
                    channel = node.label if node.label in p.CHANNELS else "image"
                    extension = p.copy_target(source, "x", folder)[1]
                    stem = p.unique_stem(p.pathfit.fit_stem(folder, "%s_%s" % (names[mat.name], channel), extension),
                                         used)
                    os.makedirs(folder, exist_ok=True)
                    target, _ = p.copy_target(source, stem, folder)
                    size = p.copy_size(*node.image.size, limit)
                    if p.copy_is_current(source, target, size):
                        copies[key] = target
                    else:
                        copies[key] = p.write_copy(node.image, source, stem, folder, limit)
                if key not in loaded:
                    image = p.bpy.data.images.load(copies[key], check_existing=False)
                    image.colorspace_settings.name = node.image.colorspace_settings.name
                    loaded[key] = image
                node.image = loaded[key]
    p.clear_old_copies(folder, {p.normal_path(path) for path in copies.values()})
    return copies


class Context:
    # Holds a job's params and state as the worker's context does.
    def __init__(self, params, state):
        self.params = params
        self.state = state


class PreviewCacheTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.root = self.folder.name
        self.sources = os.path.join(self.root, "library", "materials")
        os.makedirs(self.sources)
        self.files = {}
        for name, size in (("oak_base_color.png", (4096, 4096)), ("oak_normal.png", (4096, 2048)),
                           ("tile_base_color.png", (2048, 1024)), ("small_roughness.png", (512, 512)),
                           ("chair_base_color.png", (3000, 1000))):
            path = os.path.join(self.sources, name).replace("\\", "/")
            with open(path, "wb") as handle:
                handle.write(png_bytes(*size))
            os.utime(path, ns=(1_600_000_000_000_000_000, 1_600_000_000_000_000_000 + len(name)))
            self.files[name] = path

    def tearDown(self):
        self.folder.cleanup()

    # Builds the stand-in scene: three materials over two objects, one map shared by two materials and one map
    # small enough to need no copy.
    def scene(self, blender):
        def node(name, label, colorspace="sRGB"):
            return types.SimpleNamespace(type="TEX_IMAGE", label=label,
                                         image=Image(blender, self.files[name], colorspace))

        def material(name, nodes):
            return types.SimpleNamespace(name=name, node_tree=types.SimpleNamespace(nodes=nodes))

        oak = material("Oak", [node("oak_base_color.png", "base_color"), node("oak_normal.png", "normal", "Non-Color"),
                               node("small_roughness.png", "roughness", "Non-Color")])
        tile = material("Tile", [node("tile_base_color.png", "base_color"),
                                 node("oak_normal.png", "normal", "Non-Color")])
        chair = material("Chair", [node("chair_base_color.png", "base_color")])
        objects = [types.SimpleNamespace(data=types.SimpleNamespace(materials=[oak, None, tile])),
                   types.SimpleNamespace(data=types.SimpleNamespace(materials=[chair, oak]))]
        state = {"built_materials": [{"name": "Oak", "material": "oak"}, {"name": "Tile", "material": "tile"}],
                 "asset_materials": [{"name": "Chair", "asset": "chair"}]}
        return objects, state

    # Runs the preview copies for a project folder, with or without the library cache, and returns what came out:
    # the files of the preview folder with their bytes and change times, the copies by file name, the file each
    # node shows, and the stand-in Blender's counts.
    def run_copies(self, project, library, old=False):
        blender = Blender()
        previews = load_previews(blender)
        objects, state = self.scene(blender)
        params = {"preview_texture_size": LIMIT, "output_folder": project, "preview_textures_folder": "preview"}
        if library is not None:
            params["cache"] = {"folder": os.path.join(project, "cache"), "version": 1, "library_folder": library}
        if old:
            copies = old_make_preview_copies(previews, Context(params, state), objects)
        else:
            copies = previews.make_preview_copies(Context(params, state), objects)
        folder = os.path.join(project, "preview")
        files = {}
        for name in sorted(os.listdir(folder)):
            path = os.path.join(folder, name)
            with open(path, "rb") as handle:
                files[name] = (handle.read(), os.stat(path).st_mtime_ns)
        shown = [os.path.basename(node.image.filepath) for obj in objects for mat in obj.data.materials if mat
                 for node in mat.node_tree.nodes]
        named = {os.path.basename(key): os.path.basename(path) for key, path in copies.items()}
        loaded = [os.path.basename(path) for path in blender.loaded]
        return {"files": files, "copies": named, "shown": shown, "loaded": loaded}, blender

    # The new code gives what the code before the library cache gave, on a new project and on a second build.
    def test_same_as_before(self):
        library = os.path.join(self.root, "library", "cache", "build")
        before, _ = self.run_copies(os.path.join(self.root, "before"), None, old=True)
        now, _ = self.run_copies(os.path.join(self.root, "now"), library)
        self.assertEqual(before, now)
        before_again, _ = self.run_copies(os.path.join(self.root, "before"), None, old=True)
        now_again, _ = self.run_copies(os.path.join(self.root, "now"), library)
        self.assertEqual(before_again, now_again)
        self.assertEqual(before, before_again)

    # No library, a cold library and a warm library give byte equal copies with equal change times, the same
    # names and the same images on every node; the warm library scales and decodes nothing.
    def test_cold_and_warm_library_give_the_same_copies(self):
        library = os.path.join(self.root, "library", "cache", "build")
        plain, plain_blender = self.run_copies(os.path.join(self.root, "plain"), None)
        cold, cold_blender = self.run_copies(os.path.join(self.root, "cold"), library)
        warm, warm_blender = self.run_copies(os.path.join(self.root, "warm"), library)
        self.assertEqual(len(plain["files"]), 4)
        self.assertEqual(plain, cold)
        self.assertEqual(plain, warm)
        self.assertEqual(plain_blender.saves, 4)
        self.assertEqual(cold_blender.saves, 4)
        self.assertEqual(warm_blender.saves, 0)
        self.assertEqual(warm_blender.size_reads, 0)
        self.assertTrue(os.path.isdir(os.path.join(library, "previews")))

    # A second build of the same project keeps its copies and writes nothing, with or without the library.
    def test_kept_copies_are_not_written_again(self):
        library = os.path.join(self.root, "library", "cache", "build")
        project = os.path.join(self.root, "project")
        first, _ = self.run_copies(project, library)
        again, blender = self.run_copies(project, library)
        self.assertEqual(first, again)
        self.assertEqual(blender.saves, 0)
        self.assertEqual(blender.size_reads, 0)

    # A changed source file is not taken from the library: it is scaled again, and the copy follows the new file.
    def test_changed_source_misses_the_library(self):
        library = os.path.join(self.root, "library", "cache", "build")
        self.run_copies(os.path.join(self.root, "first"), library)
        path = self.files["chair_base_color.png"]
        with open(path, "wb") as handle:
            handle.write(png_bytes(3000, 2000))
        later, blender = self.run_copies(os.path.join(self.root, "second"), library)
        plain, _ = self.run_copies(os.path.join(self.root, "plain"), None)
        self.assertEqual(blender.saves, 1)
        self.assertEqual(later, plain)

    # A library entry whose kept file is gone is a miss, so the copy is made again the same way.
    def test_missing_kept_file_is_made_again(self):
        library = os.path.join(self.root, "library", "cache", "build")
        self.run_copies(os.path.join(self.root, "first"), library)
        kept = os.path.join(library, "previews")
        for name in os.listdir(kept):
            if name.endswith(".png"):
                os.remove(os.path.join(kept, name))
        later, blender = self.run_copies(os.path.join(self.root, "second"), library)
        plain, _ = self.run_copies(os.path.join(self.root, "plain"), None)
        self.assertEqual(blender.saves, 4)
        self.assertEqual(later, plain)


if __name__ == "__main__":
    unittest.main()
