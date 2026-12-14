"""The lamp lab check in the test editor (issue 296). After the lamp lab sample is sent at night, check() finds the
bulbs of the building's library lamps (the triangles of their bulb slots), and the building's lights, and for each
lamp of the lab's lamps.json:

- finds a bulb near each place the lab expects one,
- checks that each of those bulbs holds a light and that every light near the lamp sits inside a bulb,
- takes a night picture from the lab's fixed camera for the lamp, aimed at its first bulb, and checks that the bulb's
  pixels are bright and brighter than a ring round them.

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
# Triangles closer than this, in centimetres, belong to one bulb.
TOUCH_CM = 0.5
FIELD_OF_VIEW = 40.0
# The bulb's middle must be at least this bright (0 to 255) and the ring round it at most this share of it.
BULB_BRIGHT = 150.0
RING_SHARE = 0.8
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


# Measures a picture aimed at a bulb: the median brightness of a disc on the bulb at the middle and of a ring round
# it. radius is the bulb's half size seen from the camera, in pixels.
def bulb_contrast(width, height, rows, radius):
    cx, cy = (width - 1) / 2.0, (height - 1) / 2.0
    inner = max(1.5, 0.5 * radius)
    ring_from = max(2.0 * radius, inner + 3.0)
    ring_to = ring_from * 1.5 + 3.0
    disc, ring = [], []
    reach = int(math.ceil(ring_to)) + 1
    for y in range(max(0, int(cy) - reach), min(height, int(cy) + reach + 1)):
        for x in range(max(0, int(cx) - reach), min(width, int(cx) + reach + 1)):
            d = math.hypot(x - cx, y - cy)
            if d <= inner:
                disc.append(brightness(rows[y][x]))
            elif ring_from <= d <= ring_to:
                ring.append(brightness(rows[y][x]))
    return statistics.median(disc) if disc else 0.0, statistics.median(ring) if ring else 0.0


# Returns how many pixels across half of a thing of the given size looks from a distance, both in centimetres.
def seen_radius(size_cm, distance_cm, picture_width, field_of_view=FIELD_OF_VIEW):
    return (size_cm / 2.0) / max(distance_cm, 1e-6) / math.tan(math.radians(field_of_view) / 2.0) * (picture_width / 2.0)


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


# True when a point is inside a box, give or take margin.
def inside(point, box, margin=INSIDE_CM):
    return all(box[0][k] - margin <= point[k] <= box[1][k] + margin for k in range(3))


# Returns the distance between two points.
def distance(a, b):
    return math.sqrt(sum((a[k] - b[k]) ** 2 for k in range(3)))


# Works out one lamp of the lab without a picture: the bulb found near each place it expects one (or None), the lights
# in each, and the lights near the lamp that sit in no bulb. lights are (name, place) in centimetres.
def place_lamp(lamp, boxes, lights):
    found = []
    for bulb in lamp["bulbs"]:
        expected = [v * CM for v in bulb["centre"]]
        nearest = min(boxes, key=lambda box: distance(centre_of(box), expected), default=None)
        if nearest is not None and distance(centre_of(nearest), expected) <= FIND_CM:
            found.append(nearest)
        else:
            found.append(None)
    held = [[name for name, place in lights if box is not None and inside(place, box)] for box in found]
    centres = [centre_of(box) if box is not None else [v * CM for v in bulb["centre"]]
               for box, bulb in zip(found, lamp["bulbs"])]
    outside = [name for name, place in lights
               if any(distance(place, c) <= NEAR_CM for c in centres)
               and not any(box is not None and inside(place, box) for box in found)]
    return {"item": lamp["item"], "found": found, "held": held, "outside": outside,
            "target": centres[0] if centres else None}


# Turns what place_lamp found and the picture's measure into the lamp's entry of the report.
def lamp_entry(placed, picture, on, around):
    missing = sum(1 for box in placed["found"] if box is None)
    dark = sum(1 for names, box in zip(placed["held"], placed["found"]) if box is not None and not names)
    bright = on >= BULB_BRIGHT and around <= RING_SHARE * on
    notes = []
    if missing:
        notes.append("%d of %d bulbs not found where expected" % (missing, len(placed["found"])))
    if dark:
        notes.append("%d bulbs hold no light" % dark)
    if placed["outside"]:
        notes.append("lights outside every bulb: %s" % ", ".join(placed["outside"]))
    if not bright:
        notes.append("bulb brightness %.0f, round it %.0f" % (on, around))
    return {"item": placed["item"], "passed": not notes, "bulbs": len(placed["found"]), "missing": missing,
            "without_light": dark, "lights_outside": placed["outside"], "bulb_brightness": round(on, 1),
            "around_brightness": round(around, 1), "picture": picture, "note": "; ".join(notes) or "ok"}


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


# Returns the world triangles of every bulb slot of the building's meshes, in centimetres.
def bulb_triangles(ours, slots, screenshot):
    found = []
    for actor in ours:
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            mesh = component.get_editor_property("static_mesh")
            if mesh is None:
                continue
            indices = bulb_slots_of(component, mesh, slots)
            if not indices:
                continue
            try:
                local = screenshot.source_triangles(mesh, indices)
            except Exception:
                local = []
            local = local or screenshot.section_triangles(mesh, indices)
            for transform in draw_transforms(component):
                for triangle in local:
                    found.append([screenshot.to_world(transform, corner) for corner in triangle])
    return found


# Returns the building's lights as (name, place in centimetres).
def light_places(ours):
    found = []
    for actor in ours:
        for light in actor.get_components_by_class(unreal.LightComponent):
            if isinstance(light, unreal.DirectionalLightComponent):
                continue
            p = light.get_world_location()
            found.append(("%s.%s" % (actor.get_actor_label(), light.get_name()), (p.x, p.y, p.z)))
    return found


# Runs the lamp lab check on the building of the send whose job file is given, with the lab's lamps.json, and writes
# lamp-lab.json and a night picture of each lamp to the output folder. Returns the report.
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
    boxes = bulb_boxes(bulb_triangles(ours, slots, screenshot))
    lights = light_places(ours)
    entries = []
    plynth_test_level.night_amount(1.0)
    try:
        for lamp in lab["lamps"]:
            placed = place_lamp(lamp, boxes, lights)
            picture = os.path.join(out_folder, "lamp-%s.png" % lamp["item"])
            on = around = 0.0
            target = placed["target"]
            eye = [target[k] + lamp["camera"][k] * CM for k in range(3)]
            screenshot.capture(picture, eye, target, FIELD_OF_VIEW)
            screenshot.wait_for_rendering()
            if screenshot.capture(picture, eye, target, FIELD_OF_VIEW):
                width, height, rows = read_png(picture)
                first = placed["found"][0]
                sizes = sorted(first[1][k] - first[0][k] for k in range(3)) if first else sorted(
                    v * CM for v in lamp["bulbs"][0]["size"])
                on, around = bulb_contrast(width, height, rows, seen_radius(sizes[1], distance(eye, target), width))
            else:
                picture = None
            entries.append(lamp_entry(placed, picture, on, around))
    finally:
        plynth_test_level.night_amount(0.0)
    report = {"bulbs_found": len(boxes), "lights": len(lights), "lamps": entries}
    with open(os.path.join(out_folder, REPORT_NAME), "w", encoding="utf-8") as handle:
        json.dump(report, handle, indent=2)
    return report
