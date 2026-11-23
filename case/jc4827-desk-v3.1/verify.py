"""Verify the assembled enclosure against the V3 nominal hardware envelopes."""

from itertools import combinations
from math import isclose, pi

import build123d as bd
from cad.build123d import overlap_volume

import model as d


def verify_hardware(parts):
    board = d.box((0, d.BOARD_Y, d.BOARD_Z - d.BOARD_T / 2), (d.BOARD_W, d.BOARD_H, d.BOARD_T))
    holes = [d.cylinder(x, y, d.BOARD_Z - 3, d.BOARD_Z + 3, 3.2) for x, y in d.screw_holes()]
    ears = [d.cylinder(x, y, d.BOARD_Z - 3, d.BOARD_Z + 3, 6) for x, y in d.screw_holes()]
    board = board.cut(*holes).solids()[0]
    board_away_from_ears = board.cut(*ears).solids()[0]
    for name, part in parts.items():
        keepout = board_away_from_ears if name == 'Main shell' else board
        assert overlap_volume(part, keepout) < 1e-4, (name, 'PCB clearance')
    preload_volume = overlap_volume(parts['Main shell'], board)
    nominal_preload = 4 * pi * ((d.EAR_PAD_D / 2) ** 2 - (3.2 / 2) ** 2) * d.PRELOAD
    assert isclose(preload_volume, nominal_preload, rel_tol=0.02), preload_volume

    glass_front = -d.SCREEN_SKIN - d.GLASS_GAP
    glass = d.box((d.GLASS_DX, d.BOARD_Y + d.GLASS_DY, (glass_front + d.BOARD_Z) / 2),
                  (d.GLASS_W, d.GLASS_H, d.GLASS_TO_BOARD)).solids()[0]
    speaker = d.box((*d.SPEAKER_CENTER, d.REAR_Z + d.SPEAKER_SIZE[2] / 2), d.SPEAKER_SIZE).solids()[0]
    for name, part in parts.items():
        assert overlap_volume(part, glass) < 1e-4, (name, 'screen clearance')
        assert overlap_volume(part, speaker) < 1e-4, (name, 'speaker clearance')

    usb = d.usb_portal().solids()[0]
    for name, part in parts.items():
        assert overlap_volume(part, usb) < 1e-4, (name, 'USB-C passage')
    # A centered trial plug fits the chamfered opening. Actual cable bodies vary.
    plug = d.box((d.WIDTH / 2 - d.WALL / 2, d.USB_Y, d.USB_Z), (d.WALL + 2, 10.5, 6)).solids()[0]
    assert isclose(overlap_volume(usb, plug), plug.volume, abs_tol=1e-4)
    usb_front = d.USB_Z + d.USB_DEPTH / 2
    land = d.FRONT_Z - usb_front
    assert land >= 2
    land_probe = d.box((d.WIDTH / 2 - d.WALL / 2, d.USB_Y, (d.FRONT_Z + usb_front) / 2),
                       (0.5, 6, land)).solids()[0]
    assert isclose(overlap_volume(parts['Main shell'], land_probe), land_probe.volume, abs_tol=1e-4)
    print(f'Nominal PCB, glass and speaker clear. Ear preload {preload_volume:.3f} mm^3.')
    print(f'USB-C passage clears a centered 10.5 x 6.0 mm trial profile. Front land {land:.2f} mm.')


def verify_vents(shell):
    # Span the entire wall so an accidental inner skin cannot pass this check.
    thickness = d.WALL
    sample_width = d.VENT_TOTAL_SPAN + (d.VENT_COUNT - 1) * d.VENT_WEB + 2
    for center in d.VENT_CENTERS:
        sample = d.box((center, -d.HEIGHT / 2 + d.WALL / 2, d.VENT_Z),
                       (sample_width, thickness, d.VENT_HEIGHT + 1))
        openings = sorted(sample.cut(shell).solids(), key=lambda slot: slot.bounding_box().min.X)
        assert len(openings) == d.VENT_COUNT, (center, len(openings))
        bounds = [slot.bounding_box() for slot in openings]
        spans = [bound.size.X for bound in bounds]
        webs = [right.min.X - left.max.X for left, right in zip(bounds, bounds[1:])]
        assert all(isclose(span, d.VENT_SPAN, abs_tol=1e-5) and span < 5 for span in spans), spans
        assert all(isclose(web, d.VENT_WEB, abs_tol=1e-5) for web in webs), webs
        area = sum(slot.volume for slot in openings) / thickness
        assert isclose(area, d.VENT_TOTAL_SPAN * d.VENT_HEIGHT, abs_tol=1e-5), area
        print(f'Vent at X={center:g} mm has three through-slots of {max(spans):.3f} mm and {area:.2f} mm^2 open area.')


def verify_retention(parts):
    for name, latch in (('Front frame', d.FRONT_LATCH), ('Rear cover', d.REAR_LATCH)):
        engagement = latch.barb - d.LIP_GAP
        shoulder_z = latch.root + latch.direction * (latch.length - latch.ramp + latch.land / 2)
        for x, side in latch.spots:
            witness = d.box((x, side * (d.INNER_H / 2 + engagement / 2), shoulder_z),
                            (d.LATCH_CATCH_WIDTH - 0.1, engagement - 0.04, latch.land * 0.8)).solids()[0]
            assert isclose(overlap_volume(parts[name], witness), witness.volume, abs_tol=1e-4), (name, x)
        print(f'{name}: four catches reach {engagement:.2f} mm into their release windows.')

    dock_engagement = d.PEG_BARB - d.PEG_GAP
    socket_top = -d.INNER_H / 2 + d.SOCKET_HEIGHT
    barb_center = socket_top + 0.05 + (1 - (d.PEG_GAP + 0.3) / (d.PEG_BARB + 0.3)) * 0.9 + 0.3
    for x in (-d.DOCK_X, d.DOCK_X):
        for side in (-1, 1):
            witness_x = x + side * (d.PEG_WIDTH / 2 + d.PEG_GAP + dock_engagement / 2)
            witness = d.box((witness_x, barb_center, d.DOCK_Z), (dock_engagement - 0.04, 0.4, 5)).solids()[0]
            assert isclose(overlap_volume(parts['Wedge base'], witness), witness.volume, abs_tol=1e-4), (x, side)
    print(f'Wedge base: both pairs of barbs reach {dock_engagement:.2f} mm beyond their socket edges.')


def verify():
    assembly = d.desk_assembly().shape
    assert len(assembly.children) == 4
    assert abs(assembly.bounding_box().min.Z) < 1e-5
    to_body = bd.Rot(d.TILT - 90, 0, 0) * bd.Pos(0, 0, d.DESK_Y)
    parts = {part.label: (to_body * part).solids()[0] for part in assembly.children}
    for (left_name, left), (right_name, right) in combinations(parts.items(), 2):
        volume = overlap_volume(left, right)
        assert volume < 1e-4, (left_name, right_name, volume)
        print(f'{left_name} / {right_name} overlap: {volume:.6f} mm^3')
    verify_hardware(parts)
    verify_vents(parts['Main shell'])
    verify_retention(parts)


if __name__ == '__main__':
    verify()
