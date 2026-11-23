"""Quiet Desk V3.1 for the JC4827W543C and 2030 speaker.

Dimensions are in mm. Part builders use the V3 body frame with X right, Y up,
and Z toward the screen. The four public part models are oriented for printing.

Check: cad model dfm <part-id> --process printing --technology fdm --material petg
       --build-volume 180x180x180 --nozzle 0.4 --layer-height 0.2
"""

from dataclasses import dataclass

import build123d as bd
from bd_materials import plastics
from bd_materials.processes import fdm
from cad import model


WIDTH, HEIGHT, DEPTH = 130.0, 88.0, 28.0
WALL, CORNER = 3.0, 6.0
INNER_W, INNER_H = WIDTH - 2 * WALL, HEIGHT - 2 * WALL
FRONT_T, REAR_T = 2.0, 2.4
FRONT_Z, REAR_Z = -FRONT_T, -FRONT_T - DEPTH
LIP_DEPTH, LIP_GAP, LEAD = 4.0, 0.25, 0.6

BOARD_W, BOARD_H, BOARD_T = 120.0, 70.2, 1.6
HOLE_X, HOLE_Y = 113.0, 62.0
GLASS_W, GLASS_H = 105.0, 66.0
GLASS_DX, GLASS_DY = 0.4, -0.5
BLACK_TOP, BLACK_BOTTOM, BLACK_SIDE = 8.0, 4.0, 4.0
SCREEN_REVEAL, SCREEN_BEVEL = 2.0, 0.5
SCREEN_SKIN, GLASS_GAP, GLASS_TO_BOARD = 1.0, 0.3, 5.0
GLASS_POCKET_GAP, FPC_CLEARANCE = 0.6, 2.5
BOARD_Y = (BLACK_TOP - BLACK_BOTTOM) / 2 - GLASS_DY
BOARD_Z = -(SCREEN_SKIN + GLASS_GAP + GLASS_TO_BOARD)
EAR_PAD_D, EAR_PAD_LAND, PRELOAD = 5.0, 0.5, 0.2
SPRING_WIDTH, SPRING_DEPTH, SPRING_SLOPE = 3.8, 2.0, 1.2
PIN_D, PIN_PROJECTION = 2.7, 1.0
POST_D, POST_BORE_D, POST_BORE_DEPTH = 5.5, 3.5, 1.6

USB_Y, USB_Z = -11.4, -10.3
USB_HEIGHT, USB_DEPTH = 14.0, 12.0
USB_ROOF_SPAN, USB_ROOF_RISE = 4.8, 4.75
LIP_SIDE_RELIEF = (-13.4, 6.6)  # Existing V3 relief inside the right-hand flange.
SPEAKER_SIZE, SPEAKER_CENTER = (30.0, 20.0, 4.2), (29.0, 16.0)

DOCK_X, DOCK_Z, SOCKET_HEIGHT = 40.0, -20.0, 4.0
PEG_WIDTH, PEG_DEPTH, PEG_GAP, PEG_LENGTH = 4.2, 7.4, 0.3, 12.0
PEG_SLOT, PEG_SLOT_DEPTH, PEG_BARB = 1.8, 9.0, 0.45
TILT = 12.0
BASE_W, BASE_D, BASE_CENTER_Z, DESK_Y = 116.0, 64.0, -9.0, -57.0

VENT_CENTERS = (-20.0, 20.0)
VENT_Z, VENT_HEIGHT, VENT_TOTAL_SPAN = -25.8, 1.8, 14.0
VENT_COUNT, VENT_WEB = 3, 1.2
VENT_SPAN = VENT_TOTAL_SPAN / VENT_COUNT
LATCH_CATCH_WIDTH, LATCH_SIDE_GAP = 4.2, 0.3


@dataclass(frozen=True)
class Latch:
    root: float
    direction: int
    spots: tuple[tuple[float, int], ...]
    length: float
    width: float
    thickness: float
    barb: float
    ramp: float
    land: float
    root_ramp: float
    relief: float
    barb_overlap: float = 0.0


FRONT_LATCH = Latch(FRONT_Z, -1, ((-9, -1), (9, -1), (-46, 1), (46, 1)),
                    18.0, 8.0, 1.8, 0.9, 4.0, 1.2, 1.2, 2.0)
REAR_LATCH = Latch(REAR_Z, 1, ((-27, 1), (27, 1), (-25, -1), (25, -1)),
                   10.0, 7.0, 1.0, 0.7, 2.5, 0.6, 0.6, 1.5, 0.1)


def box(center, dimensions):
    return bd.Pos(*center) * bd.Box(*dimensions)


def cylinder(x, y, bottom, top, diameter):
    return bd.Pos(x, y, bottom) * bd.Cylinder(
        diameter / 2, top - bottom, align=(bd.Align.CENTER, bd.Align.CENTER, bd.Align.MIN))


def prism(points, direction):
    return bd.Solid.extrude(bd.Face(bd.Wire.make_polygon(points)), direction)


def prism_x(x, width, yz):
    return prism([(x, y, z) for y, z in yz], (width, 0, 0))


def cavity(z, offset=0.0):
    return bd.Pos(0, 0, z) * bd.RectangleRounded(
        INNER_W + 2 * offset, INNER_H + 2 * offset, CORNER - WALL + offset)


def opening_lead(root, inward):
    return bd.loft([cavity(root - inward * 0.02, LEAD + 0.02),
                    cavity(root + inward * LEAD)], ruled=True)


def locating_lip(latch, thickness):
    root, direction = latch.root, latch.direction
    tip = root + direction * LIP_DEPTH
    outline = bd.loft([cavity(root, -LIP_GAP),
                       cavity(tip - direction * LEAD, -LIP_GAP),
                       cavity(tip, -LIP_GAP - LEAD)], ruled=True)
    cut = bd.extrude(cavity(min(root, tip) - 1, -LIP_GAP - thickness), LIP_DEPTH + 2)
    return outline - cut


def screw_holes():
    return [(sx * HOLE_X / 2, BOARD_Y + sy * HOLE_Y / 2)
            for sx in (-1, 1) for sy in (-1, 1)]


def latch_arm(latch):
    length, width, thick = latch.length, latch.width, latch.thickness
    arm = box((0, -thick / 2, length / 2), (width, thick, length))
    root = prism_x(-width / 2, width, [(-thick, 0), (-thick - latch.root_ramp, 0),
                                       (-thick, latch.root_ramp)])
    catch = length - latch.ramp
    # The flexing beam stays wide. Only the catch enters the short-span opening.
    half = LATCH_CATCH_WIDTH / 2
    hook = prism_x(-half, LATCH_CATCH_WIDTH, [(-latch.barb_overlap, catch), (latch.barb, catch),
                                           (latch.barb, catch + latch.land),
                                           (-latch.barb_overlap, length)])
    return arm.fuse(root, hook)


def fit_latches(cover, latch):
    arm = latch_arm(latch)
    if latch.direction < 0:
        arm = arm.mirror(bd.Plane.XY)
    lower_arm = arm.mirror(bd.Plane.XZ)
    wall_y = INNER_H / 2 - LIP_GAP
    depth = LIP_DEPTH + 0.02
    for x, side in latch.spots:
        cover -= box((x, side * (wall_y - latch.relief), latch.root + latch.direction * depth / 2),
                     (latch.width + 2, 6, depth))
        cover += bd.Pos(x, side * wall_y, latch.root) * (arm if side > 0 else lower_arm)
    return cover


def release_windows(latch):
    tip = latch.root + latch.direction * (latch.length + 0.3)
    catch = latch.root + latch.direction * (latch.length - latch.ramp - 0.15)
    return [box((x, side * (INNER_H / 2 + WALL / 2), (tip + catch) / 2),
                (LATCH_CATCH_WIDTH + 2 * LATCH_SIDE_GAP, WALL + 2, abs(tip - catch)))
            for x, side in latch.spots]


def usb_portal():
    bottom, top = USB_Z - USB_DEPTH / 2, USB_Z + USB_DEPTH / 2
    side, crest = USB_HEIGHT / 2, USB_ROOF_SPAN / 2
    shoulder = top - USB_ROOF_RISE
    outline = [(-side + 1, bottom), (side - 1, bottom), (side, bottom + 1),
               (side, shoulder), (crest, top), (-crest, top),
               (-side, shoulder), (-side, bottom + 1)]
    start = WIDTH / 2 - WALL * 1.5 - 1
    return prism_x(start, 2 * (WALL + 1), [(USB_Y + y, z) for y, z in outline])


def board_supports():
    underside = BOARD_Z - BOARD_T
    pad_top = underside + PRELOAD
    pin_shoulder = pad_top + BOARD_T + PIN_PROJECTION - 0.4
    for x, y in screw_holes():
        side = 1 if x > 0 else -1
        tip_x, root_x = abs(x) - 1.1, INNER_W / 2 + 1.0
        center_top = pad_top - 2.3
        tip_top = center_top + (abs(x) - tip_x) * SPRING_SLOPE
        root_top = center_top - (root_x - abs(x)) * SPRING_SLOPE
        # The underside rises at 50.2 degrees from the build plane. A short
        # tapered boss carries the same contact pad without a flat bridge.
        blunt = 0.9
        blunt_z = tip_top - blunt * SPRING_SLOPE
        section = [(tip_x, blunt_z), (tip_x + blunt, blunt_z), (root_x, root_top),
                   (root_x, root_top - SPRING_DEPTH), (tip_x, tip_top - SPRING_DEPTH)]
        beam = prism([(side * px, y - SPRING_WIDTH / 2, z) for px, z in section], (0, SPRING_WIDTH, 0))
        foot_z = pad_top - 3.35
        transition = bd.Pos(x, y, foot_z) * bd.Cone(
            0.6, EAR_PAD_D / 2, pad_top - EAR_PAD_LAND - foot_z,
            align=(bd.Align.CENTER, bd.Align.CENTER, bd.Align.MIN))
        pad = cylinder(x, y, pad_top - EAR_PAD_LAND, pad_top, EAR_PAD_D)
        pin = cylinder(x, y, pad_top - 0.01, pin_shoulder, PIN_D)
        pin_tip = bd.Pos(x, y, pin_shoulder) * bd.Cone(
            PIN_D / 2, PIN_D / 2 - 0.4, 0.4, align=(bd.Align.CENTER, bd.Align.CENTER, bd.Align.MIN))
        yield beam.fuse(transition, pad, pin, pin_tip)


def bottom_vents():
    pitch = VENT_SPAN + VENT_WEB
    for center in VENT_CENTERS:
        for index in range(VENT_COUNT):
            x = center + (index - (VENT_COUNT - 1) / 2) * pitch
            yield box((x, -HEIGHT / 2 + WALL / 2, VENT_Z), (VENT_SPAN, WALL + 2, VENT_HEIGHT))


def bezel_in_body():
    plate = bd.extrude(bd.Pos(0, 0, FRONT_Z) * bd.RectangleRounded(WIDTH, HEIGHT, CORNER), FRONT_T)
    glass_y = BOARD_Y + GLASS_DY
    win_y = glass_y + (BLACK_BOTTOM - BLACK_TOP) / 2
    win_w = GLASS_W - 2 * BLACK_SIDE + 2 * SCREEN_REVEAL
    win_h = GLASS_H - BLACK_TOP - BLACK_BOTTOM + 2 * SCREEN_REVEAL
    window = box((GLASS_DX, win_y, 0), (win_w, win_h, 2 * FRONT_T + 2))
    bevel = bd.loft([bd.Pos(GLASS_DX, win_y, -SCREEN_BEVEL) * bd.Rectangle(win_w, win_h),
                     bd.Pos(GLASS_DX, win_y, 0.02) * bd.Rectangle(
                         win_w + 2 * (SCREEN_BEVEL + 0.02), win_h + 2 * (SCREEN_BEVEL + 0.02))], ruled=True)
    pocket_z = (FRONT_Z - 1 - SCREEN_SKIN) / 2
    pocket_depth = FRONT_T + 1 - SCREEN_SKIN
    plate = plate.cut(window, bevel,
                      box((GLASS_DX, glass_y, pocket_z),
                          (GLASS_W + 2 * GLASS_POCKET_GAP, GLASS_H + 2 * GLASS_POCKET_GAP, pocket_depth)),
                      box((GLASS_DX, glass_y + GLASS_H / 2 + FPC_CLEARANCE / 2, pocket_z),
                          (GLASS_W, FPC_CLEARANCE + 2 * GLASS_POCKET_GAP, pocket_depth)))
    for x, y in screw_holes():
        plate += cylinder(x, y, BOARD_Z, FRONT_Z, POST_D) - cylinder(
            x, y, BOARD_Z - 1, BOARD_Z + POST_BORE_DEPTH, POST_BORE_D)
    plate = fit_latches(plate + locating_lip(FRONT_LATCH, 2), FRONT_LATCH)
    low, high = LIP_SIDE_RELIEF
    return plate.cut(box((INNER_W / 2 - 1, (low + high) / 2, FRONT_Z - LIP_DEPTH / 2),
                         (4, high - low, LIP_DEPTH + 0.02)),
                     box((0, BOARD_Y, BOARD_Z - 10), (BOARD_W + 0.6, BOARD_H + 0.6, 20)),
                     usb_portal())


def shell_in_body():
    shell = bd.extrude(bd.Pos(0, 0, REAR_Z) * bd.RectangleRounded(WIDTH, HEIGHT, CORNER), DEPTH)
    shell = shell.cut(bd.extrude(cavity(REAR_Z - 1), DEPTH + 2),
                      opening_lead(REAR_Z, 1), opening_lead(FRONT_Z, -1))
    shell = shell.fuse(*board_supports())
    lip_z = FRONT_Z - LIP_DEPTH - 0.3
    lip_slot = bd.extrude(cavity(lip_z, 0.05), -lip_z) - bd.extrude(
        cavity(lip_z - 1, -(LIP_GAP + 2 + 0.3)), 2 - lip_z)
    shell -= lip_slot
    socket_width, socket_depth = PEG_WIDTH + 2 * PEG_GAP, PEG_DEPTH + 2 * PEG_GAP
    saddle_width, saddle_depth = socket_width + 3.2, socket_depth + 3.2
    low, high = -INNER_H / 2 - 1.2, -INNER_H / 2 + SOCKET_HEIGHT
    back, front = DOCK_Z - saddle_depth / 2, DOCK_Z + saddle_depth / 2
    for x in (-DOCK_X, DOCK_X):
        shell += prism_x(x - saddle_width / 2, saddle_width,
                         [(low, front), (high, front), (high, back), (low, back - (high - low))])
        shell -= box((x, -HEIGHT / 2 + (WALL + SOCKET_HEIGHT) / 2, DOCK_Z),
                     (socket_width, WALL + SOCKET_HEIGHT + 2, socket_depth))
    shell = shell.cut(usb_portal(), *release_windows(FRONT_LATCH), *release_windows(REAR_LATCH), *bottom_vents())
    return shell & box((0, 0, (REAR_Z + FRONT_Z) / 2), (WIDTH + 10, HEIGHT + 10, DEPTH))


def speaker_cradle():
    x, y = SPEAKER_CENTER
    width, height, depth = SPEAKER_SIZE
    width, height = width + 0.8, height + 0.8
    cradle_height = depth + 2
    z = REAR_Z + cradle_height / 2
    cradle = box((x, y, z), (width + 3.2, height + 3.2, cradle_height)).cut(
        box((x, y, z), (width, height, cradle_height + 1)),
        box((x - width / 2 - 0.8, y, z), (4, 6, cradle_height + 1)))
    clip = prism_x(-5, 10, [(-0.3, depth + 0.2), (0.5, depth + 0.2), (-0.3, cradle_height)])
    return cradle.fuse(bd.Pos(x, y - height / 2, REAR_Z) * clip,
                       bd.Pos(x, y + height / 2, REAR_Z) * clip.mirror(bd.Plane.XZ))


def back_in_body():
    outside = REAR_Z - REAR_T
    plate = bd.extrude(bd.Pos(0, 0, outside) * bd.RectangleRounded(
        WIDTH - 0.8, HEIGHT - 0.8, CORNER - 0.4), REAR_T)
    lip = locating_lip(REAR_LATCH, 1.6)
    for x in (-DOCK_X, DOCK_X):
        lip -= box((x, -INNER_H / 2 + 1, REAR_Z + LIP_DEPTH / 2), (14, 5, LIP_DEPTH + 0.2))
    cover = fit_latches(plate + lip, REAR_LATCH)
    speaker_x, speaker_y = SPEAKER_CENTER
    for x in (-speaker_x, speaker_x):
        for y in (-6.6, -3.3, 0, 3.3, 6.6):
            cover -= bd.Pos(x, speaker_y + y, outside - 1) * bd.extrude(bd.SlotOverall(23, 1.5), REAR_T + 2)
    return cover + speaker_cradle()


def docking_peg(x):
    low, tip = -HEIGHT / 2, -HEIGHT / 2 + PEG_LENGTH
    peg = box((x, (low + tip) / 2, DOCK_Z), (PEG_WIDTH, PEG_LENGTH, PEG_DEPTH)) - box(
        (x, tip - PEG_SLOT_DEPTH / 2 + 0.5, DOCK_Z), (PEG_SLOT, PEG_SLOT_DEPTH + 1, PEG_DEPTH + 2))
    barb_rise = 0.9
    catch = -INNER_H / 2 + SOCKET_HEIGHT + 0.05 - (PEG_GAP + 0.3) / (PEG_BARB + 0.3) * barb_rise
    for side in (-1, 1):
        outer = x + side * PEG_WIDTH / 2
        profile = [(-0.3, catch), (PEG_BARB, catch + barb_rise),
                   (PEG_BARB, catch + barb_rise + 0.6), (-0.3, min(tip, catch + barb_rise + 3))]
        peg += prism([(outer + side * offset, y, DOCK_Z - PEG_DEPTH / 2) for offset, y in profile],
                     (0, 0, PEG_DEPTH))
    return peg


def base_on_desk():
    blank = bd.Pos(0, DESK_Y, BASE_CENTER_Z) * bd.Rot(-90, 0, 0) * bd.extrude(
        bd.RectangleRounded(BASE_W, BASE_D, 5), 32)
    below_body = box((0, -HEIGHT / 2 - 0.15 - 100, 0), (400, 200, 400))
    base = bd.Rot(-TILT, 0, 0) * ((bd.Rot(TILT, 0, 0) * blank) & below_body)
    toe = prism_x(-100, 200, [(-200, -100), (-200, 24), (-54 - 0.78, 24), (-54 + 123 * 0.78, -100)])
    base = base & toe
    for x in (-DOCK_X, DOCK_X):
        seat = box((x, -HEIGHT / 2 - 0.25, DOCK_Z), (16, 0.5, 12))
        base += bd.Rot(-TILT, 0, 0) * (docking_peg(x) + seat)
    return base


def finished(shape, label, color):
    assert shape.is_valid and len(shape.solids()) == 1, label
    bounds = shape.bounding_box()
    assert abs(bounds.min.Z) < 1e-5, (label, bounds)
    assert max(bounds.size.X, bounds.size.Y, bounds.size.Z) < 180, (label, bounds)
    shape.label = label
    shape.material = plastics.petg(process=fdm(layer_height_mm=0.2))
    shape.color = color
    return shape


@model
def front_frame():
    return finished(bd.Rot(180, 0, 0) * bezel_in_body(), 'Front frame', '#E0DCD0')


@model
def main_shell():
    return finished(bd.Pos(0, 0, -REAR_Z) * shell_in_body(), 'Main shell', '#E0DCD0')


@model
def rear_cover():
    return finished(bd.Pos(0, 0, REAR_T - REAR_Z) * back_in_body(), 'Rear cover', '#D5D2C8')


@model
def wedge_base():
    base = bd.Pos(0, BASE_CENTER_Z, -DESK_Y) * bd.Rot(90, 0, 0) * base_on_desk()
    return finished(base, 'Wedge base', '#41494C')


@model
def desk_assembly():
    to_desk = bd.Pos(0, 0, -DESK_Y) * bd.Rot(90 - TILT, 0, 0)
    front = to_desk * bd.Rot(180, 0, 0) * front_frame().shape
    shell = to_desk * bd.Pos(0, 0, REAR_Z) * main_shell().shape
    back = to_desk * bd.Pos(0, 0, REAR_Z - REAR_T) * rear_cover().shape
    base = bd.Pos(0, -BASE_CENTER_Z, 0) * wedge_base().shape
    return bd.Compound(children=[front, shell, back, base], label='Quiet Desk V3.1')


@model
def usb_fit_gauge():
    # Same wall, roof, and print direction as the real shell, on a wider foot.
    x = WIDTH / 2 - WALL / 2
    coupon = box((x, USB_Y, (REAR_Z + FRONT_Z) / 2), (WALL, 22, DEPTH))
    foot = box((x, USB_Y, REAR_Z + 1), (12, 22, 2))
    shape = bd.Pos(-x, -USB_Y, -REAR_Z) * ((coupon + foot) - usb_portal())
    return finished(shape, 'USB-C fit gauge', '#E0DCD0')


@model
def pcb_pin_gauge():
    rim_width, rim_height = HOLE_X + 8, HOLE_Y + 8
    gauge = box((0, BOARD_Y, 1), (rim_width, rim_height, 2))
    gauge -= box((0, BOARD_Y, 1), (rim_width - 16, rim_height - 16, 4))
    for x, y in screw_holes():
        gauge += cylinder(x, y, 1.99, 5, PIN_D)
    return finished(gauge, 'PCB pin gauge', '#E0DCD0')


if __name__ == '__main__':
    desk_assembly()
