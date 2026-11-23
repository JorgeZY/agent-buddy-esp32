"""Deterministic orthographic mesh preview with a real per-pixel depth buffer."""
import math
import numpy as np
from PIL import Image, ImageDraw


def render(parts, path, size=(1500, 1300), view=(12, -28), background=(243, 246, 244), screen=None):
    rx, ry = map(math.radians, view)
    ry_matrix = np.array([[math.cos(ry), 0, math.sin(ry)], [0, 1, 0],
                          [-math.sin(ry), 0, math.cos(ry)]])
    rx_matrix = np.array([[1, 0, 0], [0, math.cos(rx), -math.sin(rx)],
                          [0, math.sin(rx), math.cos(rx)]])
    rotation = rx_matrix @ ry_matrix
    triangles, colors = [], []
    for manifold, color in parts:
        mesh = manifold.to_mesh64()
        vertices = np.asarray(mesh.vert_properties)[:, :3] @ rotation.T
        faces = np.asarray(mesh.tri_verts)
        triangles.append(vertices[faces])
        colors.append(np.tile(np.asarray(color, float), (len(faces), 1)))
    triangles, colors = np.concatenate(triangles), np.concatenate(colors)
    normals = np.cross(triangles[:, 1] - triangles[:, 0], triangles[:, 2] - triangles[:, 0])
    normals /= np.linalg.norm(normals, axis=1, keepdims=True) + 1e-15
    visible = normals[:, 2] > 1e-9
    triangles, colors, normals = triangles[visible], colors[visible], normals[visible]
    light = np.array([-.45, .7, 1.0]); light /= np.linalg.norm(light)
    colors *= (.58 + .42 * np.clip(normals @ light, 0, 1))[:, None]
    width, height = size
    bounds_min = triangles.min(axis=(0, 1)); bounds_max = triangles.max(axis=(0, 1))
    scale = .86 * min(width / (bounds_max[0] - bounds_min[0]), height / (bounds_max[1] - bounds_min[1]))
    center = (bounds_min + bounds_max) / 2
    projected = triangles.copy()
    projected[:, :, 0] = width / 2 + (triangles[:, :, 0] - center[0]) * scale
    projected[:, :, 1] = height / 2 - (triangles[:, :, 1] - center[1]) * scale
    pixels = np.empty((height, width, 3), np.uint8); pixels[:] = background
    depth = np.full((height, width), -np.inf)
    for tri, color in zip(projected, colors):
        x0, y0 = np.maximum(np.floor(tri[:, :2].min(0)).astype(int), 0)
        x1, y1 = np.minimum(np.ceil(tri[:, :2].max(0)).astype(int), [width - 1, height - 1])
        if x0 > x1 or y0 > y1:
            continue
        a, b, d = tri
        denominator = (b[1] - d[1]) * (a[0] - d[0]) + (d[0] - b[0]) * (a[1] - d[1])
        if abs(denominator) < 1e-12:
            continue
        yy, xx = np.mgrid[y0:y1+1, x0:x1+1]; xx = xx + .5; yy = yy + .5
        w0 = ((b[1] - d[1]) * (xx - d[0]) + (d[0] - b[0]) * (yy - d[1])) / denominator
        w1 = ((d[1] - a[1]) * (xx - d[0]) + (a[0] - d[0]) * (yy - d[1])) / denominator
        w2 = 1 - w0 - w1
        z = w0 * a[2] + w1 * b[2] + w2 * d[2]
        area = depth[y0:y1+1, x0:x1+1]
        mask = (w0 >= -1e-8) & (w1 >= -1e-8) & (w2 >= -1e-8) & (z > area)
        area[mask] = z[mask]
        pixels[y0:y1+1, x0:x1+1][mask] = np.clip(color, 0, 255).astype(np.uint8)
    output = Image.fromarray(pixels)
    if screen:
        # The active screen lies inside the bezel opening; this planar texture
        # is for the front preview only, and never modifies the printable mesh.
        corners, image_path = screen
        corners = np.asarray(corners) @ rotation.T
        uv = np.column_stack((width / 2 + (corners[:, 0] - center[0]) * scale,
                              height / 2 - (corners[:, 1] - center[1]) * scale))
        texture = Image.open(image_path).convert('RGB')
        basis = np.column_stack((uv[1] - uv[0], uv[3] - uv[0]))
        inverse = np.linalg.inv(basis)
        matrix = np.diag(texture.size) @ inverse
        offset = -matrix @ uv[0]
        warped = texture.transform(size, Image.Transform.AFFINE,
                                   (matrix[0, 0], matrix[0, 1], offset[0],
                                    matrix[1, 0], matrix[1, 1], offset[1]),
                                   resample=Image.Resampling.NEAREST)
        mask = Image.new('L', size)
        ImageDraw.Draw(mask).polygon([tuple(p) for p in uv], fill=255)
        output.paste(warped, (0, 0), mask)
    output.save(path)
