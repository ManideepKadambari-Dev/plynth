import numpy as np

# Offsets to a grid cell and the 26 cells around it.
NEIGHBOURS = np.array([(x, y, z) for x in (-1, 0, 1) for y in (-1, 0, 1) for z in (-1, 0, 1)], dtype=np.int64)
# How many point and edge pairs are looked at in one go, to keep memory low on dense meshes.
PAIRS_AT_ONCE = 4000000
# Largest number of cells along one side of the grid, so a cell number fits in 64 bits.
MAX_CELLS = 1 << 20


# Returns the cell of the grid each position falls in, as whole numbers along x, y and z, counted from 1.
def cells_of(positions, low, size):
    return np.floor((positions - low) / size).astype(np.int64) + 1


# Picks the size of a grid cell: about the usual edge length of the mesh, never below four times the reach, and
# large enough that the grid stays within MAX_CELLS along each side and the edges are not cut into too many pieces.
def cell_size(points, lengths, all_lengths, reach):
    size = max(4.0 * reach, float(np.median(all_lengths)) if len(all_lengths) else 0.0, 1e-9)
    extent = float((points.max(axis=0) - points.min(axis=0)).max()) if len(points) else 0.0
    size = max(size, extent / (MAX_CELLS - 4))
    limit = 20 * len(points) + 1000000
    while int(np.ceil(lengths / size).clip(min=1).sum()) > limit:
        size *= 2.0
    return size


# Returns the distance from each point to the segment from a to b, all as arrays of rows.
def segment_distance(p, a, b):
    d = b - a
    length2 = np.einsum("ij,ij->i", d, d)
    t = np.einsum("ij,ij->i", p - a, d) / np.where(length2 > 0.0, length2, 1.0)
    t = np.clip(t, 0.0, 1.0)
    closest = a + d * t[:, None]
    return np.linalg.norm(p - closest, axis=1)


# Finds every point that lies within reach of one of the given edges and is not one of that edge's own ends.
# points is an array of positions, ends the two point numbers of every edge of the mesh, edges the edges to look
# at. Returns two arrays of the same length: the edge and the point of each pair, each pair once, sorted. The
# search sorts the points into a grid, cuts each edge into pieces no longer than a cell and looks only in the
# cells around each piece, so it finds the same pairs as measuring every point against every edge.
def near_pairs(points, ends, edges, reach):
    points = np.asarray(points, dtype=np.float64).reshape(-1, 3)
    ends = np.asarray(ends, dtype=np.int64).reshape(-1, 2)
    edges = np.asarray(edges, dtype=np.int64).ravel()
    empty = (np.zeros(0, dtype=np.int64), np.zeros(0, dtype=np.int64))
    if not len(points) or not len(edges):
        return empty
    a = points[ends[edges, 0]]
    b = points[ends[edges, 1]]
    lengths = np.linalg.norm(b - a, axis=1)
    all_lengths = np.linalg.norm(points[ends[:, 1]] - points[ends[:, 0]], axis=1)
    size = cell_size(points, lengths, all_lengths, reach)
    low = points.min(axis=0)
    point_cells = cells_of(points, low, size)
    span = point_cells.max(axis=0) + 2
    point_keys = (point_cells[:, 0] * span[1] + point_cells[:, 1]) * span[2] + point_cells[:, 2]
    order = np.argsort(point_keys, kind="stable")
    sorted_keys = point_keys[order]
    pieces = np.ceil(lengths / size).astype(np.int64).clip(min=1)
    piece_edge = np.repeat(np.arange(len(edges)), pieces)
    piece_index = np.arange(len(piece_edge)) - np.repeat(np.cumsum(pieces) - pieces, pieces)
    fraction = (piece_index + 0.5) / pieces[piece_edge]
    middles = a[piece_edge] + (b - a)[piece_edge] * fraction[:, None]
    middle_cells = np.clip(cells_of(middles, low, size), 1, point_cells.max(axis=0))
    found_edges = []
    found_points = []
    for offset in NEIGHBOURS:
        cells = middle_cells + offset
        keys = (cells[:, 0] * span[1] + cells[:, 1]) * span[2] + cells[:, 2]
        first = np.searchsorted(sorted_keys, keys, side="left")
        last = np.searchsorted(sorted_keys, keys, side="right")
        counts = last - first
        busy = np.flatnonzero(counts)
        total = np.cumsum(counts[busy])
        start = 0
        while start < len(busy):
            before = int(total[start - 1]) if start else 0
            stop = max(start + 1, int(np.searchsorted(total, before + PAIRS_AT_ONCE, side="right")))
            chosen = busy[start:stop]
            start = stop
            amount = counts[chosen]
            owner = np.repeat(chosen, amount)
            step = np.arange(int(amount.sum())) - np.repeat(np.cumsum(amount) - amount, amount)
            point = order[first[owner] + step]
            edge = piece_edge[owner]
            near = segment_distance(points[point], a[edge], b[edge]) <= reach
            near &= (point != ends[edges[edge], 0]) & (point != ends[edges[edge], 1])
            found_edges.append(edges[edge[near]])
            found_points.append(point[near])
    if not found_edges:
        return empty
    pair_edges = np.concatenate(found_edges)
    pair_points = np.concatenate(found_points)
    if not len(pair_edges):
        return empty
    pairs = np.unique(np.stack([pair_edges, pair_points], axis=1), axis=0)
    return pairs[:, 0], pairs[:, 1]
