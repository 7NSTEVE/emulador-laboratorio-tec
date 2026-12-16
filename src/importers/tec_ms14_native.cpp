/* Read-only MS14 topology bridge. No descriptive fields or paths on stdout. */
#include "importers/ms14_importer.h"
#include "curriculum/json_text.h"
#include <iostream>
#include <filesystem>
#include <string>
#include <algorithm>

using namespace lab::curriculum::detail;
using namespace lab::importers;
using std::string;
#include <charconv>
#include <cmath>
#include <string_view>
static bool typedScalar(std::string_view token,std::string_view kind,double parsed){
    // The shared parseSI accepts all hardware suffixes. For projection check
    // the physical dimension and reject misleading overrides by display text.
    constexpr std::string_view spaces=" \t\n\r";
    const auto start=token.find_first_not_of(spaces);
    if(start==token.npos || !std::isfinite(parsed) || parsed<=0)return false;
    token=token.substr(start,token.find_last_not_of(spaces)-start+1);
    const auto si=parseSI(token);
    if(!si || *si!=parsed)return false;
    if(token.starts_with('+'))token.remove_prefix(1);
    double ignored{};
    const auto conv=std::from_chars(token.data(),token.data()+token.size(),ignored);
    if(conv.ec!=std::errc{})return false;
    token.remove_prefix(static_cast<std::size_t>(conv.ptr-token.data()));
    while(token.starts_with(' '))token.remove_prefix(1);
    if(kind=="R"){
        for(const std::string_view unit:{"Ohm","ohm","Ω"}){
            if(token.ends_with(unit)){token.remove_suffix(unit.size());break;}
        }
    }else if(kind=="V" && token.ends_with("V"))token.remove_suffix(1);
    for(const std::string_view scale:{"","f","p","n","u","µ","μ","m","k","K","M","meg","Meg","MEG","G","T"})
        if(token==scale)return true;
    return false;
}
static string classify(const MsComponent& c){
    if(c.part=="GROUND" || c.part=="GROUND_REF1") return "GND";
    // Never infer a supply from a net label, symbol colour or display text.
    if(c.family=="POWER_SOURCES" && c.part=="VCC" && !c.parameters.empty()){
        const auto volts=c.valueSI;
        if(volts && typedScalar(c.parameters.front(),"V",*volts))return "V";
    }
    if(c.family=="RESISTOR")return "R";
    if(c.family=="CAPACITOR")return "C";
    if(c.family=="INDUCTOR")return "L";
    if(c.part=="DIODE" || c.part.starts_with("LED_") || c.part.starts_with("BAR_LED_"))return "D";
    if(c.mapping.starts_with("DigitalCircuit:"))return "logic";
    return "opaque";
}
static void graph(const ImportReport& r){
    std::cout<<"{\"ok\":true,\"sha256\":"<<q(r.sha256)
      <<",\"xmlBytes\":"<<r.xmlBytes<<",\"records\":[";
    bool first=true;
    auto sep=[&](){if(!first) std::cout<<',';first=false;};
    for(const auto& [id,c]:r.components){
        sep();
        const auto k=classify(c);
        bool typed=true;
        if(k=="R"){
            const auto& token=c.parameters.size()>1?c.parameters[1]:c.displayValue;
            typed=c.valueSI && typedScalar(token,"R",*c.valueSI);
        }
        std::cout<<"{\"sourceId\":"<<q(id)<<",\"kind\":"<<q(k)
          <<",\"portIds\":"<<array(c.ports,q)
          <<",\"valueSI\":"<<((k=="R"||k=="V"||k=="C"||k=="L")&&c.valueSI&&typed?num(*c.valueSI):"null")
          <<",\"mappedNative\":"<<boolean(typed && (c.mapping.starts_with("SPICE")||c.mapping.starts_with("DigitalCircuit:")))<<"}";
    }
    std::cout<<"],\"rawNodes\":["; first=true;
    for(const auto& [id,n]:r.nodes){
        sep();
        std::cout<<"{\"sourceId\":"<<q(id)<<",\"id\":"<<q(n.net)<<",\"portIds\":"<<array(n.ports,q)<<"}";
    }
    std::cout<<"],\"ports\":[";first=true;
    for(const auto& [id,p]:r.pins){
        sep();
        bool cid=!p.component.empty()&&p.component.size()<=24&&p.component.find_first_not_of("0123456789")==string::npos;
        std::cout<<"{\"id\":"<<q(id)<<",\"owner\":"<<(cid?q(p.component):"null")<<",\"nodeIds\":"<<array(p.nodes,q)<<"}";
    }
    std::cout<<"]}\n";
}
#if defined(_WIN32)
int wmain(int argc,wchar_t** argv){
#else
int main(int argc,char** argv){
#endif
    if(argc!=2)return 2;
    try{
        auto r=importMs14(std::filesystem::path(argv[1]));
        if(r.ok){graph(r); return 0;}
    }catch(...){}
    std::cout<<"{\"ok\":false,\"error\":\"ms14_invalid_input\"}\n";
    return 1;
}
