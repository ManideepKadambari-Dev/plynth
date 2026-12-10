# The numbers behind the fake interiors (issue 257), without Blender: which rooms become pictures, where the camera
# stands for a one point view of a room, how the pictures sit in the atlas and what the engine needs to read it.
# numpy only.
import math

import numpy as np

# The most room pictures an atlas holds, and the columns of its grid.
MAX_ROOMS = 8
COLUMNS = 4
# The side of one room picture in the atlas, in pixels.
CELL = 1024
# The fraction of a picture the back wall takes. The camera stands as far in front of the room as the room is deep,
# so the back wall is always half the picture, whatever the room's size.
FAR_FRACTION = 0.5
# The smallest room that makes a picture, in metres, and the height used when a room has no ceiling.
MIN_SIDE = 1.2
DEFAULT_HEIGHT = 2.7
# The picture files a folder of the library may hold.
PICTURE_ENDINGS = (".png", ".jpg", ".jpeg")


# Returns the rooms to picture, largest floor first and at most MAX_ROOMS, from boxes given as dicts with "id",
# "min" and "max" (x, y, z of the floor box) and "ceiling" (height of the ceiling or None). Rooms smaller than
# MIN_SIDE across are left out.
def pick_rooms(rooms):
    usable = [room for room in rooms if min(room["max"][0] - room["min"][0], room["max"][1] - room["min"][1]) >= MIN_SIDE]
    usable.sort(key=lambda room: (-(room["max"][0] - room["min"][0]) * (room["max"][1] - room["min"][1]), room["id"]))
    return usable[:MAX_ROOMS]


# Returns the one point view of a room: the window wall is a long side, the camera looks across the short side. The
# answer holds the camera's place, the direction it looks, the width and height of the window wall, the depth, the
# distance from the camera to the window wall and the horizontal field of view in radians.
def view_of(room):
    low, high = room["min"], room["max"]
    floor = low[2]
    ceiling = room["ceiling"] if room["ceiling"] is not None and room["ceiling"] > floor + 0.5 else floor + DEFAULT_HEIGHT
    size_x, size_y = high[0] - low[0], high[1] - low[1]
    height = ceiling - floor
    middle_z = floor + height / 2.0
    if size_x >= size_y:
        width, depth = size_x, size_y
        distance = depth / FAR_FRACTION - depth
        camera = (low[0] + size_x / 2.0, low[1] - distance, middle_z)
        direction = (0.0, 1.0, 0.0)
    else:
        width, depth = size_y, size_x
        distance = depth / FAR_FRACTION - depth
        camera = (low[0] - distance, low[1] + size_y / 2.0, middle_z)
        direction = (1.0, 0.0, 0.0)
    return {"camera": camera, "direction": direction, "width": width, "height": height, "depth": depth,
            "distance": distance, "fov": 2.0 * math.atan(width / 2.0 / distance)}


# Returns the render size in pixels of a view: CELL pixels across the longer side of the window wall.
def render_size(view, cell=CELL):
    if view["width"] >= view["height"]:
        return cell, max(16, int(round(cell * view["height"] / view["width"])))
    return max(16, int(round(cell * view["width"] / view["height"]))), cell


# Returns the columns and rows of an atlas of a number of pictures.
def grid(count):
    columns = max(1, min(COLUMNS, count))
    return columns, int(math.ceil(count / float(columns)))


# Returns a picture (height, width, 3) scaled to size by size pixels, by averaging when it shrinks and by the nearest
# pixel when it grows, so no picture is made blurrier than it has to be.
def to_cell(picture, size=CELL):
    height, width = picture.shape[:2]
    ys = (np.arange(size) + 0.5) * height / size
    xs = (np.arange(size) + 0.5) * width / size
    if height <= size and width <= size:
        return picture[np.clip(ys.astype(int), 0, height - 1)][:, np.clip(xs.astype(int), 0, width - 1)]
    out = np.zeros((size, size, picture.shape[2]), dtype=np.float64)
    y_edges = np.linspace(0, height, size + 1).astype(int)
    x_edges = np.linspace(0, width, size + 1).astype(int)
    rows = np.add.reduceat(picture.astype(np.float64), np.minimum(y_edges[:-1], height - 1), axis=0)
    rows /= np.maximum(np.diff(y_edges), 1)[:, None, None]
    cells = np.add.reduceat(rows, np.minimum(x_edges[:-1], width - 1), axis=1)
    out[:] = cells / np.maximum(np.diff(x_edges), 1)[None, :, None]
    return out


# Returns the atlas (rows * cell, columns * cell, 3) of pictures already cut to cells, row by row from the top. A
# grid place without a picture repeats the first one, so every place the engine picks shows a room.
def atlas(cells, cell=CELL):
    columns, rows = grid(len(cells))
    out = np.zeros((rows * cell, columns * cell, 3), dtype=cells[0].dtype)
    for index in range(columns * rows):
        picture = cells[index] if index < len(cells) else cells[0]
        row, column = divmod(index, columns)
        out[row * cell:(row + 1) * cell, column * cell:(column + 1) * cell] = picture
    return out


# Returns the room size the engine uses for every room of the atlas, in metres: the middle width, height and depth of
# the pictured rooms, or the default room for pictures from a folder.
def room_size(views):
    if not views:
        return [4.0, DEFAULT_HEIGHT, 4.0]
    middle = lambda values: float(sorted(values)[len(values) // 2])
    return [round(middle([v["width"] for v in views]), 3), round(middle([v["height"] for v in views]), 3),
            round(middle([v["depth"] for v in views]), 3)]


# Returns the interiors file the engine reads: the atlas, its grid, the room count, the room size and the back wall
# fraction, with the source of each picture.
def interiors_doc(atlas_file, count, size, pictures):
    columns, rows = grid(count)
    return {"format": "plynth-interiors", "version": 1, "atlas": atlas_file, "columns": columns, "rows": rows,
            "rooms": count, "room_size": size, "far_fraction": FAR_FRACTION, "pictures": pictures}
