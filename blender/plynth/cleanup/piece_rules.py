# Issue 294: the separate pieces of each material of an asset, so a lamp's light can sit inside its bulb. Plain Python,
# so it can be tested without Blender.

# Pieces closer than this, in metres, count as touching (core AssetLight.cpp kTouching).
TOUCHING = 0.005
# A material of more pieces than this is listed as one piece for all (core kMaxMaterialPieces).
MAX_PIECES = 16
# A material of more faces or islands than these is not split: no bulb is that big, and it saves time.
MAX_FACES = 200000
MAX_ISLANDS = 2000
DIGITS = 6


# Returns the root of an item in a union of sets kept as a dict of parents, shortening the path on the way.
def root(parents, item):
    while parents[item] != item:
        parents[item] = parents[parents[item]]
        item = parents[item]
    return item


# Returns the islands of a list of faces, each a list of point ids and its area: groups of faces that share a point.
# Each island is (low corner, high corner, area).
def islands(faces, points):
    parents = {}
    for ids, _ in faces:
        for point in ids:
            parents.setdefault(point, point)
        first = root(parents, ids[0])
        for point in ids[1:]:
            other = root(parents, point)
            if other != first:
                parents[other] = first
    boxes = {}
    for ids, area in faces:
        key = root(parents, ids[0])
        low, high, total = boxes.get(key, ([float("inf")] * 3, [float("-inf")] * 3, 0.0))
        for point in ids:
            for axis in range(3):
                low[axis] = min(low[axis], points[point][axis])
                high[axis] = max(high[axis], points[point][axis])
        boxes[key] = (low, high, total + area)
    return list(boxes.values())


# True when two boxes touch or overlap.
def touching(a, b):
    return all(a[0][axis] - TOUCHING <= b[1][axis] and b[0][axis] - TOUCHING <= a[1][axis] for axis in range(3))


# Returns one box holding all the given boxes, with their areas added.
def joined(boxes):
    low = [min(box[0][axis] for box in boxes) for axis in range(3)]
    high = [max(box[1][axis] for box in boxes) for axis in range(3)]
    return low, high, sum(box[2] for box in boxes)


# Joins the boxes that touch, again and again until none do.
def merge(boxes):
    boxes = list(boxes)
    merged = True
    while merged:
        merged = False
        for i in range(len(boxes)):
            for j in range(i + 1, len(boxes)):
                if touching(boxes[i], boxes[j]):
                    boxes[i] = joined([boxes[i], boxes[j]])
                    del boxes[j]
                    merged = True
                    break
            if merged:
                break
    return boxes


# Returns the info form of one box: its middle, its size and its area.
def piece(box):
    low, high, area = box
    return {"centre": [round((low[axis] + high[axis]) / 2.0, DIGITS) for axis in range(3)],
            "size": [round(high[axis] - low[axis], DIGITS) for axis in range(3)],
            "area": round(area, DIGITS)}


# Returns the pieces of each material, sorted by material name: faces is {material: [(point ids, area), ...]} with the
# point ids keys of points, {id: (x, y, z)}. Touching islands are one piece; a material of too many is one piece.
def material_pieces(faces, points):
    found = []
    for material in sorted(faces):
        listed = faces[material]
        if not listed:
            continue
        boxes = islands(listed, points) if len(listed) <= MAX_FACES else None
        if boxes is not None and len(boxes) <= MAX_ISLANDS:
            boxes = merge(boxes)
        if boxes is None or len(boxes) > MAX_ISLANDS or len(boxes) > MAX_PIECES:
            every = [(points[p], points[p], 0.0) for ids, _ in listed for p in ids]
            boxes = [joined(every)]
            boxes[0] = (boxes[0][0], boxes[0][1], sum(area for _, area in listed))
        pieces = sorted((piece(box) for box in boxes), key=lambda p: p["centre"])
        found.append({"material": material, "pieces": pieces})
    return found
