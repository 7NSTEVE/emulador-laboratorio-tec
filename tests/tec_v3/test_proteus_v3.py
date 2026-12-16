"""Independent, generated Proteus subset fixtures. No archive from the Drive is needed."""
import hashlib, io, struct, unittest, zipfile
from proteus_v3 import parse_project, summary

def ints(*vals):
    return struct.pack('<'+'i'*len(vals),*vals)
def st(x):
    return bytes([len(x)])+x
def archive(files):
    out=io.BytesIO()
    with zipfile.ZipFile(out,'w',compression=zipfile.ZIP_DEFLATED) as z:
        for n,b in files.items():z.writestr(n,b)
    return out.getvalue()
def fixture(bridge=True,label=b'',dangling=False):
    city=ints(7,1,1,0)+st(b'ROOT')+bytes(5)+ints(1,1,2,1,3,1)+b'\0'+ints(10,0,2,2,0)
    city+=st(b'Example')+ints(10,0,2)
    for oid,ref,pid in [(12,b'X1',17),(49,b'X2',38)]:
        city+=ints(oid,1,0,oid)+st(ref)+ints(1)+st(b'P')+st(b'1')+ints(0,pid,-1)
    city+=ints(1,1)+bytes(2)+ints(1,2)
    for pid,ref in [(17,b'X1'),(38,b'X2')]:
        prop=b'{PARAM=one}\n\0'
        city+=ints(pid,1,0,0,0)+st(ref)+st(b'TEST')*2+st(b'')+ints(4+len(prop))+prop
    city+=ints(0)
    def wire(x):
        data=bytes.fromhex('001d00000000c09e00000040000001ffffff00ffffff00027f')+b'WIRE\0'
        data+=struct.pack('<H',bool(label))
        if label:data+=b'\xff'+st(label)+bytes(47)+b'WIRE LABEL'+bytes(5)
        return data+struct.pack('<H',2)+ints(x,20,x+10,20)
    ds=b'ISIS SCHEMATIC FILE\x1a'+bytes(10)
    p1=len(ds);ds+=wire(10);p2=len(ds);ds+=wire(20)
    # Only explicit records should join the two wires even though both share (20,20).
    ds+=b'\x01'+ints(20,20,p1,p2 if bridge else 0,0,0)
    if not bridge:ds+=b'\x01'+ints(20,20,p2,0,0,0)
    for oid,x,ptr in [(12,10,p1+int(dangling)),(49,30,p2)]:
        ds+=b'\x01\0'+st(b'TEST')+ints(x,20,0,oid,0,0)+b'\0'+ints(ptr)
    xml=b'<PROJECT><TIMESTAMP RELEASE="813" FILEVER="830"/><SCRIPTS><STRING>PWRRAILS.DAT</STRING></SCRIPTS></PROJECT>'
    return {'PROJECT.XML':xml,'SCRIPTS/PWRRAILS.DAT':b'*RAILS\nVCC=5\n*BINDINGS\nU1.VCC=VCC\n',
            'ROOT.DSN':ds,'ROOT.CDB':city}
class ProteusTest(unittest.TestCase):
    def test_crosslinks(self):
        p=parse_project(archive(fixture()))
        self.assertEqual(p['issues'],[])
        self.assertTrue(p['links'][0]['resolved'])
        self.assertEqual((p['rails'],p['bindings']),(['VCC=5'],['U1.VCC=VCC']))
        self.assertEqual(p['sections']['cdb']['instances'][49]['part'],38)
        self.assertEqual(p['sections']['cdb']['parts'][17]['properties'],[['PARAM','one']])
        ds=p['sections']['dsn']
        self.assertEqual(ds['counts']['explicit_groups'],1)
        self.assertEqual([x['instance'] for x in next(iter(ds['explicit_groups'].values()))['terminals']],[12,49])
        self.assertEqual(ds['counts']['bad_endpoint_counts'],0)
        self.assertEqual(p['simulation'],'NOT_RUN')
        self.assertNotIn('instances',summary(p))
    def test_coordinates_alone_do_not_join(self):
        ds=parse_project(archive(fixture(False)))['sections']['dsn']
        self.assertEqual(len(ds['explicit_groups']),2)
        self.assertEqual(len(ds['candidate_groups_same_label']),2)
    def test_labels_are_a_separate_hypothesis(self):
        ds=parse_project(archive(fixture(False,b'NET')))['sections']['dsn']
        self.assertEqual(len(ds['explicit_groups']),2)
        self.assertEqual(len(ds['candidate_groups_same_label']),1)
    def test_broken_pointer(self):
        p=parse_project(archive(fixture(dangling=True)))
        self.assertIn('DSN_UNKNOWN_WIRE_POINTER',p['issues'])
        self.assertNotIn('dsn',p['sections'])
    def test_truncated_cdb(self):
        fs=fixture();fs['ROOT.CDB']=fs['ROOT.CDB'][:-2]
        p=parse_project(archive(fs));self.assertEqual(p['graph_status'],'BLOCKED')
        self.assertEqual(p['counts']['opaque_members'],2)
    def test_unknown_version(self):
        fs=fixture();fs['PROJECT.XML']=fs['PROJECT.XML'].replace(b'813',b'999')
        self.assertIn('PROJECT_VERSION_UNSUPPORTED',parse_project(archive(fs))['issues'])
    def test_missing_script(self):
        fs=fixture();del fs['SCRIPTS/PWRRAILS.DAT']
        p=parse_project(archive(fs));self.assertFalse(p['links'][0]['resolved'])
        self.assertIn('PROJECT_SCRIPT_REFERENCE_MISSING',p['issues'])
    def test_extra_member_inert(self):
        fs=fixture();fs['SCRIPTS/unused.bin']=b'\x00\xff'
        p=parse_project(archive(fs));self.assertEqual(p['counts']['opaque_members'],1)
        self.assertEqual(p['counts']['member_bytes'],sum(map(len,fs.values())))
    def test_nonroot_owner_blocks_root_graph_not_member_identity(self):
        fs=fixture()
        old=ints(12,1,0,12)
        self.assertEqual(fs['ROOT.CDB'].count(old),1)
        fs['ROOT.CDB']=fs['ROOT.CDB'].replace(old,ints(12,2,0,12),1)
        parsed=parse_project(archive(fs),include_scope=True)
        self.assertIn('CDB_OBJECT_ID',parsed['issues'])
        self.assertEqual(parsed['graph_status'],'BLOCKED')
        self.assertNotIn('dsn',parsed['sections'])
        coverage=parsed['design_scope']
        self.assertEqual(coverage['scope'],'container_only')
        self.assertEqual(coverage['project_integral_blockers'],{'root_graph_unavailable':1})
        self.assertFalse(coverage['project_integral_ready'])
        self.assertEqual([m['path'] for m in parsed['members']],list(fs))
        self.assertEqual([m['sha256'] for m in parsed['members']],
                         [hashlib.sha256(data).hexdigest() for data in fs.values()])
    def test_bad_junction_coordinate(self):
        fs=fixture();fs['ROOT.DSN']=fs['ROOT.DSN'].replace(b'\x01'+ints(20,20),b'\x01'+ints(21,20))
        p=parse_project(archive(fs));self.assertEqual(p['graph_status'],'BLOCKED')
    def test_unsafe_archive_and_entity(self):
        for path in ('../x','FILE:X','/tmp/abs','root.cdb','SCRIPTS\\X'):
            with self.subTest(path=path),self.assertRaises(ValueError):
                fs=fixture()
                if path=='SCRIPTS\\X':
                    fs['SCRIPTS/X']=b'x'
                    raw=archive(fs).replace(b'SCRIPTS/X',b'SCRIPTS\\X')
                else:
                    fs[path]=b'x';raw=archive(fs)
                parse_project(raw)
        fs=fixture();fs['PROJECT.XML']=b'<!DOCTYPE PROJECT>'+fs['PROJECT.XML']
        with self.assertRaises(ValueError):parse_project(archive(fs))
    def test_ratio_and_end_record(self):
        fs=fixture();fs['PAD']=bytes(1<<20)
        with self.assertRaises(ValueError):parse_project(archive(fs))
        with self.assertRaises(ValueError):parse_project(archive(fixture())[:-1])
    def test_changed_model_not_masked(self):
        fs=fixture();fs['ROOT.DSN']=fs['ROOT.DSN'].replace(b'TEST',b'ALT1')
        self.assertIn('DSN_MODEL_CONFLICT',parse_project(archive(fs))['issues'])
if __name__=='__main__':unittest.main()

