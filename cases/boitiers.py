"""Editable UPrint enclosure models. Units: mm. See LISEZMOI.md before printing.

python -m pip install manifold3d numpy
python boitiers.py --output STL
"""
import argparse
import json
import math
import struct
from pathlib import Path

import manifold3d as mf
import numpy as np


ROOT = Path(__file__).resolve().parent
CS = mf.CrossSection
SOLID = mf.Manifold
WALL = 1.8
FLOOR = 2.0
BOARD_Z = 9.6                  # PCB underside; clearance beneath board = 7.6
PCB_THICK = 1.6
GAP = 0.50                     # clearance per PCB edge
HEADROOM = 5.5                  # above the circuit board's top face
BASE_H = BOARD_Z + PCB_THICK + HEADROOM
LID_T = 2.6
SCREW_X_EXTRA = 4.0
POST_R = 2.9
EPS = 0.025


def box(x0,y0,z0,x1,y1,z1):
    return SOLID.cube((x1-x0,y1-y0,z1-z0)).translate((x0,y0,z0))


def circle(x,y,r):
    return CS.circle(r,40).translate((x,y))


def cyl(x,y,z,r,h):
    return SOLID.cylinder(h,r,circular_segments=40).translate((x,y,z))


def rounded(x0,y0,x1,y1,r):
    return CS.square((x1-x0-2*r,y1-y0-2*r)).offset(r,circular_segments=40).translate((x0+r,y0+r))


def union(items):
    return SOLID.batch_boolean(items,mf.OpType.Add)


def stroke(points, width):
    discs=[circle(x,y,width/2) for x,y in points]
    return CS.batch_boolean([(a+b).hull() for a,b in zip(discs,discs[1:])],mf.OpType.Add)


def ornament():
    # Original drawing of a portable printer feeding two sheets, above the word drslid.
    body = rounded(-10,-2.5,10,2.7,1.3) - rounded(-8.95,-1.45,8.95,1.65,0.65)
    lines=[body, stroke([(-6.9,2.3),(-5.4,8.0),(5.4,8.0),(6.9,2.3)],1.0),
           stroke([(-6,-2.0),(-6.8,-5.7),(6.8,-5.7),(6,-2.0)],1.0),
           stroke([(-3.8,5.6),(3.8,5.6)],0.72),stroke([(-3.1,-3.9),(3.1,-3.9)],0.70),
           stroke([(-6.8,0.05),(3.8,0.05)],0.80),circle(7.0,0.05,0.55)]
    # Lowercase lettering made from independent monoline pen strokes, no font file.
    d=[[(2.35,4.2),(2.35,0)],[(2.35,2.05),(1.6,2.55),(.8,2.5),(.2,1.96),(.15,.7),(.7,.12),(1.5,.1),(2.35,.72)]]
    r=[[(.1,0),(.1,2.55)],[(.1,1.82),(.85,2.5),(1.85,2.55)]]
    s=[[(2.12,2.35),(1.55,2.55),(.65,2.5),(.18,2.08),(.30,1.58),(1.79,1.13),(2.08,.7),(1.85,.2),(1.18,.05),(.25,.23)]]
    l=[[(.25,4.25),(.25,.55),(.42,.12),(.85,.08)]]
    i=[[(.25,0),(.25,2.5)]]
    letters=[(d,2.5),(r,1.95),(s,2.3),(l,1.05),(i,.65),(d,2.5)]
    advance=1.2
    xpos=-(sum(w for _,w in letters)+advance*(len(letters)-1))/2
    for symbol,width in letters:
        for path in symbol:
            lines.append(stroke([(x+xpos,y-12.4) for x,y in path],.72))
        if symbol is i: lines.append(circle(xpos+.25,-8.8,.40))
        xpos+=width+advance
    return CS.batch_boolean(lines,mf.OpType.Add)


def make(p):
    w, length = p["pcb_width"],p["pcb_length"]
    front,back=-GAP-WALL,length+p["antenna_overhang"]+GAP+WALL
    outside=w/2+SCREW_X_EXTRA+POST_R+0.6
    shell=rounded(-outside, front, outside, back, 3.3)
    shape=shell.extrude(BASE_H)
    cavity=rounded(-outside+WALL, front+WALL, outside-WALL, back-WALL,1.5)
    shape-=cavity.extrude(BASE_H).translate((0,0,FLOOR))
    seat=[]; sides=[]
    # Full-height lateral posts take independent screws. None goes through the PCB.
    screws=[(s*(w/2+SCREW_X_EXTRA),y) for s in (-1,1) for y in (8,28)]
    for x,y in screws:
        shape+=cyl(x,y,FLOOR-EPS,POST_R,BASE_H-FLOOR+EPS)
    for side in (-1,1):
        x=side*(w/2+GAP)
        for y in (7.5,min(length-7,35)):
            a,b=sorted([x,side*(outside-0.8)])
            sides.append(box(a,y-2.5,FLOOR-EPS,b,y+2.5,BOARD_Z+PCB_THICK+0.5))
        # Rear stops contact the outer PCB edge beside the module, not its antenna.
        center=side*(w/2-1.6)
        sides.append(box(center-1.2,length+GAP,FLOOR-EPS,center+1.2,length+GAP+1.4,BOARD_Z+PCB_THICK))
    for x,y in p["supports"]:
        seat.append(cyl(x,y,FLOOR-EPS,1.55,BOARD_Z-FLOOR+EPS))
    shape=union([shape,*seat,*sides])
    for x,y in screws:
        # 2.15 mm pilot for a self-tapping 2.5 mm screw, 7 mm blind depth.
        shape-=cyl(x,y,BASE_H-7,1.075,7+EPS)
    for x,width in p["usb"]:
        # Open at the top to avoid a long bridge across the plug mouth.
        shape-=box(x-width/2,front-EPS,BOARD_Z-1.2,x+width/2,front+WALL+EPS,BASE_H+EPS)
    for side in (-1,1):
        a,b=sorted([side*(outside-WALL-EPS),side*(outside+EPS)])
        for offset in (7.5,12,16.5):
            y=back-offset
            shape-=box(a,y-1.05,4.0,b,y+1.05,10.4)
    # Assembly-space lid, outer face toward +Z. Position STL decorative face on bed.
    lid=shell.extrude(LID_T).translate((0,0,BASE_H))
    for x,y in screws:
        lid-=cyl(x,y,BASE_H-EPS,1.44,LID_T+2*EPS)
        lid-=cyl(x,y,BASE_H+LID_T-.8,2.55,.8+EPS)
    for x,y in p["buttons"]:
        lid-=cyl(x,y,BASE_H-EPS,2.55,LID_T+2*EPS)
    for x,y,r in p["upper_stops"]:
        bottom=BOARD_Z+PCB_THICK+.55
        lid+=cyl(x,y,bottom,r,BASE_H-bottom+EPS)
    emblem=ornament().translate((0,p["logo_y"]))
    lid-=emblem.extrude(.50+EPS).translate((0,0,BASE_H+LID_T-.5))
    lid_for_bed=lid.rotate((180,0,0)).translate((0,back+front,BASE_H+LID_T))
    return shape,lid_for_bed,lid


def export_stl(model,path):
    mesh=model.to_mesh()
    triangles=np.asarray(mesh.vert_properties[:,:3])[mesh.tri_verts]
    normals=np.cross(triangles[:,1]-triangles[:,0],triangles[:,2]-triangles[:,0])
    lengths=np.linalg.norm(normals,axis=1)
    assert np.all(lengths>0)
    normals/=lengths[:,None]
    data=np.zeros(len(triangles),dtype=[("normal","<f4",3),("triangle","<f4",(3,3)),("attribute","<u2")])
    data["normal"],data["triangle"]=normals,triangles
    path.write_bytes(b"UPrint / drslid - mm".ljust(80,b" ")+struct.pack("<I",len(data))+data.tobytes())


def main():
    args=argparse.ArgumentParser()
    args.add_argument("--profiles",type=Path,default=ROOT/"cartes.json")
    args.add_argument("--output",type=Path,default=ROOT/"STL")
    options=args.parse_args()
    options.output.mkdir(parents=True,exist_ok=True)
    for name,p in json.loads(options.profiles.read_text()).items():
        base,lid,assembly_lid=make(p)
        assert (base^assembly_lid).volume()<0.001, "lid intersects base"
        for part,model in [("fond",base),("couvercle",lid)]:
            assert model.status()==mf.Error.NoError and len(model.decompose())==1
            export_stl(model,options.output/f"{name}-{part}.stl")
            bounds=model.bounding_box()
            print(name,part, "XYZ mm:", *(round(bounds[i+3]-bounds[i],2) for i in range(3)),
                  "volume mm3:",round(model.volume()), "triangles:",model.num_tri())

if __name__=="__main__":
    main()
