"""The lamp lab check in the test editor (issue 296). After the lamp lab sample is sent at night, check() finds the
bulbs of the building's library lamps (the triangles of their bulb slots), and the building's lights, and for each
lamp of the lab's lamps.json:

- finds its own bulb near each place the lab expects one, no bigger than the lab's bulb,
- checks that each of those bulbs holds a light and that every light near the lamp sits inside a bulb,
- takes three night pictures from the lab's fixed camera for the lamp, aimed at its first bulb: as it is, with every
  light of the building off, and with the lights and the bulbs' glow off. Each bulb is measured where its box shows
  in the pictures and must be bright as it is, bright by its glow alone, and fall dark when its glow is off.

It writes lamp-lab.json with what it found to the output folder. The plain functions below need no engine, so they are
tested with a stand-in for it.
"""
import json
import math
import os
import statistics
import struct
import zlib

import unreal

# Plan metres to Unreal centimetres. The link places the building with its plan's x and y as Unreal's x and y (the
# building's frame mirrors y twice on the way) and the floor at height 0.
CM = 100.0
# How far from the place the lab expects a bulb one may be found, how close a light must be to count as near a lamp,
# and how far a light may stand outside a bulb's box and still be inside it, all in centimetres.
FIND_CM = 35.0
NEAR_CM = 60.0
INSIDE_CM = 2.0
# A found bulb may be this much longer on a side than the lab's bulb, in centimetres: a bigger box holds more than
# the bulb, such as its shade or the next bulb, and its middle is not the bulb's.
SIZE_CM = 3.0
# Triangles closer than this, in centimetres, belong to one bulb.
TOUCH_CM = 0.5
# The scene capture's field of view across the picture's width, and the picture's size (screenshot.WIDTH, HEIGHT).
FIELD_OF_VIEW = 40.0
PICTURE_WIDTH = 1280
PICTURE_HEIGHT = 720
# In the night picture the middle of each bulb must be at least this bright (0 to 255): lit and in view, not hidden.
BULB_BRIGHT = 150.0
# With every light of the building off, the bulb's own glow alone must still make its middle this bright.
GLOW_BRIGHT = 150.0
# With the glow off too the bulb's middle must fall to at most this share of its glow brightness, which proves the
# brightness is the bulb's glow and not light falling on it.
DARK_SHARE = 0.5
# The bulb is measured on a disc at its projected middle as wide as this share of its smaller seen side, so its
# outline and what is beside it stay out, and never narrower than DISC_MIN_PX.
DISC_SHARE = 0.25
DISC_MIN_PX = 1.5
# A point nearer the camera than this, in centimetres, is behind it or at it and has no place in the picture.
NEAR_CLIP_CM = 1.0
# The master material's parameters that make a bulb glow, set to nothing for the glow off picture, and the engine
# material a slot takes instead when its material cannot be changed that way.
GLOW_STRENGTH = "EmissiveStrength"
GLOW_COLOR = "EmissiveColor"
PLAIN_MATERIAL = "/Engine/EngineMaterials/DefaultMaterial"
REPORT_NAME = "lamp-lab.json"


# Reads an 8 bit RGB or RGBA PNG file and returns its width, height and rows of (red, green, blue) from the top.
def read_png(path):
    with open(path, "rb") as handle:
        data = handle.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("%s is not a PNG file" % path)
    position = 8
    width = height = channels = 0
    packed = b""
    while position < len(data):
        length = struct.unpack(">I", data[position:position + 4])[0]
        kind = data[position + 4:position + 8]
        body = data[position + 8:position + 8 + length]
        position += 12 + length
        if kind == b"IHDR":
            width, height, depth, colour = struct.unpack(">IIBB", body[:10])
            if depth != 8 or colour not in (2, 6) or body[12] != 0:
                raise ValueError("%s is not an 8 bit RGB or RGBA PNG without interlacing" % path)
            channels = 3 if colour == 2 else 4
        elif kind == b"IDAT":
            packed += body
        elif kind == b"IEND":
            break
    raw = zlib.decompress(packed)
    stride = width * channels
    rows = []
    previous = bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        row = unfilter(raw[start], bytearray(raw[start + 1:start + 1 + stride]), previous, channels)
        rows.append([(row[x], row[x + 1], row[x + 2]) for x in range(0, stride, channels)])
        previous = row
    return width, height, rows


# Undoes the PNG filter of one row, given the row above it and the bytes of one pixel.
def unfilter(kind, row, previous, step):
    for i in range(len(row)):
        left = row[i - step] if i >= step else 0
        up = previous[i]
        corner = previous[i - step] if i >= step else 0
        if kind == 1:
            row[i] = (row[i] + left) & 0xFF
        elif kind == 2:
            row[i] = (row[i] + up) & 0xFF
        elif kind == 3:
            row[i] = (row[i] + (left + up) // 2) & 0xFF
        elif kind == 4:
            guess = left + up - corner
            a, b, c = abs(guess - left), abs(guess - up), abs(guess - corner)
            best = left if a <= b and a <= c else (up if b <= c else corner)
            row[i] = (row[i] + best) & 0xFF
    return row


# Returns the brightness (0 to 255) of a pixel.
def brightness(pixel):
    return 0.2126 * pixel[0] + 0.7152 * pixel[1] + 0.0722 * pixel[2]


# Returns the camera's forward, right and up directions for a camera at eye looking at target, turned as the engine's
# look at rotation turns it: no roll, so right stays level. Unreal's y points right when looking along x.
def camera_axes(eye, target):
    d = [target[k] - eye[k] for k in range(3)]
    level = math.hypot(d[0], d[1])
    yaw = math.atan2(d[1], d[0]) if level > 1e-9 else 0.0
    pitch = math.atan2(d[2], level)
    cp, sp, cy, sy = math.cos(pitch), math.sin(pitch), math.cos(yaw), math.sin(yaw)
    return (cp * cy, cp * sy, sp), (-sy, cy, 0.0), (-sp * cy, -sp * sy, cp)


# Returns where a point shows in a picture taken from eye looking at target, as (x, y) pixels counted from the middle
# of the top left pixel, or None when the point is behind the camera.
def project(point, eye, target, width=PICTURE_WIDTH, height=PICTURE_HEIGHT, field_of_view=FIELD_OF_VIEW):
    forward, right, up = camera_axes(eye, target)
    d = [point[k] - eye[k] for k in range(3)]
    depth = sum(d[k] * forward[k] for k in range(3))
    if depth < NEAR_CLIP_CM:
        return None
    focal = (width / 2.0) / math.tan(math.radians(field_of_view) / 2.0)
    x = width / 2.0 - 0.5 + sum(d[k] * right[k] for k in range(3)) / depth * focal
    y = height / 2.0 - 0.5 - sum(d[k] * up[k] for k in range(3)) / depth * focal
    return x, y


# Returns where a box shows in a picture: its projected middle and the width and height in pixels its corners span,
# or None when part of it is behind the camera.
def projected_box(box, eye, target, width=PICTURE_WIDTH, height=PICTURE_HEIGHT, field_of_view=FIELD_OF_VIEW):
    corners = [project((box[i][0], box[j][1], box[k][2]), eye, target, width, height, field_of_view)
               for i in (0, 1) for j in (0, 1) for k in (0, 1)]
    middle = project(centre_of(box), eye, target, width, height, field_of_view)
    if middle is None or any(corner is None for corner in corners):
        return None
    xs, ys = [corner[0] for corner in corners], [corner[1] for corner in corners]
    return middle, max(xs) - min(xs), max(ys) - min(ys)


# Returns the median brightness of a disc of the picture round a pixel, or None when the pixel is outside the picture.
def disc_brightness(width, height, rows, middle, radius):
    cx, cy = middle
    if not (0.0 <= cx <= width - 1 and 0.0 <= cy <= height - 1):
        return None
    reach = int(math.ceil(radius)) + 1
    found = [brightness(rows[y][x])
             for y in range(max(0, int(cy) - reach), min(height, int(cy) + reach + 1))
             for x in range(max(0, int(cx) - reach), min(width, int(cx) + reach + 1))
             if math.hypot(x - cx, y - cy) <= radius]
    return statistics.median(found) if found else None


# Measures one bulb in a picture taken from eye looking at target: the median brightness of a disc at the middle of
# its box as the picture shows it, or None when it is not in the picture.
def bulb_brightness(width, height, rows, box, eye, target, field_of_view=FIELD_OF_VIEW):
    seen = projected_box(box, eye, target, width, height, field_of_view)
    if seen is None:
        return None
    middle, across, down = seen
    return disc_brightness(width, height, rows, middle, max(DISC_MIN_PX, DISC_SHARE * min(across, down)))


# Judges one bulb by its brightness as it is, by its glow alone and with its glow off, each None when the bulb was not
# in that picture. Returns what is wrong with it, or None when it passes.
def bulb_fault(lit, glow, dark):
    if lit is None or glow is None or dark is None:
        return "not in the picture"
    if lit < BULB_BRIGHT:
        return "dim at night (%.0f)" % lit
    if glow < GLOW_BRIGHT:
        return "dim by its glow alone (%.0f)" % glow
    if dark > DARK_SHARE * glow:
        return "as bright with its glow off (%.0f, glow %.0f)" % (dark, glow)
    return None


# Returns the box (low corner, high corner) of a list of points.
def box_of(points):
    return ([min(p[k] for p in points) for k in range(3)], [max(p[k] for p in points) for k in range(3)])


# True when two boxes touch or overlap, give or take TOUCH_CM.
def touching(a, b):
    return all(a[0][k] - TOUCH_CM <= b[1][k] and b[0][k] - TOUCH_CM <= a[1][k] for k in range(3))


# Returns the separate bulbs of a list of triangles as boxes: triangles whose boxes touch belong to one bulb.
def bulb_boxes(triangles):
    boxes = [box_of(t) for t in triangles]
    merged = True
    while merged:
        merged = False
        for i in range(len(boxes)):
            for j in range(i + 1, len(boxes)):
                if touching(boxes[i], boxes[j]):
                    boxes[i] = box_of([boxes[i][0], boxes[i][1], boxes[j][0], boxes[j][1]])
                    del boxes[j]
                    merged = True
                    break
            if merged:
                break
    return boxes


# Returns the middle of a box.
def centre_of(box):
    return [(box[0][k] + box[1][k]) / 2.0 for k in range(3)]


# Returns the side lengths of a box.
def size_of(box):
    return [box[1][k] - box[0][k] for k in range(3)]


# True when a found box is longer on some side than the lab's bulb of the given size in metres, beyond SIZE_CM. The
# sides are compared shortest to longest, so a lamp the import turned still fits.
def too_big(box, size):
    return any(have > want * CM + SIZE_CM for have, want in zip(sorted(size_of(box)), sorted(size)))


# True when a point is inside a box, give or take margin.
def inside(point, box, margin=INSIDE_CM):
    return all(box[0][k] - margin <= point[k] <= box[1][k] + margin for k in range(3))


# Returns the distance between two points.
def distance(a, b):
    return math.sqrt(sum((a[k] - b[k]) ** 2 for k in range(3)))


# Works out one lamp of the lab without a picture: the bulb found near each place it expects one (or None), each found
# bulb standing for one expected bulb only, nearest first; the lights in each; and the lights near the lamp that sit in
# no bulb. lights are (name, place) in centimetres.
def place_lamp(lamp, boxes, lights):
    expected = [[v * CM for v in bulb["centre"]] for bulb in lamp["bulbs"]]
    pairs = sorted((distance(centre_of(box), place), i, j) for i, place in enumerate(expected)
                   for j, box in enumerate(boxes) if distance(centre_of(box), place) <= FIND_CM)
    found = [None] * len(expected)
    taken = set()
    for _, i, j in pairs:
        if found[i] is None and j not in taken:
            found[i] = boxes[j]
            taken.add(j)
    held = [[name for name, place in lights if box is not None and inside(place, box)] for box in found]
    centres = [centre_of(box) if box is not None else place for box, place in zip(found, expected)]
    outside = [name for name, place in lights
               if any(distance(place, c) <= NEAR_CM for c in centres)
               and not any(box is not None and inside(place, box) for box in found)]
    big = [i for i, (box, bulb) in enumerate(zip(found, lamp["bulbs"])) if box is not None and too_big(box, bulb["size"])]
    return {"item": lamp["item"], "found": found, "held": held, "outside": outside, "too_big": big,
            "target": centres[0] if centres else None}


# Rounds a number for the report, keeping None.
def rounded(value):
    return None if value is None else round(value, 1)


# Turns what place_lamp found and the measures of its found bulbs into the lamp's entry of the report. measures has
# (as it is, glow alone, glow off) for each bulb, None for a bulb not found or not measured.
def lamp_entry(placed, pictures, measures):
    found = placed["found"]
    missing = sum(1 for box in found if box is None)
    dark = sum(1 for names, box in zip(placed["held"], found) if box is not None and not names)
    notes = []
    if missing:
        notes.append("%d of %d bulbs not found where expected" % (missing, len(found)))
    if dark:
        notes.append("%d bulbs hold no light" % dark)
    if placed["outside"]:
        notes.append("lights outside every bulb: %s" % ", ".join(placed["outside"]))
    for index in placed["too_big"]:
        notes.append("bulb %d is bigger than the lab's bulb (%s cm)" % (
            index + 1, " x ".join("%.0f" % v for v in size_of(found[index]))))
    bulbs = []
    for index, (box, measure) in enumerate(zip(found, measures)):
        if box is None:
            continue
        lit, glow, off = measure if measure is not None else (None, None, None)
        fault = bulb_fault(lit, glow, off)
        if fault:
            notes.append("bulb %d %s" % (index + 1, fault))
        bulbs.append({"bulb": index + 1, "centre": [round(v, 1) for v in centre_of(box)],
                      "size": [round(v, 1) for v in size_of(box)], "night": rounded(lit), "glow_alone": rounded(glow),
                      "glow_off": rounded(off), "note": fault or "ok"})
    return {"item": placed["item"], "passed": not notes, "bulbs": len(found), "missing": missing,
            "without_light": dark, "lights_outside": placed["outside"], "too_big": len(placed["too_big"]),
            "measured": bulbs, "pictures": pictures, "note": "; ".join(notes) or "ok"}


# Returns the world transforms a mesh component draws its mesh at: one for each instance of an instanced component,
# else its own.
def draw_transforms(component):
    if isinstance(component, unreal.InstancedStaticMeshComponent):
        found = []
        for index in range(component.get_instance_count()):
            got = component.get_instance_transform(index, True)
            if isinstance(got, tuple):
                got = next((part for part in got if isinstance(part, unreal.Transform)), None)
            if got is not None:
                found.append(got)
        return found
    return [component.get_world_transform()]


# Returns the indices of a mesh's material slots whose slot name or material names one of the bulb slots.
def bulb_slots_of(component, mesh, slots):
    names = [str(slot.get_editor_property("material_slot_name")) for slot in mesh.get_editor_property("static_materials")]
    materials = component.get_materials()
    found = []
    for index in range(max(len(names), len(materials))):
        texts = [names[index] if index < len(names) else ""]
        if index < len(materials) and materials[index] is not None:
            texts.append(materials[index].get_name())
        if any(slot in text.lower() for text in texts for slot in slots):
            found.append(index)
    return found


# Returns the actors of the building with the tag and the actors of their child actor components.
def building_actors(tag):
    ours = [a for a in unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()
            if tag in [str(t) for t in a.tags]]
    for actor in list(ours):
        for child in actor.get_components_by_class(unreal.ChildActorComponent):
            made = child.get_child_actor()
            if made is not None and made not in ours:
                ours.append(made)
    return ours


# Returns the world triangles of every bulb slot of the building's meshes, in centimetres, and the bulb slots as
# (mesh component, slot index).
def bulb_triangles(ours, slots, screenshot):
    found = []
    used = []
    for actor in ours:
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            mesh = component.get_editor_property("static_mesh")
            if mesh is None:
                continue
            indices = bulb_slots_of(component, mesh, slots)
            if not indices:
                continue
            used.extend((component, index) for index in indices)
            try:
                local = screenshot.source_triangles(mesh, indices)
            except Exception:
                local = []
            local = local or screenshot.section_triangles(mesh, indices)
            for transform in draw_transforms(component):
                for triangle in local:
                    found.append([screenshot.to_world(transform, corner) for corner in triangle])
    return found, used


# Returns the building's lights as (name, place in centimetres, light component).
def light_places(ours):
    found = []
    for actor in ours:
        for light in actor.get_components_by_class(unreal.LightComponent):
            if isinstance(light, unreal.DirectionalLightComponent):
                continue
            p = light.get_world_location()
            found.append(("%s.%s" % (actor.get_actor_label(), light.get_name()), (p.x, p.y, p.z), light))
    return found


# Turns the glow of the bulb slots off: each slot gets a copy of its material made at run time with no glow, or the
# engine's plain material when that cannot be made. Returns what to give back to each slot.
def glow_off(slots):
    kept = []
    for component, index in slots:
        original = component.get_material(index)
        kept.append((component, index, original))
        try:
            copy = component.create_dynamic_material_instance(index, original)
            copy.set_scalar_parameter_value(GLOW_STRENGTH, 0.0)
            copy.set_vector_parameter_value(GLOW_COLOR, unreal.LinearColor(0.0, 0.0, 0.0, 1.0))
        except Exception:
            component.set_material(index, unreal.load_asset(PLAIN_MATERIAL))
    return kept


# Gives each bulb slot back the material it had before glow_off.
def glow_back(kept):
    for component, index, original in kept:
        component.set_material(index, original)


# Saves a picture from eye looking at target to the path, after the engine has its shaders and textures ready, and
# returns the picture's width, height and rows, or None when no picture could be made.
def shoot(screenshot, path, eye, target):
    screenshot.capture(path, eye, target, FIELD_OF_VIEW)
    screenshot.wait_for_rendering()
    if not screenshot.capture(path, eye, target, FIELD_OF_VIEW):
        return None
    return read_png(path)


# Takes one picture of every lamp, each named with the suffix, and returns the brightness of each lamp's found bulbs
# in it (None for a bulb not found or not in the picture) and the pictures' paths.
def shoot_all(screenshot, placed_lamps, views, out_folder, suffix):
    values, paths = [], []
    for placed, (eye, target) in zip(placed_lamps, views):
        path = os.path.join(out_folder, "lamp-%s%s.png" % (placed["item"], suffix))
        picture = shoot(screenshot, path, eye, target)
        if picture is None:
            values.append([None] * len(placed["found"]))
            paths.append(None)
            continue
        width, height, rows = picture
        values.append([bulb_brightness(width, height, rows, box, eye, target) if box is not None else None
                       for box in placed["found"]])
        paths.append(path)
    return values, paths


# Runs the lamp lab check on the building of the send whose job file is given, with the lab's lamps.json, and writes
# lamp-lab.json and three night pictures of each lamp to the output folder. Returns the report.
def check(job_path, lamps_path, out_folder, scripts=None):
    import sys
    if scripts and scripts not in sys.path:
        sys.path.insert(0, scripts)
    from plynth_unreal import screenshot
    import plynth_test_level

    with open(job_path, encoding="utf-8") as handle:
        tag = json.load(handle)["level"]["tag"]
    with open(lamps_path, encoding="utf-8") as handle:
        lab = json.load(handle)
    os.makedirs(out_folder, exist_ok=True)
    ours = building_actors(tag)
    if not ours:
        raise RuntimeError("no actor has the tag %s" % tag)
    slots = sorted(set(slot.lower() for lamp in lab["lamps"] for slot in lamp["bulb_slots"]))
    triangles, bulb_slots = bulb_triangles(ours, slots, screenshot)
    boxes = bulb_boxes(triangles)
    lights = light_places(ours)
    places = [(name, place) for name, place, _ in lights]
    placed_lamps = [place_lamp(lamp, boxes, places) for lamp in lab["lamps"]]
    views = [([placed["target"][k] + lamp["camera"][k] * CM for k in range(3)], placed["target"])
             for placed, lamp in zip(placed_lamps, lab["lamps"])]
    shown = [light.is_visible() for _, _, light in lights]
    kept = []
    plynth_test_level.night_amount(1.0)
    try:
        lit, lit_paths = shoot_all(screenshot, placed_lamps, views, out_folder, "")
        for _, _, light in lights:
            light.set_visibility(False, False)
        glow, glow_paths = shoot_all(screenshot, placed_lamps, views, out_folder, "-glow")
        kept = glow_off(bulb_slots)
        off, off_paths = shoot_all(screenshot, placed_lamps, views, out_folder, "-glow-off")
    finally:
        glow_back(kept)
        for (_, _, light), visible in zip(lights, shown):
            light.set_visibility(visible, False)
        plynth_test_level.night_amount(0.0)
    entries = []
    for i, placed in enumerate(placed_lamps):
        measures = list(zip(lit[i], glow[i], off[i]))
        pictures = {"night": lit_paths[i], "glow_alone": glow_paths[i], "glow_off": off_paths[i]}
        entries.append(lamp_entry(placed, pictures, measures))
    report = {"bulbs_found": len(boxes), "lights": len(lights), "lamps": entries}
    with open(os.path.join(out_folder, REPORT_NAME), "w", encoding="utf-8") as handle:
        json.dump(report, handle, indent=2)
    return report
