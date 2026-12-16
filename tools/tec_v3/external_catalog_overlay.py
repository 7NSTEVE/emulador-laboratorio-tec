"""Create read-only provenance overlay for Fritzing against the native TEC catalog.

Candidate families are not exact part substitutions. Only two symmetric passive
pin maps are asserted; other mappings remain explicitly unresolved.
"""
import json, hashlib
from pathlib import Path

ROOT=Path(__file__).resolve().parents[2]
MAPPINGS={
 "ResistorModuleID":("res_metal_film_param",{"connector0":"1","connector1":"2"},"generic resistive family; package/value not certified"),
 "100milCeramicCapacitorModuleID":("cap_ceramic_film_mica",{"connector0":"1","connector1":"2"},"generic ceramic family; package/value not certified"),
 "3254CBFC44diode":("diode_1n4004_rectifier",{},"1N4001 versus 1N4004: family reference only, not electrical equivalence"),
 "arduino_Uno_Rev3(fix)":("mcu_arduino_uno_atmega328p",{},"duplicate headers and graphical refs need explicit mapping"),
 "BreadboardModuleID":("conn_breadboard_cables_probes",{},"840-contact Fritzing board differs from the TEC 1660-contact board"),
}
def build(inventory, native):
    rows=inventory["parts"]
    ids={x["id"]:x for x in native["entries"]}
    index=[]
    for p in rows:
        views=p["views"]; pins=p["connectors"]
        missing=sum(not pin["svg_id_found"] for c in pins for vv in c["views"].values() for pin in vv)
        bad_buses=sum(len(b["unresolved_members"]) for b in p["buses"])
        m=MAPPINGS.get(p["module_id"])
        item={"module_id":p["module_id"],"title":p["title"],"source":p["source"],"source_sha256":p["source_sha256"],
              "connector_count":len(pins),"bus_count":len(p["buses"]),"missing_svg_pin_refs":missing,
              "unresolved_view_count":sum(not v["asset"]["resolved"] for v in views.values()),
              "unresolved_bus_members":bad_buses,"duplicate_connector_ids":p["duplicate_connector_ids"],
              "spice_template_count":len(p.get("spice_templates",[])),
              "placement_enabled":False,"simulation_verified":False,"photorealistic_3d":False}
        if m:
            ident,pinmap,note=m
            assert ident in ids
            assert set(pinmap)<=set(c["id"] for c in pins)
            assert set(pinmap.values())<=set(ids[ident]["pinout"])
            item["native_family_candidate"]={"id":ident,"pin_map":pinmap,"note":note,"exact_device_equivalence":False}
        index.append(item)
    assert len({x["module_id"] for x in index})==len(index)
    return {"schema":"tec.external-fritzing-index/1","expected_revision":inventory["expected_revision"],
            "scope":"metadata and explicit family candidates; never auto-place or auto-simulate",
            "count":len(index),"mapped_family_candidates":sum("native_family_candidate" in x for x in index),"entries":index}

def main():
    src=ROOT/"evidencias/fritzing_parts_27535f2f/inventory.json"
    dest=ROOT/"data/catalog/external_fritzing_index.json"
    raw=src.read_bytes()
    native=ROOT/"data/catalog/master_catalog_v4.json"
    report=build(json.loads(raw),json.loads(native.read_text(encoding="utf-8-sig")))
    report["inventory_sha256"]=hashlib.sha256(raw).hexdigest()
    report["native_catalog_sha256"]=hashlib.sha256(native.read_bytes()).hexdigest()
    with dest.open("x",encoding="utf-8") as f:json.dump(report,f,ensure_ascii=False,separators=(",",":"))
    print(report["count"],report["mapped_family_candidates"],dest)
if __name__=="__main__":main()

