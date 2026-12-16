#pragma once

#include "CarrierGeometry.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QUrl>
#include <QVariantMap>
#include <QVariantList>
#include <QStringList>
#include <cstring>

// One read-only catalogue inspector. These objects never become BenchComp
// instances, modify m_state or imply that the solver follows all of the pins.
// Nominal drawing dimensions in millimetres, not a tolerance/clearance model.
namespace lab3d::package_view {
using namespace carrier;
using K=carrier::Type;
using P=QVector3D;
using Surface=package::detail::Surface;
using Vertex=package::detail::Vertex;

enum class Shape { Carrier, Dip, Gull, Pentawatt };
struct Item {
    const char *family,*code,*title,*outline,*source,*limitation;
    Shape form;
    K type;   // carrier to render, or material palette for a loose part
    int pins{};
    float pitch{}, length{}, width{}, span{}, height{}, leg{};
};
inline constexpr char amp[]="ic_comp_inamp_audio";
inline constexpr char analog[]="ic_pll_dds_mux_ad633";
inline constexpr char digital[]="dig_ff_counters_msi_alu";
inline constexpr char dev[]="mcu_stm32_esp32_rp2040_pic_fpga";
inline constexpr char mechanical[]="Envolvente nominal. Marcado didáctico, sin número de lote ni simulación de las patas.";
inline constexpr char mounts[]="Las dos fijaciones son soportes. No representan todas las conexiones eléctricas.";
inline constexpr Item parts[]={
    {amp,"AD620","AD620 · instrumentación","PDIP-8","ADI · AD620, fig. 50 (N-8)",mechanical,
        Shape::Dip,K::Memory,8,2.54f,9.27f,6.35f,7.62f,3.30f,.48f},
    {amp,"LM393","LM393 · comparador dual","SOIC-8","TI · LM393 / D0008A",mechanical,
        Shape::Gull,K::Memory,8,1.27f,4.90f,3.90f,6.f,1.45f,.40f},
    {amp,"TDA2030A","TDA2030A · audio","Pentawatt V","ST · TDA2030A, fig. 31",
        "Dos filas alternadas a 3,40 mm por fila. Orificio pasante de 3,75 mm. Perfil aproximado.",
        Shape::Pentawatt,K::Memory,5,1.70f,15.45f,10.30f,6.80f,4.60f,.90f},
    {analog,"CD4051B","CD4051B · multiplexor","PDIP-16","TI · CD4051B, N de 16 pines",mechanical,
        Shape::Dip,K::Memory,16,2.54f,19.30f,6.35f,7.62f,3.35f,.48f},
    {analog,"AD9833","AD9833 · síntesis digital","MSOP-10","ADI · AD9833, RM-10",mechanical,
        Shape::Gull,K::Memory,10,.50f,3.00f,3.00f,4.90f,.85f,.22f},
    {digital,"74LS74A","SN74LS74A · biestable","PDIP-14","TI · SN74LS74AN, N de 14 pines",mechanical,
        Shape::Dip,K::Memory,14,2.54f,19.30f,6.35f,7.62f,3.35f,.48f},
    {digital,"74LS193","SN74LS193 · contador","PDIP-16","TI · SN74LS193N, N de 16 pines",mechanical,
        Shape::Dip,K::Memory,16,2.54f,19.30f,6.35f,7.62f,3.35f,.48f},
    {digital,"74LS245","SN74LS245 · transceptor","PDIP-20","TI · SN74LS245N, N de 20 pines",mechanical,
        Shape::Dip,K::Memory,20,2.54f,24.33f,6.35f,7.62f,3.55f,.48f},
    {dev,"MCU_BOARD","Tarjeta de desarrollo","LQFP-64","ST · LQFP64, 10 × 10 mm",mounts,Shape::Carrier,K::Mcu},
    {dev,"FPGA","Tarjeta FPGA","CSG324","AMD · PK381, 18 × 18 bolas",mounts,Shape::Carrier,K::Fpga},
    {"cpu_riscv_rv32im","RISCV","Procesador en portadora","QFN-48","TI · RGZ, ejemplo geométrico",
        "Una arquitectura no define un encapsulado. No se identifica una CPU comercial.",Shape::Carrier,K::Risc},
    {"mem_eeprom_sram_flash_dram","MEM_IC","Memoria en adaptador","SOIC-8","TI · D0008A, ejemplo geométrico",mounts,Shape::Carrier,K::Memory},
    {"bio_ecg_ppg_educational","ECG_MOD","Portadora de señal","LFCSP-20","ADI · AD8232, CP-20-8",mounts,Shape::Carrier,K::Ecg},
    {"ctrl_robotics_plc_trms","PLC_MOD","Módulo de control","Bornera 3,50 mm","Phoenix Contact · MKDS 1/2, geometría de referencia",mounts,Shape::Carrier,K::Plc},
    {"vlsi_cmos_pdk_stdcell","VLSI_DIE","Dado y microhilos","32 uniones","ADI · HMC-SDD112, referencia de diámetro del hilo",
        "Microhilos ilustrativos de 25 μm. No reproduce la estructura interna de un circuito específico.",Shape::Carrier,K::Die},
    {"cad_enclosure_f3d_stl","HEATSINK","Disipador de aluminio","6 aletas","Boyd · perfiles extruidos, tipología",
        "Extrusión didáctica. No equivale a un modelo CAD certificado ni a su curva térmica.",Shape::Carrier,K::Sink},
    {amp,"INAMP_IC","Portadora de instrumentación","SOIC-8 y RG","TI · D0008A, geometría de ejemplo",mounts,Shape::Carrier,K::InAmp},
    {analog,"RF_IC","Portadora de síntesis","MSOP-10 y cristal","ADI · RM-10, geometría de ejemplo",mounts,Shape::Carrier,K::RfIc},
    {digital,"MSI_IC","Portadora digital","SOIC-16","TI · D0016A, geometría de ejemplo",mounts,Shape::Carrier,K::MsiIc},
    {"inst_advanced_vna_spec_logic_fluke","VINST_POD","Instrumentación portátil","Módulo conceptual","Diseño didáctico · sin escala comercial",
        "Pantalla ilustrativa. No es una lectura ni el modelo de un instrumento real.",Shape::Carrier,K::VinstPod},
    {"rf_telecom_em_2d","RF_MOD","Línea serpenteante","Microcinta","Diseño didáctico · sin calibración de RF",
        "Meandro y vías conceptuales. No acredita impedancia, sustrato ni parámetros S.",Shape::Carrier,K::RfMod},
    {"pcb_fab_repair_tools","PCB_COUPON","Cupón de prueba","32 contactos","Diseño didáctico · sin verificación de fabricación",
        "Patrón de práctica. No describe las dimensiones de la placa de taller ni las herramientas.",Shape::Carrier,K::PcbCoupon},
    {"phys_general_ii_iii_bench","PHYS_RIG","Bobinas y sonda","Montaje ilustrativo","Diseño didáctico · sin calibración de campo",
        "Dos devanados. No acredita alineación ni uniformidad de un par de Helmholtz.",Shape::Carrier,K::PhysRig}
};

inline const Item* get(const QString& id,int index) {
    if(index<0)return nullptr;
    for(const auto& p:parts)
        if(id==QLatin1String(p.family)&&index--==0)return &p;
    return nullptr;
}
inline QStringList options(const QString& id) {
    QStringList rows;
    for(const auto& p:parts)
        if(id==QLatin1String(p.family))rows.append(QString::fromUtf8(p.title));
    return rows;
}

namespace detail {
inline constexpr float scale=carrier::detail::unit;
struct Package : carrier::detail::Model {
    void dip(const Item& p) {
        // Insulated shoulder above the seating plane, narrowed tin tails.
        const float bottom=.35f, top=bottom+p.height, half=p.span*.5f;
        mould(Epoxy,{0,bottom+(p.height-.40f)*.5f,0},p.length,p.height-.40f,p.width);
        Surface cap; cap.dipCap(p.length);
        place(layer[Epoxy],cap,{0,top-.21f,0},{(p.length-.14f)*.01f,.0042f,(p.width-.12f)*.01f});
        disc(Silk,{-.5f*p.length+1.08f,top+.002f,1.91f},.28f,.012f);
        mark(p.code,{.28f,top+.012f,0},std::min(9.9f,p.length-3.2f),1.34f);
        // Two indexing witnesses on the underside; these are mould features.
        for(float sign:{-1.f,1.f})
            disc(Epoxy,{sign*(.5f*p.length-1.48f),bottom-.024f,0},.70f,.026f);
        Surface leg; leg.dipLeg();
        constexpr float depth=1.01f;
        for(int i=0;i<p.pins/2;++i) {
            const float x=p.pitch*(i-(p.pins/2-1)*.5f);
            for(float side:{-1.f,1.f}) {
                // Turn BOTH x and z axes on the opposite bank to preserve
                // winding. Centre the straight leg, not the bent envelope.
                place(layer[Tin],leg,{x,.94f,side*(half-.37f*depth)},
                      {side*p.leg/.74f*.01f,.0188f,side*depth*.01f});
                block(Tin,{x,-1.575f,side*half},p.leg,3.15f,.26f*depth);
            }
        }
    }

    void gullPart(const Item& p) {
        const bool msop=p.pins==10;
        const float base=msop?.10f:.14f,top=base+p.height;
        mould(Epoxy,{0,base+p.height*.5f,0},p.length,p.height,p.width);
        disc(Silk,{p.length*-.38f,top+.002f,p.width*.30f},msop?.12f:.18f,.010f);
        mark(p.code,{.06f,top+.009f,0},p.length*.79f,msop?.54f:.82f);
        for(int i=0;i<p.pins/2;++i)
            for(int side:{0,2})
                gull(side,p.pitch*(i-(p.pins/2-1)*.5f),p.width*.5f,p.span*.5f,
                     p.leg,msop?.70f:1.f,Foot::Loose);
    }

    // ST TDA2030A figure 31: bore centre is the drawing datum, NOT the
    // midpoint of the tab. Rounded bore and both flares are actual surfaces.
    void flange(float half,float first,float last,float centre,float thick,float hole) {
        auto& m=layer[Tin];
        const P low(0,0,centre), high(0,thick,centre);
        const std::array<P,6> rim{{
            {-half+.45f,0,first},{-half,0,first+.45f},{-half,0,last},
            {half,0,last},{half,0,first+.45f},{half-.45f,0,first}}};
        for(size_t k=0;k<rim.size();++k) {
            const P a=rim[k], b=rim[(k+1)%rim.size()];
            const int n=std::abs(a.x()-b.x())<1.f&&std::abs(a.z()-b.z())<1.f?1:18;
            auto ring=[&](int i) {
                const P v=a+(b-a)*(float(i)/n);
                const P dir=(v-low).normalized();
                const P bore=dir*(hole*.5f),lip=bore+dir*.08f;
                return std::array<P,6>{v,v+P(0,thick,0),high+lip,high+bore-P(0,.075f,0),
                                       low+bore+P(0,.075f,0),low+lip};
            };
            auto left=ring(0);
            for(int i=1;i<=n;++i) {
                const auto right=ring(i);
                for(size_t j=0;j<left.size();++j) {
                    const auto next=(j+1)%left.size();
                    m.quad(left[j],right[j],right[next],left[next]);
                }
                left=right;
            }
        }
    }

    void pentawatt(const Item& p) {
        // Centre the 25.30 mm envelope along z. Five leads alternate in depth.
        constexpr float origin=-12.65f, centre=origin+2.80f, resin=origin+6.30f;
        const float base=origin+p.length;
        flange(p.width*.5f,origin,resin+.45f,centre,1.30f,3.75f);
        mould(Epoxy,{0,1.28f,(resin+base)*.5f},p.width,2.56f,base-resin);
        mould(Epoxy,{0,(2.53f+p.height)*.5f,(resin+base)*.5f},p.width-.30f,p.height-2.53f,base-resin-.1f);
        mark(p.code,{0,p.height+.013f,resin+3.4f},7.50f,1.48f);
        disc(Epoxy,{0,p.height+.002f,base-1.43f},.63f,.028f);
        for(int i=0;i<5;++i) {
            const float x=(i-2)*p.pitch;
            const bool up=i%2==0;
            const float z=centre+(up?17.85f:15.75f);
            const float y=up?8.50f:4.50f;
            auto& s=layer[Tin];
            const auto station=[&](float depth,float elevation,float angle,float width) {
                const P at(x,elevation,depth),a(width*.5f,0,0);
                const P b(0,.225f*std::cos(angle),-.225f*std::sin(angle));
                return std::array<P,4>{at-a-b,at+a-b,at+a+b,at-a+b};
            };
            auto v=station(base-.14f,2.60f,0,1.20f);
            const auto next=[&](float depth,float h,float angle,float width) {
                auto w=station(depth,h,angle,width);
                for(int j=0;j<4;++j)s.quad(v[j],v[(j+1)%4],w[(j+1)%4],w[j]);
                v=w;
            };
            next(base+.80f,2.60f,0,1.20f);
            next(base+.94f,2.60f,0,p.leg);
            if(up) {
                next(z-2.48f,2.60f,0,p.leg);
                next(z-2.11f,2.72f,.66f,p.leg);
                next(z-1.93f,3.08f,1.23f,p.leg);
                next(z-.55f,y-.48f,1.23f,p.leg);
            } else {
                next(z-.99f,2.74f,.57f,p.leg);
                next(z-.44f,y-.42f,1.06f,p.leg);
            }
            next(z-.32f,y-.12f,.62f,p.leg);
            next(z,y,0,p.leg);
            next(centre+(up?22.50f:21.40f),y,0,p.leg);
            s.quad(v[0],v[1],v[2],v[3]);
        }
    }
    explicit Package(const Item& p) {
        switch(p.form) {
        case Shape::Dip: dip(p);break;
        case Shape::Gull: gullPart(p);break;
        case Shape::Pentawatt: pentawatt(p);break;
        case Shape::Carrier: Q_UNREACHABLE();
        }
        normalize();
    }
};
} // namespace detail

// RuntimeLoader trusts its source. Use the fixed, offline, attributed KiCad
// adaptation *only*, never a path supplied by a catalogue record or project.
// Its SHA pins the projected terminal pattern and marker audited independently.
// Recheck at each opening, even if the procedural fallback is already cached.
inline QUrl trustedSoic(const QString& packageDir) {
    if (packageDir.isEmpty()) return {};
    const QDir dir(packageDir);
    const auto verified=[&](const QString& name,qint64 limit,const char* sha,bool text=false) {
        QFile file(dir.filePath(name));
        if (!file.open(QIODevice::ReadOnly) || file.size()<1 || file.size()>limit) return false;
        auto bytes=file.read(limit+1);
        if (bytes.size()!=file.size() || bytes.size()>limit) return false;
        if (text) bytes.replace("\r\n","\n");
        return QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex()==sha;
    };
    const QString glb=QStringLiteral("SOIC-8.glb");
    if (!verified(glb,103216,"f326c598134216ccd7caeb57e6815ce8b703a3f2dc889c5a4d3647fb95e429cb")
        || !verified(QStringLiteral("SOIC-8.md"),4096,"89002c7a389520c0dd6bfb271d901f4694b47432c8b60768014bc038965cc29a",true)) return {};
    return QUrl::fromLocalFile(dir.absoluteFilePath(glb));
}

inline QVariantMap withLocalCad(QVariantMap data,const QString& dir) {
    if(data.value("code").toString()==QLatin1String("LM393")) {
        const auto url=trustedSoic(dir);
        if(!url.isEmpty())data.insert("cadUrl",url);
        else data.remove("cadUrl");
    }
    return data;
}

// Cache immutable Qt buffers lazily and separately from the live bench.
// A view may be open while exactly the same carrier is mounted on a board.
inline QVariantMap preview(QObject* owner,const QString& id,int index) {
    const auto* spec=get(id,index);
    if(!owner||!spec)return {};
    const auto& p=*spec;
    const QString key=QStringLiteral("packageView_")+QLatin1String(p.code);
    auto *cache=owner->findChild<QObject*>(key, Qt::FindDirectChildrenOnly);
    const auto directory=QCoreApplication::applicationDirPath()+QStringLiteral("/data/catalog/packages");
    if(cache)return withLocalCad(cache->property("packageData").toMap(),directory);
    cache=new QObject(owner);
    cache->setObjectName(key);
    P lo(100,100,100),hi(-100,-100,-100);
    QVariantList layers;
    auto collect=[&](QQuick3DGeometry* mesh,FinishParameters material) {
        const auto data=mesh->vertexData();
        for(qsizetype i=0;i+qsizetype(sizeof(Vertex))<=data.size();i+=sizeof(Vertex)) {
            Vertex v;
            std::memcpy(&v,data.constData()+i,sizeof v);
            const P point=P(v.x,v.y,v.z)/detail::scale;
            for(int k=0;k<3;++k) {
                lo[k]=std::min(lo[k],point[k]);hi[k]=std::max(hi[k],point[k]);
            }
        }
        layers.push_back(QVariantMap{{"mesh",QVariant::fromValue(mesh)},
            {"colour",QString::fromLatin1(material.colour)},{"metal",material.metal},
            {"rough",material.rough},{"coat",material.coat}});
    };
    if (p.form==Shape::Carrier) {
        carrier::visit(cache,p.type,collect);
    } else {
        detail::Package shape(p);
        for(int i=0;i<FinishCount;++i) {
            const auto& shell=shape.layer[i];
            if(!shell.indices.empty())
                collect(package::upload(cache,key+QString::number(i),shell),carrier::material(p.type,Finish(i)));
        }
    }
    const auto span=hi-lo;
    QVariantMap out{{"code",QString::fromLatin1(p.code)},{"title",QString::fromUtf8(p.title)},
        {"outline",QString::fromUtf8(p.outline)},{"source",QString::fromUtf8(p.source)},
        {"scope",QString::fromUtf8(p.limitation)},{"pitch",p.pitch},{"pins",p.pins},
        {"layers",layers},{"mm",1.f/detail::scale},{"centre",QVariant::fromValue((lo+hi)*.5f)},
        {"extent",QVariant::fromValue(span)}};
    cache->setProperty("packageData",out);
    return withLocalCad(out,directory);
}
} // namespace lab3d::package_view
