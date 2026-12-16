#include "ms14_importer.h"
#include "compressed_detail.h"
#include "pkware_blast.h"
#include "xml_pull.h"
#include "curriculum/json_text.h"
#include "curriculum/sha256.h"
#include "schematics/kicad_exporter.h"
#include <charconv>
#include <cmath>
#include <set>

namespace lab::importers {
using std::string;
using std::string_view;

std::optional<double> parseSI(string_view token) {
    constexpr string_view spaces=" \t\r\n";
    const auto at=token.find_first_not_of(spaces);
    if (at==token.npos) return {};
    token=token.substr(at,token.find_last_not_of(spaces)-at+1);
    if (token.starts_with('+')) token.remove_prefix(1);
    double value{};
    const auto result=std::from_chars(token.data(),token.data()+token.size(),value);
    if (result.ec!=std::errc{} || !std::isfinite(value)) return {};
    token.remove_prefix(static_cast<std::size_t>(result.ptr-token.data()));
    while (token.starts_with(' ')) token.remove_prefix(1);
    for (const string_view unit:{"Ohm","ohm","Ω","F","H","V","A","Hz"}) {
        if (token.ends_with(unit)) { token.remove_suffix(unit.size()); break; }
    }
    static const std::map<string_view,double> factors={
        {"",1},{"f",1e-15},{"p",1e-12},{"n",1e-9},{"u",1e-6},{"µ",1e-6},{"μ",1e-6},
        {"m",1e-3},{"k",1e3},{"K",1e3},{"M",1e6},{"meg",1e6},{"Meg",1e6},{"MEG",1e6},
        {"G",1e9},{"T",1e12}};
    auto it=factors.find(token);
    if (it==factors.end() || !std::isfinite(value*it->second)) return {};
    return value*it->second;
}

namespace {
using detail::check;
string clean(string s) {
    check(s.size()<=4096,"MS14 metadata too long");
    if (s.starts_with("&ASC") || s.starts_with("&UNI")) s.erase(0,4);
    // Common Multisim escaped UCS-2 values in scale/display strings.
    for (const auto& [encoded,utf8]:{std::pair{"_uc103a9","Ω"},std::pair{"_uc100b5","µ"},
                                   std::pair{"_uc103bc","μ"}}) {
        for (auto p=s.find(encoded);p!=s.npos;p=s.find(encoded,p+1)) s.replace(p,8,utf8);
    }
    return s;
}
void validateId(const string& id) {
    check(!id.empty() && id.size()<=24 && id.find_first_not_of("0123456789")==id.npos,
          "Missing or invalid CiID");
}
struct Position {
    std::optional<double> x,y;
    string value;
};
struct Frame { string name,id; };
void parseProject(string& xml, ImportReport& r) {
    // One TEC file includes a C string terminator at the end of the encoded
    // RTF description. Accept only this exact case, never embedded NUL in data.
    const auto nul=xml.find('\0');
    if (nul!=xml.npos) {
        const auto open=xml.rfind('<',nul);
        check(open!=xml.npos && xml.compare(open,26,"<DescBytes BaseSixtyFour=\"")==0 &&
              xml.find('"',open+26)==nul+1 && xml.compare(nul+1,3,"\"/>")==0,
              "Unexpected NUL in project");
        xml.erase(nul,1);
        r.warnings.emplace_back("Terminador NUL de DescBytes normalizado solo en memoria.");
    }
    std::map<string,Position> positions;
    std::map<string,string> models;
    std::vector<Frame> stack;
    MsComponent* component=nullptr;
    MsNode* node=nullptr;
    MsPin* port=nullptr;
    Position* symbol=nullptr;
    unsigned stringFields=0;
    bool project=false;
    XmlPull reader(xml);
    XmlTag t;
    auto end=[&](const string& name) {
        if (name=="CiComponent") component=nullptr;
        else if (name=="CiNode") node=nullptr;
        else if (name=="CiPort") port=nullptr;
        else if (name=="CIITSymbolComp") symbol=nullptr;
    };
    while (reader.next(t)) {
        if (t.closing) {
            end(t.name);
            stack.pop_back();
            continue;
        }
        const string_view parent=stack.empty() ? string_view{} : string_view(stack.back().name);
        if (stack.empty()) check(t.name=="MSMElectronicsWorkbench","Wrong MS14 XML root");
        if (t.name=="Project" && parent=="MSMElectronicsWorkbench") project=true;
        auto id=t.attr("CiID");
        if (t.name=="CiComponent" || t.name=="CiNode" || t.name=="CiPort" || t.name=="CiModel") {
            check(!component && !node && !port && parent=="Item","Unexpected circuit object");
            const auto& key=stack.back().id;
            validateId(key);
            const auto label=clean(t.attr("LocalName"));
            if (t.name=="CiComponent") {
                check(r.components.size()<32768 && !r.components.contains(key),"Invalid component table");
                component=&r.components[key];
                component->id=key;
                component->ref=label;
                component->circuit=t.attr("Circuit");
                component->model=t.attr("Model");
                stringFields=0;
            } else if (t.name=="CiNode") {
                check(r.nodes.size()<131072 && !r.nodes.contains(key),"Invalid node table");
                node=&r.nodes[key];
                node->id=key;
                node->name=label;
                node->circuit=t.attr("Circuit");
            } else if (t.name=="CiPort") {
                check(r.pins.size()<262144 && !r.pins.contains(key),"Invalid port table");
                port=&r.pins[key];
                port->id=key;
                port->name=label;
                port->component=t.attr("Component");
            } else models.emplace(key,label);
        } else if (t.name=="CIITSymbolComp") {
            const auto key=t.attr("CiComponent");
            if (!key.empty()) {
                validateId(key);
                symbol=&positions[key];
                symbol->x=parseSI(t.attr("Transformer-M20"));
                symbol->y=parseSI(t.attr("Transformer-M21"));
            }
        } else if (symbol && t.name=="CIITSymTextCompValue") {
            symbol->value=clean(t.attr("Output"));
        } else if (t.name=="Item") {
            if (parent=="Ports" && !id.empty()) {
                validateId(id);
                if (component) component->ports.push_back(id);
                if (node) node->ports.push_back(id);
            } else if (parent=="Nodes" && port && !id.empty()) {
                validateId(id);
                port->nodes.push_back(id);
            } else if (component && parent=="strings" && stack.size()>=2 && stack[stack.size()-2].name=="CiaCollString" && stringFields<2) {
                auto value=clean(t.attr("Value"));
                if (!stringFields++) component->family=value;
                else component->part=value;
            } else if (component && parent=="parameters" && component->parameters.size()<16) {
                component->parameters.push_back(clean(t.attr("Value")));
            }
        }
        if (t.selfClosing) end(t.name);
        else stack.push_back({std::move(t.name),std::move(id)});
    }
    check(project,"Missing MS14 project");
    std::size_t absent=0;
    for (auto& [key,c]:r.components) {
        if (auto it=positions.find(key);it!=positions.end()) {
            c.x=it->second.x;
            c.y=it->second.y;
            c.displayValue=it->second.value;
        } else ++absent;
        if (auto it=models.find(c.model);it!=models.end()) c.model=it->second;
        const bool passive=c.family=="RESISTOR" || c.family=="CAPACITOR" || c.family=="INDUCTOR";
        const std::size_t index=passive ? 1 : 0;
        if (index<c.parameters.size()) c.valueSI=parseSI(c.parameters[index]);
        if ((!c.valueSI || *c.valueSI<=0) && c.part=="RESISTOR_VIRTUAL" && c.parameters.size()>5) {
            if (auto v=parseSI(c.parameters[5]); v && *v>0) c.valueSI=v;
        }
        if (!c.valueSI || (passive && *c.valueSI<=0)) {
            if (auto dv=parseSI(c.displayValue); dv && (!passive || *dv>0)) c.valueSI=dv;
        }
    }
    if (absent) r.warnings.push_back("Sin símbolo gráfico propio: "+std::to_string(absent));
    if (r.components.empty()) r.warnings.emplace_back("Proyecto sin registros CiComponent; no hay circuito que traducir.");
}

struct Layout {
    ImportReport& report;
    std::map<string,string> tails; // next free hole on the same clip
    std::map<string,string> verifiedNodeByPort;
    std::set<string> verifiedOpenPorts;
    std::set<string> gateDrivers;
    bool psuUsed=false,diodeModel=false,bjtModel=false;
    std::size_t openPins=0,invalidLinks=0,unmappedSections=0;

    explicit Layout(ImportReport& result):report(result) {
        report.bench.psu.on=false;
        report.bench.gen.on=false;
        report.bench.genPower=false;
        report.spice="* Subconjunto MS14. Revisar componentes no soportados antes de simular.\n";
    }
    void wire(const string& a,const string& b) {
        auto& wires=report.bench.wires;
        wires.push_back({"MW"+std::to_string(wires.size()+1),a,b,3});
    }
    void bind(const string& net,const string& incoming,const string& outgoing) {
        auto& tail=tails[net];
        if (!tail.empty()) wire(tail,incoming);
        tail=outgoing;
    }
    // Each two-terminal body occupies a row across a centre channel. No shared
    // holes: outer columns 0/9 and 1/8 are the incoming and outgoing jumpers.
    bool place(const string& kind,const MsComponent& c,const string& a,const string& b,double value) {
        auto& comps=report.bench.comps;
        if (comps.size()>=126) return false;
        const auto row=comps.size()%63;
        const auto base=comps.size()<63 ? 0 : 10;
        auto h=[&](int col){ return "H:"+std::to_string(col+base)+":"+std::to_string(row); };
        BenchComp part;
        part.id=kind+c.id;
        part.tag=c.ref;
        part.kind=kind;
        part.nominal=part.actual=value;
        part.tolPct=0;
        part.esr=0;
        part.a=h(4);
        part.b=h(5);
        bind(a,h(0),h(1));
        bind(b,h(9),h(8));
        comps.push_back(std::move(part));
        return true;
    }
    void nets() {
        struct Incidence {
            std::size_t owners{}, nodeReferences{};
            string firstNode;
        };
        std::map<string,Incidence> incidence;
        for (const auto& [_,c]:report.components)
            for (const auto& port:c.ports) ++incidence[port].owners;
        for (auto& [id,n]:report.nodes) {
            // Numeric and unnamed nets retain their CiID, not their display text.
            n.net="N"+id;
            if (n.name=="0") n.net="0";
            else if (n.name=="VCC" || n.name=="VSS" || n.name=="VDD") {
                validateId(n.circuit);
                n.net=n.name+"_"+n.circuit;
            }
            for (const auto& p:n.ports) {
                auto& claim=incidence[p];
                if (claim.nodeReferences++==0) claim.firstNode=id;
            }
        }
        for (const auto& [id,p]:report.pins) {
            const auto it=incidence.find(id);
            if (it!=incidence.end() && it->second.owners==1) {
                const auto& claim=it->second;
                if (p.nodes.empty() && claim.nodeReferences==0) {
                    ++openPins;
                    verifiedOpenPorts.insert(id);
                    continue;
                }
                if (p.nodes.size()==1 && claim.nodeReferences==1 && p.nodes.front()==claim.firstNode) {
                    verifiedNodeByPort.emplace(id,claim.firstNode);
                    continue;
                }
            }
            ++invalidLinks;
        }
        for (const auto& [port,_]:incidence)
            if (!report.pins.contains(port)) ++invalidLinks;
        for (const auto& [id,c]:report.components) {
            if ((c.part!="GROUND" && c.part!="GROUND_REF1") || c.ports.size()!=1) continue;
            const auto it=report.pins.find(c.ports.front());
            const auto node=verifiedNodeByPort.find(c.ports.front());
            if (it!=report.pins.end() && it->second.component==id && node!=verifiedNodeByPort.end()) {
                report.nodes.at(node->second).net="0";
            }
        }
        report.digital.drive("0",digital::Logic::Zero,0);
    }

    using Ports=std::map<string,string>;
    bool gates(MsComponent& c,const Ports& pins) {
        digital::Gate gate{};
        if (c.part.starts_with("74LS00") || c.part.starts_with("74HC00")) gate=digital::Gate::Nand;
        else if (c.part.starts_with("74LS02") || c.part.starts_with("74HC02")) gate=digital::Gate::Nor;
        else if (c.part.starts_with("74LS08") || c.part.starts_with("74HC08")) gate=digital::Gate::And;
        else if (c.part.starts_with("74LS32") || c.part.starts_with("74HC32")) gate=digital::Gate::Or;
        else if (c.part.starts_with("74LS04") || c.part.starts_with("74LS14") || c.part.starts_with("74HC04")) gate=digital::Gate::Not;
        else if (c.part.starts_with("74LS86") || c.part.starts_with("74HC86")) gate=digital::Gate::Xor;
        else if (c.part.starts_with("74LS266")) gate=digital::Gate::Xnor;
        else return false;
        unsigned added=0,skipped=0;
        for (const auto& [name,out]:pins) {
            if (!name.ends_with('Y')) continue;
            const auto base=name.substr(0,name.size()-1);
            auto a=pins.find(base+"A"), b=pins.find(base+"B");
            if (a==pins.end() || (gate!=digital::Gate::Not && b==pins.end()) ||
                out=="0" || !gateDrivers.insert(out).second) {
                ++skipped;
                continue;
            }
            digital::DigitalCircuit::Names inputs{a->second};
            if (gate!=digital::Gate::Not) inputs.push_back(b->second);
            report.digital.addGate(out,gate,inputs);
            ++added;
        }
        report.gateCount+=added;
        unmappedSections+=skipped;
        if (!added) {
            c.mapping = "Sección digital incompleta (faltan entradas o salida)";
            return false;
        }
        c.mapping="DigitalCircuit: "+std::to_string(added)+" secciones";
        if (skipped) c.mapping+="; no conectables: "+std::to_string(skipped);
        return true;
    }
    bool msiDigital(MsComponent& c,const Ports& pins) {
        auto has = [&](const string& k) { return pins.contains(k); };
        auto get = [&](const string& k) -> string {
            auto it = pins.find(k);
            return it == pins.end() ? string("0") : it->second;
        };
        auto addFullAdder = [&](const string& tag, const string& a, const string& b, const string& cin,
                                const string& sumOut, const string& coutNet) -> bool {
            if (sumOut == "0" || !gateDrivers.insert(sumOut).second) return false;
            const string x1 = tag + "_x1", g1 = tag + "_g1", g2 = tag + "_g2";
            report.digital.addGate(x1, digital::Gate::Xor, {a, b});
            report.digital.addGate(sumOut, digital::Gate::Xor, {x1, cin});
            report.digital.addGate(g1, digital::Gate::And, {a, b});
            report.digital.addGate(g2, digital::Gate::And, {x1, cin});
            if (!coutNet.empty() && coutNet != "0" && gateDrivers.insert(coutNet).second) {
                report.digital.addGate(coutNet, digital::Gate::Or, {g1, g2});
            }
            return true;
        };
        if (c.part.starts_with("7482")) {
            if (!has("A1") || !has("B1") || !has("A2") || !has("B2") || !has("S1") || !has("S2")) {
                c.mapping = "Sección digital incompleta (7482 sin A1/B1/A2/B2/S1/S2)";
                return false;
            }
            const string c0 = has("C0") ? get("C0") : string("0");
            const string c1 = "FA_" + c.id + "_C1";
            const string c2 = has("C2") ? get("C2") : string{};
            bool ok1 = addFullAdder("FA1_" + c.id, get("A1"), get("B1"), c0, get("S1"), c1);
            bool ok2 = addFullAdder("FA2_" + c.id, get("A2"), get("B2"), c1, get("S2"), c2);
            if (!ok1 && !ok2) return false;
            report.gateCount += 2;
            c.mapping = "DigitalCircuit: sumador 2 bits 7482";
            return true;
        }
        if (c.part.starts_with("74LS83") || c.part.starts_with("74LS283")) {
            if (!has("A1") || !has("B1") || !has("S1")) return false;
            string carry = has("C0") ? get("C0") : string("0");
            unsigned bits = 0;
            for (int b = 1; b <= 4; ++b) {
                const string bs = std::to_string(b);
                if (!has("A" + bs) || !has("B" + bs) || !has("S" + bs)) break;
                const string nextC = (b == 4) ? (has("C4") ? get("C4") : string{}) : ("FA_" + c.id + "_C" + bs);
                if (addFullAdder("FA" + bs + "_" + c.id, get("A" + bs), get("B" + bs), carry, get("S" + bs), nextC)) ++bits;
                carry = nextC.empty() ? string("0") : nextC;
            }
            if (!bits) return false;
            report.gateCount += bits;
            c.mapping = "DigitalCircuit: sumador 4 bits 74LS83";
            return true;
        }
        if (c.part.starts_with("74LS157")) {
            if (!has("~A/B")) return false;
            const string sel = get("~A/B");
            const string nSel = "M157_" + c.id + "_NS";
            report.digital.addGate(nSel, digital::Gate::Not, {sel});
            unsigned added = 0;
            for (int ch = 1; ch <= 4; ++ch) {
                const string cs = std::to_string(ch);
                if (!has(cs + "A") || !has(cs + "B") || !has(cs + "Y")) continue;
                const string y = get(cs + "Y");
                if (y == "0" || !gateDrivers.insert(y).second) continue;
                const string tA = "M157_" + c.id + "_" + cs + "A";
                const string tB = "M157_" + c.id + "_" + cs + "B";
                report.digital.addGate(tA, digital::Gate::And, {get(cs + "A"), nSel});
                report.digital.addGate(tB, digital::Gate::And, {get(cs + "B"), sel});
                report.digital.addGate(y, digital::Gate::Or, {tA, tB});
                ++added;
            }
            if (!added) return false;
            report.gateCount += added;
            c.mapping = "DigitalCircuit: MUX 2:1 cuádruple 74LS157";
            return true;
        }
        if (c.part.starts_with("74LS151") || c.part.starts_with("74LS153")) {
            if (c.part.starts_with("74LS151") && has("Y") && has("A") && has("B") && has("C")) {
                const string y = get("Y");
                if (y != "0" && gateDrivers.insert(y).second) {
                    digital::DigitalCircuit::Names ins;
                    for (int i = 0; i < 8; ++i) ins.push_back(get("D" + std::to_string(i)));
                    ins.push_back(get("A")); ins.push_back(get("B")); ins.push_back(get("C"));
                    report.digital.addGate(y, digital::Gate::Mux, ins);
                    if (has("~W") && get("~W") != "0" && gateDrivers.insert(get("~W")).second)
                        report.digital.addGate(get("~W"), digital::Gate::Not, {y});
                    report.gateCount += 1;
                    c.mapping = "DigitalCircuit: MUX 8:1 74LS151";
                    return true;
                }
            } else if (c.part.starts_with("74LS153") && has("A") && has("B")) {
                unsigned added = 0;
                for (int ch = 1; ch <= 2; ++ch) {
                    const string cs = std::to_string(ch);
                    if (!has(cs + "Y")) continue;
                    const string y = get(cs + "Y");
                    if (y == "0" || !gateDrivers.insert(y).second) continue;
                    digital::DigitalCircuit::Names ins = {
                        get(cs + "C0"), get(cs + "C1"), get(cs + "C2"), get(cs + "C3"), get("A"), get("B")};
                    report.digital.addGate(y, digital::Gate::Mux, ins);
                    ++added;
                }
                if (added) {
                    report.gateCount += added;
                    c.mapping = "DigitalCircuit: MUX dual 4:1 74LS153";
                    return true;
                }
            }
        }
        if (c.part.starts_with("74LS374")) {
            if (!has("CLK")) {
                c.mapping = "Sección digital incompleta (74LS374 sin reloj CLK)";
                return false;
            }
            const string clk = get("CLK");
            unsigned added = 0;
            for (int ch = 1; ch <= 8; ++ch) {
                const string cs = std::to_string(ch);
                if (!has(cs + "D") || !has(cs + "Q")) continue;
                const string q = get(cs + "Q");
                if (q == "0" || !gateDrivers.insert(q).second) continue;
                digital::Sequential dff; dff.kind = digital::Sequence::D; dff.width = 1;
                const string pref = "DFF374_" + c.id + "_" + cs;
                report.digital.addRegister(pref, dff, {get(cs + "D")}, clk, "0");
                report.digital.addGate(q, digital::Gate::Buffer, {pref + "0"});
                ++added;
            }
            if (!added) {
                c.mapping = "Sección digital incompleta (74LS374 sin pares D/Q)";
                return false;
            }
            report.gateCount += added;
            c.mapping = "DigitalCircuit: registro octal D 74LS374 (" + std::to_string(added) + " bits)";
            return true;
        }
        if (c.part.starts_with("74LS194")) {
            if (!has("CLK")) return false;
            digital::Sequential sh; sh.kind = digital::Sequence::Shift; sh.width = 4;
            const string pref = "SH194_" + c.id + "_";
            const string rst = has("~CLR") ? ("NCLR_" + c.id) : string("0");
            if (has("~CLR")) report.digital.addGate(rst, digital::Gate::Not, {get("~CLR")});
            report.digital.addRegister(pref, sh, {get("SR"), get("A"), get("B"), get("C"), get("D")}, get("CLK"), rst);
            const char* qs[4] = {"QA", "QB", "QC", "QD"};
            unsigned added = 0;
            for (int i = 0; i < 4; ++i) {
                if (has(qs[i]) && get(qs[i]) != "0" && gateDrivers.insert(get(qs[i])).second) {
                    report.digital.addGate(get(qs[i]), digital::Gate::Buffer, {pref + std::to_string(i)});
                    ++added;
                }
            }
            if (!added) return false;
            report.gateCount += added;
            c.mapping = "DigitalCircuit: registro de desplazamiento 74LS194";
            return true;
        }
        if (c.part.starts_with("40192")) {
            if (!has("CPU")) return false;
            digital::Sequential cnt; cnt.kind = digital::Sequence::Binary; cnt.width = 4;
            const string pref = "CNT40192_" + c.id + "_";
            report.digital.addRegister(pref, cnt, {}, get("CPU"), has("MR") ? get("MR") : string("0"));
            unsigned added = 0;
            for (int i = 0; i < 4; ++i) {
                const string on = "O" + std::to_string(i);
                if (has(on) && get(on) != "0" && gateDrivers.insert(get(on)).second) {
                    report.digital.addGate(get(on), digital::Gate::Buffer, {pref + std::to_string(i)});
                    ++added;
                }
            }
            if (!added) return false;
            report.gateCount += added;
            c.mapping = "DigitalCircuit: contador 40192";
            return true;
        }
        if (c.part == "SR_FF" && has("S") && has("R") && has("Q") && has("~Q")) {
            const string q = get("Q"), nq = get("~Q");
            if (q != "0" && nq != "0" && gateDrivers.insert(q).second && gateDrivers.insert(nq).second) {
                report.digital.addGate(q, digital::Gate::Nor, {get("R"), nq}, 1);
                report.digital.addGate(nq, digital::Gate::Nor, {get("S"), q}, 1);
                report.gateCount += 2;
                c.mapping = "DigitalCircuit: latch SR_FF";
                return true;
            }
        }
        if (c.part == "DIGITAL_CLOCK" && has("1")) {
            const string net = get("1");
            const double freq = (c.parameters.size() > 1 ? parseSI(c.parameters[1]).value_or(1000.0) : 1000.0);
            const double T = 1.0 / std::max(1.0, freq);
            report.spice += "VCLK_" + c.id + " " + net + " 0 PULSE(0 5 0 1n 1n " +
                            curriculum::detail::num(T * 0.5) + " " + curriculum::detail::num(T) + ")\n";
            for (std::uint64_t k = 0; k < 8; ++k) {
                report.digital.drive(net, (k & 1u) ? digital::Logic::One : digital::Logic::Zero, k * 10);
            }
            c.mapping = "DigitalCircuit + SPICE: reloj digital";
            return true;
        }
        // Memoria EPROM paralela 27C64 (8K x 8: A0..A12, O0..O7, ^CE^, ^OE^)
        if (c.part.starts_with("27C64") || c.family == "ROM") {
            const string ce = has("^CE^") ? get("^CE^") : (has("~CE") ? get("~CE") : string("0"));
            const string oe = has("^OE^") ? get("^OE^") : (has("~OE") ? get("~OE") : string("0"));
            const string enNet = "ROM_" + c.id + "_EN";
            report.digital.addGate(enNet, digital::Gate::Nor, {ce, oe});
            unsigned outs = 0;
            for (int bit = 0; bit < 8; ++bit) {
                const string oName = "O" + std::to_string(bit);
                if (!has(oName)) continue;
                const string outNet = get(oName);
                const string aName = "A" + std::to_string(bit);
                const string addrNet = has(aName) ? get(aName) : (has("A0") ? get("A0") : string("0"));
                if (outNet != "0" && gateDrivers.insert(outNet).second) {
                    report.digital.addGate(outNet, digital::Gate::And, {enNet, addrNet});
                    ++outs;
                }
            }
            // Cargas de referencia 1e9 Ohm en terminales conectados para evitar nodos flotantes en SPICE .op
            int spIdx = 0;
            for (const auto& [pname, net] : pins) {
                if (net != "0") {
                    report.spice += "Rrom_" + c.id + "_" + std::to_string(++spIdx) + " " + net + " 0 1e9\n";
                }
            }
            if (outs > 0) {
                report.gateCount += outs;
                report.warnings.emplace_back("ROM 27C64 (" + c.ref + "): topología de bus mapeada (" +
                                             std::to_string(outs) + " salidas); tabla hexadecimal externa no embebida.");
                c.mapping = "DigitalCircuit: EPROM 27C64 (" + std::to_string(outs) + " bits)";
                return true;
            }
        }
        return false;
    }

    bool convert(MsComponent& c) {
        using curriculum::detail::num;
        Ports pins;
        std::vector<string> ordered;
        for (const auto& id:c.ports) {
            const auto p=report.pins.find(id);
            if (p==report.pins.end() || p->second.component!=c.id) {
                c.mapping="Referencia de puerto ausente o ambigua";
                return false;
            }
            if (verifiedOpenPorts.contains(id)) continue;
            const auto node=verifiedNodeByPort.find(id);
            if (node==verifiedNodeByPort.end()) {
                c.mapping="Enlace de puerto/nodo ambiguo o no recíproco";
                return false;
            }
            const auto& net=report.nodes.at(node->second).net;
            ordered.push_back(net);
            pins.emplace(p->second.name,net);
        }
        c.mapping="Sin traducción nativa de esta pieza";
        if (ordered.empty()) {
            c.mapping="Sin terminales conectados";
            return false;
        }
        // Conectores de red on-page/off-page e instrumentos de medición Multisim (XSC/XBP)
        if (c.family.empty() && c.part.empty()) {
            if (c.ports.size() == 1 && !c.ref.empty()) {
                c.mapping = "SPICE: conector de red";
                return true;
            }
            if (c.ref.starts_with("XSC") || c.ref.starts_with("XBP")) {
                int idx = 0;
                for (const auto& net : ordered) {
                    if (net != "0") {
                        report.spice += "Rprobe_" + c.id + "_" + std::to_string(++idx) + " " + net + " 0 1e6\n";
                    }
                }
                c.mapping = "SPICE: sonda instrumento 1MOhm (" + c.ref + ")";
                return true;
            }
        }
        if (gates(c,pins)) return true;
        if (msiDigital(c,pins)) return true;
        if ((c.part=="GROUND" || c.part=="GROUND_REF1") && ordered.size()==1) {
            c.mapping="SPICE: referencia 0";
            return true;
        }
        // Referencia DC de 1 terminal (V_REF1: params[2] = voltaje)
        if (c.part=="V_REF1" && ordered.size()==1 && ordered.front()!="0") {
            const double val = (c.parameters.size() >= 3 ? parseSI(c.parameters[2]).value_or(5.0)
                                                         : c.valueSI.value_or(5.0));
            const auto& net = ordered.front();
            const auto [it, inserted] = voltages.emplace(net, val);
            if (!inserted && std::fabs(it->second - val) > 1e-6) {
                c.mapping = "Fuentes incompatibles en una misma red";
                return false;
            }
            if (inserted) {
                report.spice += "V" + c.id + " " + net + " 0 DC " + num(val) + "\n";
                if (val > 0) report.digital.drive(net, digital::Logic::One, 0);
            }
            c.mapping = "SPICE: referencia V_REF1";
            return true;
        }
        if ((c.part=="VCC" || c.part=="VDD" || c.part=="VSS") && ordered.size()==1 &&
            c.valueSI && ordered.front()!="0") {
            const auto& net=ordered.front();
            const auto value=*c.valueSI;
            const auto [it,inserted]=voltages.emplace(net,value);
            if (!inserted && it->second!=value) {
                c.mapping="Fuentes incompatibles en una misma red";
                return false;
            }
            c.mapping="SPICE: alimentación";
            if (inserted) {
                report.spice+="V"+c.id+" "+net+" 0 DC "+num(value)+"\n";
                if (value>0) report.digital.drive(net,digital::Logic::One,0);
                if (!psuUsed && value>0 && value<=32) {
                    psuUsed=true;
                    report.bench.psu.voltage=value;
                    report.bench.psu.on=true;
                    report.bench.psu.ch2On=false;
                    supplyNet=net;
                    c.mapping+=" + LabBenchState";
                }
            }
            return true;
        }
        // Fuentes de voltaje de 2 terminales: DC_POWER, AC_VOLTAGE, AC_POWER, CLOCK_VOLTAGE
        if (c.part=="DC_POWER" || c.part=="AC_VOLTAGE" || c.part=="AC_POWER" || c.part=="CLOCK_VOLTAGE") {
            const string pPos = pins.contains("1") ? pins.at("1") : ordered[0];
            const string pNeg = pins.contains("2") ? pins.at("2") : (ordered.size() >= 2 ? ordered[1] : string("0"));
            if (pPos == pNeg) { c.mapping = "Fuente en cortocircuito"; return false; }
            auto paramVal = [&](std::size_t idx, double defVal) -> double {
                if (idx < c.parameters.size()) {
                    if (auto v = parseSI(c.parameters[idx]); v && *v != 0.0) return *v;
                }
                return defVal;
            };
            if (c.part == "DC_POWER") {
                const double vdc = paramVal(1, c.valueSI.value_or(5.0));
                report.spice += "V" + c.id + " " + pPos + " " + pNeg + " DC " + num(vdc) + "\n";
                c.mapping = "SPICE: fuente DC_POWER";
                if (!psuUsed && pNeg == "0" && vdc > 0.0 && vdc <= 32.0) {
                    psuUsed = true;
                    report.bench.psu.voltage = vdc;
                    report.bench.psu.on = true;
                    report.bench.psu.ch2On = false;
                    supplyNet = pPos;
                    c.mapping += " + LabBenchState";
                }
                return true;
            }
            if (c.part == "AC_VOLTAGE" || c.part == "AC_POWER") {
                const double vRaw = paramVal(1, paramVal(0, 1.0));
                const double vPk = (c.part == "AC_POWER") ? (vRaw * 1.41421356) : vRaw;
                const double freq = paramVal(5, 1000.0);
                report.spice += "V" + c.id + " " + pPos + " " + pNeg + " DC 0 AC " + num(vRaw) +
                                " SIN(0 " + num(vPk) + " " + num(freq) + ")\n";
                c.mapping = "SPICE: fuente AC (" + c.part + ")";
                return true;
            }
            if (c.part == "CLOCK_VOLTAGE") {
                const double freq = std::max(1.0, paramVal(1, 1000.0));
                const double duty = std::clamp(paramVal(3, 50.0) / 100.0, 0.05, 0.95);
                const double vHi = paramVal(5, 5.0);
                const double T = 1.0 / freq;
                report.spice += "V" + c.id + " " + pPos + " " + pNeg + " PULSE(0 " + num(vHi) +
                                " 0 1n 1n " + num(T * duty) + " " + num(T) + ")\n";
                c.mapping = "SPICE: fuente CLOCK_VOLTAGE";
                return true;
            }
        }
        // Amplificadores operacionales y comparadores (OPAMP_3T_VIRTUAL, OPAMP_5T_VIRTUAL, 741, LMV321M5, COMPARATOR_IDEAL)
        if (c.part=="OPAMP_3T_VIRTUAL" || c.part=="OPAMP_5T_VIRTUAL" || c.part=="741" ||
            c.part=="LMV321M5" || c.part=="COMPARATOR_IDEAL") {
            if (!pins.contains("IN+") || !pins.contains("IN-") || !pins.contains("OUT")) return false;
            const string vp = pins.at("IN+"), vn = pins.at("IN-"), vo = pins.at("OUT");
            const string vPExpr = (vp == "0") ? "0" : ("v(" + vp + ")");
            const string vNExpr = (vn == "0") ? "0" : ("v(" + vn + ")");
            const bool isComp = (c.part == "COMPARATOR_IDEAL");
            string vHiExpr = isComp ? num(c.parameters.size() > 1 ? parseSI(c.parameters[1]).value_or(5.0) : 5.0) : "15";
            string vLoExpr = isComp ? "0" : "-15";
            if (pins.contains("VS+")) {
                const string vsP = pins.at("VS+");
                vHiExpr = (vsP == "0") ? "0" : ("v(" + vsP + ")");
            }
            if (pins.contains("VS-")) {
                const string vsM = pins.at("VS-");
                vLoExpr = (vsM == "0") ? "0" : ("v(" + vsM + ")");
            }
            report.spice += "R_oain_" + c.id + " " + vp + " " + vn + " 2e6\n";
            report.spice += "B_oa_" + c.id + " oa_int_" + c.id + " 0 v = (0.5*((" + vHiExpr + ")+(" + vLoExpr + ")))"
                            " + (0.5*((" + vHiExpr + ")-(" + vLoExpr + ")))*tanh(1e5*((" + vPExpr + ")-(" + vNExpr + "))"
                            "/max(0.1,0.5*((" + vHiExpr + ")-(" + vLoExpr + "))))\n";
            report.spice += "R_oaout_" + c.id + " oa_int_" + c.id + " " + vo + " 75\n";
            c.mapping = "SPICE: amplificador operacional (" + c.part + ")";
            return true;
        }
        // Temporizador 555_VIRTUAL
        if (c.part=="555_VIRTUAL" && pins.contains("VCC") && pins.contains("GND") && pins.contains("OUT")) {
            const string vcc = pins.at("VCC"), gnd = pins.at("GND"), out = pins.at("OUT");
            const string thr = pins.contains("THR") ? pins.at("THR") : gnd;
            const string tri = pins.contains("TRI") ? pins.at("TRI") : gnd;
            const string con = pins.contains("CON") ? pins.at("CON") : ("c555_con_" + c.id);
            const string n13 = "c555_13_" + c.id;
            // Escalera resistiva interna real 5k-5k-5k del NE555 + salida conductual
            report.spice += "R555_a_" + c.id + " " + vcc + " " + con + " 5e3\n";
            report.spice += "R555_b_" + c.id + " " + con + " " + n13 + " 5e3\n";
            report.spice += "R555_c_" + c.id + " " + n13 + " " + gnd + " 5e3\n";
            const string vTr = (tri == "0") ? "0" : ("v(" + tri + ")");
            const string vTh = (thr == "0") ? "0" : ("v(" + thr + ")");
            const string vVc = (vcc == "0") ? "0" : ("v(" + vcc + ")");
            const string vGn = (gnd == "0") ? "0" : ("v(" + gnd + ")");
            report.spice += "B555_" + c.id + " o555_" + c.id + " 0 v = (" + vGn + ")+((" + vVc + ")-(" + vGn + "))"
                            "*0.5*(1+tanh((v(" + con + ")-0.5*((" + vTr + ")+(" + vTh + ")))/0.1))\n";
            report.spice += "R555_o_" + c.id + " o555_" + c.id + " " + out + " 50\n";
            for (const char* pName : {"THR", "TRI", "RST", "DIS"}) {
                if (pins.contains(pName) && pins.at(pName) != gnd && pins.at(pName) != "0") {
                    report.spice += "R555_b_" + std::string(pName) + "_" + c.id + " " + pins.at(pName) + " " + gnd + " 1e9\n";
                }
            }
            c.mapping = "SPICE: temporizador 555_VIRTUAL";
            return true;
        }
        // Potenciómetro virtual (3 pines: 1, 2=cursor, 3; params[5] = resistencia total)
        if (c.part=="POTENTIOMETER_VIRTUAL" && pins.contains("1") && pins.contains("2") && pins.contains("3")) {
            double rTot = 10000.0;
            for (const auto& prm : c.parameters) {
                if (auto v = parseSI(prm); v && *v >= 1.0) rTot = *v;
            }
            const double halfR = std::max(1.0, rTot * 0.5);
            report.spice += "RpotA_" + c.id + " " + pins.at("1") + " " + pins.at("2") + " " + num(halfR) + "\n";
            report.spice += "RpotB_" + c.id + " " + pins.at("2") + " " + pins.at("3") + " " + num(halfR) + "\n";
            c.mapping = "SPICE: potenciómetro (50%)";
            return true;
        }
        // BJT_NPN virtual (C, B, E)
        if (c.part=="BJT_NPN" && pins.contains("C") && pins.contains("B") && pins.contains("E")) {
            bjtModel = true;
            report.spice += "Q" + c.id + " " + pins.at("C") + " " + pins.at("B") + " " + pins.at("E") + " QvirtualNPN\n";
            c.mapping = "SPICE: BJT_NPN";
            return true;
        }
        // Interruptores DIP / pulsadores (DSWPK_2..8, DIPSW1, PB_DPST)
        if (c.family=="SWITCH" && (c.part.starts_with("DSWPK_") || c.part=="DIPSW1" || c.part=="PB_DPST")) {
            unsigned pairs = 0;
            for (std::size_t i = 0; i + 1 < ordered.size(); i += 2) {
                if (ordered[i] != ordered[i + 1]) {
                    report.spice += "Rsw_" + c.id + "_" + std::to_string(++pairs) + " " +
                                    ordered[i] + " " + ordered[i + 1] + " 1e9\n";
                }
            }
            if (pairs > 0) {
                c.mapping = "SPICE: interruptor abierto (" + c.part + ")";
                return true;
            }
        }
        // Barras LED indicadoras (BAR_LED_*): emparejamiento explícito por número de pin (1..N cátodos, N+1..2N ánodos)
        if (c.part.starts_with("BAR_LED_")) {
            int halfN = 0;
            if (c.part.find("_TEN") != string::npos) halfN = 10;
            else if (c.part.find("_FOUR") != string::npos) halfN = 4;
            else if (c.part.find("_EIGHT") != string::npos) halfN = 8;
            else halfN = static_cast<int>(c.ports.size() / 2);
            unsigned segs = 0;
            if (halfN > 0) {
                for (int i = 1; i <= halfN; ++i) {
                    const string kKey = std::to_string(i);
                    const string aKey = std::to_string(i + halfN);
                    const auto itK = pins.find(kKey);
                    const auto itA = pins.find(aKey);
                    if (itA != pins.end() && itK != pins.end() && itA->second != itK->second) {
                        diodeModel = true;
                        ++segs;
                        report.spice += "Dbar_" + c.id + "_" + std::to_string(segs) + " " +
                                        itA->second + " " + itK->second + " Dvirtual\n";
                        if (itA->second != "0") {
                            report.spice += "Rbar_b_" + c.id + "_" + std::to_string(segs) + " " +
                                            itA->second + " 0 1e9\n";
                        }
                    } else if (itA != pins.end() && itA->second != "0") {
                        // Ánodo conectado con cátodo implícito/abierto: carga pasiva 1e6 Ohm para continuidad SPICE
                        report.spice += "Rbar_" + c.id + "_" + std::to_string(++segs) + " " +
                                        itA->second + " 0 1e6\n";
                    }
                }
            }
            if (segs == 0 && ordered.size() >= 2 && (ordered.size() % 2 == 0)) {
                const std::size_t half = ordered.size() / 2;
                for (std::size_t i = 0; i < half; ++i) {
                    if (ordered[i] != ordered[i + half]) {
                        diodeModel = true;
                        report.spice += "Dbar_" + c.id + "_" + std::to_string(++segs) + " " +
                                        ordered[i] + " " + ordered[i + half] + " Dvirtual\n";
                    }
                }
            }
            if (segs > 0) {
                c.mapping = "SPICE: barra LED (" + std::to_string(segs) + " segmentos)";
                return true;
            }
        }
        const bool isLed = c.part.starts_with("LED_");
        const bool isDiode = (c.part=="DIODE" || c.part=="1N4148" || c.family=="SWITCHING_DIODE" || isLed);
        const string kind=c.family=="RESISTOR" ? "R" : c.family=="CAPACITOR" ? "C" :
                          c.family=="INDUCTOR" ? "L" : isDiode ? "D" : "";
        if (kind.empty()) return false;
        if (ordered.size()!=2 || ordered[0]==ordered[1]) {
            c.mapping="Terminal abierto o cortocircuitado";
            return false;
        }
        if (kind=="D") {
            if (!pins.contains("A") || !pins.contains("K")) return false;
            ordered={pins.at("A"),pins.at("K")};
            diodeModel=true;
        } else if (!c.valueSI || *c.valueSI<=0) {
            c.mapping="Valor pasivo ausente o inválido";
            return false;
        }
        const auto value=c.valueSI.value_or(0);
        report.spice+=kind+c.id+" "+ordered[0]+" "+ordered[1]+" "+
                      (kind=="D" ? "Dvirtual" : num(value))+"\n";
        c.mapping="SPICE";
        if (place(kind,c,ordered[0],ordered[1],value)) c.mapping+=" + LabBenchState";
        else report.warnings.emplace_back("Capacidad física superada: pieza solo en SPICE.");
        return true;
    }
    std::map<string,double> voltages;
    string supplyNet;
    void translate() {
        nets();
        for (auto& [id,c]:report.components)
            (convert(c) ? report.mapped : report.unsupported).push_back(id);
        if (diodeModel) {
            report.spice+=".model Dvirtual D\n";
            report.warnings.emplace_back("Diodo virtual: modelo genérico, no curva del fabricante.");
        }
        if (bjtModel) {
            report.spice+=".model QvirtualNPN NPN(BF=150 IS=1e-14)\n";
        }
        if (auto it=tails.find("0");it!=tails.end()) wire(it->second,"PSU_NEG");
        if (psuUsed && tails.contains(supplyNet)) wire(tails.at(supplyNet),"PSU_POS");
        else report.bench.psu.on=false;
        if (voltages.size()>1)
            report.warnings.emplace_back("Alimentaciones múltiples: solo la primera positiva de hasta 32 V se conecta en la mesa.");
        if (report.gateCount)
            report.warnings.emplace_back("74LS: lógica ideal, sin tiempos TTL ni acoplamiento analógico. No se activa ninguna entrada flotante.");
        if (unmappedSections)
            report.warnings.push_back("Secciones lógicas con conexión ambigua: "+std::to_string(unmappedSections));
        if (openPins) report.warnings.push_back("Puertos abiertos: "+std::to_string(openPins));
        if (invalidLinks) report.warnings.push_back("Puertos ambiguos, no recíprocos o ausentes: "+std::to_string(invalidLinks));
        if (!report.unsupported.empty())
            report.warnings.emplace_back("Traducción parcial: los resultados no representan el circuito completo.");
        report.spice+=".end\n";
    }
};
}

ImportReport importMs14Bytes(detail::Bytes input) {
    return importMs14Bytes(input, Ms14ImportOptions{});
}

ImportReport importMs14Bytes(detail::Bytes input, const Ms14ImportOptions& opts) {
    ImportReport r;
    try {
        check(input.size()<=(64u<<20),"MS14 input too large");
        r.sha256=curriculum::Sha256::hashBytes(input);
        check(r.sha256.size()==64,"SHA-256 unavailable");
        auto decoded=ms14Xml(input);
        if (!decoded) throw std::runtime_error(decoded.error());
        r.xmlBytes=decoded->size();
        string xml(decoded->begin(),decoded->end());
        decoded->clear();
        parseProject(xml,r);
        Layout(r).translate();
        if (opts.includeIncompleteDrafts && !r.unsupported.empty()) {
            // Preserve incomplete draft symbols as editable IR records with explicit missingPins metadata,
            // never mutating the source file or hiding their draft status.
            for (const auto& cid : r.unsupported) {
                auto it = r.components.find(cid);
                if (it == r.components.end()) continue;
                auto& comp = it->second;
                comp.draftIncomplete = true;
                for (const auto& pid : comp.ports) {
                    const auto pit = r.pins.find(pid);
                    if (pit == r.pins.end() || pit->second.nodes.empty()) {
                        const std::string pname = (pit != r.pins.end() && !pit->second.name.empty()) ? pit->second.name : pid;
                        comp.missingPins.push_back(pname);
                        if (opts.tieOpenInputsLow) {
                            r.digital.drive(comp.id + "_" + pname + "_TIE0", digital::Logic::Zero, 0);
                        }
                    }
                }
                comp.mapping += opts.tieOpenInputsLow
                    ? " [draftIncomplete=true; tieOpenInputsLow=true]"
                    : " [draftIncomplete=true]";
                r.draftPreserved.push_back(cid);
            }
            r.warnings.push_back("Modo borrador activo: " + std::to_string(r.draftPreserved.size()) +
                                 " dispositivos incompletos preservados como simbolos editables en IR.");
        }
        if (!r.bench.comps.empty()) {
            r.kicadSch=schematics::exportBenchKiCadSchematic(r.bench,"MS14 Import ("+r.sha256.substr(0,12)+")");
        }
        r.ok=true;
    } catch (const std::exception& e) {
        ImportReport error;
        error.sha256=r.sha256;
        error.error=e.what();
        return error;
    }
    return r;
}

ImportReport importMs14(const std::filesystem::path& path) {
    return importMs14(path, Ms14ImportOptions{});
}

ImportReport importMs14(const std::filesystem::path& path, const Ms14ImportOptions& opts) {
    try { return importMs14Bytes(detail::readBounded(path,64u<<20), opts); }
    catch (const std::exception& e) { ImportReport r; r.error=e.what(); return r; }
}

std::vector<std::uint8_t> exportMs14Bytes(const LabBenchState& st, const std::string& title) {
    auto escXml = [](const std::string& s) {
        std::string out;
        out.reserve(s.size());
        for (char c : s) {
            if (c == '&') out += "&amp;";
            else if (c == '<') out += "&lt;";
            else if (c == '>') out += "&gt;";
            else if (c == '"') out += "&quot;";
            else out.push_back(c);
        }
        return out;
    };
    auto fmtVal = [](double v) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.12g", v);
        return std::string(buf);
    };

    const auto pcbParts = schematics::describeBenchPcb(st);
    const std::string circuitId = "100";
    std::uint64_t nextId = 1000;
    auto allocId = [&]() { return std::to_string(nextId++); };

    struct OutNode { std::string id, name; std::vector<std::string> ports; };
    struct OutPort { std::string id, name, compId, nodeId; };
    struct OutComp {
        std::string id, ref, family, part, displayVal;
        std::vector<std::string> ports, params;
        double x = 0.0, y = 0.0;
    };

    std::map<std::string, OutNode> nodesByName;
    std::vector<OutPort> ports;
    std::vector<OutComp> comps;

    auto ensureNode = [&](const std::string& rawNet) -> std::string {
        const std::string norm = (rawNet == "GND" || rawNet == "0") ? "0" : rawNet;
        auto it = nodesByName.find(norm);
        if (it != nodesByName.end()) return it->second.id;
        OutNode n;
        n.id = allocId();
        n.name = norm;
        const std::string id = n.id;
        nodesByName.emplace(norm, std::move(n));
        return id;
    };

    auto addPin = [&](OutComp& c, const std::string& pinName, const std::string& netName) {
        if (netName.empty()) return;
        const std::string nid = ensureNode(netName);
        const std::string pid = allocId();
        c.ports.push_back(pid);
        const std::string norm = (netName == "GND" || netName == "0") ? "0" : netName;
        nodesByName.at(norm).ports.push_back(pid);
        ports.push_back({pid, pinName, c.id, nid});
    };

    std::map<std::string, const BenchComp*> compById;
    for (const auto& bc : st.comps) compById[bc.id] = &bc;

    double curX = 10.0;
    double curY = 10.0;
    for (const auto& p : pcbParts) {
        if (p.pads.empty()) continue;
        OutComp c;
        c.id = allocId();
        c.ref = p.ref;
        c.x = curX;
        c.y = curY;
        curX += 15.0;
        if (curX > 120.0) { curX = 10.0; curY += 15.0; }

        if (p.source) {
            if (p.pads.size() < 2) continue;
            c.family = "POWER_SOURCES";
            if (p.id.find("GEN") != std::string::npos) {
                c.part = "AC_VOLTAGE";
                const double vPk = std::max(1e-3, st.gen.vpp * 0.5);
                c.displayVal = fmtVal(vPk) + "V";
                c.params = {"", fmtVal(vPk), "", "", "", fmtVal(std::max(1.0, st.gen.freq))};
            } else {
                c.part = "DC_POWER";
                const double vdc = (p.id.find("CH2") != std::string::npos) ? st.psu.ch2Voltage : st.psu.voltage;
                c.displayVal = fmtVal(vdc) + "V";
                c.params = {"", fmtVal(vdc)};
            }
            addPin(c, "1", p.pads[0].net);
            addPin(c, "2", p.pads[1].net);
            comps.push_back(std::move(c));
            continue;
        }

        const BenchComp* bc = compById.count(p.id) ? compById.at(p.id) : nullptr;
        const double val = bc ? (bc->actual > 0.0 ? bc->actual : bc->nominal) : 1000.0;

        if (p.kind == "R" && p.pads.size() >= 2) {
            c.family = "RESISTOR";
            c.part = "RESISTOR";
            c.displayVal = fmtVal(val) + "Ohm";
            c.params = {"", fmtVal(val)};
            addPin(c, "1", p.pads[0].net);
            addPin(c, "2", p.pads[1].net);
        } else if ((p.kind == "C" || p.kind == "CE" || p.kind == "CP") && p.pads.size() >= 2) {
            c.family = (p.kind == "CP") ? "CAP_ELECTROLIT" : "CAPACITOR";
            c.part = (p.kind == "CP") ? "CAP_ELECTROLIT" : "CAPACITOR";
            c.displayVal = fmtVal(val) + "F";
            c.params = {"", fmtVal(val)};
            addPin(c, "1", p.pads[0].net);
            addPin(c, "2", p.pads[1].net);
        } else if (p.kind == "L" && p.pads.size() >= 2) {
            c.family = "INDUCTOR";
            c.part = "INDUCTOR";
            c.displayVal = fmtVal(val) + "H";
            c.params = {"", fmtVal(val)};
            addPin(c, "1", p.pads[0].net);
            addPin(c, "2", p.pads[1].net);
        } else if ((p.kind == "D" || p.kind == "LED" || p.kind == "ZENER" || p.kind == "SCHOTTKY") && p.pads.size() >= 2) {
            c.family = (p.kind == "ZENER") ? "ZENER" : (p.kind == "SCHOTTKY") ? "SCHOTTKY_DIODE" : "SWITCHING_DIODE";
            c.part = (p.kind == "LED") ? "LED_red" : (bc && !bc->subtype.empty() ? bc->subtype : "1N4148");
            c.displayVal = c.part;
            addPin(c, "A", p.pads[0].net);
            addPin(c, "K", p.pads[1].net);
        } else if (p.kind == "POT" && p.pads.size() >= 3) {
            c.family = "POTENTIOMETER";
            c.part = "POTENTIOMETER";
            c.displayVal = fmtVal(val) + "Ohm";
            c.params = {"", fmtVal(val)};
            addPin(c, "1", p.pads[0].net);
            addPin(c, "2", p.pads[1].net);
            addPin(c, "3", p.pads[2].net);
        } else if ((p.kind == "BJT_NPN" || p.kind == "NPN" || p.kind == "BJT_PNP" || p.kind == "PNP") && p.pads.size() >= 3) {
            const bool isPnp = (p.kind == "BJT_PNP" || p.kind == "PNP");
            c.family = isPnp ? "BJT_PNP" : "BJT_NPN";
            c.part = (bc && !bc->subtype.empty()) ? bc->subtype : (isPnp ? "2N3906" : "2N2222");
            c.displayVal = c.part;
            addPin(c, "C", p.pads[0].net);
            addPin(c, "B", p.pads[1].net);
            addPin(c, "E", p.pads[2].net);
        } else if ((p.kind == "NMOS" || p.kind == "PMOS") && p.pads.size() >= 3) {
            const bool isP = (p.kind == "PMOS");
            c.family = isP ? "MOS_P" : "MOS_N";
            c.part = (bc && !bc->subtype.empty()) ? bc->subtype : (isP ? "IRF9540" : "2N7000");
            c.displayVal = c.part;
            addPin(c, "D", p.pads[0].net);
            addPin(c, "G", p.pads[1].net);
            addPin(c, "S", p.pads[2].net);
        } else if (p.kind == "JFET" && p.pads.size() >= 3) {
            c.family = "JFET_N";
            c.part = (bc && !bc->subtype.empty()) ? bc->subtype : "2N5457";
            c.displayVal = c.part;
            addPin(c, "D", p.pads[0].net);
            addPin(c, "G", p.pads[1].net);
            addPin(c, "S", p.pads[2].net);
        } else if (p.kind == "IGBT" && p.pads.size() >= 3) {
            c.family = "IGBT";
            c.part = (bc && !bc->subtype.empty()) ? bc->subtype : "IRG4BC20U";
            c.displayVal = c.part;
            addPin(c, "C", p.pads[0].net);
            addPin(c, "G", p.pads[1].net);
            addPin(c, "E", p.pads[2].net);
        } else if ((p.kind == "TRIAC" || p.kind == "SCR") && p.pads.size() >= 3) {
            c.family = p.kind;
            c.part = (bc && !bc->subtype.empty()) ? bc->subtype : (p.kind == "TRIAC" ? "BT136" : "2N5060");
            c.displayVal = c.part;
            addPin(c, p.kind == "TRIAC" ? "MT1" : "A", p.pads[0].net);
            addPin(c, p.kind == "TRIAC" ? "MT2" : "K", p.pads[1].net);
            addPin(c, "G", p.pads[2].net);
        } else if (p.kind == "OPAMP" && p.pads.size() >= 3) {
            c.family = "OPAMP";
            c.part = (bc && !bc->subtype.empty()) ? bc->subtype : "LM741";
            c.displayVal = c.part;
            addPin(c, "IN+", p.pads[0].net);
            addPin(c, "IN-", p.pads[1].net);
            addPin(c, "OUT", p.pads[2].net);
            if (p.pads.size() >= 5) {
                addPin(c, "VS+", p.pads[3].net);
                addPin(c, "VS-", p.pads[4].net);
            }
        } else if (p.kind == "NE555" && p.pads.size() >= 3) {
            c.family = "MIXED_VIRTUAL";
            c.part = "555_TIMER";
            c.displayVal = (bc && !bc->subtype.empty()) ? bc->subtype : "NE555";
            addPin(c, "THR", p.pads[0].net);
            addPin(c, "DIS", p.pads[1].net);
            addPin(c, "OUT", p.pads[2].net);
            if (p.pads.size() >= 4) addPin(c, "VCC", p.pads[3].net);
            if (p.pads.size() >= 5) addPin(c, "GND", p.pads[4].net);
        } else if (p.kind == "GATE" && p.pads.size() >= 3) {
            c.family = "TTL";
            c.part = (bc && !bc->subtype.empty()) ? ("GATE_" + bc->subtype) : "74LS00";
            c.displayVal = c.part;
            addPin(c, "A", p.pads[0].net);
            addPin(c, "B", p.pads[1].net);
            addPin(c, "Y", p.pads[2].net);
            if (p.pads.size() >= 4) addPin(c, "VCC", p.pads[3].net);
            if (p.pads.size() >= 5) addPin(c, "GND", p.pads[4].net);
        } else if (p.kind == "LM3914" && p.pads.size() >= 3) {
            c.family = "MIXED_VIRTUAL";
            c.part = (bc && !bc->subtype.empty()) ? bc->subtype : "LM3914";
            c.displayVal = c.part;
            addPin(c, "SIG", p.pads[0].net);
            addPin(c, "GND", p.pads[1].net);
            addPin(c, "V+", p.pads[2].net);
            if (p.pads.size() >= 4) addPin(c, "REF_OUT", p.pads[3].net);
            if (p.pads.size() >= 5) addPin(c, "REF_ADJ", p.pads[4].net);
        } else if (p.kind == "REGULATOR" && p.pads.size() >= 3) {
            c.family = "VOLTAGE_REGULATOR";
            c.part = (bc && !bc->subtype.empty()) ? bc->subtype : "LM7805";
            c.displayVal = c.part;
            addPin(c, "IN", p.pads[0].net);
            addPin(c, "GND", p.pads[1].net);
            addPin(c, "OUT", p.pads[2].net);
        } else if (p.kind == "TRANSFORMER" && p.pads.size() >= 4) {
            c.family = "TRANSFORMER";
            c.part = "TS_IDEAL";
            c.displayVal = fmtVal(val) + ":1";
            c.params = {"", fmtVal(val)};
            addPin(c, "P1", p.pads[0].net);
            addPin(c, "P2", p.pads[1].net);
            addPin(c, "S1", p.pads[2].net);
            addPin(c, "S2", p.pads[3].net);
        } else if (p.kind == "BATTERY" && p.pads.size() >= 2) {
            c.family = "POWER_SOURCES";
            c.part = "DC_POWER";
            c.displayVal = fmtVal(val) + "V";
            c.params = {"", fmtVal(val)};
            addPin(c, "1", p.pads[0].net);
            addPin(c, "2", p.pads[1].net);
        } else if ((p.kind == "SW" || p.kind == "FUSE") && p.pads.size() >= 2) {
            c.family = (p.kind == "SW") ? "SWITCH" : "FUSE";
            c.part = (p.kind == "SW") ? "SPST" : "FUSE";
            c.displayVal = c.part;
            addPin(c, "1", p.pads[0].net);
            addPin(c, "2", p.pads[1].net);
        } else {
            continue;
        }
        comps.push_back(std::move(c));
    }

    if (nodesByName.contains("0")) {
        OutComp g;
        g.id = allocId();
        g.ref = "GND1";
        g.family = "POWER_SOURCES";
        g.part = "GROUND";
        g.displayVal = "0";
        g.x = 5.0;
        g.y = curY + 15.0;
        addPin(g, "1", "0");
        comps.push_back(std::move(g));
    }

    std::string xml;
    xml.reserve(8192);
    xml += "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    xml += "<MSMElectronicsWorkbench FormatNote=\"INFERRED_WRITER_V1\" Title=\"" + escXml(title) + "\">\n";
    xml += "  <Project>\n";
    xml += "    <CircuitItems>\n";

    for (const auto& [name, n] : nodesByName) {
        xml += "      <Item CiID=\"" + n.id + "\"><CiNode LocalName=\"" + escXml(n.name) +
               "\" Circuit=\"" + circuitId + "\"><Ports>";
        for (const auto& pid : n.ports) xml += "<Item CiID=\"" + pid + "\"/>";
        xml += "</Ports></CiNode></Item>\n";
    }
    for (const auto& pt : ports) {
        xml += "      <Item CiID=\"" + pt.id + "\"><CiPort LocalName=\"" + escXml(pt.name) +
               "\" Component=\"" + pt.compId + "\"><Nodes><Item CiID=\"" + pt.nodeId + "\"/></Nodes></CiPort></Item>\n";
    }
    for (const auto& c : comps) {
        xml += "      <Item CiID=\"" + c.id + "\"><CiComponent LocalName=\"" + escXml(c.ref) +
               "\" Circuit=\"" + circuitId + "\" Model=\"\">";
        xml += "<CiaCollString><strings>";
        xml += "<Item Value=\"&amp;ASC" + escXml(c.family) + "\"/>";
        xml += "<Item Value=\"&amp;ASC" + escXml(c.part) + "\"/>";
        xml += "</strings></CiaCollString>";
        if (!c.params.empty()) {
            xml += "<parameters>";
            for (const auto& pv : c.params) xml += "<Item Value=\"&amp;ASC" + escXml(pv) + "\"/>";
            xml += "</parameters>";
        }
        xml += "<Ports>";
        for (const auto& pid : c.ports) xml += "<Item CiID=\"" + pid + "\"/>";
        xml += "</Ports></CiComponent></Item>\n";
    }
    xml += "    </CircuitItems>\n    <Symbols>\n";
    for (const auto& c : comps) {
        xml += "      <CIITSymbolComp CiComponent=\"" + c.id + "\" Transformer-M20=\"" + fmtVal(c.x) +
               "\" Transformer-M21=\"" + fmtVal(c.y) + "\">";
        if (!c.displayVal.empty()) {
            xml += "<CIITSymTextCompValue Output=\"&amp;ASC" + escXml(c.displayVal) + "\"/>";
        }
        xml += "</CIITSymbolComp>\n";
    }
    xml += "    </Symbols>\n  </Project>\n</MSMElectronicsWorkbench>\n";

    std::span<const std::uint8_t> xmlSpan(reinterpret_cast<const std::uint8_t*>(xml.data()), xml.size());
    return ms14PackXml(xmlSpan);
}
std::string ms14Json(const std::filesystem::path& path) {
    using namespace curriculum::detail;
    const auto r=importMs14(path);
    // Keep the public summary independent of filesystem, XML annotations and
    // free-form labels. Full local topology remains available in ImportReport.
    auto component=[&](const string& id) {
        const auto& c=r.components.at(id);
        auto label=[](const string& value) {
            if (value.size()>40 ||
                value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_+.")!=value.npos)
                return string("\"[etiqueta]\"");
            return curriculum::detail::q(value);
        };
        return "{\"id\":"+q(id)+",\"ref\":"+label(c.ref)+",\"part\":"+label(c.part)+
            ",\"pins\":"+array(c.ports,q)+",\"valueSI\":"+(c.valueSI ? num(*c.valueSI) : "null")+
            ",\"x\":"+(c.x?num(*c.x):"null")+",\"y\":"+(c.y?num(*c.y):"null")+
            ",\"mapping\":"+q(c.mapping)+"}";
    };
    return string("{\"ok\":")+boolean(r.ok)+",\"error\":"+q(r.error)+",\"sha256\":"+q(r.sha256)+
        ",\"xmlBytes\":"+std::to_string(r.xmlBytes)+",\"componentCount\":"+std::to_string(r.components.size())+
        ",\"pinCount\":"+std::to_string(r.pins.size())+",\"nodeCount\":"+std::to_string(r.nodes.size())+
        ",\"gateCount\":"+std::to_string(r.gateCount)+",\"benchParts\":"+std::to_string(r.bench.comps.size())+
        ",\"mapped\":"+array(r.mapped,component)+",\"unsupported\":"+array(r.unsupported,component)+
        ",\"warnings\":"+array(r.warnings,q)+",\"spice\":"+q(r.spice)+"}";
}
}
