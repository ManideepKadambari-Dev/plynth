"""plynth-generator
{"format": "plynth-generator", "version": 1, "name": "Plain column",
 "description": "A square column made from a plain mesh.",
 "size": {"width": {"param": "width"}, "depth": {"param": "width", "times": 1, "plus": 0}, "height": {"param": "height"}},
 "params": [
  {"id": "width", "label": "Width", "type": "number", "unit": "m", "default": 0.4, "min": 0.1, "max": 2.0},
  {"id": "height", "label": "Height", "type": "number", "unit": "m", "default": "ceiling_height", "min": 0.5, "max": 10},
  {"id": "material", "label": "Material", "type": "material", "default": null}]}
"""

# Test file. Core reads the declaration above and never runs this.
def generate(gen):
    w, d, h = gen.size
    x, y = w / 2, d / 2
    verts = [(-x, -y, 0), (x, -y, 0), (x, y, 0), (-x, y, 0), (-x, -y, h), (x, -y, h), (x, y, h), (-x, y, h)]
    faces = [[3, 2, 1, 0], [4, 5, 6, 7], [0, 1, 5, 4], [1, 2, 6, 5], [2, 3, 7, 6], [3, 0, 4, 7]]
    return [gen.mesh_object("column", verts, faces)]
