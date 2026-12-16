"""Rebuild non-interactive chassis and bench details in the calibrated GLB.

Run: python -B tools/scene_mechanics.py [--apply]
Uses the live display and knob datums in blender/assets/scene_manifest.json
plus control meshes; the four front detail batches have no picking roles.
Also rebuilds the Hantek and GDS dials and cap ink in their original local frames.
Requires Python 3.11, matplotlib and Shapely >=2.1 on the modelling machine,
not on the lab PC. No textures are imported. Coordinates below are estimates
in mm relative to each existing rear face, looking from the back; they are
NOT metrology data. No serial numbers, MACs or optional ports are inferred.

References: TEC IMG_0068/0069/0071/0073/0091/0169, Rapid-vista-trasera.jpg;
GDS-1000B manual p22 (2 CH: no Ethernet); GDM-834X p22 (8341: no GPIB);
HDG3000B series p30; GPE-1326/2323/3323/4323 manual 82GP343230E01 pp16,25-26:
https://www.gwinstek.com/en-global/download/downloadFile/8033#page=16
The live sockets retain their calibration nodes; bore profiles are illustrations
based on the front photographs, not dimensions for fabrication or repair.
"""
import argparse
import collections
import hashlib
import json
import math
import struct
from pathlib import Path

from matplotlib.textpath import TextPath
from matplotlib.font_manager import FontProperties
from shapely import Polygon, constrained_delaunay_triangles

from r8_supports import load, point, vertex_cloud

ROOT = Path(__file__).resolve().parents[1]
FILE = ROOT / "blender" / "assets" / "lab_scene.glb"
TAG = "labMechanicalPass"
CASES = ("GDS1202B_CARCASA", "GDM_CARCASA", "HK_CARCASA", "GPE_CARCASA")
COLORS = {
    # linear albedo, perceptual roughness, metallic fraction
    "graphite": ((.046,.056,.071), .54, .05),
    "lining": ((.105,.126,.15), .70, .0),
    "rubber": ((.016,.019,.025), .81, .0),
    "void": ((.004,.005,.008), .95, .0),
    "anodized": ((.38,.43,.49), .37, .68),
    "nickel": ((.74,.76,.78), .26, .86),
    "ceramic": ((.82,.81,.75), .50, .0),
    "handle": ((.225,.285,.365), .49, .0),
    "polymer": ((.455,.50,.55), .56, .0),
    "tint": ((.315,.36,.40), .57, .08),
    "light": ((.615,.655,.68), .52, .0),
    "ink": ((.018,.021,.024), .69, .0),
    "floor": ((.235,.245,.25), .83, .0),
    "floor_grout": ((.194,.201,.204), .92, .0),
    "border": ((.115,.13,.15), .73, .08),
    "frame": ((.24,.28,.32), .46, .42),
    "bench_trim": ((.026,.043,.105), .49, .06),
    "wall": ((.54,.511,.436), .93, .0),
    "bezel": ((.019,.021,.025), .32, .035),
    "brass": ((.81,.58,.225), .24, .845),
    "silk": ((.974,.972,.937), .695, .0),
    "carbon": ((.004,.006,.009), .775, .0),
    "pale": ((.698,.724,.774), .52, .0),
    "indigo": ((.012,.029,.067), .69, .0),
    "oxide": ((.39,.013,.009), .345, .0),
    # Printed inserts. Approximate linear albedo from the front references
    # in evidencias/referencias-fabricantes (8-bit medians, left/top/right/bottom):
    # ref_02 (836,116,850,126) 98,90,88; ref_03 (870,114,907,164) 224,218,200;
    # ref_05 (704,142,711,184) 64,63,63; ref_04 (465,244,481,256) 49,66,93.
    "scope_satin": ((.122,.102,.098), .58, 0.),
    "meter_satin": ((.745,.701,.578), .53, 0.),
    "hantek_satin": ((.051,.050,.050), .61, 0.),
    "supply_satin": ((.031,.055,.109), .48, 0.),
    # Injection moulded GPE LCD bezel and the cooler output chart, ref_04.
    "porcelain": ((.796,.835,.908), .41, 0.),
    "enamel": ((.319,.443,.647), .52, 0.),
    "blue_ink": ((.019,.076,.254), .52, 0.),
    "varnish": ((.050,.042,.061), .27, 0.),
}


# Modulate the original UV artwork in linear colour space. One consistent
# studio white point across TEC IMG_0069, IMG_0071 and IMG_0169; these are
# material estimates, not spectrophotometer readings. Never tint live pixels.
FACE_FINISHES={
    "GDS_BEZEL_UV":((.495,.510,.567),.48),
    # The TEC room is warm and the UV atlas already contains that tint.
    # Check neutral, unprinted plastic against GDS-1202B/Eleshop-frontal.jpg
    # (624,335,734,439): 199/199/199 and Test-Equipment-Depot-frontal.jpg
    # (380,229,433,278): 193/193/193. Keep the lower skirt slightly brighter.
    "GDS_PANEL_UV":((.822,.86,.95),.57),
    "GDS_LOWER_UV":((.86,.90,1.),.57),
    "GDM_FRONT_UV":((.88,.89,.80),.515),
    "HK_PANEL_UV":((.79,.81,.86),.59),
    "GPE_FRONT_UV":((.82,.86,.935),.49),
}


def unit(v):
    n = math.hypot(*v)
    assert n > 1e-12
    return tuple(a/n for a in v)


class Parts:
    """One indexed primitive per finish; do not allocate a model per screw."""
    def __init__(self):
        self.batches = collections.defaultdict(lambda: ([],[],[]))

    def face(self, mat, *poly):
        a,b,c = poly[:3]
        x,y,z = (q-p for p,q in zip(a,b))
        i,j,k = (q-p for p,q in zip(a,c))
        normal = unit((y*k-z*j, z*i-x*k, x*j-y*i))
        pos, norms, idx = self.batches[mat]
        first = len(pos)
        pos.extend(tuple(t*.001 for t in p) for p in poly)
        norms.extend([normal]*len(poly))
        for q in range(1,len(poly)-1):
            idx.extend((first,first+q,first+q+1))

    def slab(self, mat, xy, back, top, bevel=0):
        # Convex profiles must be CCW. Contact surfaces are closed, not decals.
        low = [(x,y,back) for x,y in xy]
        high = [(x,y,top-bevel) for x,y in xy]
        self.face(mat, *reversed(low))
        self.strip(mat, low, high)
        if bevel:
            cx,cy = [sum(u)/len(u) for u in zip(*xy)]
            dx,dy = [max(u)-min(u) for u in zip(*xy)]
            rim = [(x+(cx-x)*2*bevel/dx,y+(cy-y)*2*bevel/dy,top) for x,y in xy]
            self.strip(mat, high, rim)
            high = rim
        self.face(mat,*high)

    def strip(self, mat, a, b):
        for i in range(len(a)):
            self.face(mat, a[i-1],a[i],b[i],b[i-1])

    def box(self, mat, x,y,w,h,back,top, radius=0, bevel=0):
        assert w>0 and h>0 and top>back+bevel
        u,v = w/2,h/2
        if radius:
            r = min(radius,u*.98,v*.98)
            xy = []
            for k,(a,b) in enumerate(((1,1),(-1,1),(-1,-1),(1,-1))):
                for q in range(5):
                    t = (k+q/4)*math.pi/2
                    xy.append((x+a*(u-r)+r*math.cos(t),y+b*(v-r)+r*math.sin(t)))
        else:
            xy = [(x-u,y-v),(x+u,y-v),(x+u,y+v),(x-u,y+v)]
        self.slab(mat,xy,back,top,bevel)

    def disk(self, mat,x,y,r,back,top,count=24,bevel=0):
        xy = [(x+r*math.cos(math.tau*q/count),y+r*math.sin(math.tau*q/count)) for q in range(count)]
        self.slab(mat,xy,back,top,bevel)

    def lathe(self, mat,x,y,profile,count=32):
        rows = [[(x+r*math.cos(math.tau*i/count),y+r*math.sin(math.tau*i/count),z)
                 for i in range(count)] for r,z in profile]
        for a,b in zip(rows,rows[1:]):
            self.strip(mat,a,b)

    def slot(self, mat,x,y,r,width,z,start,end):
        count = max(8,int((end-start)*.25))
        rings = [[(x+s*math.cos(math.radians(start+t*(end-start)/count)),
                   y+s*math.sin(math.radians(start+t*(end-start)/count)),z)
                  for s in (r+width/2,r-width/2)] for t in range(count+1)]
        for a,b in zip(rings,rings[1:]):
            self.face(mat,a[0],b[0],b[1],a[1])

    def print(self, txt,x,y,z,size=2.5,mat="ink"):
        # Vector ink: constrained triangulation keeps counters in A, B, O, etc.
        path=TextPath((0,0),txt,size=size,prop=FontProperties(family="DejaVu Sans",weight="bold"))
        centre=path.get_extents().x0+path.get_extents().width/2
        shape=Polygon()
        for xy in path.to_polygons():
            if len(xy)>3:
                shape=shape.symmetric_difference(Polygon(xy).buffer(0))
        for tri in constrained_delaunay_triangles(shape).geoms:
            if tri.area<1.e-7:
                continue
            p=[(x+u-centre,y+v,z) for u,v in list(tri.exterior.coords)[:3]]
            if not tri.exterior.is_ccw:
                p.reverse()
            self.face(mat,*p)

    def screw(self,x,y,z,scale=1):
        self.disk("lining",x,y,3.4*scale,z-.25,z+.34)
        self.disk("void",x,y,2.6*scale,z+.30,z+.54)
        self.disk("nickel",x,y,2.12*scale,z+.48,z+1.25,16,.32)
        self.box("ink",x,y,2.8*scale,.53*scale,z+1.2,z+1.35)
        for s in (1,-1):
            self.box("ink",x,y+s*.84*scale,.53*scale,1.15*scale,z+1.2,z+1.35)

    def bnc(self,x,y,z):
        self.disk("void",x,y,7.35,z-.35,z+.65)
        self.disk("anodized",x,y,6.96,z+.56,z+2.75,6,.35)
        self.lathe("nickel",x,y,[(5.65,z+2.4),(5.65,z+3.2),(4.85,z+3.8),
                                 (4.85,z+10.9),(4.7,z+11.2),(4.18,z+11.2),(4.1,z+10.9),(4.1,z+2.45)])
        self.disk("ceramic",x,y,4.12,z+2.8,z+9.05,24,.20)
        self.disk("ink",x,y,1.15,z+8.94,z+9.18)
        self.lathe("nickel",x,y,[(1.1,z+9.11),(1.1,z+9.4),(.62,z+9.4),(.62,z+9.16)],16)
        for s in (1,-1):
            self.box("nickel",x+s*5.15,y,1.18,1.8,z+6.2,z+8.1,.5,.25)

    def usb(self,x,y,z):
        self.box("void",x,y,13,12,z-.25,z+.86,.68)
        for mat,w,h,d in (("nickel",11.9,10.8,1.19),("graphite",10.5,9.55,1.34)):
            u,v=w/2,h/2
            self.slab(mat,[(x-u,y-v),(x+u,y-v),(x+u,y+v-2),(x+u-2,y+v),
                           (x-u+2,y+v),(x-u,y+v-2)],z+.76,z+d,.13)
        self.box("ceramic",x,y-.25,5.75,3.45,z+1.3,z+2.26,.2,.1)

    def inlet(self,x,y,z,inverted=False):
        self.box("rubber",x,y,33,25,z-.4,z+1.6,4,.45)
        self.box("graphite",x,y,29,21,z+1.4,z+2.0,3,.33)
        s = -1 if inverted else 1
        pts=[(x+u,y+s*v) for u,v in ((-12,-8),(12,-8),(12,4),(8,8),(-8,8),(-12,4))]
        self.slab("void",pts[::s],z+1.85,z+2.24)
        for q in (-1,0,1):
            self.box("nickel",x+7*q,y+s*(-2 if q else 2.3),1.3,5,z+2.15,z+4.1,.26,.18)


def scope():
    p=Parts()
    # Rounded lower rear moulding, fan chamber and opposing ventilation banks.
    p.box("polymer",0,33,364,75,-1,4.7,7,.9)
    p.box("light",0,71,357,3.2,.5,4.9,1.55,.48)
    p.box("tint",-93,34,65,61,4.2,5.8,6,.4)
    p.box("void",-93,34,62,58,5.2,6.2,5)
    p.disk("graphite",-93,34,26,6,6.6)
    for k in range(7):
        a=k*360/7
        p.slot("rubber",-93,34,17,12,6.8,a,a+38)
    p.disk("lining",-93,34,9,6.65,7.1)
    for i in (-1,1):
        p.box("tint",-93+12*i,34,2.1,58,6,7.7,.45)
        p.screw(-93+25*i,9,6.25,.78)
    for i in range(-4,5):
        p.box("polymer",-93,34+6.35*i,62,1.8,7.5,8.54,.6,.29)
    for i in range(-3,4):
        p.box("void",159,34+7*i,43,3.5,4.52,5.3,1.55)
        p.box("tint",-158,34+7*i,42,3.5,4.52,5.3,1.55)
    for i in (-1,1):
        p.box("polymer",159+i*8.5,34,2.1,46,4.8,5.75,.65,.31)
        p.screw(i*164,2,4.74)
        p.box("light",i*147,4.8,22,12,3.5,6.05,3,.51)
        p.box("handle",i*147,3,19.55,10,5.9,8.45,2,.8)
    p.inlet(108,26,4.8)
    p.print("AC",108,43,5.22,3.6)
    p.box("tint",15,28,132,45,4.56,5.24,2)
    p.box("light",15,28,131,44,5.1,5.66,2)
    p.box("ink",-28,40,39,16,5.6,6.12,1)
    p.print("GW INSTEK",-28,40,6.52,4.9,"ceramic")
    p.print("GDS-1202B",-28,35,6.52,3.25,"ceramic")
    p.print("CAUTION",-30,23,6.02,4)
    p.print("PROTECTIVE EARTH REQUIRED",-17,16.5,6.02,2.65)
    p.print("SERVICE BY QUALIFIED PERSONNEL",-17,12,6.02,2.65)
    for y in (10,18,26,34):
        p.box("ink",53,y,51,.38,5.64,6.06)
    for x in (27.5,53,78.5):
        p.box("ink",x,22,.38,24,5.65,6.05)
    for y,k,v in ((28,"LINE","100-240 V"),(20,"FREQ","50-60 Hz"),(12,"MAX","30 W")):
        p.print(k,40,y,6.06,3.45)
        p.print(v,66,y,6.06,3.45)
    # The two-channel model has a blank option cover beside the USB-B.
    p.box("tint",-131,151,65,61,-1,1.1,3,.42)
    p.box("polymer",-116,166,31,28,1,1.6,1.45,.18)
    p.box("light",-131,151,63,1.5,1,2)
    p.usb(-144,164,1.23)
    p.print("DEVICE",-144,173,1.67,3)
    for x,label in ((-144,"CAL"),(-118,"GO / NO GO")):
        p.bnc(x,136,1.27)
        p.print(label,x,145,1.68,2.84)
    p.print("OPEN COLLECTOR",-118,124,1.68,2.78)
    p.box("tint",131,151,62,59,-.3,1.3,3,.33)
    p.box("polymer",131,151,59,56,1.1,1.95,2,.48)
    p.box("void",56,99,3.5,7.5,-.2,.55,1)
    # The carrying handle folded flat against its recess.
    p.box("lining",0,149,166,63,-.65,1,14,.4)
    p.box("light",0,163,129,52,.9,2.1,10,.8)
    for side in (-1,1):
        p.box("handle",side*72,157,16.7,59,.85,7.2,7,1.7)
        p.screw(side*61,181,2.15,.88)
    p.box("handle",0,131,155,23,1,7.65,10,1.85)
    return p

def meter():
    p=Parts()
    p.box("polymer",0,50,252,104,-1,2.1,8,.9)
    p.box("light",0,50,242,94,2,2.7,6,.45)
    for s in (-1,1):
        p.screw(s*114,49,2.75)
        p.box("tint",s*125,50,9,90,1.35,4.7,4,1.24)
    p.box("graphite",68,70,58,29,2.6,4,2)
    p.inlet(81,70,4)
    p.box("lining",52,70,21,24,4,5.2,2,.49)
    p.disk("tint",52,70,8.4,5.12,6.14)
    p.box("ink",52,70,1,13,6,6.4)
    p.print("AC LINE",20,76,3.12,3.1)
    p.print("FUSE",20,68,3.12,2.9)
    p.print("100 / 120 V",20,63,3.12)
    p.print("220 / 240 V",20,59,3.12)
    p.usb(-59,30,2.8)
    p.print("USB",-59,39.5,3.2,3.2)
    p.print("CALIBRATION",-83,30.5,3.2,2.9)
    p.print("PORT",-83,26.3,3.2,2.9)
    p.box("lining",-83,22,16,3.8,2.6,3.26,.6)
    p.print("WARNING",0,25,3.2,4.1)
    p.print("TO AVOID SHOCK",0,19,3.2,2.9)
    p.print("REMOVE INPUTS BEFORE OPENING",0,14,3.2,2.9)
    p.print("GDM-8341",87,17,3.2,4.6)
    return p


def generator():
    p=Parts()
    p.box("anodized",0,56,298,99,-.6,1.16,4,.35)
    p.box("graphite",0,56,292,93,1,1.7,3,.39)
    for sign in (-1,1):
        for end in (-1,1):
            x,y=sign*131,56+end*38
            p.box("rubber",x,y,45,25,-17,6.9,7,2)
            p.box("rubber",sign*143,y-end*9,21,36,-16,6.3,6,1.4)
            p.screw(sign*135,y,7,1.12)
    for x,y,label in ((-111,48,"CH1"),(-83,48,"CH2"),(-55,26,"10 MHz IN/OUT"),(-26,26,"COUNTER")):
        p.bnc(x,y,1.81)
        p.print(label,x,y+(10 if y==26 else -12),2.22,2.82,"ceramic")
    for x in (-111,-83):
        p.print("SYNC / TRIG",x,31.5,2.22,2.47,"ceramic")
        p.print("EXT MOD",x,27.5,2.22,2.47,"ceramic")
    p.usb(24,25,1.8)
    p.print("USB",24,36,2.22,3.1,"ceramic")
    p.box("void",56,57,9,4,1.5,2.35,.7)
    p.print("LOCK",56,49,2.22,2.3,"ceramic")
    p.inlet(96,66,1.8)
    p.print("AC",96,82,2.24,2.8,"ceramic")
    p.screw(132,57,1.86)
    p.print("HDG3000B SERIES",0,57,2.24,4.5,"ceramic")
    return p


def supply():
    p=Parts()
    p.box("polymer",0,86,201,145,-1,1.1,5,.42)
    p.box("light",0,86,197,141,.82,1.7,4,.4)
    for side in (-1,1):
        p.screw(side*48,22,1.72)
        for y in (34,109):
            p.screw(side*36,y,1.72,1.08)
    # Radially punched three-ring grille, with solid ribs and hub.
    p.disk("tint",0,72,38,1.52,2.03,64)
    p.disk("light",0,72,37.4,1.92,2.23,64)
    for r in (18,27,35):
        for start in (0,120,240):
            p.slot("void",0,72,r,4.4,2.55,start-28,start+80)
    p.print("WARNING",-58,147,2.16,4.45)
    p.print("PROTECTIVE EARTH REQUIRED",-58,140,2.16,3.2)
    p.print("REFER SERVICING TO QUALIFIED",-58,134,2.16,3.2)
    p.print("PERSONNEL",-58,128,2.16,3.2)
    p.print("AC SELECTOR",38,148,2.16,3.5)
    p.box("tint",38,137,92,17,1.5,2.12,1)
    for x in (14,61):
        p.box("void",x,135,16,7,1.95,2.75,.73)
        p.box("rubber",x-3,135,7.5,6,2.68,4.3,.6,.3)
        for d in (-2,0,2):
            p.box("tint",x-3+d,135,.68,5,4,4.89)
        p.print("100   120    220    230 V",x,141,2.5,2.45)
        for offset in (-15,15):
            p.screw(x+offset,135,2.2,.87)
    p.box("graphite",77,101,33,36,1.57,3.2,2,.44)
    p.inlet(77,96,3.3,True)
    p.box("lining",77,114,27,7.8,3,4.4,1,.44)
    p.print("FUSE",77,112.5,4.81,3.55,"ceramic")
    p.print("AC   50 / 60 Hz",77,78,2.16,3.1)
    p.print("REMOTE CONTROL",-76,40,2.16,3.02)
    p.box("graphite",-76,31,22,10,1.51,2.81,.8)
    p.box("ceramic",-76,31,19,8,2.7,3.53,.6)
    for k in range(-2,3):
        for y in (29.3,32.7):
            p.disk("ink",-76+k*3.23,y,.78,3.4,3.87,8)
    p.print("GPE-2323",-74,54,2.17,4.74)
    return p


def room():
    p=Parts()
    # The old 44 mm top is the mechanical datum. Legs have adjustable feet.
    for x in (-1030,1130):
        for z in (-515,475):
            p.box("frame",x,-379,61,668,z-31,z+31,4,2)
            p.box("border",x,-710,63,21,z-32,z+32,3,1)
            p.box("anodized",x,-733,29,26,z-15,z+15)
            p.box("rubber",x,-753,64,14,z-33,z+33,5,2)
        p.box("frame",x,-80,56,72,-550,510,2,.8)
    for z in (-506,466):
        p.box("frame",50,-86,2110,83,z-26,z+26,4,1.25)
    for z in (-609,569):
        p.box("bench_trim",50,-35,2396,16,z-11.4,z+11.4,2,.61)
    for x in (-1139,1239):
        p.box("bench_trim",x,-35,22.8,16,-600,560,1,.7)
    # Neutral flush grout underneath the ceramic tiles. The 0.8 mm recess
    # leaves physical separation from both the tile surface and the shadow decal.
    # Avoid black 13 mm trenches that break into dots in the 720p buffer.
    p.box("floor_grout",0,-780.8,8440,40,-4012,4200)
    for i in range(-7,7):
        for j in range(-7,7):
            p.box("floor",300+i*600,-766.5,596.2,13,j*600+1.9,j*600+598.1)
    p.box("wall",0,1210,8400,3940,4130,4170)
    for s in (-1,1):
        p.box("wall",s*4180,1210,40,3940,-4010,4130)
        p.box("border",s*4145,-706,32,108,-4000,4130)
    for z in (-3953,4107):
        p.box("border",0,-706,8320,108,z-23,z+23)
        p.box("light",0,-239,8320,97,z-32,z+32)
        p.box("frame",0,-288,8320,11,z-30,z+30)
    # Window is a translucent-looking frosted insert, not a portal.
    for x in (600,1375,2150,2925,3700):
        p.box("frame",x,1000,32,1620,-3918,-3886,4,2)
        p.box("anodized",x+4,1000,14,1600,-3888,-3882)
    for y in (192,1330,1808):
        p.box("frame",2150,y,3140,39,-3915,-3879,4,2)
    p.box("light",2150,145,3250,58,-3974,-3797,4,2)
    return p

def instrument_front(owner,device,nodes,manifest):
    """Fixed relief only, in the original panel frame (+Z towards the user).

    IMG_0069 / 0073 / 0071 / 0169 show the keys, negative space and the
    stepped optical wells. Positions come from the live display and control
    datums, not from the camera. Depths / finishes are visual estimates.
    """
    parts=Parts()
    root=nodes[owner]
    def local(pos):
        x,y,z,w=root["rotation"]
        delta=tuple(a-b for a,b in zip(pos,root["translation"]))
        return [round(u*1000,3) for u in point({"rotation":[-x,-y,-z,w]},delta)]

    def outline(x,y,width,height,r,z):
        # CCW from +Z. Corresponding vertices line up on every step.
        path=[]
        for i,(u,v) in enumerate(((1,1),(-1,1),(-1,-1),(1,-1))):
            for j in range(5):
                a=(i+j/4)*math.pi/2
                path.append((x+u*(width/2-r)+r*math.cos(a),
                             y+v*(height/2-r)+r*math.sin(a),z))
        return path

    screen=manifest["screens"][device]
    x,y,glass=local(screen["pos"])
    width,height=[t*1000 for t in screen["size"]]
    # A thin dark seal descends into the display. The conductive lip reflects
    # glancing light but leaves *every* live pixel clear, even at the corners.
    def border(offset,z):
        path=outline(x,y,width+2*offset,height+2*offset,offset+.22,z)
        assert all(abs(a-x)>width/2 or abs(b-y)>height/2 for a,b,_ in path)
        return path
    shoulder={"dmm":2.45,"psu":2.75,"hantek":3.15,"scope":3.48}[device]
    prev=border(shoulder,glass-1.9)
    rim={"psu":"porcelain","dmm":"varnish"}.get(device,"bezel")
    # The GDM keys leave <1 mm between the UP key and the VFD. Narrow
    # only the lower edge of the gasket to restore the RANGE + legend.
    for radius,depth,finish in [(shoulder,-.2,rim),(shoulder-.34,.21,rim),
                                (shoulder-.72,.34,rim),(1.25,.34,rim),
                                (.94,.28,"lining"),(.28,-.04,"rubber"),(.22,-1.78,"void")]:
        cur=border(radius,glass+depth)
        # The GDM glass sits just above the upper navigation key.
        if device=="dmm":
            def reduce_lip(path):
                bottom=y-height*.5
                return [(u,bottom+(v-bottom)*.33 if v<bottom else v,w) for u,v,w in path]
            if depth==-.2:
                prev=reduce_lip(prev)
            cur=reduce_lip(cur)
        parts.strip(finish,prev,cur)
        prev=cur

    def key(x,y,w,h,z):
        # Moulded recess under a button, never a dummy cover over the press.
        a=outline(x,y,w+1.32,h+1.32,min(2.5,h*.36),z-.08)
        b=outline(x,y,w+.83,h+.83,min(2.3,h*.33),z+.24)
        c=outline(x,y,w-.7,h-.7,min(1.8,h*.29),z+.12)
        parts.strip("lining" if device!="hantek" else "bezel",a,b)
        parts.strip("lining" if device=="scope" else "void",b,c)

    def skirt(x,y,r,z):
        parts.lathe("graphite",x,y,[(r+1.06,z-.06),(r+.89,z+.33),(r+.61,z+.46)],40)
        parts.lathe("void",x,y,[(r+.61,z+.46),(r-.58,z+.16)],40)

    def usb(x,y,z):
        # Recess, steel rolled lip and four small contacts in the insulator.
        outer=outline(x,y,6.8,14.1,.85,z-.34)
        top=outline(x,y,6.4,13.65,.72,z+.34)
        inside=outline(x,y,5.43,12.54,.55,z+.34)
        parts.strip("anodized",outer,top)
        parts.strip("nickel",top,inside)
        parts.strip("lining",inside,outline(x,y,5.04,12.08,.47,z-.42))
        parts.box("ceramic",x+1.17,y,1.89,10.5,z-.4,z+.05,.42,.13)
        for j in (-3,-1,1,3):
            parts.box("brass",x+.54,y+j*1.12,.57,.8,z-.07,z+.18,.13,.08)

    # Attach the fixed collars to the exact 13 dial centres in the manifest.
    mounts=0
    plane={"scope":-5,"dmm":305,"hantek":119,"psu":320.5}[device]
    for c in manifest["controls"]:
        if c["device"]!=device or c["kind"]!="knob":
            continue
        x0,y0,_=local(c["pos"])
        cg,ct=load(FILE.parent/c["glb"])
        body=next(n for n in cg["nodes"] if "_cuerpo" in n["name"])
        r=max(math.hypot(*point(body,p)[:2]) for p in vertex_cloud(cg,ct,body))
        assert .006<r<.020
        skirt(x0,y0,round(1000*r,3),plane)
        mounts+=1
    assert mounts=={"scope":8,"dmm":0,"hantek":1,"psu":4}[device]

    def ink(x0,y0,x1,y1,width,material="ink"):
        # Printed silkscreen strokes, one material batch, no extra textures.
        length=math.hypot(x1-x0,y1-y0)
        a=(y1-y0)*width/(2*length)
        b=(x0-x1)*width/(2*length)
        z=plane+.19
        parts.face(material,(x0+a,y0+b,z),(x1+a,y1+b,z),(x1-a,y1-b,z),(x0-a,y0-b,z))

    if device=="scope":
        # TEC IMG_0069 and 0073: printed dark tabs, grouping boxes, actual
        # channel index lines. Keep the original UV art on the face beneath.
        def tab(x,y,w,h,label,size):
            parts.box("bezel",x,y,w,h,plane+.06,plane+.28,h*.44,.11)
            parts.print(label,x,y-size*.37,plane+.52,size,"ceramic")
        def zero(x,y):
            parts.box("lining",x,y,16.1,5.9,plane+.06,plane+.3,1,.12)
            for text,offset in (("PUSH TO",.31),("ZERO",-2.03)):
                parts.print(text,x,y+offset,plane+.55,2.38,"ceramic")

        # Front membrane ink stays behind the key seats, including at full travel.
        parts.box("scope_satin",115.72,170.23,95.58,27.6,plane-.3,plane+.07,2.72,.12)
        parts.box("scope_satin",177,75.20,25.5,88.40,plane-.25,plane+.07,3.1,.12)
        tab(105.8,151.85,26.3,4.5,"HORIZONTAL",3.12)
        tab(80.55,115.92,20.4,4.45,"VERTICAL",3.06)
        tab(177,121.52,26.32,4.56,"TRIGGER",3.06)
        parts.print("LEVEL",177,115.78,plane+.34,2.78,"ceramic")
        zero(110,124.25)
        for x0 in (56,110):
            zero(x0,86.95)
        zero(177,86.95)

        # Follow the corners rather than leaving lines ending in mid-panel.
        # IMG_0073: Select is on the cap only. Join its seat to the
        # variable encoder with a single trace over the earlier UV caption.
        parts.face("GDS_PANEL_UV",*outline(49,154.15,13.35,5.56,1.8,plane+.08))
        ink(49,151.65,49,158.62,.61)
        # Right-hand menu legends were just 1.5 mm high and offset to
        # the left. Align all three to the actual cap axes on the bezel.
        for h,txt in ((166.05,"HARDCOPY"),(61.7,"MENU OFF"),(44.82,"OPTION")):
            parts.face("graphite",*outline(13.5,h,23.5,4.9,1.72,-2.31))
            parts.print(txt,13.5,h-1.17,-2.15,3.22,"silk")
        # The old POWER insert is absent from the active scene. Follow the
        # sloping skirt and extend the black strip into the channel banner.
        parts.slab("bezel",[(-183,-13.9),(-108,-13.9),(-100,19.075),(-183,19.075)],
                   plane-.06,plane+.14,.06)
        # PANEL_INF: 2V and its calibration square wave start at atlas
        # row 59/400, i.e. y = 21 - 59*38/400 = 15.395 mm. Keep 1 mm clear.
        strip_y,strip_h=17.75,2.65
        assert strip_y-strip_h/2 >= 21-59*38/400+1
        parts.box("bezel",-42,strip_y,124,strip_h,plane-.05,plane+.14,.45,.08)
        parts.print("POWER",-123,4.,plane+.31,3.82,"silk")
        for sx,mark,h in ((-131,"I",.84),(-121,"O",2.04)):
            ink(sx-1.85,-4.15,sx+1.85,-4.15,.4,"silk")
            ink(sx,-4.15,sx,-4.15+h,1.9,"silk")
            parts.print(mark,sx+3.86,-4.45,plane+.31,3.26,"silk")
        for x0,x1 in ((64.55,92.03),(119.63,158.43)):
            ink(x0,151.79,x1,151.79,.53)
        for x0,a,b in ((64.55,90,180),(158.43,0,90)):
            parts.slot("ink",x0,149.34,2.45,.53,plane+.19,a,b)
        for x0 in (62.1,160.88):
            ink(x0,149.34,x0,126.76,.53)
        ink(41.75,115.98,69.52,115.98,.54)
        ink(91.58,115.98,131,115.98,.54)
        parts.slot("ink",131,113.48,2.5,.54,plane+.19,0,90)
        ink(133.5,113.48,133.5,23.2,.54)
        for j in range(7):
            x0=-158.5+j*21.5
            parts.box("graphite",x0,44.61,.56,7.04,-2.67,-2.16,.23,.12)
        for j in range(5):
            parts.box("graphite",3.77,139-j*16.5,6.73,.55,-2.71,-2.15,.23,.11)
        for x0 in (80,103,126,149):
            for y0 in (163,176): key(x0,y0,18.5,10.5,plane)
        for y0 in (176,162.5,149,135.5): key(177,y0,20,10.5,plane)
        for y0 in (75,59,43): key(177,y0,19,10,plane)
        for x0 in (56,110): key(x0,75,17.5,11,plane)
        for x0,y0,w,h in ((49,147,13.5,8.5),(72,137,11.5,8),(94,137,11.5,8),
                         (83,143.5,13,7.8),(83,130,13,7.8),(126,143,12.5,7.8),(126,130.5,12.5,7.8)):
            key(x0,y0,w,h,plane)
        for y0 in (103,90.5,77.5): skirt(83,y0,5.2,plane)
        for j in range(7): key(-158.5+j*21.5,35.5,15.5,6.8,-2.5)
        for j in range(5): skirt(13.5,139-j*16.5,5.2,-2.5)
        for y0 in (159,54,37): skirt(13.5,y0,4,-2.5)
        usb(-64,2,-1.5)
        skirt(-148,2,8.6,-3.1)
    elif device=="dmm":
        for i in range(6):
            for y0 in (21,42): key(-90.5+i*20.5,y0,15.5,10.5,plane)
        skirt(-111,36,7.4,306.05)
        skirt(44,32,17.6,plane)
        # An 0.81 mm seal instead of 2.45 mm below the VFD leaves room
        # above the key (y<=49.5). Both legends are outside the live glass
        # and fixed above the 305.80 mm moulded base (TEC IMG_0169).
        parts.box("meter_satin",44,51.04,35.8,2.37,305.06,306.05,.46,.12)
        parts.print("RANGE +",44,50.13,306.23,2.52,"ink")
        parts.box("meter_satin",44,11.6,30.7,3.42,305.08,305.47,.56,.09)
        parts.print("RANGE −",44,10.42,305.68,3.08,"ink")
        # Set the legend above POWER clear of the original dark shadow.
        parts.box("meter_satin",-111,48.63,19.8,4.78,304.92,305.54,.54,.12)
        parts.print("POWER",-111,47.42,305.78,3.31,"ink")
        # The old raised "DC + AC" overlaps the printed DCI / ACI. Set the
        # three legends on one non-reflective band clear of display and caps.
        parts.box("meter_satin",-80.25,49.61,39.75,3.95,plane+.17,plane+.50,.24)
        for x0,s0 in ((-91.9,"DCI"),(-68.6,"ACI")):
            parts.print(s0,x0,48.36,plane+.74,2.88,"blue_ink")
        parts.print("DC + AC",-80.25,49.23,plane+.74,2.75,"carbon")
        # IMG_0169: laminate and blue alternate functions, aligned to the
        # centre of every key. The two printed strips avoid both rows of
        # moving caps and the optical seal, including with keys held down.
        parts.face("meter_satin",*outline(-19.05,49.12,80.15,3.82,.75,plane+.11))
        parts.face("meter_satin",*outline(-59.62,30.17,81.0,5.6,.91,plane+.11))
        for x0,title in ((-49.5,"dB"),(-29,"dBm")):
            parts.print(title,x0,48.09,plane+.42,2.91,"blue_ink")
        parts.box("graphite",12,49.34,13.1,3.37,plane+.14,plane+.34,.8,.065)
        parts.print("LOCAL",12,48.43,plane+.49,2.51,"silk")
        for j,title in enumerate(("REL#","MATH","COMP","INT/EXT")):
            parts.print(title,-90.5+j*20.5,29.11,plane+.42,3.08,"blue_ink")
        # The former atlas put FUSE/MAX/COM *under* the bodies of the
        # jacks. Reprint in the gaps of the live geometry. Voltage and
        # current legends here are the printed markings, not solver limits.
        parts.face("meter_satin",*outline(96.35,59.,56.7,78.2,2.36,plane+.09))
        def term(s,x,y,h=2.77):
            parts.print(s,x,y-h*.37,plane+.36,h,"carbon")
        def warn(x,y,s):
            ink(x-s,y-s*.65,x+s,y-s*.65,.40)
            for sign in (-1,1):
                ink(x+sign*s,y-s*.65,x,y+s*1.08,.40)
            term("!",x,y-.1,s*1.16)
        warn(86.4,88.6,4.85)
        warn(122.1,24.7,2.56)
        term("CAT II    600V",86.4,79.42,3.26)
        term("INPUT",113.57,95.18,3.1)
        term("V Ω",108,90.95,2.84)
        ink(112,91,116.1,91,.33)
        parts.face("carbon",(112.5,89.91,plane+.33),(114.7,91,plane+.33),(112.5,92.09,plane+.33))
        ink(114.7,89.91,114.7,92.09,.32)
        for sign in (-1,1):
            ink(119+sign*.56,89.89,119+sign*.56,92.11,.33)
            ink(119+sign*.56,91,119+sign*2.14,91,.33)
        term("MAX",100.2,70.04,2.65)
        term("0.5A",100.2,66.89,2.69)
        term("MAX",121.45,73.32,2.24)
        term("1000V =",117,70.12,2.58)
        term("750V ~",117,66.94,2.57)
        term("COM",113.6,44.63,2.87)
        term("MAX",123.,46.51,2.22)
        term("12A",123.,43.58,2.48)
        for j,line in enumerate(("FUSE","T0.5A","250V")):
            term(line,91.93,43.83-j*3.55,3.07)
        term("MAX",102.81,46.41,2.33)
        term("500Vpk",102.81,43.35,2.30)
        ink(102.8,41.2,102.8,39.0,.38)
        for j,w in enumerate((2.85,2.07,1.19)):
            ink(102.8-w,39-j*.94,102.8+w,39-j*.94,.37)
        # IMG_0169: current/voltage bracket strokes. The collars and
        # contact wells are turned solids, not black decals on flat discs.
        ink(73.20,75.9,101.5,75.9,.36)
        ink(92,64.2,92,68.3,.38)
        ink(92,68.3,95.2,68.3,.38)
        ink(104.17,68.3,108.45,68.3,.38)
        ink(108.45,68.3,108.45,62.72,.38)
        ink(122.1,80,124.75,80,.39)
        ink(124.75,80,124.75,74.93,.39)
        ink(122.1,32,124.75,32,.39)
        ink(124.75,32,124.75,43.9,.39)
        # POWER profiles, located to the left of the existing I / O legends.
        for x0,h in ((-118.68,1.45),(-111.83,.8)):
            ink(x0-1.54,20.95,x0+1.54,20.95,.23)
            ink(x0,20.95,x0,20.95+h,1.39)
        # Three ribs below the current input, visible in TEC IMG_0169.
        for y0 in (10.6,14.25,17.9):
            parts.box("lining",98.5,y0,52,1.78,304.7,305.46,.83,.31)
            parts.box("meter_satin",98.5,y0+.32,51.6,2.22,305.19,306.18,1.07,.53)
    elif device=="hantek":
        # IMG_0071. The old blue header and tiny Edit/Function captions
        # are under the calibrated Qt legend. Provide the charcoal backing
        # once, not a second copy of the screen or the moving key legends.
        parts.face("hantek_satin",*outline(-1,99.11,149.,11.78,2.36,plane+.14))
        parts.face("hantek_satin",*outline(80.27,54.9,126.7,100.,4.1,plane+.065))
        # Segmented sweep arc around the master wheel, tapered at the low
        # end, registered to the wheel rather than the earlier atlas centre.
        for a,b,w in ((146,162,2.47),(165,176,1.89),(179,188,1.37),(191,203,.81)):
            parts.slot("ceramic",114,72,23.14,w,plane+.36,a,b)
        # Moulded USB trident under the receptacle, not over the contacts.
        ink(-142.4,33.11,-134.1,33.11,.40,"tint")
        parts.disk("tint",-142.4,33.11,.68,plane+.11,plane+.26,14)
        parts.face("tint",(-134.2,32.32,plane+.26),(-132.94,33.11,plane+.26),(-134.2,33.9,plane+.26))
        for sx,sign in ((-140.64,1),(-139.35,-1)):
            ink(sx,33.11,sx+1.76,33.11+1.76*sign,.34,"tint")
            ink(sx+1.76,33.11+1.76*sign,sx+3.28,33.11+1.76*sign,.34,"tint")
        parts.disk("tint",-137.36,34.87,.52,plane+.13,plane+.26,12)
        parts.box("tint",-136.07,31.35,1.03,1.03,plane+.13,plane+.26)
        for j in range(6): key(-112+j*23.2,20,16,7.5,plane)
        for i in range(3):
            # IMG_0071 shows round wells, not a square key outline.
            for j in range(4):
                def well(rx,ry,z):
                    return [(26+19.5*i+rx*math.cos(a*math.tau/24),
                             86-13.5*j+ry*math.sin(a*math.tau/24),plane+z)
                            for a in range(24)]
                edge=well(7.48,5.65,.22)
                parts.strip("bezel",well(7.83,6,-.08),edge)
                parts.strip("void",edge,well(6.7,4.96,.1))
        for x0,y0 in ((26,31),(26,18),(45.5,28),(45.5,15),(65,31),(65,18),(65,6)):
            key(x0,y0,16,8.5,plane)
        for x0 in (98,128):
            key(x0,31,15,8.5,plane)
        for x0 in (98,130): key(x0,46,16,10,plane)
        for y0 in (84,66): key(-138,y0,11,8,plane)
        key(-138,21,14,12,plane)
        usb(-138,44,121.5)
    else:
        # Reprint the original functions above the switches, not on them.
        # A continuous insert, rather than individual patches, covers the UV
        # captions. Raise Voltage clear of both dial rims at the detail camera.
        def bed(x,y,w,h):
            parts.face("pale",*outline(x,y,w,h,1.35,plane+.085))
        def legend(text,x,y,size=3.42,max_width=None,finish="indigo"):
            ink_vertices=parts.batches[finish][0]
            start=len(ink_vertices)
            parts.print(text,x,y-.35*size,plane+.35,size,finish)
            if max_width is not None:
                # Optical condensation of the legends between two switch symbols.
                run=ink_vertices[start:]
                radius=max(abs(u*1000-x) for u,_,_ in run)
                scale=min(1.,max_width/(2*radius))
                ink_vertices[start:]=[(x*.001+(u-x*.001)*scale,v,w) for u,v,w in run]
        def profile(x,y,pushed,finish="indigo"):
            # GW Instek 82GP343230E01, pp16 and 25-26: the short symbol
            # represents a depressed button, the tall one a released button.
            ink(x-1.68,y-.87,x+1.68,y-.87,.39,finish)
            h=.76 if pushed else 1.89
            parts.face(finish,*outline(x,y-.84+h*.5,1.81,h,.12,plane+.25))
        def frame(x,y,w,h,r,outer,inner):
            a=outline(x,y,w,h,r,plane+.11)
            b=outline(x,y,w-.94,h-.94,r-.47,plane+.64)
            c=outline(x,y,w-1.86,h-1.86,r-.93,plane+.73)
            d=outline(x,y,w-2.18,h-2.18,r-1.09,plane+.14)
            parts.strip(outer,a,b)
            parts.strip(inner,b,c)
            parts.strip("lining",c,d)
        # Recess behind each printed membrane, following the two independent
        # halves of the actual fascia. Do not cover the live display or keys.
        frame(-43.5,108.05,115.8,97.35,5.6,"light","porcelain")
        frame(57.45,108.05,87.32,97.35,4.89,"light","porcelain")
        frame(0,37.44,202.0,44.28,4.51,"light","porcelain")
        frame(84,77,20.03,14.25,4.31,"enamel","supply_satin")
        # GPE-2323_01_0925.jpg: continuous CH strip, tracking diagram,
        # long-press lock underline and vent slots between the face panels.
        parts.face("supply_satin",*outline(57.3,150.42,82.2,6.04,1.3,plane+.13))
        for x0,label in ((31,"CH1"),(85,"CH2")):
            parts.print(label,x0,149.13,plane+.36,3.63,"silk")
        for i in range(8):
            parts.face("graphite",*outline(-86.1+24.6*i,60.65,22.62,.92,.41,plane+.16))
        bed(57,105.47,81.55,83.94)
        for cx in (31,85):
            parts.slot("supply_satin",cx,107,11.93,.7,plane+.21,180,360)
        for a,b in ((16.8,19.07),(42.93,73.07),(96.93,97.44)):
            ink(a,107,b,107,.65,"supply_satin")
        ink(58,106.7,58,104.7,.61,"supply_satin")
        ink(58,135.9,58,147.42,.61,"supply_satin")
        ink(49.9,66.43,58.1,66.43,.42,"indigo")
        ink(20.9,69.5,25,69.5,.43,"indigo")
        legend("Long Push",34.45,69.52,2.56)
        for x0 in (76.10,91.90):
            parts.face("supply_satin",*outline(x0,77.0,2.15,11.8,.92,plane+.16))
        for x0 in (31,85):
            legend("Voltage",x0,146.04,3.13)
            legend("Current",x0,120.47,3.37)
        # The tracking legend is printed on a radiused surround. The three
        # pairs of pictograms mirror the manufacturer's left/right combinations.
        parts.strip("supply_satin",outline(58,120.30,29.02,31.57,5.84,plane+.21),
                                    outline(58,120.30,27.54,30.09,5.10,plane+.21))
        for label,cy,left,right in (("Series",132.48,False,True),
                                    ("Parallel",128.24,True,True),
                                    ("Independent",109.73,False,False)):
            legend(label,58,cy,3.15,16.70)
            profile(47.35,cy,left)
            profile(68.65,cy,right)
        legend("Set View",54,85.67,3.57)
        legend("On / Off",84,85.67,3.57)
        legend("Lock",54,69.12,3.18)
        # The asymmetric lower fascia flares towards the backlit power key.
        # Keep the blue/white COM & SERIES/PARALLEL guide under the live posts.
        parts.face("supply_satin",*outline(0,37.22,199.20,41.27,3.29,plane+.07))
        parts.face("pale",*[(a,b,plane+.11) for a,b in (
            (-51,16.86),(96.0,16.86),(98.44,17.69),(99.18,19.74),
            (99.18,51.21),(-40.65,51.21),(-43.30,50.52),(-45.14,48.32),(-46.37,44.58))])
        parts.face("enamel",*outline(25.,22.99,82.,3.72,.86,plane+.17))
        for x0,channel,mode in ((-3.5,"CH1","MASTER"),(53.5,"CH2","SLAVE")):
            for cx,s0 in ((x0-9.5,"+"),(x0,channel),(x0+9.5,"−")):
                legend(s0,cx,54.07,3.56,finish="silk")
            legend("0–32 V",x0,49.13,3.07)
            legend("3 A",x0,45.89,2.79)
            # Advance the printed triangular caution mark between binding posts.
            ink(x0-2.11,38.71,x0+2.11,38.71,.35)
            for sign in (-1,1):
                ink(x0+sign*2.11,38.71,x0,43.04,.35)
            legend("!",x0,40.21,2.70)
            legend(mode,x0,27.29,3.12)
        legend("GND",25,54.07,3.57,finish="silk")
        legend("COM",6.0,22.99,2.76)
        legend("SERIES OUTPUT",31.67,22.99,3.00)
        legend("PARALLEL OUTPUT",31.67,19.35,3.00)
        for x0 in (-13,63):
            legend("+" if x0<0 else "−",x0,22.99,3.7)
        for x0 in (-13,6):
            legend("+" if x0<0 else "−",x0,19.35,3.7)
        legend("POWER",-63.17,40.06,3.63,finish="silk")
        for x0,mark,down in ((-69.4,"I",True),(-61.65,"O",False)):
            profile(x0,33.96,down,"silk")
            legend(mark,x0+3.31,33.96,3.24,finish="silk")
        parts.lathe("porcelain",-82,36,[(9.97,plane+.23),(9.74,plane+.88),
                    (9.29,plane+1.2),(8.89,plane+.74),(8.70,plane+.19)],48)
        ink(32.65,38,34.41,38,.48,"indigo")
        ink(34.41,38,34.41,33.25,.48,"indigo")
        for j,w in enumerate((2.67,1.83,1.09)):
            ink(34.41-w,33.25-j*.98,34.41+w,33.25-j*.98,.45,"indigo")
        for x0 in (51,65): key(x0,120,9,6,plane)
        key(54,77,12,7,plane)
        key(84,77,14,9,plane)
        skirt(-82,36,8.5,plane)
    return parts


def mesh_writer(doc,data):
    def accessor(values,kind):
        vector=kind in ("VEC2","VEC3")
        seq=[t for xyz in values for t in xyz] if vector else values
        code="f" if vector else ("I" if max(seq)>=65535 else "H")
        data.extend(b"\0"*(-len(data)%4))
        raw=struct.pack("<%d%s"%(len(seq),code),*seq)
        view=dict(buffer=0,byteLength=len(raw),byteOffset=len(data),target=34962 if vector else 34963)
        item=dict(bufferView=len(doc["bufferViews"]),componentType=dict(f=5126,H=5123,I=5125)[code],
                  type=kind,count=len(values))
        if vector:
            floats=struct.unpack("<%df"%len(seq),raw)
            dim=int(kind[-1])
            item["min"]=[min(floats[i::dim]) for i in range(dim)]
            item["max"]=[max(floats[i::dim]) for i in range(dim)]
        doc["bufferViews"].append(view)
        doc["accessors"].append(item)
        data.extend(raw)
        return len(doc["accessors"])-1

    return accessor


def jog_wheel(path):
    """Reproduce the twelve moulded ribs in the TEC IMG_0071 detail.

    Keep the exact original node transforms (including the former painted
    marker's offset) and the application-controlled rotation axis. Everything
    is modelled in the wheel frame then transformed back into mesh space.
    """
    doc,tail=load(path)
    tag="labJogRelief"
    if tag in doc["asset"].get("extras",{}):
        digest=doc["asset"]["extras"].pop(tag)
        assert fingerprint(doc,tail[8:])==digest, "Wheel edited after generation"
    else:
        assert hashlib.sha256(path.read_bytes()).hexdigest()==(
            "628aa7fb23bb27876c991f9712f1c2fdfd6c7c75f5880c95f9ab01e9b85b50ff"), "Unknown wheel"
    assert [n["mesh"] for n in doc["nodes"]]==[0,1,2]
    data=bytearray()
    for k in ("accessors","bufferViews"):
        doc[k]=[]
    write=mesh_writer(doc,data)
    p=Parts()
    p.lathe("grip",0,0,[(17.85,-6.5),(18.26,-6.32),(18.61247,-5.53),
                         (18.54,2.7),(18.2,3.75),(17.4,4.95),(16.54,5.86),
                         (15.73,6.31),(14.10,6.48),(13.68,6.34),(13.29,5.97),
                         (13.04,5.46),(12.65,5.23),(12.16,5.23),(11.98,5.51)],84)
    p.lathe("hub",0,0,[(11.91,4.91),(12.17,5.43),(12.17,5.98),(12.01,6.25),
                        (11.76,6.41),(11.28,6.47)],84)
    for batch,r,z,sign in (("grip",17.85,-6.5,-1),("hub",11.28,6.47,1)):
        for j in range(84):
            angles=[sign*math.tau*i/84 for i in (j,j+1)]
            p.face(batch,(0,0,z),*((r*math.cos(a),r*math.sin(a),z) for a in angles))

    # A sloping root, a crest and curved chamfers instead of a white stripe.
    profile=[(8.87,6.22),(15.88,2.08),(18.12,2.15),(17.87,4.42),
             (16.67,6.36),(15.22,7.21),(13.31,7.52),(9.49,7.34),(8.96,7.01)]
    for i in range(12):
        angle=(i+.5)*math.tau/12
        u,v=math.cos(angle),math.sin(angle)
        def edge(t,shrink):
            strip=[]
            for r,z in profile:
                r=r+shrink*(13.5-r)
                z=z+shrink*(4.5-z)
                strip.append((u*r-v*t,v*r+u*t,z))
            return strip
        rings=[edge(y,s) for y,s in ((.62,.076),(.47,.014),(.32,0),(-.32,0),(-.47,.014),(-.62,.076))]
        p.face("ribs",*reversed(rings[0]))
        for a,b in zip(rings,rings[1:]):
            p.strip("ribs",a,b)
        p.face("ribs",*rings[-1])

    for k,(name,rgb,rough) in enumerate((("grip",(.049,.05,.057),.39),
                                         ("ribs",(.079,.081,.091),.36),
                                         ("hub",(.048,.049,.055),.51))):
        node=doc["nodes"][k]
        tx,ty,tz=node.get("translation",(0,0,0))
        assert "scale" not in node
        def inverse(x,y,z):
            return (x,z,-y) if "rotation" in node else (x,y,z)
        v,n,t=p.batches[name]
        pos=[inverse(x-tx,y-ty,z-tz) for x,y,z in v]
        normals=[inverse(*q) for q in n]
        assert len(v)==len(n) and max(t)<len(v)
        assert all(math.hypot(x,y)<.018613 and -.006501<=z<=.007521 for x,y,z in v)
        assert max(math.dist(point(node,b),a) for a,b in zip(v,pos))<1.e-7
        doc["meshes"][k]["primitives"]=[dict(attributes=dict(
            POSITION=write(pos,"VEC3"),NORMAL=write(normals,"VEC3")),
            indices=write(t,"SCALAR"),material=k)]
        doc["materials"][k].update(name="hk_jog_"+name,pbrMetallicRoughness=dict(
            baseColorFactor=[*rgb,1.],metallicFactor=0.,roughnessFactor=rough))
    data.extend(b"\0"*(-len(data)%4))
    doc["buffers"][0]["byteLength"]=len(data)
    extras=doc["asset"].setdefault("extras",{})
    extras[tag]=fingerprint(doc,data)
    print("HAN_KNOB_MAIN: 12 ribs,",sum(len(i)//3 for _,_,i in p.batches.values()),"triangles")
    return encode(doc,data)


# Preserve the measured outer envelope and depth of each original control.
# Model radius / half-depth (mm) and hash of the unrefined control.
DIALS={
    "GDS_KNOB_CH1_VDIV":(12.5911781,8.25,"302fca0310404190ebd7b419d119a2e2a1797975b61f6470c780e6d9061604df"),
    "GDS_KNOB_CH2_VDIV":(12.5911781,8.25,"38a7efdb722708c1ff2aa226a6ca822dc3f58869e3f9b6554ffccbfd72a3f269"),
    "GDS_KNOB_HPOS":(8.5547996,7.0,"0a7fcd6d056a9e0c98f48befa76a3fa06dd3e8e9d149cfcf31bd2774e0e3837f"),
    "GDS_KNOB_SDIV":(12.5911781,8.25,"d70b85a46b31115dfa23452227bf3ed23cd6302e388b84a04226b8844ccf71e6"),
    "GDS_KNOB_TRIG":(10.5716201,7.5,"642734b0fed27ef1538f0938460643338fe8bc9a0d2ce937acebd90ca7bbf27f"),
    "GDS_KNOB_VARIABLE":(11.5821731,8.0,"0ad7637d97507dea20d2b5d5aafafa7b35a03a3ec0e5cf65ec8ba41705d31bb8"),
    "GDS_KNOB_VPOS1":(8.8567405,7.0,"18a2fe59503cf5d797097273f2b5e6d74fc2aaffa66a8513f56b213d20dbd7de"),
    "GDS_KNOB_VPOS2":(8.8567405,7.0,"f4881c82289ecf092598616ba4e66923fb31e68f8f75a6f9a9964a8006e23ac6"),
}


def scope_dial(path):
    """Scalloped grip and satin push cap, after the TEC 0069 / 0073 photos.

    Keep a contrasting timebase index and retain the original three pickable
    meshes (and frames), using the old marker mesh for the cap's annular seam.
    Smooth, indexed rings keep each dial inside its previous triangle count.
    """
    key=path.name.split(".")[0]
    radius,d,source=DIALS[key]
    doc,tail=load(path)
    tag="labScopeDial"
    if tag in doc["asset"].get("extras",{}):
        digest=doc["asset"]["extras"].pop(tag)
        assert fingerprint(doc,tail[8:])==digest, "Scope control edited after generation"
    else:
        assert hashlib.sha256(path.read_bytes()).hexdigest()==source, "Unknown control"
    assert [n["mesh"] for n in doc["nodes"]]==[0,1,2]
    doc["accessors"]=[]
    doc["bufferViews"]=[]
    data=bytearray()
    write=mesh_writer(doc,data)
    # Radius fraction, axial position, fluting. Join profiles at common rings.
    profile=[(.95,-d,0),(1,-d+.6,0),(1,-d+1,.014),(.997,-1,.067),
             (.973,.48*d,.103),(.935,d-.94,.072),(.9,d-.24,.028),
             (.857,d+.085,0),(.814,d+.15,0),(.792,d+.06,0),(.777,d+.08,0),
             (.766,d+.25,0),(.754,d+.43,0),(.713,d+.61,0),(.625,d+.67,0)]
    count=64
    def ring(r,z,depth):
        for i in range(count):
            a=math.tau*i/count
            q=radius*(r-depth*(.5+.5*math.cos(8*a))**2)
            yield (q*math.cos(a),q*math.sin(a),z)
    rings=[list(ring(*row)) for row in profile]
    def delta(a,b):
        return tuple(x-y for x,y in zip(a,b))
    def cross(u,v):
        x,y,z=u
        a,b,c=v
        return unit((y*c-z*b,z*a-x*c,x*b-y*a))
    finishes=(("grip",(.565,.557,.523),.43,rings[:9]),
              ("seam",(.222,.219,.205),.565,rings[8:12]),
              ("cap",(.49,.485,.457),.395,rings[11:]))
    triangles=0
    for k,(name,rgb,rough,rows) in enumerate(finishes):
        node=doc["nodes"][k]
        tx,ty,tz=node.get("translation",(0,0,0))
        assert "scale" not in node
        def inverse(x,y,z):
            return (x,z,-y) if "rotation" in node else (x,y,z)
        v,n,t=[],[],[]
        for h,row in enumerate(rows):
            offset=len(v)
            for i,p in enumerate(row):
                j=(i+1)%count
                v.append(p)
                tangent=delta(row[j],row[i-1])
                axial=delta(rows[min(h+1,len(rows)-1)][i],rows[max(h-1,0)][i])
                n.append(cross(tangent,axial))
                if h:
                    a,b=offset+i,offset+j
                    t.extend((a-count,b-count,b,a-count,b,a))
        if k!=1:
            side=-1 if k==0 else 1
            row=rows[0] if k==0 else rows[-1]
            offset=len(v)
            centre=offset+count
            v.extend(row)
            v.append((0,0,row[0][2]))
            n.extend([(0,0,side)]*(count+1))
            for i in range(count):
                t.extend((centre,offset+i,offset+(i+side)%count))
        assert len(n)==len(v) and max(t)<len(v)
        assert all(math.hypot(x,y)<=radius+1.e-6 and -d<=z<d+.71 for x,y,z in v)
        pos=[inverse(x/1000-tx,y/1000-ty,z/1000-tz) for x,y,z in v]
        normals=[inverse(*q) for q in n]
        assert max(math.dist(point(node,b),[x/1000 for x in a]) for a,b in zip(v,pos))<1.e-7
        doc["meshes"][k]["primitives"]=[dict(attributes=dict(
            POSITION=write(pos,"VEC3"),NORMAL=write(normals,"VEC3")),
            indices=write(t,"SCALAR"),material=k)]
        doc["materials"][k].update(name="gds_dial_"+name,pbrMetallicRoughness=dict(
            baseColorFactor=[*rgb,1.],metallicFactor=0.,roughnessFactor=rough))
        triangles+=len(t)//3
    if key=="GDS_KNOB_SDIV":
        # Preserve a visible turning index for the interactive timebase. It is
        # ink on the flat hub (not a second pointer above the chassis).
        marker=doc["nodes"][1]
        assert "rotation" not in marker
        tx,ty,tz=marker["translation"]
        pos=[]
        for j,(u,v) in enumerate(((1,1),(-1,1),(-1,-1),(1,-1))):
            for h in range(4):
                a=(j+h/3)*math.pi/2
                x=u*.575+.30*math.cos(a)
                y=4.92+v*2.40+.30*math.sin(a)
                assert math.hypot(x,y)<radius*.625
                pos.append((x*.001-tx,y*.001-ty,(d+.76)*.001-tz))
        indices=[i for h in range(1,len(pos)-1) for i in (0,h,h+1)]
        del doc["materials"][3:]
        doc["materials"].append(dict(name="gds_timebase_index",pbrMetallicRoughness=dict(
            baseColorFactor=[.004,.006,.008,1.],metallicFactor=0.,roughnessFactor=.81)))
        doc["meshes"][1]["primitives"].append(dict(attributes=dict(
            POSITION=write(pos,"VEC3"),NORMAL=write([(0.,0.,1.)]*len(pos),"VEC3")),
            indices=write(indices,"SCALAR"),material=3))
        triangles+=len(indices)//3
    assert triangles<=1972
    data.extend(b"\0"*(-len(data)%4))
    doc["buffers"][0]["byteLength"]=len(data)
    extras=doc["asset"].setdefault("extras",{})
    extras[tag]=fingerprint(doc,data)
    return encode(doc,data)


# Text height and maximum width, mm of actual ink (not font em size).
# The original exporter left <2 mm high hairline text on many key caps.
KEY_INK={
    "BTN_"+k+"_lbl":(label,w,h) for k,label,w,h in (
        ("APP","APP",13,3.8),("Acquire","Acquire",15,3.58),
        ("Measure","Measure",15,3.14),("Cursor","Cursor",14.8,3.18),
        ("Display","Display",15,3.62),("Help","Help",14.8,3.66),
        ("Utility","Utility",14.8,3.64),("SaveRecall","Save/Recall",15.4,3.10),
        ("Autoset","Autoset",16.4,3.25),("RunStop","Run/Stop",16.4,3.54),
        ("Single","Single",16,3.8),("Default","Default",16,3.25),
        ("Select","Select",10.75,2.73),("Zoom","Zoom",10.1,2.75),
        ("Search","Search",10.65,2.61),("SetClear","Set/Clear",10.8,2.44),
        ("H_Left","←",6.8,3.04),("H_Right","→",6.8,3.04),("PlayPause","▶Ⅱ",7.6,3.05),
        ("MATH","M",5,4.3),("REF_R","R",5,4.3),("BUS_B","B",5,4.3),
        ("CH1","CH1",12.8,4.08),("CH2","CH2",12.8,4.08),
        ("TR_Menu","Menu",14.8,3.53),("TR_50","50%",14.8,3.6),
        ("TR_Force","Force-Trig",15.9,3.45))
}
KEY_INK.update({"GDM_L1_"+str(i):(s,12.3,3.34) for i,s in enumerate(
                ("DCV","ACV","Ω/•))","diode","Hz/P","2ND"))})
KEY_INK.update({"GDM_L2_"+str(i):(s,12.6,5.94 if i==5 else 3.15) for i,s in enumerate(
                ("REL","MX/MN","HOLD","TRIG","MENU","SHIFT\nEXIT"))})
KEY_INK.update({"GDM_L_AUTO":("Auto\nEnter",9.32,6.19),
                "HK_L_P":("P",5,4.19),"HK_L_Q":("?",5,4.19),
                "HK_L_L":("◀",5.5,3.20),"HK_L_R":("▶",5.5,3.20)})
KEY_INK.update({"HK_LG_"+s:(s,12.94,3.62 if s in ("Setting","Utility","Trigger","Sweep") else 3.2)
                for s in ("Wave","Sweep","Mod","Setting","Utility","Burst","Trigger")})
KEY_INK.update({"HK_LK_%d_%d"%divmod(i,3):(s,9,1.36 if i==9 else 4.19)
                for i,s in enumerate(("1","2","3","4","5","6","7","8","9",".","0","±"))})


def print_key(doc,node,write,material):
    """Re-typeset an existing cap; preserve its original axis and depth.

    Local glyphs from Blender lie in X,-Z even on Auto/Enter (that encoder
    carries a separate manifest rotation). Replace only the ink primitive.
    """
    name=node["name"].removesuffix(".001")
    text,width,height=KEY_INK[name]
    p=Parts()
    if text=="diode":
        # Circuit symbols, not an ASCII arrow or a missing font glyph.
        def line(x,y,a,b,w=.38):
            d=math.hypot(a-x,b-y)
            u,v=(b-y)*w/(2*d),(x-a)*w/(2*d)
            p.face("ink",(x+u,y+v,0),(a+u,b+v,0),(a-u,b-v,0),(x-u,y-v,0))
        line(-6,0,-1.1,0)
        p.face("ink",(-4.82,-1.53,0),(-2.36,0,0),(-4.82,1.53,0))
        line(-2.36,-1.53,-2.36,1.53)
        line(-.6,-1.62,.6,1.62)
        for s in (-1,1):
            line(3.66+s*.55,0,3.66+s*2.52,0)
            line(3.66+s*.55,-1.5,3.66+s*.55,1.5)
    else:
        for i,row in enumerate(text.splitlines()):
            p.print(row,0,-i*4,0,3.45)
    vertices,_,indices=p.batches["ink"]
    xx,yy,_=zip(*vertices)
    cx,cy=(max(xx)+min(xx))/2,(max(yy)+min(yy))/2
    sy=height*.001/(max(yy)-min(yy))
    sx=min(sy,width*.001/(max(xx)-min(xx)))
    # Reuse shared edges between triangles. Faces wind towards local +Y.
    pool={}
    triangles=[]
    for i in indices:
        x,y,_=vertices[i]
        xyz=((x-cx)*sx,0.,-(y-cy)*sy)
        triangles.append(pool.setdefault(xyz,len(pool)))
    assert max(abs(x) for x,y,z in pool)*2000<=width+.00001
    assert abs(max(abs(z) for x,y,z in pool)*2000-height)<.0001
    mesh=doc["meshes"][node["mesh"]]
    mesh["primitives"]=[dict(attributes=dict(POSITION=write(list(pool),"VEC3"),
        NORMAL=write([(0.,1.,0.)]*len(pool),"VEC3")),indices=write(triangles,"SCALAR"),
        material=material)]


def key_colour(doc,node):
    old=doc["meshes"][node["mesh"]]["primitives"][0]["material"]
    name=doc["materials"][old]["name"]
    assert name in {"gds_white","hk_white","TEC_GDM_silk","gds_ink","gdm_ink","hk_ink"}
    return "silk" if name in {"gds_white","hk_white","TEC_GDM_silk"} else "carbon"


# Preserve the original cap positions, travel and pick meshes. The export
# splits vertices at UV seams. Analytic normals keep the moulded edge smooth
# across all copies without rounding the flat ink-bearing face or its recess.
FIXED_CAPS=("POWER","GPE_POWER","GDM_POWER","HK_OUT2_btn",
            "BTN_HARDCOPY","BTN_MENU_OFF","BTN_OPTION","HK_BTN_P","HK_BTN_Q",
            "HK_SK_0","HK_SK_5")+tuple(
            ["BTN_"+k for k in "BUS_B Display H_Left H_Right Help MATH PlayPause REF_R SaveRecall Search Select SetClear Utility Zoom".split()]+
            ["SOFTKEY_"+k for k in "145"]+["SOFTKEY_R_"+str(i) for i in range(5)]+
            ["GDM_B2_"+k for k in "1345"]+["HK_G_"+k for k in "Burst Mod Sweep Trigger Utility".split()]+
            ["HK_KEY_%d_%d"%divmod(i,3) for i in range(12)])

# Same physical polymers on both static and pressable caps. Retain the
# emitted component of the live lamp materials; only diffuse reflection
# and the size of the specular lobe are calibrated here.
KEY_FINISHES={
    "gds_btn_light":((.62,.598,.541),.48), "gds_btn_dark":((.077,.073,.071),.47),
    "gds_knob_light":((.68,.65,.59),.50), "gds_red_btn":((.69,.243,.228),.41),
    "gds_purp_btn":((.284,.194,.54),.445), "gdm_btn_cream":((.72,.69,.604),.49),
    "TEC_GDM_graphite":((.121,.128,.136),.48), "gdm_shift":((.028,.119,.495),.43),
    "hk_btn_d":((.043,.041,.045),.455), "hk_btn_w":((.832,.808,.714),.46),
    "hk_green":((.084,.459,.106),.475), "gpe_white":((.818,.855,.91),.45),
    "gpe_dark":((.064,.079,.106),.48),
}


def satin_cap(doc,tail,node,write):
    primitive,=doc["meshes"][node["mesh"]]["primitives"]
    xyz=list(vertex_cloud(doc,tail,node))
    half=[max(map(abs,c)) for c in zip(*xyz)]
    low=[min(map(abs,c)) for c in zip(*xyz)]
    if len(xyz)==384:       # rounded box: a Minkowski sum with a sphere
        assert max(half[d]-low[d] for d in range(3))-min(half[d]-low[d] for d in range(3))<1.e-6
        normals=[unit([math.copysign(max(0.,abs(t)-h),t) for t,h in zip(v,low)]) for v in xyz]
    else:                   # buttons of revolution; local Y is the axle
        assert len(xyz)>=720 and .00065<half[1]-low[1]<.0012,(node["name"],half,low)
        normals=[]
        for x,y,z in xyz:
            # Parameterise the rolled profile by its vertical rise. On
            # Hantek the elliptical rim has unequal transverse radii.
            rise=max(-1.,min(1.,math.copysign(max(0.,abs(y)-low[1])/(half[1]-low[1]),y)))
            radial=math.sqrt(max(0.,1.-rise**2))
            a,b=unit((x/half[0]**2,z/half[2]**2)) if radial else (0.,0.)
            normals.append((radial*a,rise,radial*b))
    assert all(abs(math.hypot(*normal)-1.)<1.e-6 and
               sum(a*b for a,b in zip(normal,v))>0 for v,normal in zip(xyz,normals))
    primitive["attributes"]["NORMAL"]=write(normals,"VEC3")
    mat=doc["materials"][primitive["material"]]
    if mat["name"] in KEY_FINISHES:
        rgb,roughness=KEY_FINISHES[mat["name"]]
        mat["pbrMetallicRoughness"].update(baseColorFactor=[*rgb,1.],roughnessFactor=roughness)
    else:
        assert mat["name"].endswith("_lit")
        mat["pbrMetallicRoughness"].update(roughnessFactor=.39)


def button(path):
    doc,tail=load(path)
    key=path.name.split(".")[0]
    tag="labKeyInk"
    data=bytearray(tail[8:])
    extras=doc["asset"].setdefault("extras",{})
    cap=doc["nodes"][0]
    assert cap["mesh"]==0 and len(doc["nodes"])==(2 if key in BUTTON_SOURCE else 1)
    cap_mat=doc["meshes"][0]["primitives"][0]["material"]
    node=doc["nodes"][1] if key in BUTTON_SOURCE else None
    if node:
        assert node["mesh"]==1 and node["name"].removesuffix(".001") in KEY_INK
    if tag in extras:
        state=extras.pop(tag)
        assert state["digest"]==fingerprint(doc,data),"Control changed after generation"
        del data[state["bytes"]:]
        for k,count in state["counts"].items():
            del doc[k][count:]
        if node:
            doc["meshes"][1]=state["mesh"]
        if "cap" in state:
            doc["meshes"][0]=state["cap"]
            doc["materials"][cap_mat]=state["finish"]
    else:
        source=BUTTON_SOURCE if node else PLAIN_SOURCE
        assert hashlib.sha256(path.read_bytes()).hexdigest()==source[key],"Unknown key"
    state={"bytes":len(data),"counts":{k:len(doc[k]) for k in ("bufferViews","materials","accessors")},
           "cap":doc["meshes"][0],"finish":doc["materials"][cap_mat]}
    if node:
        state["mesh"]=doc["meshes"][1]
    state=json.loads(json.dumps(state))
    write=mesh_writer(doc,data)
    satin_cap(doc,tail,cap,write)
    if node:
        ink=key_colour(doc,node)
        rgb,rough,metal=COLORS[ink]
        material=len(doc["materials"])
        doc["materials"].append(dict(name="LAB_"+ink,pbrMetallicRoughness=dict(
            baseColorFactor=[*rgb,1.],metallicFactor=metal,roughnessFactor=rough)))
        print_key(doc,node,write,material)
    data.extend(b"\0"*(-len(data)%4))
    doc["buffers"][0]["byteLength"]=len(data)
    state["digest"]=fingerprint(doc,data)
    extras[tag]=state
    return encode(doc,data)


# Unlettered switches share the finishing pass but must never gain a label.
PLAIN_SOURCE={
    "GDS_SK_BWLIMIT":"8623ea2d095fcdf9a82afe308a1c2b4c40b928968e2ebc74b66654055e5e46e4",
    "GDS_SK_COUPLING":"53f289ed69f90dab6fc87396c1bb358856d69df1a996da0decb69ff905badda7",
    "GDS_SK_INVERT":"340daecc8a517ca00fc14fdf0e8bcaa01fc3b506b321638808caf3f1753ddb2a",
    "GDS_SK_PROBE":"7c6063a513fbdd9210579c485683bd8e0713ac7b39863b25c4537228cc653fc6",
    "GPE_BTN_OUTPUT":"bf120a6e09c2a50604597ff2a7b8a656c014474ac81bd15018228a9570b0d137",
    "GPE_BTN_PARALLEL":"1495e77aa2245f9348b966837afeb6a69de8d0b89e47e5f5ead0a65f053db227",
    "GPE_BTN_SERIES":"c1df331844f650a88007622a0b9f708a2ba90d8ba560d4267c845ff0ee9a4999",
    "GPE_BTN_SETVIEW":"51300af75d391b40cc3c15ed28202487a762858867aadbb1ae5f03328ac7bead",
    "HAN_BTN_OUT1":"2e47035506b2c90b0320609d9f90e03f10b68fb6ad271fa28d8f08b734a4b318",
    "HAN_BTN_PWR":"898608c60b9613fef4f7884e765095ba3b615127aaafe449c2bb064bad97870f",
    "HAN_SK_AMP":"fc4a66b6de12774454247866209294a04b3a7d8b30ac22f2470fef1a02826763",
    "HAN_SK_FREQ":"0b33344edd65e64e6f44c84342ba807250bd635d293aaae38236f93606a1d56d",
    "HAN_SK_OFFSET":"de7ad353c850d34f37631815bf7f9954a4c038693d99918fd253a4f7a81b57a3",
    "HAN_SK_PHASE":"3b198dab04d3dc2e1a97e65f154b58cda068bc6ce3443580bad79d8f866761e2",
}

BUTTON_SOURCE={
    "GDM_BTN_2ND":"62c15cf245fc98a6f85f9bb182923e5bc053771b6c6e52e0eb90181cf9651554",
    "GDM_BTN_ACV":"b00050cb68b4f972f1e70fd0b77a35af53aad443eda326396f0faf58d0f83668",
    "GDM_BTN_AUTO":"fd67ff1c59579385ebd30ad8a7461d2062007a55598f2757524fd76ccad13900",
    "GDM_BTN_DCV":"4291820ee7847f0965e9e16770d2ad1cca84d8ab02f5634a882d581b3699d4dd",
    "GDM_BTN_DIODE":"6bb7263152d4815269741a32b0e697d970b586f0047888bf13b4de6872aac7a5",
    "GDM_BTN_FREQ":"d93c4e8aee949ff77ab5b3ce7ec750f1004b353a6089721260f3bb9cb8f957da",
    "GDM_BTN_HOLD":"680bd68f0ccc1be6f7eec5132adeb8fdddff910c5845c388706edacd52b95aa4",
    "GDM_BTN_OHM":"c23b7628fe3a5b0c93500d5ea0e64603a26370e7d08a470b8e67a1c6d7afb678",
    "GDM_BTN_REL":"876eb839025f243dbfbe2ee12c3bafdc6d8b07003a097cd91065dde5c9722b5d",
    "GDS_BTN_ACQUIRE":"bc72ca769c00577152aacea22cb8ab0d5683225f8232d804e8fd0ba17cad1042",
    "GDS_BTN_AUTOSET":"a1b6aef2aba0fc76b48031788180c4f2320fe3fa6b09cb0dbb4bcb3aff7ef16f",
    "GDS_BTN_CH1":"bd3981533c5c45f26bb5d8cdeb4e7b59ac613223091ed04bc3ccbc62dc2fa2d0",
    "GDS_BTN_CH2":"50dc7e4877156c5ce6261e5dbb93119b6bbeb2a6d2d12d2e3f9339c9689a293e",
    "GDS_BTN_CURSOR":"8784007438300ecf5d46c5b1d5e2e64d12ea27cd731d9082648a11f0531b6809",
    "GDS_BTN_DEFAULT":"167313b5926798dcb54c3a916f83f14dc1f3fef5d7cd9002dec8eb934329846f",
    "GDS_BTN_FFT":"a3c6e33fa1ba70ee46d5c58a6561069d1e5e4d1250dcb9b432802f91f7702476",
    "GDS_BTN_MEASURE":"335f8954222e28dc2cc7e073d684e0ec0b4dd68b74d15fcf1ccfc3d0a5b76849",
    "GDS_BTN_RUNSTOP":"c23e8e6a6aed3a14273164a6bc6085de84c3d98b5ed552eaeab979f85bda7da3",
    "GDS_BTN_SINGLE":"05f50e7d71bbfa20a41a821b64e240f11e053971b3df6e0d4bf90362918b58d7",
    "GDS_BTN_TRIG_50":"bf6fb7434afe143d75a2e715325ec6e8d1d3fe87b3196569a5f60cc2d971f89a",
    "GDS_BTN_TRIG_FORCE":"09211fb4dee3fe3ff612c052752ac0065edaebccf4d141ec9de13405c460fc22",
    "GDS_BTN_TRIG_SLOPE":"cfdd9bba4373b57f576cb2bf175819be91c8b9415177339f34b0cf20ec3d33bd",
    "HAN_BTN_LEFT":"431341a07d38503a55e278dd2f2f9aa77d8e7824a5fbe05e96920428e7d94dc1",
    "HAN_BTN_LOAD":"5a8c8ba763e436b5e27c0f78ffe3d1b935cc6a9a6dbe6badabacdbac5388cf78",
    "HAN_BTN_RIGHT":"08da9078d20fdeb1eb54d6524eaa36063b2ad98a74bcf96e202d1c07038a5022",
    "HAN_BTN_WAVE":"c8124f8880134dfc306e0b378c73e05aed58044ec42d0e41efffc0af1096bf46",
}


# Calibrated socket nodes are shared by the Qt hit model, the cable endpoints
# and the local coordinate frame. Do not translate, detach or rename them.
# GDS CH1/CH2 and GDM V come from independent GLBs; the other wells are in
# the scene. Every radius and axial offset below is a visual estimate in mm
# measured relative to the model's socket root (+Y local, +Z on the panel).
PORT_FILES={
    "GDS_JACK_CH1":("BNC_CH1","e37b5fdaf953a3a0b0b538e61c9acb5f427e76ddb1b04f0883f38761045f48d9"),
    "GDS_JACK_CH2":("BNC_CH2","683b60f54d4ced387f8f6dd60d318e090409d9440626b958427521686d3b650f"),
    "GDM_JACK_V":("GDM_J_V","d8e961260ebe41036fd8952ac76926ef4abfc8c17787ada3741164202cabdac1"),
}
STATIC_PORTS=("BNC_EXT","HK_OUT1","HK_OUT2","GDM_J_12A","GDM_J_COM","GDM_J_MA",
              "GPE_J_CH1P","GPE_J_CH1N","GPE_J_CH2P","GPE_J_CH2N","GPE_J_GND")


def turn_ports(doc,write,ports,materials,backup):
    """Revolve analytic sections, preserving the material seams and axial lips.

    Each segment has its own hard edge in the axial direction and a smooth
    normal around the circumference. A flat well bottom uses one shared pole
    rather than coincident vertices. No vertex of the lip caps the bore.
    """
    nodes={n["name"].removesuffix(".001"):n for n in doc["nodes"]}
    count=36
    angles=[(math.cos(i*math.tau/count),-math.sin(i*math.tau/count)) for i in range(count)]
    for port in ports:
        coax=port.startswith(("BNC_","HK_"))
        axis=nodes[port+("_barrel" if coax else "")]
        def axial_offset(node):
            if len(ports)==1:  # Interactive GLB, no chassis transform.
                assert "rotation" not in node
                return node.get("translation",[0.,0.,0.])[1]*1000.
            assert math.dist(node["rotation"],[2**-.5,0,0,2**-.5])<1.e-6
            assert math.dist(node["translation"][:2],axis["translation"][:2])<1.e-6
            return (node["translation"][2]-axis["translation"][2])*1000.

        def turn(suffix,*bands):
            target=nodes[port+suffix]
            mesh_id=target["mesh"]
            assert sum(n.get("mesh")==mesh_id for n in nodes.values())==1
            mesh=doc["meshes"][mesh_id]
            assert str(mesh_id) not in backup and "scale" not in target
            backup[str(mesh_id)]=json.loads(json.dumps(mesh))
            original,=mesh["primitives"]
            depth=axial_offset(target)
            batches=collections.defaultdict(lambda:([],[],[]))
            for finish,profile in bands:
                material=original["material"] if finish is None else materials[finish]
                coords,normals,indices=batches[material]
                for (r,a),(s,b) in zip(profile,profile[1:]):
                    assert r>0 and s>=0 and (s or a==b)
                    nr,ny=unit((b-a,r-s))
                    start=len(coords)
                    for radius,h in ((r,a),(s,b)):
                        for u,v in (angles if radius else [(0,0)]):
                            coords.append((u*radius*.001,(h-depth)*.001,v*radius*.001))
                            normals.append((u*nr,ny,v*nr))
                    for j in range(count):
                        x=start+j
                        y=start+(j+1)%count
                        if s==0:
                            indices.extend((x,y,start+count))
                        else:
                            indices.extend((x,y,y+count,x,y+count,x+count))
            mesh["primitives"]=[
                dict(attributes=dict(POSITION=write(v,"VEC3"),NORMAL=write(n,"VEC3")),
                     indices=write(idx,"SCALAR"),material=mat)
                for mat,(v,n,idx) in batches.items()]

        if coax:
            # TEC IMG_0071 and 0073. The dish reveals the PTFE behind the
            # cylindrical outer contact. The female centre is not a pin.
            turn("_barrel",("nickel",[(6.52,-5.15),(6.76,-4.48),(6.76,-3.94),
                                      (6.39,-3.54),(6.39,-3.26),(6.71,-2.87),
                                      (6.71,5.66),(6.61,6.11),(6.34,6.37),
                                      (5.92,6.37),(5.69,6.08)]),
                            ("lining",[(5.69,6.08),(5.66,1.83),(5.18,1.65)]))
            turn("_ptfe",(None,[(5.55,1.55),(5.44,2.88),(5.14,3.23),(2.12,3.23),
                                (1.91,3.35),(1.54,3.35),(1.36,3.15),(1.36,.60)]))
            turn("_pin",("brass",[(1.35,.72),(1.35,3.51),(1.24,3.86),
                                  (1.04,3.96),(.77,3.96),(.64,3.71),(.64,.79)]))
            turn("_core",("void",[(2.26,.86),(0.,.86)]))
        elif port.startswith("GDM_"):
            # Two red safety shrouds, neutral black COM and the fused white
            # low-current jack. These are the colours seen in IMG_0169.
            lining={"GDM_J_COM":"graphite","GDM_J_MA":"ceramic"}.get(port,"oxide")
            turn("",(None,[(7.37,-2.40),(7.59,.62),(7.43,2.46),(7.17,3.18),
                           (6.61,3.64),(6.15,3.64),(5.94,3.42)]),
                    (lining,[(5.94,3.42),(5.66,2.98),(5.55,.04),(5.11,-.33),
                             (3.34,-.33)]))
            turn("_collar",(lining,[(3.47,-.34),(3.47,4.02),(3.22,4.53),
                                    (2.52,4.53),(2.11,4.17),(2.11,3.49)]))
            turn("_in",("lining",[(2.11,3.49),(2.02,3.19),(2.02,1.26)]),
                       ("void",[(2.02,1.26),(2.02,-.27),(0.,-.27)]))
        else:
            # GPE-2323_01_0925: pale shoulder, plated ring, dark well.
            # Retain a narrow identification ring on the existing cable
            # colour, but not the former full red/black/green cylinder.
            turn("",("porcelain",[(6.44,-1.12),(6.50,-.15),(6.23,2.21),
                                  (6.13,2.81),(5.82,3.27),(5.43,3.38)]),
                    (None,[(5.43,3.38),(4.90,3.38),(4.69,3.09)]))
            turn("_m",("nickel",[(4.69,3.09),(4.36,3.38),(4.06,3.62),
                                 (3.50,3.68),(3.33,3.51),(3.06,3.52),
                                 (2.87,3.82),(2.33,3.82),(2.08,3.62)]),
                      ("lining",[(2.08,3.62),(2.02,3.34),(2.02,1.53)]),
                      ("void",[(2.02,1.53),(2.02,-.75),(0.,-.75)]))


def jack(path):
    """Regenerate a removable jack without stacking another exported pass."""
    doc,tail=load(path)
    data=bytearray(tail[8:])
    port,digest=PORT_FILES[path.name.split(".")[0]]
    extras=doc["asset"].setdefault("extras",{})
    tag="labRecessedJack"
    if tag in extras:
        previous=extras.pop(tag)
        assert previous["digest"]==fingerprint(doc,data),"Externally edited jack"
        del data[previous["bytes"]:]
        for k,count in previous["counts"].items():
            del doc[k][count:]
        for i,mesh in previous["meshes"].items():
            doc["meshes"][int(i)]=mesh
    else:
        assert hashlib.sha256(path.read_bytes()).hexdigest()==digest,"Unknown input jack"
    state={"bytes":len(data),"counts":{k:len(doc[k]) for k in
           ("bufferViews","accessors","materials")},"meshes":{}}
    finishes={}
    for name in (("oxide","lining","void") if port=="GDM_J_V" else ("nickel","brass","lining","void")):
        rgb,r,m=COLORS[name]
        finishes[name]=len(doc["materials"])
        doc["materials"].append(dict(name="LAB_"+name,pbrMetallicRoughness=dict(
            baseColorFactor=[*rgb,1.],metallicFactor=m,roughnessFactor=r)))
    turn_ports(doc,mesh_writer(doc,data),(port,),finishes,state["meshes"])
    data.extend(b"\0"*(-len(data)%4))
    doc["buffers"][0]["byteLength"]=len(data)
    state["digest"]=fingerprint(doc,data)
    extras[tag]=state
    return encode(doc,data)


def patch(path):
    doc,tail=load(path)
    data=bytearray(tail[8:])
    nodes={n["name"]:n for n in doc["nodes"]}
    table=doc["scenes"][doc.get("scene",0)]["nodes"]
    keys=("nodes","materials","meshes","bufferViews","accessors")
    extras=doc["asset"].setdefault("extras",{})
    if TAG in extras:
        # Restore only our generated tail if no other author appended or edited.
        prev=extras.pop(TAG)
        assert prev["digest"]==fingerprint(doc,data), "GLB edited after pass: inspect changes first"
        for k,c in prev["counts"].items():
            del doc[k][c:]
        del data[prev["bytes"]:]
        del table[prev["roots"]:]
        for name,node in prev["nodes"].items():
            nodes[name].clear()
            nodes[name].update(node)
        for index,m in prev["mats"].items():
            doc["materials"][int(index)]=m
        for index,m in prev["shell"].items():
            doc["meshes"][int(index)]=m
        doc["buffers"][0]["byteLength"]=len(data)
        nodes={n["name"]:n for n in doc["nodes"]}
    assert "R8_GDS_SCALE_1_0" in nodes and len(doc["buffers"])==1
    baseline=bytes(data)
    owners=("SCOPE_TILT","GDM8341","HANTEK_HDG3000B","GPE2323")
    edits=owners+("PAPEL","PARED","VENTANA_MARCO","VENTANA_VIDRIO",
                  "VENT_FONDO_-1","VENT_FONDO_1")+tuple("VENT_%s_%d"%(s,i) for s in "LR" for i in range(6))
    printed=tuple(k for k in KEY_INK if k in nodes)
    assert len(printed)+len(BUTTON_SOURCE)==len(KEY_INK)
    mat_edits={"pared_lab","MESA_UV","win_fr","win_gl","pb_papel_uv"} | set(FACE_FINISHES) | set(KEY_FINISHES)
    state={"counts":{k:len(doc[k]) for k in keys},"bytes":len(data),"roots":len(table),
           "nodes":{k:nodes[k] for k in edits},
           "shell":{str(nodes[k]["mesh"]):doc["meshes"][nodes[k]["mesh"]] for k in CASES+printed+FIXED_CAPS},
           "mats":{str(i):m for i,m in enumerate(doc["materials"]) if m["name"] in mat_edits}}
    state=json.loads(json.dumps(state))
    accessor=mesh_writer(doc,data)
    def install(group,name,owner=None,depth=0,*,front=False):
        item=dict(name=name,primitives=[])
        count=0
        for mat,(v,n,t) in group.batches.items():
            p=accessor(v,"VEC3")
            q=accessor(n,"VEC3")
            i=accessor(t,"SCALAR")
            assert max(t)<len(v)==len(n)
            attrs=dict(POSITION=p,NORMAL=q)
            if mat=="GDS_PANEL_UV":
                # Match the polymer under Select in all light and quality
                # settings: same material, same scanlines, 11 mm to the right
                # on the blank part of the existing 1560 x 1700 atlas.
                assert name=="GDS_FRONT_RELIEF"
                uv=[((x-.036+.011)/.156,(.188-y)/.170) for x,y,_ in v]
                assert all(170<u*1560<310 and 300<b*1700<380 for u,b in uv)
                attrs["TEXCOORD_0"]=accessor(uv,"VEC2")
            item["primitives"].append(dict(attributes=attrs,indices=i,material=mats[mat]))
            count+=len(t)//3
        inst=dict(name=name,mesh=len(doc["meshes"]))
        if owner:
            if not front:
                inst.update(translation=[0,0,depth],rotation=[0,1,0,0])
            nodes[owner]["children"].append(len(doc["nodes"]))
            ys=[point(nodes[owner],point(inst,xyz))[1] for vs,_,_ in group.batches.values() for xyz in vs]
            assert min(ys)>=-.00001,(name,"below table",min(ys))
        else:
            table.append(len(doc["nodes"]))
        doc["nodes"].append(inst)
        doc["meshes"].append(item)
        print(name,"triangles",count,"material batches",len(item["primitives"]))

    for m in doc["materials"]:
        p=m["pbrMetallicRoughness"]
        if m["name"] in FACE_FINISHES:
            tint,roughness=FACE_FINISHES[m["name"]]
            assert "baseColorTexture" in p
            p.update(baseColorFactor=[*tint,1.],roughnessFactor=roughness)
        elif m["name"]=="MESA_UV":
            p.update(baseColorFactor=[.49,.53,.64,1.],roughnessFactor=.43)
        elif m["name"]=="pb_papel_uv":
            p.update(baseColorFactor=[.82,.815,.79,1.])
        elif m["name"]=="pared_lab":
            p.update(baseColorFactor=[.54,.511,.436,1.])
        elif m["name"]=="win_fr":
            p.update(baseColorFactor=[.24,.28,.32,1.],metallicFactor=.43)
        elif m["name"]=="win_gl":
            p.update(baseColorFactor=[.35,.53,.67,1.])
            m["emissiveFactor"]=[.17,.23,.28]
    mats={"GDS_PANEL_UV":next(i for i,m in enumerate(doc["materials"]) if m["name"]=="GDS_PANEL_UV")}
    for name,(rgb,r,m) in COLORS.items():
        mats[name]=len(doc["materials"])
        doc["materials"].append(dict(name="LAB_"+name,pbrMetallicRoughness=dict(
            baseColorFactor=[*rgb,1],metallicFactor=m,roughnessFactor=r)))
    turn_ports(doc,accessor,STATIC_PORTS,mats,state["shell"])
    for k in printed:
        node=nodes[k]
        print_key(doc,node,accessor,mats[key_colour(doc,node)])
    for key in FIXED_CAPS:
        cap=nodes[key]
        assert sum(n.get("mesh")==cap["mesh"] for n in nodes.values())==1
        satin_cap(doc,tail,cap,accessor)
    print("Smoothed",len(FIXED_CAPS),"fixed and",len(BUTTON_SOURCE)+len(PLAIN_SOURCE),"movable keycaps")
    # Rounded cases: preserve all vertices and UVs, only smooth the fillet normals.
    for name,radius in zip(CASES,(.008,.007,.006,.007)):
        body=nodes[name]
        assert sum(n.get("mesh")==body["mesh"] for n in nodes.values())==1
        mesh=doc["meshes"][body["mesh"]]
        assert len(mesh["primitives"])==1
        attr=mesh["primitives"][0]["attributes"]
        bounds=doc["accessors"][attr["POSITION"]]["max"]
        normals=[]
        for v in vertex_cloud(doc,tail,body):
            normals.append(unit(tuple(math.copysign(max(0,abs(t)-b+radius),t) for t,b in zip(v,bounds))))
        attr["NORMAL"]=accessor(normals,"VEC3")

    # The left/right vent backing was coplanar at +/-192 mm; recess 2.5 mm.
    for side,key in ((-1,"L"),(1,"R")):
        n=nodes["VENT_FONDO_"+str(side)]
        n["translation"][0]=side*.1885
        for i in range(6):
            n=nodes["VENT_%s_%d"%(key,i)]
            n["scale"]=[.50,.94,.85]
            n["translation"][0]=side*.19182
    # Sheet was 80.8 mm over the bench edge. Retain the angle and 210x280 size.
    nodes["PAPEL"]["translation"]=[-.545,.000525,.355]
    nodes["PAPEL"]["scale"]=[1,1.05/3.6,1]
    nodes["PARED"].update(translation=[0.,1.21,-4.],scale=[8.4/4.6,3.94/1.35,1])
    nodes["VENTANA_MARCO"].update(translation=[2.15,1.,-3.959],scale=[5,2.5,1.95])
    nodes["VENTANA_VIDRIO"].update(translation=[2.15,1.,-3.928],scale=[3.10/.58,1.62/.62,1.25])
    def bounds(name):
        node=nodes[name]
        coords=zip(*(point(node,p) for p in vertex_cloud(doc,tail,node)))
        return [(min(axis),max(axis)) for axis in coords]

    # Fail before publication if the export topology or datum has changed.
    x,y,z=bounds("PAPEL")
    tx,ty,tz=bounds("MESA")
    assert abs(y[0]-ty[1]) < 1e-6 and y[1]-y[0] < .002
    assert tx[0]<x[0]<x[1]<tx[1] and tz[0]<z[0]<z[1]<tz[1]-.05
    assert bounds("PARED")[2][1] < -3.90
    for i,side in enumerate((-1,1)):
        limit=bounds(CASES[0])[0][i]*side
        assert bounds("VENT_FONDO_"+str(side))[0][i]*side < limit-.001
        for j in range(6):
            edge=bounds("VENT_%s_%d"%("LR"[i],j))[0][i]*side
            assert .00025 < edge-limit < .001
    for parent,case,make,name in zip(owners,CASES,(scope,meter,generator,supply),
                                     ("GDS_REAR","GDM_REAR","HDG_REAR","GPE_REAR")):
        shell=nodes[case]
        rear=min(point(shell,p)[2] for p in vertex_cloud(doc,tail,shell))
        install(make(),name,parent,rear)
    install(room(),"BENCH_FRAME_AND_ROOM")
    manifest=json.loads((FILE.parent/"scene_manifest.json").read_bytes())
    for parent,device,title in zip(owners,("scope","dmm","hantek","psu"),
                                   ("GDS_FRONT_RELIEF","GDM_FRONT_RELIEF","HDG_FRONT_RELIEF","GPE_FRONT_RELIEF")):
        install(instrument_front(parent,device,nodes,manifest),title,parent,front=True)
    assert data.startswith(baseline)
    data.extend(b"\x00"*(-len(data)%4))
    doc["buffers"][0]["byteLength"]=len(data)
    state["digest"]=fingerprint(doc,data)
    extras[TAG]=state
    return encode(doc,data)


def encode(doc,data):
    meta=json.dumps(doc,ensure_ascii=False,separators=(",",":")).encode()
    meta+=b" "*(-len(meta)%4)
    return (struct.pack("<4sIII4s",b"glTF",2,28+len(meta)+len(data),len(meta),b"JSON")+
            meta+struct.pack("<I4s",len(data),b"BIN\0")+data)


def fingerprint(doc,data):
    h=hashlib.sha256(json.dumps(doc,sort_keys=True,separators=(",",":")).encode())
    h.update(data)
    return h.hexdigest()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--apply",action="store_true",help="atomically replace each changed GLB")
    args=parser.parse_args()
    if not __debug__:
        raise SystemExit("Run with validation enabled")
    jobs=((FILE,patch),(FILE.parent/"controls"/"HAN_KNOB_MAIN.glb",jog_wheel))
    jobs+=tuple((FILE.parent/"controls"/(key+".glb"),scope_dial) for key in DIALS)
    jobs+=tuple((FILE.parent/"controls"/(key+".glb"),jack) for key in PORT_FILES)
    jobs+=tuple((FILE.parent/"controls"/(key+".glb"),button) for key in (*BUTTON_SOURCE,*PLAIN_SOURCE))
    pending=[]
    for target,make in jobs:
        original=target.read_bytes()
        result=make(target)
        print(target.name,"sha256:",hashlib.sha256(result).hexdigest())
        if result!=original:
            pending.append((target,make,original,result))
    if not pending:
        print("No changes needed.")
        return
    if not args.apply:
        print("Dry run only, use --apply to publish.")
        return
    for target,make,original,result in pending:
        tmp=target.with_suffix(".mechanics.tmp")
        with tmp.open("xb") as f:
            f.write(result)
        try:
            assert result==make(tmp), "Non-repeatable asset"
            assert target.read_bytes()==original, "Concurrent GLB change"
            tmp.replace(target)
        finally:
            if tmp.exists() and tmp.read_bytes()==result:
                tmp.unlink()
        print("Updated",target.name)


if __name__=="__main__":
    main()

