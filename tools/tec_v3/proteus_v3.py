"""V3: bounded, read-only decoder of the observed Proteus 813/830 single-sheet profile.
No programs, scripts, model files or external paths are opened. No hash-based templates.
"""
import argparse, collections, hashlib, io, json, pathlib, re, stat, struct, zipfile
from xml.etree import ElementTree as ET

MIB = 1 << 20
ARCHIVE, TOTAL, ENTRY, MEMBERS = 16*MIB, 24*MIB, 8*MIB, 128
SIG = b'ISIS SCHEMATIC FILE\x1a'
# Little-endian CDB-v7 single-root / one-sheet header. The sheet name follows.
PRE = (struct.pack('<4I',7,1,1,0) + b'\x04ROOT' + bytes(5)
       + struct.pack('<6I',1,1,2,1,3,1) + bytes(1) + struct.pack('<5I',10,0,2,2,0))
SEP = struct.pack('<IIHI',1,1,0,1)
WIRE = bytes.fromhex('00 1d 00 00 00 00 c0 9e 00 00 00 40 00 00 01 ff ff ff 00 ff ff ff 00 02 7f')+b'WIRE\0'
def check(ok, code):
    if not ok:
        raise ValueError(code)
def sha(data):
    return hashlib.sha256(data).hexdigest()
def safe(name):
    check(0 < len(name) <= 256 and '\\' not in name and ':' not in name and
          all(s not in ('', '.', '..') and not s.endswith((' ','.')) for s in name.split('/'))
          and all(ord(c)>=32 for c in name), 'UNSAFE_MEMBER_NAME')
    return name.upper()
def unzip(raw, *, original_names=None):
    check(len(raw)<=ARCHIVE, 'ZIP_ARCHIVE_LIMIT')
    e=raw.rfind(b'PK\x05\x06',max(0,len(raw)-65557))
    check(e>=0 and e+22<=len(raw), 'ZIP_END')
    disk, start, a,b, size, off, comment=struct.unpack_from('<HHHHIIH',raw,e+4)
    check(e+22+comment==len(raw) and disk==start==0 and a==b and 0<b<=MEMBERS and
          size<=MIB and off+size==e, 'ZIP_DIRECTORY_LIMIT')
    # Count actual central entries before allocating ZipInfo objects.
    cursor=off
    for _ in range(b):
        check(raw[cursor:cursor+4]==b'PK\x01\x02' and cursor+46<=e, 'ZIP_DIRECTORY_INVALID')
        dims=struct.unpack_from('<3H',raw,cursor+28)
        raw_name=raw[cursor+46:cursor+46+dims[0]]
        check(b'\\' not in raw_name and b'\0' not in raw_name,'UNSAFE_MEMBER_NAME')
        cursor+=46+sum(dims)
    check(cursor==e, 'ZIP_DIRECTORY_MISMATCH')
    files={};seen=set();total=0
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        for m in z.infolist():
            check(m.orig_filename==m.filename and not (m.flag_bits&1) and
                  m.compress_type in (0,8) and not stat.S_ISLNK(m.external_attr>>16), 'ZIP_UNSAFE_TYPE')
            name=safe(m.filename.rstrip('/'))
            check(name not in seen,'ZIP_DUPLICATE')
            seen.add(name)
            if m.is_dir():
                check(m.file_size==0,'ZIP_NOT_DIRECTORY')
                continue
            total+=m.file_size
            check(total<=TOTAL and m.file_size<=ENTRY and m.file_size<=max(1,m.compress_size)*256,'ZIP_LIMIT')
            with z.open(m) as f:
                payload=f.read(ENTRY+1)
            check(len(payload)==m.file_size,'ZIP_MEMBER_SIZE')
            files[name]=payload
            if original_names is not None:
                original_names[name]=m.orig_filename
    return files

class Reader:
    def __init__(self,data):
        self.data=data;self.pos=0
    def take(self,n):
        check(0<=n<=len(self.data)-self.pos,'TRUNCATED_RECORD')
        self.pos+=n
        return self.data[self.pos-n:self.pos]
    def num(self):
        return int.from_bytes(self.take(4),'little',signed=True)
    def string(self):
        return self.take(self.take(1)[0]).decode('latin1')
    def expect(self,b):
        check(self.take(len(b))==b,'CDB_LAYOUT_UNSUPPORTED')

def cdb(data):
    r=Reader(data);r.expect(PRE);sheet=r.string();r.expect(struct.pack('<II',10,0))
    n=r.num();check(0<n<=4096,'CDB_INSTANCE_COUNT')
    parts={};instances={};pins=0
    for _ in range(n):
        pos=r.pos;oid,owner,flags,link=[r.num() for _ in range(4)]
        check(oid>0 and oid not in instances and owner==1 and flags==0 and link==oid,'CDB_OBJECT_ID')
        ref=r.string();np=r.num();pins+=np
        check(0<np<=128 and pins<=65536,'CDB_PIN_COUNT')
        rows=[dict(name=r.string(),pad=r.string()) for _ in range(np)]
        extra,pid,unit=r.num(),r.num(),r.num()
        check(extra==0 and pid>=0,'CDB_OBJECT_LINK')
        instances[oid]=dict(cdb_offset=pos,ref=ref,part=pid or None,unit_index=unit,pins=rows)
    r.expect(SEP);count=r.num()
    check(0<=count<=4096,'CDB_PART_COUNT')
    for _ in range(count):
        pos=r.pos;pid=r.num();r.expect(struct.pack('<4I',1,0,0,0))
        check(pid>0 and pid not in parts,'CDB_PART_ID')
        ref,model,value,package=[r.string() for _ in range(4)]
        length=r.num()
        check(5<=length<=65536,'CDB_PROPERTY_LENGTH')
        raw=r.take(length-4)
        check(raw.endswith(b'\0'),'CDB_PROPERTY_TERMINATOR')
        props=[]
        for line in raw[:-1].decode('latin1').splitlines():
            m=re.fullmatch(r'\{([A-Za-z0-9_.-]+)=([^{}]*)\}',line)
            check(m is not None,'CDB_PROPERTY_UNSUPPORTED')
            props.append(list(m.groups()))
        parts[pid]=dict(cdb_offset=pos,ref=ref,model=model,value=value,package=package,properties=props)
    r.expect(bytes(4));check(r.pos==len(data),'CDB_TRAILING_BYTES')
    for o in instances.values():
        if o['part'] is not None:
            check(o['part'] in parts and parts[o['part']]['ref']==o['ref'].split(':')[0], 'CDB_COMPONENT_REFERENCE')
    return dict(profile='CDB7_SINGLE_ROOT',sheet=sheet,parts=parts,instances=instances,
                part_count=count,instance_count=n,pin_count=pins,framed_bytes=r.pos)

def parse_wires(ds):
    wires={};point_count=0;previous_end=0
    for m in re.finditer(re.escape(WIRE),ds):
        w=m.start();p=m.end()
        check(w>=previous_end,'DSN_OVERLAPPING_WIRES')
        check(len(wires)<16384 and p+4<=len(ds),'WIRE_LIMIT')
        n=struct.unpack_from('<H',ds,p)[0];p+=2
        check(n in (0,1),'WIRE_LABEL_LAYOUT')
        label=None
        if n:
            check(ds[p]==255,'WIRE_LABEL_MARKER')
            length=ds[p+1];p+=2
            label=ds[p:p+length].decode('latin1');p+=length+47
            check(ds[p:p+15]==b'WIRE LABEL'+bytes(5),'WIRE_LABEL_TRAILER')
            p+=15
        k=struct.unpack_from('<H',ds,p)[0];p+=2
        check(2<=k<=1024 and p+8*k<=len(ds),'WIRE_POINTS')
        point_count+=k;previous_end=p+8*k
        check(point_count<=131072,'DSN_POINT_LIMIT')
        points=[struct.unpack_from('<ii',ds,p+8*i) for i in range(k)]
        wires[w]=dict(offset=w,label=label,points=points,end=p+8*k,terminals=[])
    check(wires,'NO_WIRE_RECORDS')
    return wires

def dsn(ds,db):
    check(ds.startswith(SIG),'DSN_SIGNATURE')
    wires=parse_wires(ds); objs=db['instances']; records={};unused=[]
    spans=[(w,row['end']) for w,row in wires.items()]
    for m in re.finditer(rb'(?=([\x01-\x80])\x00([\x01-\x40])[A-Za-z0-9_$])',ds):
        n=m[1][0];start=m.start();k=start+3+m[2][0];end=k+25+4*n
        if end>len(ds): continue
        x,y,orientation,oid=struct.unpack_from('<iiII',ds,k)
        if oid not in objs or n!=len(objs[oid]['pins']):continue
        name=ds[start+3:k].decode('latin1')
        if not re.fullmatch(r'[A-Za-z0-9_ ()$.-]+',name):continue
        o=objs[oid];pid=o['part']
        check(not pid or name==db['parts'][pid]['model'],'DSN_MODEL_CONFLICT')
        check(oid not in records,'DSN_DUPLICATE_INSTANCE')
        refs=struct.unpack_from('<'+'I'*n,ds,k+25)
        for slot,w in enumerate(refs):
            pin=dict(instance=oid,slot=slot,pin=o['pins'][slot]['name'],pad=o['pins'][slot]['pad'])
            if w:
                check(w in wires,'DSN_UNKNOWN_WIRE_POINTER')
                wires[w]['terminals'].append(pin)
            else:
                unused.append(pin)
        records[oid]=dict(dsn_offset=start,model=name,xy_raw=(x,y),orientation_raw=orientation,pin_wires=refs)
        spans.append((start,end))
    check(set(records)==set(objs),'DSN_INSTANCE_COVERAGE')
    nodes={}; incidence=collections.Counter()
    for m in re.finditer(rb'\x01(?=.{8}...\x00)',ds,re.S):
        j=m.start()
        if j+25>len(ds):break
        x,y,w1,w2,w3,w4=struct.unpack_from('<iiIIII',ds,j+1)
        if w1 not in wires:continue
        refs=[w for w in (w1,w2,w3,w4) if w]
        if not all(w in wires and (x,y) in (wires[w]['points'][0],wires[w]['points'][-1]) for w in refs):
            continue
        check(len(set(refs))==len(refs) and len(nodes)<32768,'DSN_JUNCTION_LAYOUT')
        nodes[j]=dict(xy_raw=(x,y),wire_ids=refs)
        spans.append((j,j+25));incidence.update(refs)
    spans.sort()
    check(all(x[1]<=y[0] for x,y in zip(spans,spans[1:])), 'DSN_OVERLAPPING_RECORDS')
    bad=[w for w,row in wires.items() if len(row['terminals'])+incidence[w]!=2]
    check(not bad,'DSN_ENDPOINT_COVERAGE:'+str(len(bad)))
    # Union only by explicit junction wire pointers; never by coordinate overlap.
    parent={w:w for w in wires}
    def find(w):
        while parent[w]!=w:
            parent[w]=parent[parent[w]];w=parent[w]
        return w
    def join(a,b):
        a,b=find(a),find(b);parent[max(a,b)]=min(a,b)
    def groups():
        out={}
        for w,v in wires.items():
            bucket=out.setdefault(find(w),dict(wires=[],labels=[],terminals=[]))
            bucket['wires'].append(w);bucket['terminals'].extend(v['terminals'])
            if v['label'] and v['label'] not in bucket['labels']:bucket['labels'].append(v['label'])
        return out
    for node in nodes.values():
        ws=node['wire_ids']
        for w in ws[1:]:join(ws[0],w)
    strict=groups();labels={}
    for w,v in wires.items():
        if v['label']:join(w,labels.setdefault(v['label'],w))
    candidates=groups()
    sizes=collections.Counter(len(n['wire_ids']) for n in nodes.values())
    return dict(instances=records,wires=wires,nodes=nodes,explicit_groups=strict,
                candidate_groups_same_label=candidates,unassigned=unused,
                counts=dict(instances_linked=len(records),wires=len(wires),assigned_pins=db['pin_count']-len(unused),
                            unassigned_pins=len(unused),labeled_wires=sum(bool(v['label']) for v in wires.values()),
                            labels_distinct=len(labels),nodes_by_degree=dict(sizes),explicit_groups=len(strict),
                            same_label_candidate_groups=len(candidates),bad_endpoint_counts=len(bad),
                            dsn_record_bytes=sum(b-a for a,b in spans),dsn_total_bytes=len(ds)))

def model_references(project):
    """Keep declared references separate from the presence of similarly named files."""
    return [dict(part=str(key), type=tag, reference=ref, status='unresolved_external')
            for key, part in project['sections'].get('cdb', {}).get('parts', {}).items()
            for tag, ref in part['properties'] if tag == 'MODFILE']


def _design_scope(project, files, original_names):
    """Identify the observed root scope and unknown members, not inferred hierarchy."""
    designs=[]
    blocked=collections.Counter()
    for member in project['members']:
        path=member['path']
        if path in ('ROOT.DSN', 'ROOT.CDB'):
            continue
        if path.endswith('.DSN'):
            header = 'isis_signature' if files[path].startswith(SIG) else 'unrecognized'
            reason = 'unresolved_hierarchy' if header == 'isis_signature' else 'unrecognized_dsn_member'
        elif path.endswith('.CDB'):
            header = 'cdb7_single_root_prefix' if files[path].startswith(PRE) else 'unrecognized'
            reason = 'unresolved_hierarchy' if header == 'cdb7_single_root_prefix' else 'unrecognized_cdb_member'
        elif path.endswith('.LIB'):
            header = 'not_verified'
            reason = 'opaque_library_member'
        else:
            continue
        # A path/SHA or even a recognized prefix identifies bytes only. No
        # model or parent instance is assigned by extension, name, or hash.
        designs.append({**member, 'original_path':original_names[path], 'header':header,
                        'status':'preserved_uninterpreted', 'reason':reason})
        blocked[reason]+=1
    refs=model_references(project)
    if refs:
        blocked['unresolved_model_reference']=len(refs)
    root_parsed=not project['issues'] and 'dsn' in project['sections']
    if not root_parsed:
        blocked['root_graph_unavailable']=1
    return dict(scope='root_only' if root_parsed else 'container_only',
                project_integral_ready=False,
                project_integral_status='blocked' if blocked else 'not_verified',
                project_integral_blockers=dict(sorted(blocked.items())),
                design_members=designs, model_references=refs)


def project_scope_summary(scope):
    """Return the gate without member names, paths, or model references."""
    return {key:scope[key] for key in ('scope', 'project_integral_ready',
                                      'project_integral_status', 'project_integral_blockers')}


def parse_project(raw, *, include_scope=False):
    original_names={} if include_scope else None
    files=unzip(raw,original_names=original_names);xml=files.get('PROJECT.XML',b'')
    check(0<len(xml)<=262144 and b'\0' not in xml and b'<!' not in xml,'PROJECT_XML_UNSAFE')
    root=ET.fromstring(xml.decode('utf-8-sig'))
    check(root.tag=='PROJECT' and len(root.findall('TIMESTAMP'))==1,'PROJECT_STRUCTURE')
    version=root.find('TIMESTAMP')
    release=version.get('RELEASE','');filever=version.get('FILEVER','')
    check(all(re.fullmatch(r'\d{1,8}',s) for s in (release,filever)),'PROJECT_VERSION')
    links=[]
    for entry in root.findall('SCRIPTS/STRING'):
        target=safe('SCRIPTS/'+(entry.text or ''));links.append(dict(source='PROJECT.XML',target=target,resolved=target in files))
    rails=[];bindings=[];status=[]
    dat=files.get('SCRIPTS/PWRRAILS.DAT')
    if dat is not None:
        check(len(dat)<=262144,'RAIL_LIMIT')
        block=None
        for line in dat.decode('latin1').splitlines():
            line=line.strip()
            if not line:continue
            if line=='*RAILS' and block is None:block=rails
            elif line=='*BINDINGS' and block is rails:block=bindings
            else:
                check(block is not None and not line.startswith('*') and len(line)<=4096,'RAIL_LAYOUT')
                block.append(line)
        check(block is bindings,'RAIL_LAYOUT')
    else:status.append('PWRRAILS_ABSENT')
    if not all(x['resolved'] for x in links):status.append('PROJECT_SCRIPT_REFERENCE_MISSING')
    if (release,filever)!=('813','830'):status.append('PROJECT_VERSION_UNSUPPORTED')
    out=dict(schema='proteus-v3/1',project_sha256=sha(raw),release=release,filever=filever,links=links,
             rails=rails,bindings=bindings,issues=status,netlist_parity='BLOCKED_NO_INDEPENDENT_NETLIST',
             simulation='NOT_RUN',sections={},counts={'archive_bytes':len(raw),'members':len(files),
             'member_bytes':sum(map(len,files.values()))})
    typed={'PROJECT.XML':'metadata','SCRIPTS/PWRRAILS.DAT':'section_records'}
    if not status:
        try:
            check('ROOT.CDB' in files,'CDB_ABSENT')
            db=out['sections']['cdb']=cdb(files['ROOT.CDB'])
            typed['ROOT.CDB']='objects_and_pins'
            check('ROOT.DSN' in files,'DSN_ABSENT')
            graph=out['sections']['dsn']=dsn(files['ROOT.DSN'],db)
            typed['ROOT.DSN']='partial_explicit_records'
            for item in db['instances'].values():
                if item['part'] is not None:check(item['part'] in db['parts'],'DANGLING_PART')
        except (ValueError,struct.error,IndexError) as e:
            status.append(str(e) if isinstance(e,ValueError) else 'RECORD_TRUNCATED')
    out['members']=[dict(path=k,bytes=len(v),sha256=sha(v),coverage=typed.get(k,'opaque')) for k,v in files.items()]
    out['counts']['opaque_members']=sum(k not in typed for k in files)
    out['graph_status']='BLOCKED' if status else 'PARTIAL_EXPLICIT_TOPOLOGY'
    if include_scope:
        # Diagnostic metadata is separate from the canonical neutral overlay.
        out['design_scope']=_design_scope(out,files,original_names)
    return out

def read_project(path, *, include_scope=False):
    with pathlib.Path(path).open('rb') as stream:
        return parse_project(stream.read(ARCHIVE+1),include_scope=include_scope)

def summary(p):
    row={k:p[k] for k in ('schema','project_sha256','release','filever','counts','issues','graph_status','netlist_parity','simulation')}
    row['structure']={k:v for k,v in p['sections'].get('cdb',{}).items() if k.endswith('_count') or k=='framed_bytes'}
    row['topology']=p['sections'].get('dsn',{}).get('counts',{})
    row['member_coverage']=[{k:v for k,v in x.items() if k in ('coverage','bytes','sha256')} for x in p['members']]
    if 'design_scope' in p:
        row.update(project_scope_summary(p['design_scope']))
    return row

if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('paths',nargs='+')
    ap.add_argument('--detail',action='store_true',help='Output local typed project graph, including component references.')
    args=ap.parse_args();rows=[];failed=False
    for path in args.paths:
        try:
            p=read_project(path,include_scope=True);rows.append(p if args.detail else summary(p));failed|=bool(p['issues'])
        except (ValueError,ET.ParseError,zipfile.BadZipFile,struct.error,EOFError,OSError) as e:
            failed=True;rows.append(dict(graph_status='BLOCKED',error=type(e).__name__,reason=str(e) if type(e) is ValueError else 'INVALID_INPUT'))
    print(json.dumps(rows,indent=2,ensure_ascii=True))
    raise SystemExit(2 if failed else 0)

