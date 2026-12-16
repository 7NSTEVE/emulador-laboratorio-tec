#pragma once
#include "bench_display_nets.h"
#include "breadboard_roundtrip.h"

#include <array>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace lab::breadboard {

// Compare an independently assembled, possibly measured board with a drawing.
// Neither the solver result nor a matching reference designator proves contact.
// Match two-terminal branches by nominal SI value, kind and connectivity, then
// ask the independent physical verifier to check the proposed correspondence.
// Nothing here consumes a build ticket or changes the student's board.
[[nodiscard]] inline Verification compareManualContacts(const BuildRequest& drawing,
                                                         const LabBenchState& bench) {
    using namespace verify_detail;
    const auto count=drawing.elements.size();
    if (!count || count>40 || drawing.pins.size()!=2*count+2 || bench.wires.size()>883)
        return reject("capacity","Revise el dibujo: se comparan de 1 a 40 piezas y los dos bornes de CH1.");
    if (!bench.externalPinVoltages.empty() || !bench.externalPinResistances.empty())
        return reject("external","Hay excitaciones en pines externos que el dibujo no representa.");
    if (auto valid=validateValues(drawing.elements,drawing.valuesSI); !valid.ok) return valid;
    constexpr double zener5v1=5.1;
    const auto hasKnownKind=[](const std::string& kind) {
        return kind=="R" || kind=="C" || kind=="CP" || kind=="ZENER";
    };
    const auto matchesValue=[](double actual,double reference) {
        return valueMatches(actual,reference,ValueCheck::JsonRoundTrip);
    };
    std::map<Pin,std::string> target;
    for (const auto& p : drawing.pins)
        if (!label(p.net) || !target.emplace(Pin{p.id,p.pin},p.net).second)
            return reject("pin","Hay una patilla repetida o sin red en el dibujo.");
    const auto pos=target.find({positive,"terminal"}), neg=target.find({negative,"terminal"});
    if (pos==target.end() || neg==target.end() || pos->second==neg->second)
        return reject("source","Separe los bornes de CH1 en el dibujo.");
    using Ends=std::array<std::string,2>;
    std::vector<Ends> wanted, observed;
    for (const auto& p : drawing.elements) {
        if (!hasKnownKind(p.kind))
            return reject("unsupported","La comparación admite CH1, R, C, C polarizado y Zener 1N4733A.");
        if (p.kind=="ZENER" && !matchesValue(drawing.valuesSI.at(p.id),zener5v1))
            return reject("zener_value","Para "+p.id+" se compara la ruptura de 5,1 V del Zener 1N4733A, no la caída directa.");
        const auto a=target.find({p.id,"a"}), b=target.find({p.id,"b"});
        if (a==target.end() || b==target.end() || a->second==b->second)
            return reject("pin","Revise los dos extremos de "+p.id+" en el dibujo.");
        wanted.push_back({a->second,b->second});
    }
    if (bench.comps.size()!=count)
        return reject("parts","Piezas sin contar CH1: "+std::to_string(bench.comps.size())+
                      " en la placa y "+std::to_string(count)+" en el dibujo.");

    Plan layout;
    layout.ok=true;
    std::set<std::string> sockets;
    auto reserve=[&](const std::string& key) {return sockets.insert(key).second;};
    const auto lead=[](const std::string& ep) {
        return ep=="PSU_POS" || ep=="PSU_NEG" ? rawNetOfEndpoint(ep) : ep;
    };
    for (const auto& w : bench.wires) {
        auto a=lead(w.a), b=lead(w.b);
        if (contact(a).empty() || contact(b).empty())
            return reject("endpoint","Compare sólo cables entre la placa y CH1 o entre orificios.");
        if (!reserve(a) || !reserve(b))
            return reject("occupied","Hay más de un extremo en el mismo contacto físico.");
        layout.jumpers.push_back({a,b,{}});
    }
    const BoardNets copper(bench);
    const auto root=[&](const std::string& ep) {return copper.root(rawNetOfEndpoint(ep));};
    const auto high=root(positive), low=root(negative);
    if (high==low) return reject("short","Los dos bornes de CH1 quedaron unidos.");
    std::set<std::string> ids;
    for (const auto& c : bench.comps) {
        if (c.id.empty() || !ids.insert(c.id).second || !c.c.empty() || !c.d.empty() || !c.e.empty() ||
            !hasKnownKind(c.kind))
            return reject("unsupported","Se comparan piezas de dos patillas: R, C, C polarizado y Zener 1N4733A.");
        if (c.kind=="ZENER") {
            if (c.subtype!="1N4733A")
                return reject("zener_model",c.id+": la comparación de Zener está limitada al modelo 1N4733A.");
            // Match the breakdown voltage used by the solver, never an
            // arbitrary forward voltage or a disconnected display parameter.
            const auto breakdown=c.param2>0.5 ? c.param2 : c.nominal;
            if (!std::isfinite(c.param2) || !matchesValue(breakdown,zener5v1))
                return reject("zener_value",c.id+": la ruptura configurada no es 5,1 V.");
        }
        if (!c.lifted.empty() && c.lifted!="a" && c.lifted!="b")
            return reject("pin","El estado de las patillas de "+c.id+" no es reconocible.");
        if (!c.failure.empty()) return reject("fault","Revise "+c.id+": la pieza está dañada.");
        for (bool b : {false,true}) {
            const auto& ep=b ? c.b : c.a;
            const auto pin=c.id+(b?".B":".A");
            if (b ? c.pinBDisconnected || c.lifted=="b" : c.pinADisconnected || c.lifted=="a")
                return reject("lifted",pin+" fuera de "+endpointLabel(ep)+". Esa rama está abierta.");
            bool rail=false; int row=0,col=0;
            if (!decode(ep,rail,col,row) || rail)
                return reject("hole","No se puede comparar "+pin+" fuera de las tiras de señal.");
            if (!reserve(ep)) return reject("occupied","Hay dos extremos en "+endpointLabel(ep)+".");
        }
        auto a=root(c.a), b=root(c.b);
        if (a==b) return reject("shunted",c.id+": ambas patillas comparten el mismo nodo.");
        observed.push_back({a,b});
    }
    if (!sockets.contains(positive) || !sockets.contains(negative))
        return reject("source_open",!sockets.contains(positive) && !sockets.contains(negative)
                      ? "Falta conectar CH1 + y CH1 −."
                      : !sockets.contains(positive) ? "Falta conectar CH1 +." : "Falta conectar CH1 −.");

    // A net's degree counts part pins and CH1 terminals, never jumper bends.
    std::map<std::string,int> degree{{pos->second,1},{neg->second,1}}, actual{{high,1},{low,1}};
    for (const auto& edge : wanted) for (const auto& end : edge) ++degree[end];
    for (const auto& edge : observed) for (const auto& end : edge) ++actual[end];
    for (const auto& entry : degree)
        if (entry.second==1) return reject("drawing_open","El dibujo contiene una red con un solo extremo.");
    for (std::size_t i=0;i<count;++i) for (int b=0;b<2;++b) {
        if (actual.at(observed[i][b])!=1) continue;
        const auto& part=bench.comps[i];
        return reject("open",part.id+(b?".B":".A")+" en "+endpointLabel(b?part.b:part.a)+
                      " no tiene otro terminal en su red.");
    }
    if (actual.size()!=degree.size())
        return reject("net_count",actual.size()>degree.size() ? "Hay redes separadas que el dibujo une."
                                                              : "Hay redes unidas que el dibujo separa.");

    struct Choice { std::size_t part=0; bool flipped=false; };
    std::vector<std::vector<Choice>> candidates(count);
    for (std::size_t i=0;i<count;++i) {
        const auto& e=drawing.elements[i];
        bool nominal=false;
        for (std::size_t j=0;j<count;++j) {
            const auto& c=bench.comps[j];
            if (e.kind!=c.kind || !matchesValue(c.nominal,drawing.valuesSI.at(e.id)))
                continue;
            nominal=true;
            const bool polar=e.kind=="CP" || e.kind=="ZENER";
            for (int flip=0;flip<(polar?1:2);++flip)
                if (degree.at(wanted[i][0])==actual.at(observed[j][flip]) &&
                    degree.at(wanted[i][1])==actual.at(observed[j][1-flip]))
                    candidates[i].push_back({j,flip!=0});
        }
        if (!nominal) return reject("nominal","Falta una pieza del tipo y valor nominal de "+e.id+".");
    }

    // Choose branches adjacent to a known net first. CH1 polarity is fixed;
    // a resistor or unpolarised capacitor may be turned around. Bound search
    // on highly symmetric disconnected/incorrect inputs: never report a pass
    // or a mismatch if the comparison did not finish.
    std::map<std::string,std::string> paired{{pos->second,high},{neg->second,low}};
    std::set<std::string> occupied{high,low};
    std::vector<bool> taken(count), assigned(count);
    std::vector<Choice> choices(count);
    int budget=32768;
    auto match=[&](auto&& self,std::size_t depth)->bool {
        if (depth==count) return true;
        std::size_t i=count;
        int best=-1;
        for (std::size_t k=0;k<count;++k) if (!assigned[k]) {
            const int score=int(paired.contains(wanted[k][0]))+int(paired.contains(wanted[k][1]));
            if (i==count || score>best || (score==best && candidates[k].size()<candidates[i].size())) { best=score; i=k; }
        }
        const auto& [a,b]=wanted[i];
        auto fits=[&](const std::string& net,const std::string& node) {
            const auto it=paired.find(net);
            return it==paired.end() ? !occupied.contains(node) : it->second==node;
        };
        std::set<std::tuple<std::string,std::string,double>> seen;
        for (const auto& option : candidates[i]) {
            if (budget<=0) return false;
            --budget;
            if (taken[option.part]) continue;
            const auto& edge=observed[option.part];
            const auto& x=edge[option.flipped];
            const auto& y=edge[!option.flipped];
            if (!fits(a,x) || !fits(b,y) || !seen.emplace(x,y,bench.comps[option.part].nominal).second) continue;
            const bool freshA=paired.emplace(a,x).second, freshB=paired.emplace(b,y).second;
            occupied.insert(x); occupied.insert(y);
            assigned[i]=true; taken[option.part]=true;
            choices[i]=option;
            if (self(self,depth+1)) return true;
            assigned[i]=false; taken[option.part]=false;
            if (freshA) {paired.erase(a); occupied.erase(x);}
            if (freshB) {paired.erase(b); occupied.erase(y);}
        }
        return false;
    };
    if (!match(match,0)) {
        if (budget<=0) return reject("limit","No se pudo resolver la correspondencia de estas ramas.");
        return reject("different","Revise conexiones, valores y polaridad. La placa difiere del dibujo.");
    }
    for (std::size_t i=0;i<count;++i) {
        const auto& e=drawing.elements[i];
        const auto& c=bench.comps[choices[i].part];
        layout.assignments.push_back({e.id,"a",choices[i].flipped ? c.b : c.a});
        layout.assignments.push_back({e.id,"b",choices[i].flipped ? c.a : c.b});
    }
    return verify_detail::check(drawing.elements,drawing.pins,layout,
                                verify_detail::contact,PartScope::PhysicalComparison);
}
} // namespace lab::breadboard
