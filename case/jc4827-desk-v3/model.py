"""Quiet Desk v3: rounded JC4827W543C desktop enclosure, four screwless parts.

Millimetres. Body coordinates X right, Y up, Z towards viewer; front Z=0.
The pedestal is stored in assembled world coordinates (body tilted -12°).
Original PCB-ear spring-support design is credited in base_model.py/LICENSE.
"""
from pathlib import Path
import importlib.util
import json
import math
import numpy as np
from manifold3d import CrossSection, JoinType, Manifold

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('desk_base', HERE / 'base_model.py')
c = importlib.util.module_from_spec(spec)
spec.loader.exec_module(c)

# Existing project board/glass measurements; supplier revision needs fit check.
c.BOARD_H = 70.2
c.OUT_W, c.OUT_H = 130.0, 88.0
c.IN_W, c.IN_H = 124.0, 82.0
c.WALL, c.DEPTH, c.BACK_T = 3.0, 28.0, 2.4
c.GLASS_FIT = .3
c.PCB_Z = -(c.SKIN + c.GLASS_FIT + c.STANDOFF)
c.POST_L = -c.PCB_Z - c.FRONT_T
c.PIN_D, c.LIP_TOL = 2.7, .25
c.HOOK_B, c.SNAP_SLACK = .9, .15
c.SPK = (30.0, 20.0, 4.2)
c.LEG_X, c.PEG, c.TOL = 40.0, 7.4, .3
c.LEG_PEG, c.PEG_SLOT_L, c.SLEEVE_H = 12.0, 9.0, 4.0
c.PEG_BARB = .45
c.TILT = 12.0

CORNER_R = 6.0
REAR = -c.FRONT_T - c.DEPTH
REAR_HOOK_L, REAR_HOOK_B = 10.0, .7
REAR_SPOTS = [(-27., 1), (27., 1), (-25., -1), (25., -1)]
BASE_Z = -20.0
BASE_W, BASE_D = 116.0, 64.0
BASE_CENTER_Z = -9.0
FLOOR_Y = -57.0
USB_CENTER_Y, USB_CENTER_Z = -11.4, -10.3
USB_H, USB_D = 14.0, 12.0
SPK_X, SPK_Y = 29.0, 16.0


def rounded(w, h, radius=CORNER_R):
    return CrossSection.square([w - 2 * radius, h - 2 * radius], True).offset(
        radius, JoinType.Round, circular_segments=64)


def cavity():
    return rounded(c.IN_W, c.IN_H, CORNER_R - c.WALL)


c.stepped = lambda w, h, *args, **kwargs: rounded(w, h)
c.cavity = cavity
def cavity_top(x):
    w, h, r = c.IN_W / 2, c.IN_H / 2, CORNER_R - c.WALL
    return h if abs(x) <= w - r else h - r + math.sqrt(max(0, r*r - (abs(x) - (w-r))**2))
c.cavity_top = cavity_top
c.pixel_text = lambda *args, **kwargs: (Manifold(), 0, 0)
original_hook = c.hook
c.hook = lambda: original_hook(b=c.HOOK_B)


def rear_hook():
    # Thinner, shorter service-cover beam. Front snaps remain original 18 mm.
    length, width, thick, barb, ramp = REAR_HOOK_L, 7.0, 1.0, REAR_HOOK_B, 2.5
    m = c.box(0, -thick / 2, length / 2, width, thick, length)
    m += c.hull([(x, y, z) for x in (-width/2, width/2)
                 for y, z in ((-thick, 0), (-thick-.6, 0), (-thick, .6))])
    m += c.hull([(x, y, z) for x in (-width/2, width/2)
                 for y, z in ((-.1, length-ramp), (barb, length-ramp),
                              (barb, length-ramp+.6), (-.1, length))])
    return m


def rear_snaps():
    add, cut, windows = Manifold(), Manifold(), Manifold()
    y_in = c.IN_H / 2 - c.LIP_TOL
    for x, sy in REAR_SPOTS:
        arm = rear_hook() if sy > 0 else rear_hook().mirror([0, 1, 0])
        add += arm.translate([x, sy * y_in, REAR])
        cut += c.box(x, sy * (y_in - 1.5), REAR + c.LIP_D / 2,
                     9, 6, c.LIP_D + .1)
        lo, hi = REAR + REAR_HOOK_L - 2.5 - .15, REAR + REAR_HOOK_L + .3
        windows += c.box(x, sy * (c.IN_H / 2 + c.WALL / 2), (lo + hi) / 2,
                         7.6, c.WALL + 2, hi - lo)
    return add, cut, windows


def usb_cut():
    # Rounded 14 mm Y x 12 mm Z portal. Front land is 2.3 mm, not a thin web.
    cs = rounded(USB_D, USB_H, 2)
    return c.slab(cs, -c.WALL - 1, c.WALL + 1).rotate([0, 90, 0]).translate(
        [c.OUT_W / 2 - c.WALL / 2, USB_CENTER_Y, USB_CENTER_Z])


def pcb_supports():
    # Original four spring bridges and opposed ear pads. All touch loads go
    # through mounting ears; no retainer preloads the touch glass.
    m = Manifold()
    zp = c.PCB_Z - c.PCB_T
    zt, bx0, bx1 = zp - .3, 54.3, 57.8
    for x, y in c.holes_xy():
        sx, sy = (1 if x > 0 else -1), (1 if y > 0 else -1)
        X = lambda value: sx * value
        Y = lambda value: y + sy * value
        xw = c.IN_W / 2 + .5
        m += c.hull([(X(xx), Y(dy), zz) for dy in (-9.5, -7.5) for xx, zz in
                     ((bx0, zt), (bx1, zt), (xw, zt-1.1), (bx0, zt-2),
                      (xw, zt-2-(xw-bx0)))])
        dw = cavity_top(bx1) - sy * y + .5
        m += c.hull([(X(xx), Y(dy), zz) for xx in (bx0, bx1) for dy, zz in
                     ((6.5, zt), (dw, zt), (6.5, zt-2), (dw, zt-2-(dw-6.5)))])
        m += c.box(X((bx0+bx1)/2), Y(.75), zt-c.SPRING_T/2,
                   bx1-bx0, 17.5, c.SPRING_T)
        top = zp + c.PRELOAD
        m += c.cyl(x, y, zt-.01, top, 5)
        m += c.cyl(x, y, top-.01, top+c.PCB_T+c.PIN_UP-.4, c.PIN_D, 32)
        m += Manifold.cylinder(.4, c.PIN_D/2, c.PIN_D/2-.4, 32).translate(
            [x, y, top+c.PCB_T+c.PIN_UP-.4])
    return m


def bezel():
    m = c.bezel()
    # Also clear the actual USB portal through the internal flange. This
    # cutter stays behind the unbroken front face (Z=-4.3 and farther back).
    return m - usb_cut()


def body():
    outer, inner = rounded(c.OUT_W, c.OUT_H), cavity()
    m = c.slab(outer, REAR, -c.FRONT_T) - c.slab(inner, REAR-1, 0)
    m -= c.chamfer_ring(inner, -c.FRONT_T+.01, -1)
    m -= c.chamfer_ring(inner, REAR-.01, 1)
    m += pcb_supports()
    # Extend the clearance cutter .05 mm into the wall to avoid coincident
    # curved edges becoming zero-area STL seams after vertex welding.
    m -= c.slab(cavity().offset(.05, JoinType.Miter) - c.inset(cavity(), c.LIP_TOL + 2.0 + .3),
                -c.FRONT_T-c.LIP_D-.3, 0)
    # Bottom sockets, backed by sloping walls for rear-face-down printing.
    for sx in (-1, 1):
        sw = c.PEG + 2*c.TOL + 3.2
        yw, yt = -c.IN_H/2-.5, -c.IN_H/2+c.SLEEVE_H
        m += c.hull([(sx*c.LEG_X+dx, y, z) for dx in (-sw/2, sw/2) for y,z in
                     ((yw, BASE_Z+sw/2), (yt, BASE_Z+sw/2),
                      (yt, BASE_Z-sw/2), (yw, BASE_Z-sw/2-(yt-yw)))])
        m -= c.box(sx*c.LEG_X, -c.OUT_H/2+(c.WALL+c.SLEEVE_H)/2,
                   BASE_Z, c.PEG+2*c.TOL, c.WALL+c.SLEEVE_H+2, c.PEG+2*c.TOL)
    m -= usb_cut()
    m -= c.snap_holes(-c.FRONT_T, -1) + rear_snaps()[2]
    # Concealed lower ventilation, away from sockets and clips.
    for x in (-20, 20):
        m -= c.box(x, -c.OUT_H/2, -25.8, 14, c.WALL+2, 1.8)
    # Trim the ends of the socket ramps to the common rear print plane.
    return m ^ c.box(0,0,(REAR-c.FRONT_T)/2,400,400,c.DEPTH)


def slot_xy(x, y, z0, width, height):
    return c.slab(rounded(width, height, height/2), z0-1, z0+c.BACK_T+1).translate([x,y,0])


def rear_cover():
    z0 = REAR - c.BACK_T
    # Slightly smaller rear face leaves a quiet .4 mm perimeter reveal.
    m = c.slab(rounded(c.OUT_W-.8, c.OUT_H-.8, CORNER_R-.4), z0, REAR)
    add, cut, _ = rear_snaps()
    lip=c.lip(c.LIP_D,1.6).mirror([0,0,1]).translate([0,0,REAR])
    # Lower lip relief lets the rear cover pass both sloping dock sockets.
    for sx in (-1,1):
        lip-=c.box(sx*c.LEG_X,-c.IN_H/2+1,REAR+c.LIP_D/2,14,5,c.LIP_D+.2)
    m += lip - cut + add
    for sx in (-1, 1):
        for y in (-6.6, -3.3, 0, 3.3, 6.6):
            m -= slot_xy(sx*SPK_X, SPK_Y+y, z0, 23, 1.5)
    sw, sh, height = c.SPK[0]+.8, c.SPK[1]+.8, c.SPK[2]+2.0
    frame = c.box(SPK_X, SPK_Y, REAR+height/2, sw+3.2, sh+3.2, height)
    frame -= c.box(SPK_X, SPK_Y, REAR+height/2, sw, sh, height+1)
    frame -= c.box(SPK_X-sw/2-.8, SPK_Y, REAR+height/2, 4, 6, height+1)
    for sy in (-1, 1):
        clip = c.clip(10, c.SPK[2]+.2, height-c.SPK[2]-.2, b=.5)
        frame += (clip if sy < 0 else clip.mirror([0,1,0])).translate(
            [SPK_X, SPK_Y+sy*sh/2, REAR])
    m += frame
    return m


def pedestal():
    # A broad, low wedge hides both docking posts; no visible two-leg stand.
    # Round floor footprint in X/world-Z, extruded vertically in world-Y.
    footprint = rounded(BASE_W, BASE_D, 5)
    solid = c.slab(footprint, 0, 32).rotate([-90,0,0]).translate([0,FLOOR_Y,BASE_CENTER_Z])
    # Transform to body coordinates; trim against bottom plane, leaving .15
    # mm clearance to the body except for small seating pads.
    local = solid.rotate([c.TILT,0,0])
    local = local ^ c.box(0, -c.OUT_H/2-.15-100, 0, 400, 200, 400)
    # Top rear/front transitions reduce the visual mass to a low wedge.
    # Keep enough back/front footprint for a static desktop support polygon.
    base = local.rotate([-c.TILT,0,0])
    # Low toe: bevel down to a 3 mm front edge instead of raising the plinth
    # in front of the screen. CAD volume uses normal slicer infill (15–20%).
    front_bevel = c.hull([(x,y,z) for x in (-100,100)
                          for z,y in ((-100,-200),(24,-200),
                                      (24,-54-.78),(-100,-54+123*.78))])
    base = base ^ front_bevel
    for sx in (-1,1):
        old_z = -c.FRONT_T-c.DEPTH/2
        peg = c.peg(sx*c.LEG_X).translate([0,0,BASE_Z-old_z])
        # Pedestal touches shell only at the two broad flat seats.
        seat = c.box(sx*c.LEG_X, -c.OUT_H/2-.25, BASE_Z, 16, .5, 12)
        base += (peg + seat).rotate([-c.TILT,0,0])
    return base


def make_parts():
    return {
        '01-front-frame': (bezel(), (180,0,0)),
        '02-main-shell': (body(), (0,0,0)),
        '03-rear-cover': (rear_cover(), (0,0,0)),
        '04-wedge-base': (pedestal(), (90,0,0)),
    }


def stl_stat(m):
    box = np.array(m.bounding_box())
    return {'bounds_mm': box.tolist(), 'size_mm': (box[3:]-box[:3]).round(3).tolist(),
            'volume_mm3': round(m.volume(),3), 'solids': len(m.decompose())}


def display_parts(parts, theme='cream', screen=True):
    palette = {'cream': [(224,220,208),(224,220,208),(213,210,200),(65,73,76)],
               'graphite': [(68,75,80),(68,75,80),(68,75,80),(175,167,149)]}[theme]
    meshes = [(m.rotate([-c.TILT,0,0]) if name[:2]!='04' else m, color)
              for (name,(m,_)),color in zip(parts.items(),palette)]
    if screen:
        glass = c.box(c.GLASS_DX,c.SCREEN_CY+c.GLASS_DY,-1.65,c.GLASS_W,c.GLASS_H,.6)
        meshes.append((glass.rotate([-c.TILT,0,0]),(21,30,36)))
    return meshes


def screen_texture():
    corners = np.array([[c.GLASS_DX-95.04/2,53.86/2,-1.29],
                        [c.GLASS_DX+95.04/2,53.86/2,-1.29],
                        [c.GLASS_DX+95.04/2,-53.86/2,-1.29],
                        [c.GLASS_DX-95.04/2,-53.86/2,-1.29]])
    a=np.deg2rad(-c.TILT)
    transform=np.array([[1,0,0],[0,np.cos(a),-np.sin(a)],[0,np.sin(a),np.cos(a)]])
    return corners@transform.T, HERE/'screen-preview.png'


def fit_samples():
    folder=HERE/'fit-check'
    # Four-pin gauge for the actual board revision.
    gauge=c.box(0,c.SCREEN_CY,1,c.HOLE_DX+8,c.HOLE_DY+8,2)
    gauge-=c.box(0,c.SCREEN_CY,1,c.HOLE_DX-8,c.HOLE_DY-8,4)
    for x,y in c.holes_xy():
        gauge+=c.cyl(x,y,2,5,c.PIN_D)
    c.write_stl(c.on_bed(gauge),folder/'pcb-four-pin-gauge.stl')
    # Exact service-cover beam + one wall piece; print apart, then slide X into
    # alignment. Both pieces rest flat on the bed, avoiding supports.
    arm=c.box(0,-2,1,14,8,2)+rear_hook().translate([0,0,2])
    for gap in (.2,.25,.3):
        wall=c.box(0,gap+1.5,7,14,3,14)
        wall-=c.box(0,gap+1.5,11,7.6,5,3.3)
        wall+=c.box(0,gap+4,1,18,8,2)
        c.write_stl(arm+wall.translate([24,0,0]),folder/f'rear-latch-gap-{gap:.2f}.stl')
    usb_gauge=body() ^ c.box(c.OUT_W/2-c.WALL/2,USB_CENTER_Y,USB_CENTER_Z,6,22,20)
    c.write_stl(c.on_bed(usb_gauge,(0,90,0)),folder/'usb-portal-gauge.stl')


def export():
    for sub in ('stl','preview','fit-check'):
        (HERE/sub).mkdir(exist_ok=True)
    parts=make_parts()
    report={'name':'Quiet Desk V3','units':'mm','physical_fit_tested':False,
            'body_envelope_mm':[130,88,32.4],'tilt_degrees':c.TILT,
            'base_footprint_mm':[BASE_W,BASE_D],'parts':{}}
    for name,(m,rotation) in parts.items():
        assert str(m.status())=='Error.NoError' and len(m.decompose())==1,(name,m.status(),len(m.decompose()))
        bed=c.on_bed(m,rotation)
        c.write_stl(bed,HERE/'stl'/f'{name}.stl')
        report['parts'][name]={'assembly':stl_stat(m),'print':stl_stat(bed),'quantity':1}
    fit_samples()
    from render import render
    for theme in ('cream','graphite'):
        render(display_parts(parts,theme),HERE/'preview'/f'desk-{theme}.png',
               (1600,1200),view=(9,-25),screen=screen_texture())
    render(display_parts(parts),HERE/'preview'/'rear.png',(1400,1100),view=(14,150))
    render(display_parts(parts),HERE/'preview'/'side.png',(1200,1000),view=(0,90))
    render(display_parts(parts),HERE/'preview'/'front.png',(1400,1100),view=(12,0),screen=screen_texture())
    expanded=[]
    offsets=[(0,0,24),(0,0,0),(0,0,-27),(0,-22,0)]
    for ((name,(m,_)),color),delta in zip(zip(parts.items(),[(224,220,208)]*3+[(65,73,76)]),offsets):
        if name[:2]!='04': m=m.rotate([-c.TILT,0,0])
        expanded.append((m.translate(delta),color))
    render(expanded,HERE/'preview'/'exploded.png',(1500,1300),view=(15,-33))
    inside=[(parts['03-rear-cover'][0],(210,206,195)),
            (c.box(SPK_X,SPK_Y,REAR+c.SPK[2]/2,*c.SPK),(46,55,59))]
    render(inside,HERE/'preview'/'rear-inside.png',(1300,1000),view=(8,-12))
    assembly=display_parts(parts,screen=False)
    bbox=np.array([m.bounding_box() for m,_ in assembly])
    mn=bbox[:,:3].min(0);mx=bbox[:,3:].max(0)
    report['assembled_envelope_xyz_mm']=(mx-mn).round(3).tolist()
    (HERE/'preview'/'parts.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(json.dumps({'parts':len(parts),'body_mm':report['body_envelope_mm'],
                      'assembled_xyz_mm':report['assembled_envelope_xyz_mm']},indent=2))


if __name__=='__main__':
    export()
