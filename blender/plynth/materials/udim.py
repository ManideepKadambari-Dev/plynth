# The UV maps a material's images read and the layout of its UDIM tiles in one picture, for the asset maps.
import os

import bpy
import numpy as np

from . import encode, is_linear_file, linear_to_srgb, map_math, read_image, write_png
from .bakers import eevee_render
from .bakers.eevee_surface import face_loops, faces_using
from .coordinates import upstream
from .sources import blend
from .. import scene

LAYOUT_FOLDER = "udim_layouts"


# Returns (object, face indices) for every mesh object of the scene with faces that use the material.
def objects_using(material):
    found = []
    for obj in scene.mesh_objects(scene.scene_objects()):
        faces = faces_using(obj, material)
        if len(faces):
            found.append((obj, faces))
    return found


# Returns the name of the UV map a mesh renders with, or None when it has none.
def render_uv(mesh):
    layer = next((item for item in mesh.uv_layers if item.active_render), None)
    return layer.name if layer is not None else None


# Returns the image nodes upstream of the material's output and those upstream of the glTF settings group, which
# holds the occlusion, as two lists. Image nodes inside node groups are not looked at.
def image_nodes(material):
    tree = material.node_tree
    output = blend.output_node(tree)
    shading = images_feeding(output) if output is not None else []
    occlusion = []
    for node in tree.nodes:
        if node.type == "GROUP" and node.node_tree is not None and node.node_tree.name.startswith("glTF"):
            occlusion.extend(images_feeding(node))
    shading_names = {node.name for node in shading}
    return shading, [node for node in occlusion if node.name not in shading_names]


# Returns the image nodes among the nodes that feed a node.
def images_feeding(node):
    return [item for item in upstream(node) if item.bl_idname == "ShaderNodeTexImage" and item.image is not None]


# Returns the UV map an image node reads on the material's meshes: None for each mesh's render UV map, else its
# name.
def uv_of(node, renders):
    name, _ = eevee_render.coordinates_of(node)
    return None if name is None or all(name == render for render in renders) else name


# Says which UV map the maps of a material are laid out in. Returns (name, mixed, occlusion_apart): name is the one
# UV map other than the meshes' own that every image reads, or None; mixed is True when the images read several;
# occlusion_apart is True when a noted occlusion image reads a UV map the other images do not.
def uv_choice(material):
    renders = {render_uv(obj.data) for obj, _ in objects_using(material)}
    shading, occlusion = image_nodes(material)
    name, mixed = map_math.choose_uv_map(uv_of(node, renders) for node in shading)
    apart = any(uv_of(node, renders) != name for node in occlusion) if not mixed else False
    return name, mixed, apart


# Returns the tiled images a material reads and whether it reads other images beside them, looking at every image
# node of the material and its node groups.
def tiled_images(material):
    tiled, other = [], False
    for image, _, _ in eevee_render.image_uses(material):
        if image.source == "TILED":
            if image not in tiled:
                tiled.append(image)
        else:
            other = True
    return tiled, other


# Writes the tiles of a tiled image as one picture into the folder and loads it. A linear tile of a colour image is
# turned into sRGB, and deep tiles stay 16 bit. Returns the new image, or None when the tiles cannot be read or do
# not fit in one picture.
def lay_out_image(image, folder):
    pattern = bpy.path.abspath(image.filepath)
    tiles, deep, linear = {}, False, False
    for tile in image.tiles:
        path = map_math.udim_tile_path(pattern, tile.number)
        try:
            pixels, bits = read_image(path)
        except ValueError:
            return None
        deep = deep or bits > 8
        linear = linear or is_linear_file(path)
        tiles[tile.number] = pixels[:, :, :4]
    picture = map_math.layout_tiles(tiles)
    if picture is None:
        return None
    colour = image.colorspace_settings.name != "Non-Color"
    if linear and colour:
        picture = np.concatenate([linear_to_srgb(picture[:, :, :3]), picture[:, :, 3:]], axis=2)
    os.makedirs(folder, exist_ok=True)
    target = os.path.join(folder, "%s.png" % "".join(c if c.isalnum() else "_" for c in image.name))
    write_png(target, encode(np.clip(picture, 0.0, 1.0), deep))
    made = bpy.data.images.load(target, check_existing=False)
    made.colorspace_settings.name = "sRGB" if linear and colour else image.colorspace_settings.name
    made.alpha_mode = image.alpha_mode
    return made


# Moves the UVs of the faces that use the material from their UDIM tiles into the one picture, on the UV map the
# images read. Returns False, changing nothing, when a face lies in a tile the picture does not hold.
def move_uvs(material, uv_name, columns, rows, places):
    moves = []
    for obj, faces in objects_using(material):
        mesh = obj.data
        layer = mesh.uv_layers.get(uv_name) if uv_name else next(
            (item for item in mesh.uv_layers if item.active_render), None)
        if layer is None:
            return False
        uv = np.zeros(len(mesh.loops) * 2, dtype=np.float64)
        layer.data.foreach_get("uv", uv)
        uv = uv.reshape(-1, 2)
        starts, counts = face_loops(mesh)
        loops = np.concatenate([np.arange(starts[f], starts[f] + counts[f]) for f in faces])
        tiles = map_math.face_tiles([uv[starts[f]:starts[f] + counts[f]] for f in faces])
        if not map_math.tiles_held(tiles, places):
            return False
        moves.append((layer, uv, loops))
    done = set()
    for layer, uv, loops in moves:
        key = layer.as_pointer()
        if key in done:
            continue
        done.add(key)
        uv[loops] = map_math.move_udim_uvs(uv[loops], columns, rows)
        layer.data.foreach_set("uv", uv.ravel())
    return True


# Lays the UDIM tiles of a material out in one picture at full size, points its image nodes at it and moves the UVs
# of its faces to match. Returns None when the material has no tiles or they were laid out, or the reason they
# could not be, for the material's not exact list; nothing is changed then.
def lay_out(ctx, material):
    tiled, other = tiled_images(material)
    if not tiled:
        return None
    if other:
        return "UDIM tiles beside other images"
    numbers = {tuple(sorted(tile.number for tile in image.tiles)) for image in tiled}
    if len(numbers) != 1:
        return "UDIM tiles that differ between its maps"
    uv_names = {name for _, name, _ in eevee_render.image_uses(material)}
    if len(uv_names) != 1:
        return "UDIM tiles on several UV maps"
    columns, rows, places = map_math.udim_grid(next(iter(numbers)))
    folder = os.path.join(ctx.work_folder, LAYOUT_FOLDER)
    made = {}
    for image in tiled:
        picture = lay_out_image(image, folder)
        if picture is None:
            for done in made.values():
                bpy.data.images.remove(done)
            return "UDIM tiles that could not be laid out in one picture"
        made[image.name] = picture
    if not move_uvs(material, next(iter(uv_names)), columns, rows, places):
        for done in made.values():
            bpy.data.images.remove(done)
        return "UDIM faces outside its tiles"
    for tree in trees_of(material):
        for node in tree.nodes:
            if node.bl_idname == "ShaderNodeTexImage" and node.image is not None and node.image.name in made:
                node.image = made[node.image.name]
    return None


# Returns the node tree of a material and those of the node groups inside it.
def trees_of(material):
    found, pending, seen = [], [material.node_tree], set()
    while pending:
        tree = pending.pop()
        if tree is None or tree.as_pointer() in seen:
            continue
        seen.add(tree.as_pointer())
        found.append(tree)
        pending.extend(node.node_tree for node in tree.nodes if node.bl_idname == "ShaderNodeGroup")
    return found
