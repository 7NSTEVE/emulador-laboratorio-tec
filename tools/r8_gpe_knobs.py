"""GPE-2323 R8. Rebuild the 4 removable knobs from R7 GLBs. Python 3.9+, no dependencies.
Usage: python knobs.py <revision7/work/blender/assets/controls> <candidate/blender/assets/controls>
The destination must be a separate directory with absent, R7, or identical output assets.
"""
from hashlib import sha256
import argparse, json, struct
from math import cos, sin, tau, hypot, sqrt, isfinite
from pathlib import Path

R7 = {
    'CH1_I':'e3cb3bbf361477f32cd9d5283b4254c12b33530bbd8d544389f3f694a09610d1',
    'CH1_V':'8bda18f391a0250e3cf9a2dc40b578e70a5acdd272e9eab14df887a7cc224542',
    'CH2_I':'b6fd9b76c7ca738b631c3788aa1acac74c41b163d293df6a83a4ba10811afb63',
    'CH2_V':'0633f5ea2ad5c42e4fb66a3a0de7097ca499d896fb251e5a344c7e7d6a73fdaf',
}

def check(test, error):
    if not test:
        raise ValueError(error)

def spin(profile, n=96, y0=0):
    # profile = radius, depth and scallop amplitude in mm. Body centered on local Z.
    # Triangles wind CCW from outside. End centers are single vertices.
    v, tri = [], []
    for radius,z,recess in profile:
        for i in range(n):
            a = tau*i/n
            r = radius - recess*max(0.,cos(8*a))**2
            v.append((r*cos(a)/1000, (r*sin(a)+y0)/1000, z/1000))
    top = len(v)-n
    v.extend([(0,y0/1000,z/1000) for z in (profile[0][1],profile[-1][1])])
    for i in range(n):
        j = (i+1)%n
        tri.extend([(len(v)-2,j,i),(len(v)-1,top+i,top+j)])
        for k in range(0,top,n):
            tri.extend([(k+i,k+j,k+j+n),(k+i,k+j+n,k+i+n)])
    normals = [[0.,0.,0.] for _ in v]
    edges = set()
    for a,b,c in tri:
        x,y,z = (q-p for p,q in zip(v[a],v[b]))
        X,Y,Z = (q-p for p,q in zip(v[a],v[c]))
        cross = (y*Z-z*Y,z*X-x*Z,x*Y-y*X)
        check(hypot(*cross)>1e-15, 'degenerate triangle')
        for i,j in ((a,b),(b,c),(c,a)):
            check((i,j) not in edges,'duplicated edge')
            edges.add((i,j))
            for axis in range(3):
                normals[i][axis] += cross[axis]
    check(all((b,a) in edges for a,b in edges),'hole or flipped face')
    normals = [tuple(x/hypot(*p) for x in p) for p in normals]
    check(abs(normals[-1][2]-1)<1e-8 and normals[-2][2]<-.999, 'cap winding')
    check(all(abs(hypot(*p)-1)<1e-7 for p in normals),'normal length')
    check(all(-.0065<=z<=.00752 and hypot(x,y)<.00955721 for x,y,z in v),'R7 envelope')
    return v,normals,tri

# Estimates from the manufacturer's frontal GPE-2323 photo, not measured CAD.
# A small cupped witness in front of the solid cap replaces the rectangular bar.
shapes = [
    spin([(8.80,-6.5,0),(9.17,-6.5,0),(9.42,-6.38,0),(9.55,-6.14,0),
          (9.5572,-5.54,0),(9.55,-4.97,.12),(9.53,-4.20,.49),
          (9.44,-3.22,.69),(9.27,4.75,.76),(9.21,5.33,.68),
          (9.01,5.93,.55),(8.56,6.48,.32),(7.95,6.83,.07),
          (7.36,6.94,0),(6.71,6.94,0),(6.50,6.85,0),(6.29,6.75,0)]),
    spin([(.95,7.11,0),(1.10,7.19,0),(1.12,7.38,0),(1.02,7.48,0),
          (.93,7.50,0),(.82,7.44,0),(.66,7.31,0),(.43,7.25,0)],32,5.03),
    spin([(6.09,6.57,0),(6.36,6.64,0),(6.46,6.81,0),(6.42,6.97,0),
          (6.24,7.10,0),(5.90,7.18,0),(4.85,7.20,0),(3.50,7.21,0)])
]
colors = [(.68,.72,.77,.48),(.17,.205,.24,.43),(.80,.82,.85,.40)]

def rebuild(source):
    glb = json.loads(source[20:20+struct.unpack_from('<I',source,12)[0]])
    data = bytearray()
    doc = {'asset':{'version':'2.0','generator':'TEC GPE-2323 knobs R8'},
           'scene':0, 'scenes':[{'nodes':[0,1,2]}],
           'nodes':[], 'meshes':[], 'materials':[], 'bufferViews':[], 'accessors':[]}

    def write(rows, indices=False):
        values = [i for row in rows for i in row]
        count = len(values)
        fmt = '<%d%s' % (count,'H' if indices else 'f')
        payload = struct.pack(fmt,*values)
        data.extend(b'\0'*(-len(data)%4))
        a = len(doc['accessors'])
        doc['bufferViews'].append({'buffer':0,'byteOffset':len(data),'byteLength':len(payload),
                                   'target':34963 if indices else 34962})
        data.extend(payload)
        step = 1 if indices else 3
        actual = struct.unpack(fmt,payload)
        check(all(isfinite(i) for i in actual),'nonfinite buffer data')
        doc['accessors'].append({'bufferView':a,'componentType':5123 if indices else 5126,
                                 'count':count//step,'type':'SCALAR' if indices else 'VEC3',
                                 'min':[min(actual[i::step]) for i in range(step)],
                                 'max':[max(actual[i::step]) for i in range(step)]})
        return a

    for k,(vertices,normals,tri) in enumerate(shapes):
        r,g,b,rough = colors[k]
        doc['materials'].append({'name':glb['materials'][k]['name'],
                                 'pbrMetallicRoughness':{'baseColorFactor':[r,g,b,1],
                                 'metallicFactor':0,'roughnessFactor':rough}})
        doc['nodes'].append({'mesh':k,'name':glb['nodes'][k]['name']})
        doc['meshes'].append({'name':glb['meshes'][k]['name'],'primitives':[
            {'attributes':{'POSITION':write(vertices),'NORMAL':write(normals)},
             'indices':write(tri,True),'material':k}]})
    doc['buffers'] = [{'byteLength':len(data)}]
    meta = json.dumps(doc,separators=(',',':'),allow_nan=False).encode('ascii')
    meta += b' '*(-len(meta)%4)
    data.extend(b'\0'*(-len(data)%4))
    return (struct.pack('<4sIII4s',b'glTF',2,28+len(meta)+len(data),len(meta),b'JSON')+
            meta+struct.pack('<I4s',len(data),b'BIN\0')+data)

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('source',type=Path)
    ap.add_argument('destination',type=Path)
    ap.add_argument('--allow-fresh-export',action='store_true',
                    help='Allow rebuilding freshly exported Blender GPE knobs without pinned R7 SHA-256')
    args = ap.parse_args()
    check(args.source.resolve()!=args.destination.resolve(),'Separate source and output required')
    output = {}
    for key,expected in R7.items():
        name = 'GPE_KNOB_'+key+'.glb'
        src = args.source/name
        dst = args.destination/name
        original = src.read_bytes()
        if not args.allow_fresh_export:
            check(sha256(original).hexdigest()==expected,'Unknown input '+name)
        blob = rebuild(original)
        check(not dst.is_symlink() and (not dst.exists() or
              (not dst.samefile(src) and dst.read_bytes() in (original,blob))),'Unsafe overwrite '+name)
        output[dst] = blob
    args.destination.mkdir(parents=True,exist_ok=True)
    for dst,blob in output.items():
        if not dst.exists() or dst.read_bytes()!=blob:
            tmp = dst.with_suffix('.r8.tmp')
            with tmp.open('xb') as f:
                f.write(blob)
            tmp.replace(dst)
        print(dst.name, len(blob), sha256(blob).hexdigest())
    print('Triangles per knob:',sum(len(m[-1]) for m in shapes))
if __name__ == '__main__':
    main()

