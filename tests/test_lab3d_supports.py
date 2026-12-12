"""Measure physical contact from glTF vertex buffers and world matrices, not mesh names alone."""
from pathlib import Path
import json, math, struct, sys, hashlib
from functools import lru_cache


def validate_meshes(path):
    data=path.read_bytes()
    n=int.from_bytes(data[12:16],'little')
    assert data[:4]==b'glTF' and len(data)==int.from_bytes(data[8:12],'little')
    g=json.loads(data[20:20+n])
    raw=memoryview(data)[28+n:]
    total=0
    for m in g['meshes']:
        for p in m['primitives']:
            count=g['accessors'][p['attributes']['POSITION']]['count']
            assert count and all(g['accessors'][i]['count']==count for i in p['attributes'].values())
            assert p.get('mode',4)==4
            a=g['accessors'][p['indices']]
            v=g['bufferViews'][a['bufferView']]
            off=a.get('byteOffset',0)
            k={5121:'B',5123:'H',5125:'I'}[a['componentType']]
            nb=a['count']*struct.calcsize(k)
            assert a['type']=='SCALAR' and a['count']%3==0 and off+nb<=v['byteLength']
            start=v.get('byteOffset',0)+off
            assert start+nb<=len(raw)
            high=max(raw[start:start+nb].cast(k))
            assert high<count,(path.name,m.get('name','?'),high,count)
            total+=a['count']//3
    return total

def audit(assets):
    data=(Path(assets)/'lab_scene.glb').read_bytes()
    length=struct.unpack_from('<I',data,12)[0]
    g=json.loads(data[20:20+length])
    nodes={n['name']:n for n in g['nodes']}
    parents={g['nodes'][i]['name']:n['name'] for n in g['nodes'] for i in n.get('children',[])}
    @lru_cache(None)
    def basis(name):
        n=nodes[name]
        assert 'matrix' not in n
        x,y,z,w=n.get('rotation',[0,0,0,1])
        assert abs(math.hypot(x,y,z,w)-1)<1e-5
        rows=((1-2*y*y-2*z*z,2*x*y-2*z*w,2*x*z+2*y*w),
              (2*x*y+2*z*w,1-2*x*x-2*z*z,2*y*z-2*x*w),
              (2*x*z-2*y*w,2*y*z+2*x*w,1-2*x*x-2*y*y))
        if name in parents:P,t=basis(parents[name])
        else:P,t=((1,0,0),(0,1,0),(0,0,1)),(0,0,0)
        A=[[sum(row[k]*rows[k][j] for k in range(3))*s
            for j,s in enumerate(n.get('scale',(1,1,1)))] for row in P]
        b=[bi+sum(u*v for u,v in zip(row,n.get('translation',(0,0,0)))) for row,bi in zip(P,t)]
        return A,b
    def world(name,p):
        A,b=basis(name)
        return tuple(1000*(sum(r*k for r,k in zip(row,p))+v) for row,v in zip(A,b))
    def vertices(name):
        for part in g['meshes'][nodes[name]['mesh']]['primitives']:
            a=g['accessors'][part['attributes']['POSITION']]
            v=g['bufferViews'][a['bufferView']]
            start=28+length+v.get('byteOffset',0)+a.get('byteOffset',0)
            assert a['componentType']==5126 and a['type']=='VEC3'
            for i in range(a['count']):
                yield struct.unpack_from('<fff',data,start+i*v.get('byteStride',12))
    def vertical(name):
        row,b=basis(name)
        u,v,w=row[1]
        yy=[1000*(u*x+v*y+w*z+b[1]) for x,y,z in vertices(name)]
        return min(yy),max(yy)
    table=vertical('MESA')[1]
    target=['GDS1202B_CARCASA','GDS_BAIL_BAR','GDS_PATA_-1','GDS_PATA_1','GDM_CARCASA',
            'GDM_BAIL_BAR','HK_CARCASA','HK_STAND','GPE_PATA_-1_-1','GPE_PATA_1_-1',
            'GPE_PATA_-1_1','GPE_PATA_1_1','PB_PLACA_VERDE']
    clearances={n:round(vertical(n)[0]-table,5) for n in target}
    support_checks={}
    for sign in (-1,1):
        arm='GDM_BAIL_'+str(sign)
        h=world('GDM_HUB_'+str(sign),(0,0,0))
        y=max(abs(v[1]) for v in vertices(arm))
        ends=[world(arm,(0,t,0)) for t in [-y,y]]
        joint=world('GDM_BAIL_BAR',(0,sign*.137,0))
        support_checks[arm]=round(max(min(math.dist(p,q) for p in ends) for q in (joint,h)),5)
    markers=[n for n in nodes if n.startswith('R8_GDS_SCALE_')]
    overlaps=[vertical('GDS_PATA_'+s)[1]-vertical('R8_GDS_SHOE_'+s)[0] for s in ('-1','1') if 'R8_GDS_SHOE_'+s in nodes]
    ok=(max(map(abs,clearances.values()))<.025 and max(support_checks.values())<.1
        and len(markers)==10 and len(overlaps)==2 and min(overlaps)>0)
    return dict(sha256=hashlib.sha256(data).hexdigest(),table_top_mm=table,
                contact_gap_mm=clearances,gdm_handle_axis_error_mm=support_checks,scale_dots=len(markers),
                gds_pad_intersection_mm=[round(x,4) for x in overlaps],passed=ok)

if __name__=='__main__':
    report=audit(sys.argv[1])
    files=list(Path(sys.argv[1]).rglob('*.glb'))
    assert len(files)==59 and sys.byteorder=='little'
    report.update(files_checked=len(files),triangles_checked=sum(validate_meshes(p) for p in files))
    if len(sys.argv)>2:report['R7']=audit(sys.argv[2])
    print(json.dumps(report,indent=2,allow_nan=False))
    assert report['passed'], 'Bench contact, GDM pivots, GDS pads or colours are inconsistent'

