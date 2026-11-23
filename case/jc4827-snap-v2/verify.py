"""Geometry checks for prototype export; these do not replace physical fit tests."""
import itertools
import json
from pathlib import Path

import numpy as np
import trimesh
import model as d


def component_count(mesh):
    parent = list(range(len(mesh.vertices)))
    def root(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i
    for face in mesh.faces:
        a = root(int(face[0]))
        for v in face[1:]:
            parent[root(int(v))] = a
    return len({root(i) for i in range(len(parent))})


def verify():
    parts, _ = d.make_parts()
    result = {"physical_tested": False, "mesh_checks": [], "interferences_mm3": {},
              "electronics_clearance_mm3": {}}
    assembly = {}
    for name, (m, rotation, qty) in parts.items():
        path = d.HERE / 'stl' / f'{name}.stl'
        mesh = trimesh.load_mesh(path)
        assert mesh.is_watertight and mesh.is_winding_consistent, name
        assert mesh.volume > 0 and component_count(mesh) == 1, name
        assert np.all(mesh.extents <= 220.01), name
        assert abs(mesh.bounds[0, 2]) < 1e-5, name
        assert abs(mesh.volume - m.volume()) / m.volume() < 1e-5, name
        result['mesh_checks'].append({'part': name, 'watertight': True,
                                     'single_solid': True, 'bed_size_mm': mesh.extents.tolist()})
        if name.startswith('07'):
            for sx in (-1, 1):
                assembly[name + str(sx)] = m.translate([sx * d.MOUNT_X, d.POD_Y - d.c.WALL, d.MOUNT_Z])
        elif name.startswith('04'):
            assembly[name] = m.rotate([d.c.TILT, 0, 0])
        else:
            assembly[name] = m
    for (na, a), (nb, b) in itertools.combinations(assembly.items(), 2):
        overlap = max(0, (a ^ b).volume())
        if overlap > 1e-4:
            result['interferences_mm3'][na + '/' + nb] = overlap
    assert not result['interferences_mm3'], result['interferences_mm3']
    result['fit_check_meshes'] = []
    for path in sorted((d.HERE / 'fit-check').glob('*.stl')):
        mesh = trimesh.load_mesh(path)
        assert mesh.is_watertight and mesh.is_winding_consistent, path.name
        assert mesh.volume > 0 and abs(mesh.bounds[0, 2]) < 1e-5, path.name
        # Latch coupon intentionally contains the two separately printed parts.
        expected = 2 if path.name.startswith('latch-') else 1
        assert component_count(mesh) == expected, path.name
        result['fit_check_meshes'].append({'file': path.name, 'watertight': True,
                                           'components': expected})

    # Coarse occupied envelopes: these validate chosen nominal dimensions only.
    battery = d.c.box(d.BAT_X, d.BAT_Y, d.REAR_INNER + d.BAT_MAX[2] / 2,
                     *d.BAT_MAX)
    speaker = d.c.box(28, 18, d.REAR_INNER + d.c.SPK[2] / 2, *d.c.SPK)
    radar = d.c.box(0, d.RADAR_BOTTOM + d.RADAR_H / 2,
                   d.RADAR_FRONT - .6, d.RADAR_W, d.RADAR_H, 1.2)
    for label, hardware in [('battery', battery), ('speaker', speaker), ('radar_pcb', radar)]:
        total = sum(max(0, (hardware ^ m).volume()) for m in assembly.values())
        result['electronics_clearance_mm3'][label] = total
        assert total < 1e-4, (label, total)
    # Board spring-pad preload is intentional; nothing else may touch the PCB.
    pcb = d.c.box(0, d.c.SCREEN_CY, d.c.PCB_Z - d.c.PCB_T / 2,
                  d.c.BOARD_W, d.c.BOARD_H, d.c.PCB_T)
    pads = d.Manifold()
    for x, y in d.c.holes_xy():
        pads += d.c.cyl(x, y, d.c.PCB_Z - 3, d.c.PCB_Z + 3, 6)
        pcb -= d.c.cyl(x, y, d.c.PCB_Z - 3, d.c.PCB_Z + 3, 3.2)
    extra = max(0, ((pcb ^ assembly['02-body']) - pads).volume())
    assert extra < 1e-4, ('pcb collision away from mounting ears', extra)
    assert max(0, (pcb ^ assembly['01-bezel']).volume()) < 1e-4
    result['pcb_intentional_preload_mm3'] = (pcb ^ assembly['02-body']).volume()
    # Sliding insertion path of the bare radar PCB. Connector not represented.
    for lift in np.arange(0, 26, 1):
        assert (radar.translate([0, float(lift), 0]) ^ assembly['05-radar-pod']).volume() < 1e-4
    # Guide stop clearance should be .5 mm, and broad bridge clears the pouch.
    assert abs(d.POD_TOP - 3.5 - (d.RADAR_BOTTOM + d.RADAR_H) - .5) < 1e-6
    assert d.BAT_BRIDGE_Z - d.BAT_MAX[2] >= 1.5
    result['radar_pcb_insertion_path_checked'] = True
    result['limits'] = ['connector/FPC/antenna/component envelope requires actual board',
                        'snap deflection, fatigue, printer tolerances, thermal and RF tests not performed',
                        'no slicer-specific G-code or physical print validation']
    (d.HERE / 'preview' / 'validation.json').write_text(json.dumps(result, indent=2), encoding='utf-8')
    print('PASS: 8 watertight single-solid STL types; 36 assembly pairs clear; nominal module envelopes clear.')
    return result


if __name__ == '__main__':
    verify()
