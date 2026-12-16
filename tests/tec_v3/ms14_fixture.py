"""Gold fixture: a minimal *synthetic* project in a genuine two-block DCL envelope.
Not a general MS14 exporter. No authentic file content is copied into this test.
"""
from pathlib import Path
import struct
import xml.etree.ElementTree as E


def _pack_literals(payload):
    result = bytearray(b"\x00\x04")
    queue = count = 0
    def append(value, width):
        nonlocal queue, count
        queue |= value << count
        count += width
        while count >= 8:
            result.append(queue & 255)
            queue >>= 8
            count -= 8
    for byte in payload:
        append(byte << 1, 9)
    append(0xff01, 16)
    if count:
        result.append(queue & 255)
    return result


def envelope(xml):
    body = b"MSMCompressedElectronicsWorkbenchXML" + struct.pack("<II", len(xml), 0)
    for block in (xml[:len(xml)//2], xml[len(xml)//2:]):
        stored = _pack_literals(block)
        body += struct.pack("<II", len(block), len(stored)) + stored
    return body


def divider(r2="2k", voltage="5V", *, break_edge=False, extra=False,
            second_terminal=103, supply="VCC"):
    root = E.Element("MSMElectronicsWorkbench")
    project = E.SubElement(root, "Project")
    def item(i):
        return E.SubElement(project, "Item", CiID=str(i))
    def link(parent, target):
        E.SubElement(parent, "Item", CiID=str(target))
    def part(i, family, name, params, ports):
        c = E.SubElement(item(i), "CiComponent", Circuit="7", LocalName="&ASCprivate-label-do-not-export")
        labels = E.SubElement(E.SubElement(c, "CiaCollString"), "strings")
        for label in (family,name):
            E.SubElement(labels,"Item",Value="&ASC"+label)
        pp = E.SubElement(c, "parameters")
        for val in params:
            E.SubElement(pp, "Item", Value="&ASC"+val)
        pins = E.SubElement(c, "Ports")
        for j in ports:
            link(pins, j)
    part(1,"RESISTOR","RESISTOR_VIRTUAL",["unused","1k"],[11,12])
    part(2,"RESISTOR","RESISTOR_VIRTUAL",["unused",r2],[21,22])
    part(3,"POWER_SOURCES",supply,[voltage],[31])
    part(4,"POWER_SOURCES","GROUND",[],[41])
    if extra:
        part(5,"OTHER","UNKNOWN",[],[])
    conns = {11:101, 12:102, 21:102, 22:second_terminal, 31:101, 41:103}
    for idx, target in conns.items():
        pin = E.SubElement(item(idx), "CiPort", Component=str(idx//10), LocalName=str(idx%10))
        link(E.SubElement(pin,"Nodes"), target)
    for idx, name in ((101,"vin"),(102,"vout"),(103,"0")):
        n = E.SubElement(item(idx), "CiNode", Circuit="7", LocalName="&ASC"+name)
        pp = E.SubElement(n,"Ports")
        for j, target in conns.items():
            if target == idx and not (break_edge and j==22):
                link(pp,j)
    return envelope(E.tostring(root, encoding="utf-8"))


if __name__ == "__main__":
    path = Path(__file__).with_name("fixtures") / "ms14_divider.ms14"
    with path.open("xb") as out:
        out.write(divider())
