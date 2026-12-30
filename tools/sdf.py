"""Offline, positive-inside signed distances for the shader's symbol sheet."""
import numpy as np
from PIL import Image


SIZE = 2048
RANGE = 8
# The marching-squares origin is one sample before the first contour.
# RANGE pixels on each side cover the entire [-RANGE+1, RANGE] stencil.
PADDING = RANGE


def _segments(mask):
    """March antialiased contours at half coverage, in texel-centre units."""
    inside = mask >= 128
    # Four clockwise corners per cell. Only cells crossing an edge are needed.
    a, b, c, d = (inside[:-1, :-1], inside[:-1, 1:], inside[1:, 1:], inside[1:, :-1])
    y, x = np.nonzero((a != b) | (b != c) | (c != d))
    dx, dy = np.array([[0, 1, 1, 0], [0, 0, 1, 1]], dtype=np.int32)
    alpha = mask[y[:, None] + dy, x[:, None] + dx].astype(np.float32) - 127.5
    side = alpha >= 0
    cell, start = np.nonzero(side != np.roll(side, -1, axis=1))
    end = (start + 1) % 4
    t = alpha[cell, start] / (alpha[cell, start] - alpha[cell, end])
    px = dx[start] + t * (dx[end] - dx[start])
    py = dy[start] + t * (dy[end] - dy[start])
    # For a diagonal pair of filled corners, resolve the two possible segment
    # pairings by the sign at the centre of the cell.
    saddle = (side[:, 0] != side[:, 1]) & (side[:, 0] == side[:, 2]) & (side[:, 1] == side[:, 3])
    swap = np.flatnonzero(saddle & ((alpha.sum(axis=1) >= 0) != side[:, 0]))
    i = np.searchsorted(cell, swap)
    for axis in (px, py):
        axis[i + 1], axis[i + 3] = axis[i + 3], axis[i + 1]
    return (x[cell[::2]], y[cell[::2]], px[::2].astype(np.float32), py[::2].astype(np.float32),
            (px[1::2] - px[::2]).astype(np.float32), (py[1::2] - py[::2]).astype(np.float32))


def distance_field(mask):
    """Exact point-to-segment distance within the shader's finite recording range.

    The sheet includes a clear gutter around every symbol, including at its
    edges. The distance transform never crosses between neighbouring symbols.
    """
    field = np.full(mask.shape, RANGE**2, dtype=np.float32)
    x, y, ax, ay, vx, vy = _segments(mask)
    inv = 1 / (vx * vx + vy * vy)
    # Each output sample can belong to several contours. Reduce all candidates
    # with minimum.at, including those from ambiguous marching-squares cells.
    for j in range(-RANGE + 1, RANGE + 1):
        ry = j - ay
        for i in range(-RANGE + 1, RANGE + 1):
            rx = i - ax
            t = np.clip((rx * vx + ry * vy) * inv, 0, 1)
            dsq = (rx - t * vx)**2 + (ry - t * vy)**2
            np.minimum.at(field, (y + j, x + i), dsq)
    distance = np.sqrt(field)
    distance[mask < 128] *= -1
    return np.rint(127.5 + distance * (127.5 / RANGE)).astype(np.uint8)


class Atlas:
    def __init__(self):
        self.sheet = Image.new('L', (SIZE, SIZE))
        self.skyline = np.zeros(SIZE, dtype=np.int32)

    def add(self, mask):
        """Return unpadded UVs so that SDF and legacy sprites share layout."""
        w, h = mask.size
        heights = np.lib.stride_tricks.sliding_window_view(self.skyline, w + 2 * PADDING)
        floors = heights.max(axis=1)
        start = int(floors.argmin())
        x, y = start + PADDING, int(floors[start]) + PADDING
        if y + h + PADDING > SIZE:
            raise ValueError('Quality sprite atlas overflow')
        self.skyline[start:x+w+PADDING] = y + h + PADDING
        self.sheet.paste(mask, (x, y))
        return (x / SIZE, y / SIZE, (x + w) / SIZE, (y + h) / SIZE)

    def write(self, path):
        path.write_bytes(distance_field(np.asarray(self.sheet)).tobytes())
