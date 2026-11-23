"""Check exported mesh topology, nominal hardware space and four-part assembly."""
import itertools
import json
import numpy as np
import trimesh
import model as d


def component_count(mesh):
    parent=list(range(len(mesh.vertices)))
    def root(i):
        while parent[i]!=i:
            parent[i]=parent[parent[i]];i=parent[i]
        return i
    for face in mesh.faces:
        a=root(int(face[0]))
        for v in face[1:]: parent[root(int(v))]=a
    return len({root(i) for i in range(len(parent))})


def verify():
    parts=d.make_parts()
    report={'physical_fit_tested':False,'meshes':{},'static_pair_intersections_mm3':{},
            'nominal_hardware_intersections_mm3':{},'fit_samples':{}}
    assembly={}
    for name,(m,rotation) in parts.items():
        mesh=trimesh.load_mesh(d.HERE/'stl'/f'{name}.stl')
        assert mesh.is_watertight and mesh.is_winding_consistent,name
        assert mesh.volume>0 and component_count(mesh)==1,name
        assert abs(mesh.bounds[0,2])<1e-5,name
        assert np.all(mesh.extents<180),name
        assert abs(mesh.volume-m.volume())/m.volume()<1e-5,name
        report['meshes'][name]={'watertight':True,'single_solid':True,
                                'bed_size_mm':mesh.extents.round(3).tolist()}
        assembly[name]=m.rotate([d.c.TILT,0,0]) if name.startswith('04') else m
    for (an,a),(bn,b) in itertools.combinations(assembly.items(),2):
        volume=max(0,(a^b).volume())
        report['static_pair_intersections_mm3'][an+'/'+bn]=round(volume,8)
        assert volume<1e-4,(an,bn,volume)
    for path in (d.HERE/'fit-check').glob('*.stl'):
        mesh=trimesh.load_mesh(path)
        assert mesh.is_watertight and mesh.is_winding_consistent,path.name
        assert abs(mesh.bounds[0,2])<1e-5,path.name
        expected=2 if 'latch-' in path.name else 1
        assert component_count(mesh)==expected,path.name
        report['fit_samples'][path.name]={'watertight':True,'components':expected}
    # 0.2 mm preload is allowed only around the four PCB mounting ears.
    pcb=d.c.box(0,d.c.SCREEN_CY,d.c.PCB_Z-d.c.PCB_T/2,d.c.BOARD_W,d.c.BOARD_H,d.c.PCB_T)
    pads=d.Manifold()
    for x,y in d.c.holes_xy():
        pcb-=d.c.cyl(x,y,d.c.PCB_Z-3,d.c.PCB_Z+3,3.2)
        pads+=d.c.cyl(x,y,d.c.PCB_Z-3,d.c.PCB_Z+3,6)
    for name,m in assembly.items():
        collision=pcb^m
        if name.startswith('02'):
            report['ear_pad_preload_volume_mm3']=collision.volume()
            collision-=pads
        assert max(0,collision.volume())<1e-4,('PCB',name,collision.volume())
    # Coarse occupied envelopes, not purchased-component CAD or connector data.
    glass=d.c.box(d.c.GLASS_DX,d.c.SCREEN_CY+d.c.GLASS_DY,
                  (-d.c.SKIN-d.c.GLASS_FIT+d.c.PCB_Z)/2,
                  d.c.GLASS_W,d.c.GLASS_H,d.c.STANDOFF)
    speaker=d.c.box(d.SPK_X,d.SPK_Y,d.REAR+d.c.SPK[2]/2,*d.c.SPK)
    for name,hardware in [('screen_stack',glass),('speaker',speaker)]:
        volume=sum(max(0,(hardware^m).volume()) for m in assembly.values())
        report['nominal_hardware_intersections_mm3'][name]=round(volume,8)
        assert volume<1e-4,(name,volume)
    # USB aperture has a proper printable land; all base floor vertices are on
    # the common horizontal desk plane in world coordinates.
    assert -d.c.FRONT_T-(d.USB_CENTER_Z+d.USB_D/2)>=2.0
    base=parts['04-wedge-base'][0]
    assert abs(base.bounding_box()[1]-d.FLOOR_Y)<1e-6
    report['desk_floor_world_y_mm']=d.FLOOR_Y
    report['limits']=['No physical print or purchased-board fit test',
                      'Connector/FPC/component envelope requires actual board',
                      'No measured fatigue, touch tipping, thermal or acoustic test',
                      'No printer-specific slicing or G-code generated']
    (d.HERE/'preview'/'validation.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print('PASS: four closed single-solid STL meshes; six assembly pairs clear; five fit samples valid; nominal PCB/glass/speaker fit.')


if __name__=='__main__': verify()
