import math

import numpy as np


# Turns the points given for a hull (an array of rows or a list of point lists) into an array of X, Y and Z
# rows. An array is cut and converted in one go; anything else is read point by point.
def point_cloud(points):
    if isinstance(points, np.ndarray) and points.ndim == 2 and points.shape[1] >= 3:
        return np.array(points[:, :3], dtype=np.float64, order="C")
    return np.array([tuple(p)[:3] for p in points], dtype=np.float64).reshape(-1, 3)


# Returns the outward unit normal and offset of the plane through three points, or None for a sliver. Worked
# out on plain numbers, which is much quicker than array math on three values and gives the same bits.
def face_plane(a, b, c):
    ax, ay, az = a.tolist()
    bx, by, bz = b.tolist()
    cx, cy, cz = c.tolist()
    ux, uy, uz = bx - ax, by - ay, bz - az
    vx, vy, vz = cx - ax, cy - ay, cz - az
    nx = uy * vz - uz * vy
    ny = uz * vx - ux * vz
    nz = ux * vy - uy * vx
    length = math.sqrt(nx * nx + ny * ny + nz * nz)
    if length < 1e-12:
        return None
    nx, ny, nz = nx / length, ny / length, nz / length
    return np.array((nx, ny, nz)), nx * ax + ny * ay + nz * az
