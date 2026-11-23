"""JC4827W543C screwless enclosure, prototype v2. Dimensions in mm.

Assembly coordinates: X right, Y up, Z toward viewer, main front Z=0.
The preserved original generator in base_model.py supplies the pixel perimeter,
four PCB-ear spring supports, main snaps, stand, STL writer and preview renderer.
This generator never overwrites the original case/stl files.
"""
from pathlib import Path
import importlib.util
import json
import zipfile

import numpy as np
from manifold3d import CrossSection, Manifold

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("buddy_case_base", HERE / "base_model.py")
c = importlib.util.module_from_spec(spec)
spec.loader.exec_module(c)

# Existing board measurements, with conservative prototype clearances.
c.BOARD_H = 70.2
c.GLASS_FIT = 0.3
c.PCB_Z = -(c.SKIN + c.GLASS_FIT + c.STANDOFF)
c.POST_L = -c.PCB_Z - c.FRONT_T
c.PIN_D = 2.7
c.LIP_TOL = 0.25
c.HOOK_B = 0.9
c.DEPTH = 40.0
c.USB_W = 14.0
c.IN_H = 2 * max(c.BOARD_H / 2 + c.SCREEN_CY + c.EDGE_TOP,
                 c.BOARD_H / 2 - c.SCREEN_CY + c.EDGE_BOT)
c.OUT_H = c.IN_H + 2 * c.WALL
c.MIC_Z = (c.PCB_Z - c.PCB_T + (-c.FRONT_T - c.DEPTH + c.LIP_D)) / 2
c.SPK = (30.0, 20.0, 4.2)  # Supplier-dependent cavity speaker: measure before printing.

# Independent top pod: thin uniform radome, no embossed pattern over antennas.
POD_W, POD_H, POD_D = 66.0, 24.0, 32.0
POD_WALL, POD_FLOOR, RADOME = 2.4, 2.4, 0.8
POD_Y = c.OUT_H / 2
POD_TOP = POD_Y + POD_H
RADAR_W, RADAR_H = 44.0, 15.0
RADAR_GAP = 12.4  # Air gap per Hi-Link radome guide; RF still needs bench comparison.
RADAR_FRONT = -RADOME - RADAR_GAP
RADAR_SLOT = 1.8  # PCB edge slot, not the whole component thickness.
RADAR_BOTTOM = POD_Y + 5.0
MOUNT_X, MOUNT_Z, MOUNT_HOLE = 15.0, -24.0, 8.0

# Pouch battery envelope includes some allowance for leads/protection board.
# No snap barb touches the pouch; the bridge locks to separate outer towers.
BAT_X, BAT_Y = -20.0, -16.0
BAT_BAY_W, BAT_BAY_H = 56.0, 38.0
BAT_MAX = (54.0, 36.0, 7.5)
BAT_BRIDGE_Z = 9.0  # Underside above inner rear face; free clearance, no preload.
BRIDGE_ARM_X, BRIDGE_ARM_T = 33.2, 1.0
BRIDGE_ARM_L, BRIDGE_BARB = 7.0, 0.6
REAR_INNER = -c.FRONT_T - c.DEPTH


def clean_cavity():
    # Convex hidden chamfers avoid the zero-width offset folds of the original
    # stepped inside corners. Outside still has the original pixel silhouette.
    w, h, a = c.IN_W / 2, c.IN_H / 2, 4.0
    return CrossSection([[[-w+a, -h], [w-a, -h], [w, -h+a], [w, h-a],
                          [w-a, h], [-w+a, h], [-w, h-a], [-w, -h+a]]])


c.cavity = clean_cavity
c.cavity_top = lambda x: c.IN_H / 2 - max(0, abs(x) - (c.IN_W / 2 - 4))


def pixel_label(text, **unused):
    glyphs = {
        'A': '01110/10001/10001/11111/10001/10001/10001',
        'G': '01111/10000/10000/10111/10001/10001/01111',
        'E': '11111/10000/10000/11110/10000/10000/11111',
        'N': '10001/11001/10101/10011/10001/10001/10001',
        'T': '11111/00100/00100/00100/00100/00100/00100',
        'B': '11110/10001/10001/11110/10001/10001/11110',
        'U': '10001/10001/10001/10001/10001/10001/01110',
        'D': '11110/10001/10001/10001/10001/10001/11110',
        'Y': '10001/10001/01010/00100/00100/00100/00100',
        ' ': '00000/00000/00000/00000/00000/00000/00000'}
    text, pitch = text.upper(), .7
    width = (len(text) * 6 - 1) * pitch
    m = Manifold()
    for k, letter in enumerate(text):
        for j, row in enumerate(glyphs[letter].split('/')):
            for i, bit in enumerate(row):
                if bit == '1':
                    m += c.box((k * 6 + i + .5) * pitch - width / 2,
                               (3 - j) * pitch, 0, .62, .62, .9)
    return m, width, 7 * pitch


c.pixel_text = pixel_label


def hook(length, width, thick, barb, ramp=3.0, land=0.8):
    """Cantilever along +Z; outward face Y=0; root gusset, ramped insertion."""
    arm = c.box(0, -thick / 2, length / 2, width, thick, length)
    arm += c.hull([(x, y, z) for x in (-width / 2, width / 2)
                  for y, z in ((-thick, 0), (-thick - .6, 0), (-thick, .6))])
    catch = length - ramp
    arm += c.hull([(x, y, z) for x in (-width / 2, width / 2)
                  for y, z in ((-.15, catch), (barb, catch),
                               (barb, catch + land), (-.15, length))])
    return arm


def main_bezel():
    # hook() in the original has definition-time defaults: replace its factory
    # rather than assuming changing HOOK_B updates the Python default argument.
    return c.bezel()


original_hook = c.hook
c.hook = lambda: original_hook(b=c.HOOK_B)


def main_body():
    m = c.body()
    # Remove the optional microphone holder and close its unused perforations.
    m += c.box(-c.IN_W / 2 - c.WALL / 2, c.MIC_Y, c.MIC_Z,
               c.WALL, 18, 18)
    m -= c.box(-c.IN_W / 2 + 3.5, c.MIC_Y, c.MIC_Z, 7, 19, 19)
    # Two keys join the pod floor to the main roof. No glue or metal fasteners.
    for x in (-MOUNT_X, MOUNT_X):
        m -= c.box(x, POD_Y, MOUNT_Z, MOUNT_HOLE, c.WALL * 2 + 2, MOUNT_HOLE)
    m -= c.box(0, POD_Y, MOUNT_Z, 10, c.WALL * 2 + 2, 6)  # Internal radar cable.
    # Recessed SW1 probe access, based on the original measured approximate X.
    # It is intentionally a service opening, not a guessed rigid button pusher.
    m -= c.box(-24, -c.OUT_H / 2, c.PCB_Z - 1.6, 5, c.WALL + 2, 6)
    # P1 faces right: the original 2 mm edge gap cannot contain its plug bend.
    # A local right-hand cable pocket leaves 16.8 x 20.4 x 16.2 mm of room,
    # above the USB opening. Its rear outside ramps at 45 degrees to the wall.
    # Exact plug/strain-relief dimensions still require the purchased cable.
    pocket = c.hull([(x, y, z) for y in (-3.2, 22.0)
                     for x, z in ((64, -39), (81, -22), (81, -2), (64, -2))])
    pocket -= c.box(70.2, 9.4, -12.5, 16.8, 20.4, 16.2)
    m += pocket
    # Open the old side wall into the pocket, without changing the USB portal.
    m -= c.box(64, 9.4, -12.5, 5, 20.4, 16.2)
    return m


def rear_cover():
    z0 = REAR_INNER - c.BACK_T
    m = c.slab(c.stepped(c.OUT_W, c.OUT_H), z0, REAR_INNER)
    add, cut = c.snaps(REAR_INNER, 1)
    m += c.lip(c.LIP_D, 1.6).mirror([0, 0, 1]).translate([0, 0, REAR_INNER]) - cut + add
    # Speaker grille and edge-only snap frame.
    sx0, sy0 = 28.0, 18.0
    for i in range(-4, 5):
        for j in range(-3, 4):
            if abs(i) + abs(j) <= 6:
                m -= c.box(sx0 + i * 3.2, sy0 + j * 3.2, z0 + c.BACK_T / 2,
                           2, 2, c.BACK_T + 2)
    sw, sh = c.SPK[0] + .8, c.SPK[1] + .8
    fh = c.SPK[2] + 2.0
    frame = c.box(sx0, sy0, REAR_INNER + fh / 2, sw + 3.2, sh + 3.2, fh)
    frame -= c.box(sx0, sy0, REAR_INNER + fh / 2, sw, sh, fh + 1)
    frame -= c.box(sx0 - sw / 2 - .8, sy0, REAR_INNER + fh / 2, 4, 6, fh + 1)
    for sy in (-1, 1):
        cl = c.clip(10, c.SPK[2] + .2, fh - c.SPK[2] - .2, b=.5)
        frame += (cl if sy < 0 else cl.mirror([0, 1, 0])).translate(
            [sx0, sy0 + sy * sh / 2, REAR_INNER])
    m += frame
    # Battery cage: low smooth walls; end notch for the protected cell lead.
    cage = c.box(BAT_X, BAT_Y, REAR_INNER + 3, BAT_BAY_W + 4.8, BAT_BAY_H + 4.8, 6)
    cage -= c.box(BAT_X, BAT_Y, REAR_INNER + 3, BAT_BAY_W, BAT_BAY_H, 7)
    cage -= c.box(BAT_X + BAT_BAY_W / 2 + 1.2, BAT_Y, REAR_INNER + 3, 5, 12, 7)
    m += cage
    # Two receiver walls lie outside the cell and cage. Window ledge catches
    # the bridge arm at Z=REAR_INNER+5.0, with .2 mm axial slack.
    for sx in (-1, 1):
        x = BAT_X + sx * 35.0
        tower = c.box(x, BAT_Y, REAR_INNER + 4.5, 3, 14, 9)
        tower -= c.box(x, BAT_Y, REAR_INNER + 3.6, 5, 8.6, 3.2)
        m += tower
    # Rear vents are clear of the battery. Leave the upper left area free for
    # an external Wi-Fi antenna; two printed loops can hold its existing lead.
    for y in (29, 35):
        m -= c.box(-28, y, z0 + c.BACK_T / 2, 38, 2.4, c.BACK_T + 2)
    for x in (-47, -10):
        # Open side-entry cable guide. No clip squeezes the radiating element.
        loop = c.box(x, 17, REAR_INNER + 2.5, 6, 4, 5)
        loop -= c.box(x, 17, REAR_INNER + 2.2, 3.2, 6, 2.4)
        loop -= c.box(x + 2.2, 17, REAR_INNER + 3.5, 2.5, 6, 3)
        m += loop
    return m


def battery_bridge():
    z = REAR_INNER + BAT_BRIDGE_Z
    m = c.box(BAT_X, BAT_Y, z + .9, 2 * (BRIDGE_ARM_X + .6), 12, 1.8)
    for sx in (-1, 1):
        # Local Y outward becomes +/-X, local +Z becomes assembly -Z.
        h = hook(BRIDGE_ARM_L, 8, BRIDGE_ARM_T, BRIDGE_BARB, ramp=3)
        h = h.rotate([0, 0, -90 if sx > 0 else 90]).mirror([0, 0, 1])
        m += h.translate([BAT_X + sx * BRIDGE_ARM_X, BAT_Y, z])
    # Broad soft edge bevel on bridge underside (no battery preload).
    return m


def radar_pod():
    # Open-top box, printed on its floor. Front has constant .8 mm thickness.
    m = c.box(0, POD_Y + POD_H / 2, -POD_D / 2, POD_W, POD_H, POD_D)
    inner_d = POD_D - RADOME - POD_WALL
    m -= c.box(0, POD_Y + POD_FLOOR + POD_H / 2,
               -RADOME - inner_d / 2, POD_W - 2 * POD_WALL, POD_H, inner_d)
    # Side edge grooves, open at the top. Last .7 mm of PCB edge is captured;
    # confirm that these margins have no components on the purchased revision.
    for sx in (-1, 1):
        xc = sx * (RADAR_W / 2 + .65)
        rail = c.box(xc, POD_Y + 12, RADAR_FRONT - RADAR_SLOT / 2,
                     2.7, 19.2, RADAR_SLOT + 3.6)
        rail -= c.box(sx * (RADAR_W / 2 - .15), POD_Y + 15.5,
                      RADAR_FRONT - RADAR_SLOT / 2, 1.4, 21, RADAR_SLOT)
        # Supports extend back to the rear wall, away from the antenna face.
        rear_edge = RADAR_FRONT - RADAR_SLOT - 1.8
        rail += c.box(xc, POD_Y + 11.6, (-POD_D + POD_WALL + rear_edge) / 2,
                      2.7, 18.4, rear_edge + POD_D - POD_WALL + .1)
        m += rail
    # Side snap windows for lid, accessible with a plastic release pick.
    for sx in (-1, 1):
        m -= c.box(sx * (POD_W / 2 - POD_WALL / 2), POD_TOP - 11.6,
                   -22, POD_WALL + 2, 3.8, 6.6)
    for x in (-MOUNT_X, MOUNT_X):
        m -= c.box(x, POD_Y, MOUNT_Z, MOUNT_HOLE, POD_FLOOR * 2 + 2, MOUNT_HOLE)
    m -= c.box(0, POD_Y, MOUNT_Z, 10, POD_FLOOR * 2 + 2, 6)
    return m


def radar_lid():
    m = c.box(0, POD_TOP + 1.0, -POD_D / 2, POD_W, 2, POD_D)
    # Inset lip, 0.25 mm per side; x sides have relief around snap beams.
    lip_w = POD_W - 2 * POD_WALL - .5
    lip_d = POD_D - RADOME - POD_WALL - .5
    zc = (-RADOME - POD_D + POD_WALL) / 2
    lip = c.box(0, POD_TOP - 1.5, zc, lip_w, 3, lip_d)
    lip -= c.box(0, POD_TOP - 1.5, zc, lip_w - 2.4, 5, lip_d - 2.4)
    for sx in (-1, 1):
        lip -= c.box(sx * lip_w / 2, POD_TOP - 1.5, -22, 5, 5, 8)
        h = hook(14, 6, 1.2, .7, ramp=3.4)
        # +Z beam -> -Y insertion; outward +Y -> +/-X.
        h = h.rotate([90, 0, 0]).rotate([0, 90 if sx > 0 else -90, 0])
        m += h.translate([sx * (POD_W / 2 - POD_WALL - .25), POD_TOP, -22])
    # Top stop leaves .5 mm axial clearance above the PCB edge (no preload).
    m += c.box(0, POD_TOP - 1.75, RADAR_FRONT - RADAR_SLOT / 2, 12, 3.5, 1.6)
    return m + lip


def mount_key():
    """Reusable split key, local +Y insertion; flat broad Z face on print bed."""
    stem, length = 7.4, 8.6
    m = c.box(0, -1, 0, 12, 2, 7.4)
    m += c.box(0, length / 2, 0, stem, length, 7.4)
    m -= c.box(0, (length + .8) / 2, 0, 3.6, length - .8 + .1, 9)
    catch = c.WALL + POD_FLOOR + .2
    for sx in (-1, 1):
        m += c.hull([(sx * (stem / 2 + dx), y, z) for z in (-3.7, 3.7)
                     for dx, y in ((-.2, catch), (.7, catch),
                                   (.7, catch + .6), (-.2, length))])
    return m


def wide_stand():
    legs = Manifold()
    for sx in (-1, 1):
        x = sx * c.LEG_X
        legs += c.box(x, -c.OUT_H / 2 - 10, -c.FRONT_T - c.DEPTH / 2,
                      c.LEG_W, 20, c.LEG_D) + c.peg(x)
    legs = legs.rotate([-c.TILT, 0, 0])
    floor = legs.bounding_box()[1] + 6
    legs = legs ^ c.box(0, floor + 200, 0, 400, 400, 400)
    bb = legs.bounding_box()
    base = c.box(0, floor - 2, (bb[2] + bb[5]) / 2 - 4, 118, 4, 70)
    return legs + base, floor


def latch_coupon(gap):
    """Exact main-cover latch and a receiving wall, printed as two objects."""
    # Cover sample base faces bed, beam grows vertically like the actual cover.
    arm = c.box(0, -3, 1, 16, 11, 2) + original_hook(b=c.HOOK_B).translate([0, 0, 2])
    wall = c.box(0, gap + 1.5, 10, 16, 3, 20)
    catch = 2 + c.HOOK_L - c.BARB_L
    wall -= c.box(0, gap + 1.5, (catch - .15 + 20.3) / 2, c.HOOK_W + .6,
                  5, 20.3 - catch + .15)
    wall += c.box(0, gap + 4, 1, 20, 8, 2)
    # Export independently on the bed, away from the other coupon.
    return arm, wall.translate([26, 0, 0])


def make_parts():
    stand, floor = wide_stand()
    return {
        "01-bezel": (main_bezel(), (180, 0, 0), 1),
        "02-body": (main_body(), (0, 0, 0), 1),
        "03-rear-cover": (rear_cover(), (0, 0, 0), 1),
        "04-stand": (stand, (90, 0, 0), 1),
        "05-radar-pod": (radar_pod(), (90, 0, 0), 1),
        "06-radar-lid": (radar_lid(), (-90, 0, 0), 1),
        "07-pod-mount-key": (mount_key(), (0, 0, 0), 2),
        "08-battery-bridge": (battery_bridge(), (180, 0, 0), 1),
    }, floor


def stats(m):
    b = m.bounding_box()
    return {"bounds_mm": [round(float(v), 4) for v in b],
            "size_mm": [round(float(b[i + 3] - b[i]), 3) for i in range(3)],
            "volume_mm3": round(m.volume(), 3),
            "solid_components": len(m.decompose()), "status": str(m.status())}


def display_parts(parts, tilt=True):
    colors = {"01": (211, 216, 219), "02": (54, 72, 78), "03": (54, 72, 78),
              "04": (63, 88, 90), "05": (211, 216, 219), "06": (82, 168, 146),
              "07": (82, 168, 146), "08": (82, 168, 146)}
    out = []
    for name, (m, _, qty) in parts.items():
        if name.startswith("07"):
            for sx in (-1, 1):
                key = m.translate([sx * MOUNT_X, POD_Y - c.WALL, MOUNT_Z])
                out.append((key, colors[name[:2]]))
        else:
            out.append((m, colors[name[:2]]))
    # Placeholders are not fabrication dimensions or electronics CAD.
    out += [(c.box(c.GLASS_DX, c.SCREEN_CY + c.GLASS_DY, -1.65,
                   c.GLASS_W, c.GLASS_H, .6), (22, 39, 49))]
    return [(m.rotate([-c.TILT, 0, 0]) if tilt and i != 3 else m, col)
            for i, (m, col) in enumerate(out)]


def export():
    for sub in ("stl", "preview", "fit-check"):
        (HERE / sub).mkdir(exist_ok=True)
    parts, floor = make_parts()
    report = {"design": "JC4827W543C snap-fit v2 prototype", "units": "mm",
              "physical_fit_tested": False, "parts": {},
              "main_envelope_mm": [c.OUT_W, c.OUT_H, c.FRONT_T + c.DEPTH + c.BACK_T],
              "housing_with_pod_and_pocket_mm": [146.0, 115.2, 45.0],
              "stand_footprint_mm": [118.0, 70.0],
              "pcb_hole_spacing_mm": [c.HOLE_DX, c.HOLE_DY],
              "radar_air_gap_mm": RADAR_GAP, "battery_max_envelope_mm": list(BAT_MAX)}
    for name, (m, rotation, qty) in parts.items():
        bed = c.on_bed(m, rotation)
        report["parts"][name] = {"quantity": qty, "assembly": stats(m), "print": stats(bed)}
        if len(m.decompose()) != 1 or m.volume() <= 0 or str(m.status()) != "Error.NoError":
            raise RuntimeError(f"Invalid or disconnected part: {name}: {stats(m)}")
        c.write_stl(bed, HERE / "stl" / f"{name}.stl")
    # Small mechanical samples, cheaper than printing the full shell first.
    for gap in (.2, .25, .3):
        a, b = latch_coupon(gap)
        c.write_stl(a + b, HERE / "fit-check" / f"latch-gap-{gap:.2f}.stl")
    # A four-hole plate checks board hole spacing and pin diameter, and a short
    # actual pod-groove section checks the component-free PCB edge margins.
    gauge = c.box(0, c.SCREEN_CY, 1, c.HOLE_DX + 8, c.HOLE_DY + 8, 2)
    gauge -= c.box(0, c.SCREEN_CY, 1, c.HOLE_DX - 8, c.HOLE_DY - 8, 4)
    for x, y in c.holes_xy():
        gauge += c.cyl(x, y, 2, 5, c.PIN_D)
    c.write_stl(c.on_bed(gauge), HERE / "fit-check" / "pcb-four-pin-gauge.stl")
    # Separate small rail fixture avoids sliced coplanar scraps from the full
    # pod and retains exactly the same edge engagement and 1.8 mm groove.
    groove = c.box(0, 1, RADAR_FRONT - RADAR_SLOT / 2, 55, 2, 8)
    for sx in (-1, 1):
        rail = c.box(sx * (RADAR_W / 2 + .65), 6, RADAR_FRONT - RADAR_SLOT / 2,
                     2.7, 8.2, RADAR_SLOT + 3.6)
        rail -= c.box(sx * (RADAR_W / 2 - .15), 7.2, RADAR_FRONT - RADAR_SLOT / 2,
                      1.4, 10, RADAR_SLOT)
        groove += rail
    c.write_stl(c.on_bed(groove, (90, 0, 0)), HERE / "fit-check" / "radar-edge-gauge.stl")
    (HERE / "preview" / "parts.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    asm = display_parts(parts)
    from render import render
    # Actual project demo UI as a preview texture; hardware UI port is separate.
    corners = np.array([[c.GLASS_DX - 95.04 / 2, 53.86 / 2, -1.29],
                        [c.GLASS_DX + 95.04 / 2, 53.86 / 2, -1.29],
                        [c.GLASS_DX + 95.04 / 2, -53.86 / 2, -1.29],
                        [c.GLASS_DX - 95.04 / 2, -53.86 / 2, -1.29]])
    angle = np.deg2rad(-c.TILT)
    tilt = np.array([[1, 0, 0], [0, np.cos(angle), -np.sin(angle)],
                     [0, np.sin(angle), np.cos(angle)]])
    screen = (corners @ tilt.T, HERE / 'screen-preview.png')
    render(asm, HERE / "preview" / "assembly-front.png", (1500, 1300), view=(13, -28), screen=screen)
    render(asm, HERE / "preview" / "assembly-back.png", (1500, 1300), view=(12, 150))
    render(asm, HERE / "preview" / "assembly-side.png", (1200, 1200), view=(0, 90))
    # Rear cover viewed from inside; colored boxes are nominal occupied
    # envelopes, not detailed purchased-component CAD.
    inside = [(parts['03-rear-cover'][0], (150, 165, 163)),
              (parts['08-battery-bridge'][0], (82, 168, 146)),
              (c.box(BAT_X, BAT_Y, REAR_INNER + BAT_MAX[2] / 2, *BAT_MAX), (79, 121, 143)),
              (c.box(28, 18, REAR_INNER + c.SPK[2] / 2, *c.SPK), (43, 52, 59))]
    render(inside, HERE / 'preview' / 'rear-inside.png', (1400, 1100), view=(10, -12))
    # Exploded front/rear, lifted radar lid and pod, loose mounting keys.
    exp = []
    offsets = {"01": (0, 0, 28), "02": (0, 0, 0), "03": (0, 0, -34),
               "04": (0, -28, 0), "05": (0, 18, 0), "06": (0, 39, 0),
               "08": (0, 0, -17)}
    colors = [(211, 216, 219), (54, 72, 78), (54, 72, 78), (63, 88, 90),
              (211, 216, 219), (82, 168, 146), (82, 168, 146), (82, 168, 146)]
    for (name, (m, _, _)), col in zip(parts.items(), colors):
        if name.startswith("07"):
            continue
        exp.append((m.translate(offsets[name[:2]]), col))
    render(exp, HERE / "preview" / "exploded.png", (1600, 1600), view=(16, -38))
    print(json.dumps({"parts": len(parts), "printed_pieces": 9,
                      "body_mm": report["main_envelope_mm"], "output": str(HERE)}, indent=2))


if __name__ == "__main__":
    export()
