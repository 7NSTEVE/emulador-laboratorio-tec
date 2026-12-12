"""R8 GDM-8341. Native GLB styling from TEC IMG_0169; no Blender or images required.
python gdm_faceplate.py SOURCE_ASSETS EMPTY_OUTPUT
Writes only replacement GLBs. Overlay onto a candidate's blender/assets before building.
Never run on already modified inputs. Paths, nodes, transforms and other instruments stay intact.
Dimensions of relief and material coefficients are visual approximations, not measurements.
"""
from pathlib import Path
from math import sin, cos, radians, dist, isfinite
import json, struct as st, hashlib, sys, copy


def load(src):
    b=src.read_bytes()
    assert st.unpack_from('<4sII',b)==(b'glTF',2,len(b))
    n,typ=st.unpack_from('<I4s',b,12)
    assert typ==b'JSON'
    g=json.loads(b[20:20+n])
    m,typ=st.unpack_from('<I4s',b,20+n)
    assert typ==b'BIN\0' and len(g['buffers'])==1 and m+28+n==len(b)
    return g,bytearray(b[n+28:n+28+g['buffers'][0]['byteLength']])


def save(dst,g,b):
    g['buffers'][0]['byteLength']=len(b)
    j=json.dumps(g,separators=(',',':'),ensure_ascii=False).encode()
    j+=b' '*(-len(j)%4)
    b+=b'\0'*(-len(b)%4)
    dst.parent.mkdir(exist_ok=True,parents=True)
    with dst.open('xb') as out:
        out.write(st.pack('<4sIII4s',b'glTF',2,28+len(j)+len(b),len(j),b'JSON'))
        out.write(j); out.write(st.pack('<I4s',len(b),b'BIN\0'));out.write(b)
    again,blob=load(dst)
    assert again==g and bytes(blob)==bytes(b[:g['buffers'][0]['byteLength']])


class Mesh:
    def __init__(self):
        self.xyz=[]; self.norm=[]
    def tri(self,a,b,c):
        u=[i-j for i,j in zip(b,a)];v=[i-j for i,j in zip(c,a)]
        n=[u[i-2]*v[i-1]-v[i-2]*u[i-1] for i in range(3)]
        length=dist(n,(0,0,0))
        assert length>1e-9
        normal=tuple(x/length for x in n)
        for pt in (a,b,c):
            self.xyz.append(tuple(x*.001 for x in pt));self.norm.append(normal)
    def quad(self,a,b,c,d):
        self.tri(a,b,c);self.tri(a,c,d)
    def stroke(self,x0,y0,x1,y1,w=.45,z=2.15):
        d=2*dist((x0,y0),(x1,y1))
        dx=(y1-y0)*w/d;dy=(x0-x1)*w/d
        self.quad((x0+dx,y0+dy,z),(x1+dx,y1+dy,z),
                  (x1-dx,y1-dy,z),(x0-dx,y0-dy,z))
    def primitive(self,g,b,material):
        def store(rows,isindex=False):
            idx=len(g['accessors']);vi=len(g['bufferViews'])
            n=len(rows); assert 0<n<65535
            b.extend(b'\0'*(-len(b)%4));off=len(b)
            flat=[x for row in rows for x in row]
            assert all(isfinite(x) for x in flat)
            b.extend(st.pack('<'+str(len(flat))+('H' if isindex else 'f'),*flat))
            g['bufferViews'].append(dict(buffer=0,byteOffset=off,byteLength=len(b)-off,target=34963 if isindex else 34962))
            acc=dict(bufferView=vi,componentType=5123 if isindex else 5126,count=n,type='SCALAR' if isindex else 'VEC3')
            if rows is self.xyz:
                acc.update(min=list(map(min,zip(*rows))),max=list(map(max,zip(*rows))))
            g['accessors'].append(acc)
            return idx
        return dict(attributes=dict(POSITION=store(self.xyz),NORMAL=store(self.norm)),
                    indices=store([(i,) for i in range(len(self.xyz))],True),material=material)


def rocker(dir):
    # Keep original origin, press axis, and radial centre. Curved ivory keys + raised chevron.
    cos0,sin0={'UP':(1,0),'DN':(-1,0),'LF':(0,1),'RT':(0,-1)}[dir]
    def xy(x,y,z): return x*cos0-y*sin0,x*sin0+y*cos0,z
    def arc(r,angle,z): return xy(r*sin(radians(angle)),r*cos(radians(angle))-12.5,z)
    body=Mesh(); mark=Mesh()
    def loop(k,z):
        a=32.-k*3.
        return [arc(9.5+k,-a+i*(2*a/20),z) for i in range(21)]+[arc(17.5-k,a-i*(2*a/20),z) for i in range(21)]
    layers=[loop(k,z) for k,z in [(.35,-2),(0,-1.5),(0,1.20),(.2,1.7),(.65,1.96),(.90,2.)]]
    for lo,hi in zip(layers,layers[1:]):
        for i in range(len(lo)):body.quad(lo[i-1],lo[i],hi[i],hi[i-1])
    for i in range(20):
        a=layers[-1];b=layers[0]
        body.quad(a[i],a[i+1],a[40-i],a[41-i])
        body.quad(b[i],b[41-i],b[40-i],b[i+1])
    a=[xy(-2.9,-.95,2.01),xy(2.9,-.95,2.01),xy(0,3.45,2.01)]
    b=[xy(-2.45,-.68,2.44),xy(2.45,-.68,2.44),xy(0,2.95,2.44)]
    mark.tri(*b)
    for i in range(3):mark.quad(a[i-1],a[i],b[i],b[i-1])
    return body,mark


def legend():
    m=Mesh()
    # Frontal node centre y=53.5 mm; clear the frame at y=50.5 mm and the DCI/ACI labels.
    def line(x,y,X,Y,w=.46):m.stroke(x,y-53.5,X,Y-53.5,w)
    for x in (-100.4,-60.1):
        line(x,34.35,x,49.95)
    line(-100.4,34.35,-60.1,34.35)
    line(-100.4,49.95,-84.95,49.95)
    line(-74.9,49.95,-60.1,49.95)
    # Small stroke lettering D C + A C. Black; never printed over a measurement.
    parts=[[(0,0),(0,2),(1,2),(1.45,1.6),(1.45,.4),(1,0),(0,0)],
           [(1.45,2),(0,2),(0,0),(1.45,0)],[(0,1),(1.45,1)],
           [(0,0),(.73,2),(1.45,0)],[(1.45,2),(0,2),(0,0),(1.45,0)]]
    for i,path in enumerate(parts):
        x=-84.0+1.85*i;y=48.10
        for (a,b),(c,d) in zip(path,path[1:]):line(x+.78*a,y+b,x+.78*c,y+d,.30)
        if i==2:line(x+.56,y+.27,x+.56,y+1.73,.30)
        if i==3:line(x+.20,y+.65,x+.94,y+.65,.30)
    return m


def transform(src,dst):
    g,b=load(src);before=copy.deepcopy(g)
    assert not any(m.get('name','').startswith('TEC_GDM_') for m in g['materials']), 'already styled'
    cache={}
    def mat(name,rgb,rough):
        if name not in cache:
            cache[name]=len(g['materials'])
            g['materials'].append(dict(name='TEC_GDM_'+name,doubleSided=True,pbrMetallicRoughness={
               'baseColorFactor':[*rgb,1],'metallicFactor':0.,'roughnessFactor':rough}))
        return cache[name]
    changes=[]
    for node in g['nodes']:
        name=node.get('name','').split('.')[0]
        if 'mesh' not in node or not name.startswith('GDM_'):continue
        mesh=g['meshes'][node['mesh']]; prim=mesh['primitives'][0]
        if name.startswith('GDM_B2_') and not name.endswith('5'):
            prim['material']=mat('graphite',(.145,.15,.158),.53)
        elif name.startswith('GDM_L2_'):
            prim['material']=mat('silk',(.92,.922,.89),.6)
        elif name in ('GDM_NAV_UP','GDM_NAV_DN','GDM_NAV_LF','GDM_NAV_RT'):
            key,triangle=rocker(name[-2:])
            mesh['primitives']=[key.primitive(g,b,mat('ivory',(.81,.77,.65),.43)),
               triangle.primitive(g,b,mat('relief',(.97,.93,.79),.46))]
        elif name=='GDM_NAV_RING':
            prim['material']=mat('navseat',(.57,.54,.47),.57)
        elif name.startswith('GDM_J_') and name.endswith('_in'):
            prim['material']=mat('socket',(.018,.013,.016),.69)
        elif name=='GDM_FRONTAL':
            mesh['primitives'].append(legend().primitive(g,b,mat('ink',(.025,.026,.029),.57)))
        else:continue
        assert sum(n.get('mesh')==node['mesh'] for n in g['nodes'])==1, 'shared mesh'
        changes.append(name)
    assert changes and g['nodes']==before['nodes']
    for n in g['nodes']:
        if 'mesh' in n and not n.get('name','').startswith('GDM_'):
            assert g['meshes'][n['mesh']]==before['meshes'][n['mesh']]
    assert g['materials'][:len(before['materials'])]==before['materials']
    save(dst,g,b)
    print(src.name,', '.join(changes),hashlib.sha256(dst.read_bytes()).hexdigest())


if __name__=='__main__':
    if len(sys.argv)!=3: raise SystemExit(__doc__)
    root,out=map(Path,sys.argv[1:])
    if root.resolve()==out.resolve() or (out.exists() and any(out.iterdir())):
        raise SystemExit('Use an empty isolated output directory')
    for rel in ['lab_scene.glb', *['controls/GDM_'+k+'.glb' for k in ('BTN_HOLD','BTN_REL','BTN_RANGE_UP','BTN_RANGE_DN','JACK_V')]]:
        transform(root/rel,out/rel)
