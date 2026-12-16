"""Shared local entry point for TEC v3 project and instrument exchange."""
import argparse
import csv
import hashlib
import io
import json
from pathlib import Path

from evidence_matrix import dump_new, read_json
from inspect_corpus import DOMAINS, EXTENDED_DOMAINS, inspect as inspect_corpus

ROUTES = {
    "fritzing": "read-only Fritzing part metadata, connector and SVG reference inventory",
    "corpus": "inventory and native circuit/control/digital/geometry/document adapters",
    "trace": "VCD digital states and CSV/TSV analog voltage captures",
    "mesh": "OBJ, STL and selected GLB geometry adapters",
    "slx-trace": "export an existing Simulink simulation as a declared-unit capture",
    "release": "check the built artifacts and recorded evidence in the same checkout",
    "plan": "query and verify the cumulative 27-section master catalog",
    "bom": "consultar las listas EL2110 y EL3307 y contrastar con inventarios locales",
    "model": "evaluate a declared, generic didactic model with explicit units",
}


def read_bounded(path, limit):
    if not path.is_file():
        raise ValueError("source must be a regular file")
    with path.open("rb") as f:
        data=f.read(limit+1)
    if len(data)>limit:
        raise ValueError("source exceeds exchange byte budget")
    return data


def trace_action(source, destination=None):
    data=read_bounded(source,16*1024*1024)
    ext=source.suffix.casefold()
    header=data.removeprefix(b"\xef\xbb\xbf").split(b"\n",1)[0].rstrip(b"\r")
    if ext==".vcd" or (ext==".csv" and header.startswith(b"# tec.vcd-states/1 ")):
        import vcd_states
        kind="digital-four-state"
        model=vcd_states.parse(data) if ext==".vcd" else vcd_states.parse_csv(data)
        result=vcd_states.measure(model)
        if destination is not None:
            if destination.suffix.casefold()!=".csv":
                raise ValueError("digital state tables use .csv")
            normalized=vcd_states.export_csv(model)
            restored=vcd_states.parse_csv(normalized)
            if vcd_states.measure(restored)!=result or vcd_states.export_csv(restored)!=normalized:
                raise ValueError("digital table changed during round-trip")
    elif ext in {".csv",".tsv"} and header.startswith(b"# tec.slx-trace/1 "):
        if len(header)>512:
            raise ValueError("SLX trace header exceeds budget")
        from slx_capture import MARKER, read_trace
        tag=json.loads(header[len(MARKER):])
        if not isinstance(tag,dict) or not isinstance(tag.get("channel"),str):
            raise ValueError("invalid SLX trace header")
        srcdel="\t" if ext==".tsv" else ","
        model=read_trace(data,channel=tag["channel"],delimiter=srcdel)
        kind="slx-declared-unit"
        result={k:v for k,v in model.items() if k not in {"time_s","samples"}}
        result.update(sample_count=len(model["samples"]),
                      start_s=model["time_s"][0],stop_s=model["time_s"][-1])
        if destination is not None:
            out=destination.suffix.casefold()
            if out not in {".csv",".tsv"}:
                raise ValueError("SLX traces normalize only to .csv or .tsv")
            dstdel="\t" if out==".tsv" else ","
            stream=io.StringIO(newline="")
            stream.write(header.decode("utf-8")+"\n")
            rows=csv.reader(data.decode("utf-8-sig").splitlines()[1:],delimiter=srcdel,strict=True)
            csv.writer(stream,delimiter=dstdel,lineterminator="\n").writerows(rows)
            normalized=stream.getvalue().encode("utf-8")
            restored=read_trace(normalized,channel=model["channel"],delimiter=dstdel)
            if any(restored[k]!=model[k] for k in ("channel","unit","time_s","samples")):
                raise ValueError("SLX trace changed during round-trip")
    elif ext in {".csv",".tsv"}:
        from capture_csv import parse, measure, export_csv
        kind="analog-voltage"
        model=parse(data,"\t" if ext==".tsv" else ",")
        result=measure(model)
        result["screen_zeros_may_be_padding"]=model["tec_display_zeros_may_be_padding"]
        if destination is not None:
            out=destination.suffix.casefold()
            if out not in {".csv",".tsv"}:
                raise ValueError("normalized voltage captures use .csv or .tsv")
            normalized=export_csv(model,"\t" if out==".tsv" else ",")
    else:
        raise ValueError("trace supports .vcd, .csv or .tsv")
    if destination is not None:
        with destination.open("xb") as f:
            f.write(normalized)
        result["export_sha256"]=hashlib.sha256(normalized).hexdigest()
    return {"schema":"tec.lab-exchange.trace/1","kind":kind,"summary":result,
            "source_sha256":hashlib.sha256(data).hexdigest()}


def mesh_action(source,destination,source_unit,target_unit,source_up=None,surface_id=None):
    if destination.suffix.casefold()==".glb":
        if source_up is None or target_unit not in {None,"m"}:
            raise ValueError("GLB needs explicit --source-up; target unit is metres")
        from mesh_glb import export_glb
        return export_glb(source,destination,source_unit=source_unit,
                          source_up=source_up,surface_id=surface_id)
    if not target_unit or source_up is not None or surface_id is not None:
        raise ValueError("OBJ/STL needs --target-unit; orientation and surface options are GLB-only")
    from obj_stl import convert
    return convert(source,destination,source_unit=source_unit,target_unit=target_unit)


def slx_trace_action(source,destination,unit,channel,model_sha256):
    from slx_capture import export_trace, compare_capture
    if source.suffix.casefold() != ".json":
        raise ValueError("SLX traces require completed simulation JSON")
    payload,source_hash=read_json(source)
    ext=destination.suffix.casefold()
    if ext not in {".csv",".tsv"}:
        raise ValueError("SLX traces export only to .csv or .tsv")
    delimiter="\t" if ext==".tsv" else ","
    data=export_trace(payload,unit=unit,channel=channel,
                      model_sha256=model_sha256,delimiter=delimiter)
    check=compare_capture(payload,data,unit=unit,channel=channel,delimiter=delimiter)
    with destination.open("xb") as f:
        f.write(data)
    return {"schema":"tec.lab-exchange.slx-trace/1","comparison":check,
            "source_sha256":source_hash,
            "export_sha256":hashlib.sha256(data).hexdigest()}


def release_action(root,round_number):
    from verify_release_evidence import verify
    return verify(root,round_number=round_number)


def model_action(domain, source):
    request,_=read_json(source)
    if not isinstance(request,dict):
        raise ValueError("model request must be a JSON object")
    if domain=="electronics":
        from electronics_models import evaluate
    elif domain=="workbench":
        from workbench_measurements import evaluate
    elif domain=="systems":
        from education_systems import evaluate
    elif domain=="materials":
        from material_properties import evaluate
    elif domain=="tcad":
        from devsim_adapter import evaluate
    elif domain=="embedded":
        from renode_adapter import evaluate
    elif domain=="dsp":
        from fftw_adapter import evaluate
    elif domain=="hdl":
        from verilator_adapter import evaluate
    elif domain=="avr":
        from simavr_adapter import evaluate
    elif domain=="protocol":
        from sigrok_adapter import evaluate
    elif domain=="em":
        from openems_adapter import evaluate
    elif domain=="modelica":
        from modelica_adapter import evaluate
    elif domain=="xyce":
        from xyce_adapter import evaluate
    else:
        raise ValueError("unknown model domain")
    result=evaluate(request)
    if not isinstance(result,dict):
        raise ValueError("model must return a JSON object")
    return {"schema":"tec.lab-exchange.model/1","domain":domain,"ok":result.get("ok",True),
            "scope":"didactic; not device, instrument or vendor parity","result":result}


def main(argv=None):
    ap=argparse.ArgumentParser(description=__doc__)
    sp=ap.add_subparsers(dest="command",required=True)
    sp.add_parser("catalog")
    fritzing=sp.add_parser("fritzing")
    fritzing.add_argument("--root",type=Path)
    fritzing.add_argument("--query",default="")
    fritzing.add_argument("--part",help="exact catalog-relative path, e.g. core/resistor.fzp")
    fritzing.add_argument("--limit",type=int)
    fritzing.add_argument("--report",type=Path)
    plan=sp.add_parser("plan")
    plan.add_argument("--section",type=int,choices=range(1,28))
    plan.add_argument("--query")
    plan.add_argument("--course",help="consultar relaciones catálogo–curso, p. ej. EL2110")
    plan.add_argument("--details",action="store_true")
    plan.add_argument("--require-complete",action="store_true")
    plan.add_argument("--report",type=Path)
    bom=sp.add_parser("bom",help="materiales TEC sin importar contenido privado")
    bom.add_argument("--course",help="EL2110 o EL3307")
    bom.add_argument("--practice",type=int,choices=range(1,11))
    bom.add_argument("--figure",choices=("1","2","2a","2b"))
    bom_filter=bom.add_mutually_exclusive_group()
    bom_filter.add_argument("--part",help="referencia literal sin sustituciones")
    bom_filter.add_argument("--query",help="texto de la lista o identificador de término")
    bom.add_argument("--inventory",type=Path,help="carpeta con coincidencias_archivo.jsonl y MS14 opcional")
    bom.add_argument("--verify-sources",action="store_true",help="verificar huellas de fuentes privadas locales")
    bom.add_argument("--details",action="store_true")
    bom.add_argument("--require-complete",action="store_true")
    bom.add_argument("--report",type=Path)
    model=sp.add_parser("model")
    model.add_argument("domain",choices=("electronics","workbench","systems","materials","tcad","embedded","dsp","hdl","avr","protocol","em","modelica","xyce"))
    model.add_argument("source",type=Path)
    model.add_argument("--report",type=Path)
    kor=sp.add_parser("corpus")
    kor.add_argument("root",type=Path)
    pick=kor.add_mutually_exclusive_group()
    pick.add_argument("--domain",action="append",choices=EXTENDED_DOMAINS)
    pick.add_argument("--all-domains",action="store_true")
    kor.add_argument("--sevenzip",type=Path)
    kor.add_argument("--report",type=Path,required=True)
    tr=sp.add_parser("trace")
    tr.add_argument("source",type=Path)
    tr.add_argument("--normalize",type=Path)
    tr.add_argument("--report",type=Path)
    me=sp.add_parser("mesh")
    me.add_argument("source",type=Path)
    me.add_argument("destination",type=Path)
    me.add_argument("--source-unit",required=True)
    me.add_argument("--target-unit")
    me.add_argument("--source-up",choices=("Y","Z"))
    me.add_argument("--surface-id")
    me.add_argument("--report",type=Path)
    slx=sp.add_parser("slx-trace")
    slx.add_argument("source",type=Path)
    slx.add_argument("destination",type=Path)
    slx.add_argument("--unit",required=True)
    slx.add_argument("--channel",default="primary")
    slx.add_argument("--model-sha256")
    slx.add_argument("--report",type=Path)
    re=sp.add_parser("release")
    re.add_argument("root",type=Path)
    re.add_argument("--round",type=int)
    re.add_argument("--report",type=Path)
    a=ap.parse_args(argv)
    try:
        dest=getattr(a,"report",None)
        if dest is not None and dest.exists():
            raise ValueError("report must be a new file")
        if a.command=="catalog":
            result={"schema":"tec.lab-exchange/1","actions":ROUTES,"corpus_domains":EXTENDED_DOMAINS}
        elif a.command=="fritzing":
            from fritzing_adapter import inventory, read_part
            if a.limit is not None and a.limit < 0:
                raise ValueError("limit must be nonnegative")
            if a.part is not None and (a.query or a.limit is not None):
                raise ValueError("--part cannot be combined with --query or --limit")
            result=read_part(a.part,a.root) if a.part is not None else inventory(a.root,a.query,a.limit)
        elif a.command=="plan":
            from catalog_expansion import course_report, load, report
            if a.course is not None:
                if a.section is not None or a.query or a.require_complete:
                    raise ValueError("--course no se combina con filtros de cobertura")
                result=course_report(a.course, with_examples=a.details)
            else:
                result=report(load(),section=a.section,query=a.query,details=a.details,
                              require_complete=a.require_complete)
        elif a.command=="bom":
            from tec_bom import report
            result=report(course=a.course,practice=a.practice,figure=a.figure,part=a.part,query=a.query,
                          inventory=a.inventory,details=a.details,verify_sources=a.verify_sources,
                          require_complete=a.require_complete)
        elif a.command=="model":
            result=model_action(a.domain,a.source)
        elif a.command=="corpus":
            root=a.root.resolve(strict=True)
            if dest.resolve().is_relative_to(root):
                raise ValueError("corpus report must stay outside the collection")
            result=inspect_corpus(root,EXTENDED_DOMAINS if a.all_domains else (a.domain or DOMAINS),a.sevenzip)
        elif a.command=="trace":
            if dest is not None and a.normalize is not None and dest.resolve()==a.normalize.resolve():
                raise ValueError("report and capture output must differ")
            result=trace_action(a.source,a.normalize)
        elif a.command in {"mesh","slx-trace"}:
            if dest is not None and dest.resolve()==a.destination.resolve():
                raise ValueError("report and output must differ")
            if a.command=="mesh":
                result=mesh_action(a.source,a.destination,a.source_unit,a.target_unit,a.source_up,a.surface_id)
            else:
                result=slx_trace_action(a.source,a.destination,a.unit,a.channel,a.model_sha256)
        else:
            result=release_action(a.root,a.round)
        if dest is not None:
            dump_new(dest,result)
            print(json.dumps({"action":a.command,"written":True}))
        else:
            print(json.dumps(result,ensure_ascii=False,allow_nan=False))
        return 0 if result.get("ok",True) else 1
    except (OSError,ValueError,RuntimeError,OverflowError) as e:
        ap.error(str(e))


if __name__=="__main__":
    raise SystemExit(main())
