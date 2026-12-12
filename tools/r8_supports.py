"""R8 mechanical contact pass. Run on the merged GLB after the GDM and breadboard passes.
Pure Python; no texture decoding, no normalized positions, no edits to control or socket anchors.
All internal calculations are metres in right-handed Y-up glTF space.
"""
from pathlib import Path
import json, math, struct, sys, copy

def load(path):
    blob=path.read_bytes()
    magic,version,total,jlen,typ=struct.unpack_from('<4sIII4s',blob)
    assert magic==b'glTF' and version==2 and len(blob)==total and typ==b'JSON'
    g=json.loads(blob[20:20+jlen]); tail=blob[20+jlen:]
    assert tail[4:8]==b'BIN\0' and len(tail)==8+int.from_bytes(tail[:4],'little')
    return g,tail

def rotate(n,p):
    x,y,z,w=n.get('rotation',[0,0,0,1])
    a,b,c=(t*s for t,s in zip(p,n.get('scale',[1,1,1])))
    u,v,h=2*(y*c-z*b),2*(z*a-x*c),2*(x*b-y*a)
    return a+w*u+y*h-z*v,b+w*v+z*u-x*h,c+w*h+x*v-y*u

def point(n,p):
    return [a+b for a,b in zip(rotate(n,p),n.get('translation',[0,0,0]))]

def vertex_cloud(g,tail,node):
    for primitive in g['meshes'][node['mesh']]['primitives']:
        a=g['accessors'][primitive['attributes']['POSITION']]
        v=g['bufferViews'][a['bufferView']]
        assert a['componentType']==5126 and a['type']=='VEC3' and v.get('buffer',0)==0
        pos=8+v.get('byteOffset',0)+a.get('byteOffset',0)
        for j in range(a['count']):
            yield struct.unpack_from('<3f',tail,pos+v.get('byteStride',12)*j)

def bottom(g,tail,node,parent):
    return min(point(parent,point(node,p))[1] for p in vertex_cloud(g,tail,node))

def rx(angle): return [math.sin(angle*.5),0,0,math.cos(angle*.5)]
def rz(angle): return [0,0,math.sin(angle*.5),math.cos(angle*.5)]
def modify(src,dst):
    g,tail=load(src)
    node={n['name']:n for n in g['nodes']}
    assert 'R8_GDS_SCALE_1_0' not in node,'R8 support pass already applied'
    material={m['name']:i for i,m in enumerate(g['materials'])}
    def coat(name,rgb,roughness):
        if name not in material:
            material[name]=len(g['materials'])
            g['materials'].append({'name':name,'pbrMetallicRoughness':{'metallicFactor':0}})
        p=g['materials'][material[name]]['pbrMetallicRoughness']
        p['baseColorFactor']=[*rgb,1.]
        p['roughnessFactor']=roughness
    def clone(name,part,parent,key=None):
        assert name not in node
        n=copy.deepcopy(node[part]);n['name']=name
        if key:
            mesh=copy.deepcopy(g['meshes'][n['mesh']]);mesh['name']=name
            for a in mesh['primitives']:a['material']=material[key]
            n['mesh']=len(g['meshes']);g['meshes'].append(mesh)
        node[parent]['children'].append(len(g['nodes']));g['nodes'].append(n);node[name]=n
        return n
    def dy(n,parent,dist):
        # Translate in world Y only. Compensate pitch so a contact never slides.
        for i,axis in enumerate(((1,0,0),(0,1,0),(0,0,1))):
            n['translation'][i]+=rotate(parent,axis)[1]*dist
    def seat(n,parent):dy(n,parent,-bottom(g,tail,n,parent))
    def seat_case(n,parent):
        # Preserve top height. Adjust only the non-interactive shell, never the roots.
        half=max(p[1] for p in vertex_cloud(g,tail,n))
        start=n['translation'][1]
        lo,hi=.91,1.09
        for _ in range(36):
            s=(lo+hi)*.5
            n['scale']=[1,s,1];n['translation'][1]=start+half*(1-s)
            if bottom(g,tail,n,parent)>0:lo=s
            else:hi=s
        assert abs(bottom(g,tail,n,parent))<1e-7
    # Official GW GDS-1202B front: slate bezel, grey panel and coloured scale markers.
    # RGB multipliers act on scene albedo, not on the photographs; not colorimetry.
    coat('GDS_BEZEL_UV',[.42,.59,.86],.49)
    coat('GDS_PANEL_UV',[.77,.86,1.],.54)
    coat('GDS_LOWER_UV',[.8,.87,1.],.54)
    coat('gds_beige',[.54,.58,.62],.55)
    coat('gds_beige_p',[.18,.20,.25],.69)
    coat('R8_GDS_CH1',[1.,.59,.014],.47)
    coat('R8_GDS_CH2',[.018,.21,.54],.47)
    coat('hk_rubber',[.021,.024,.03],.83)
    coat('hk_body',[.046,.048,.054],.53)
    coat('HK_PANEL_UV',[.81,.84,.91],.55)
    coat('gpe_body',[.60,.67,.77],.54)
    coat('GPE_FRONT_UV',[.82,.89,.97],.53)
    coat('gdm_bumper_blue',[.31,.40,.52],.68)
    coat('GDM_FRONT_UV',[.85,.9,.98],.53)
    # These are decorative reference dots, not controls or fictitious LEDs.
    for channel,x in ((1,.056),(2,.110)):
        for j,(offset,r) in enumerate(((.010,.00065),(.006,.00096),(.001,.00150),(-.005,.00210),(-.012,.0028))):
            dot=clone('R8_GDS_SCALE_%d_%d'%(channel,j),'GPE_PATA_1_1','SCOPE_TILT','R8_GDS_CH%d'%channel)
            dot['translation']=[x+.01625-.00042*abs(j-3)**2,.0435+offset,-.00488]
            dot['scale']=[r/.011,.04,r/.011];dot['rotation']=rx(math.pi/2)
    # Give the upper name strip a separate finish. Transform vertex UVs
    # onto the existing GLB artwork, without re-encoding any texture pixels.
    mat=copy.deepcopy(g['materials'][material['GDS_BEZEL_UV']])
    mat['name']='R8_GDS_PRINT'
    mat['pbrMetallicRoughness']['baseColorFactor']=[.99,1.,1.,1.]
    mat['pbrMetallicRoughness']['roughnessFactor']=.38
    material[mat['name']]=len(g['materials']);g['materials'].append(mat)
    plate=clone('R8_GDS_NAMEPLATE','BEZEL','SCOPE_TILT',mat['name'])
    plate['translation']=[-.078,.1757,-.00242]
    plate['scale']=[.969,.082,.045]
    a=g['meshes'][plate['mesh']]['primitives'][0]
    uv=[]
    for v in vertex_cloud(g,tail,plate):
        x,y,_=point(plate,v)
        uv.extend([.5+(x+.078)/.228,.5-(y-.103)/.17])
    buf=tail[8:]; original=buf
    buf+=struct.pack('<%df'%len(uv),*uv)
    a['attributes']['TEXCOORD_0']=len(g['accessors'])
    g['accessors'].append(dict(bufferView=len(g['bufferViews']),componentType=5126,count=len(uv)//2,type='VEC2'))
    g['bufferViews'].append(dict(buffer=0,byteOffset=len(original),byteLength=len(uv)*4,target=34962))
    g['buffers'][0]['byteLength']=len(buf)
    tail=struct.pack('<I4s',len(buf),b'BIN\0')+buf
    assert buf.startswith(original)
    parent=node['SCOPE_TILT']
    seat_case(node['GDS1202B_CARCASA'],parent)
    for side in ('-1','1'):
        f=node['GDS_PATA_'+side]
        # Flat rubber pad and ivory mounting shoe under the front panel.
        f['rotation']=rx(.16);f['scale']=[.86,1.,.91];seat(f,parent)
        shoe=clone('R8_GDS_SHOE_'+side,'GDS_PATA_'+side,'SCOPE_TILT','gds_beige')
        shoe['scale']=[1.65,.75,1.16];dy(shoe,parent,.0092)
    for name in ['GDS_BAIL_BAR','GDS_BAIL_ARM_-1','GDS_BAIL_ARM_1']:seat(node[name],parent)
    # GDM handle as three connected pieces: hubs -> floor bar. Preserve sockets.
    node['GDM_NAV_RING']['scale']=[.90,1.,.90]  # clear the lower RANGE engraving
    parent=node['GDM8341'];seat_case(node['GDM_CARCASA'],parent)
    bar=node['GDM_BAIL_BAR']; seat(bar,parent)
    for side in ('-1','1'):
        hub=node['GDM_HUB_'+side];hub['rotation']=rz(math.pi/2)
        arm=node['GDM_BAIL_'+side]
        a=hub['translation'];b=list(bar['translation']);b[0]=a[0]
        arm['translation']=[(u+v)/2 for u,v in zip(a,b)]
        arm['scale']=[1.,math.dist(a,b)/.285,1.]
        arm['rotation']=rx(math.atan2(b[2]-a[2],b[1]-a[1]))
    # HDG FoX: dark, projecting elastomer corner pieces and a level underside.
    parent=node['HANTEK_HDG3000B'];seat_case(node['HK_CARCASA'],parent)
    stand=node['HK_STAND'];stand['rotation']=rx(.06)
    stand['scale']=[.97,1.,.28];stand['translation']=[0.,0.,.080]
    seat(stand,parent)
    for side in ('-1','1'):
        for y,yy in (('100',.104),('12',.007)):
            bumper=node['HK_BUMPER_'+side+'_'+y]
            bumper['translation'][1]=yy
            bumper['scale']=[1.,1.67,1.]
            bumper['translation'][2]=.0955
    data=json.dumps(g,ensure_ascii=False,separators=(',',':')).encode()
    data+=b' '*(-len(data)%4)
    out=struct.pack('<4sIII4s',b'glTF',2,20+len(data)+len(tail),len(data),b'JSON')+data+tail
    dst.write_bytes(out)
    assert load(dst)[1]==tail
    print('New UV strip, mechanics and finish; source GLB binary buffers retained,',len(g['nodes']),'nodes')

if __name__=='__main__':
    a,b=map(Path,sys.argv[1:]);assert a.resolve()!=b.resolve()
    modify(a,b)

