#include "CarrierGeometry.h"
#include "PackagePreview.h"
#include <QCoreApplication>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <set>
#include <vector>

// Tests the buffers consumed by Qt Quick 3D. No GL context, imported mesh,
// reference image, automatic circuit equivalence or firmware claim.
namespace {
using namespace lab3d::carrier;
using V=lab3d::package::detail::Vertex;
using P=QVector3D;
using Surface=lab3d::package::detail::Surface;
constexpr auto mm=1.f/detail::unit;
bool near(float x,float y) { return std::abs(x-y)<.002f; }
P point(const V& v) {return P(v.x,v.y,v.z)*mm;}
P normal(const V& v) {return {v.nx,v.ny,v.nz};}

int checks=0,errors=0;
void check(const char* name,bool ok) {
    ++checks;
    if (!ok) {++errors; std::cerr<<"FAIL "<<name<<'\n';}
}

struct Example {
    Type kind;
    const char* name;
    float width,depth,top,anchor;
};
constexpr Example examples[]={
    {Type::Mcu,"MCU_BOARD",26,16,3.166f,10.16f},
    {Type::Risc,"RISCV",26,16,2.575f,10.16f},
    {Type::Fpga,"FPGA",26,16,3.280f,10.16f},
    {Type::Memory,"MEM_IC",19.5f,7.6f,3.186f,7.62f},
    {Type::Ecg,"ECG_MOD",19.5f,7.6f,2.440f,7.62f},
    {Type::Plc,"PLC_MOD",19.5f,7.6f,10.1f,7.62f},
    // Bond apex at t=.4: 2.171*.648 + 1.708*.352 + .75*.432 + .69*.288 + ~.0125.
    {Type::Die,"VLSI_DIE",19.5f,7.6f,2.543f,7.62f},
    {Type::Sink,"HEATSINK",22,16,12.25f,7.62f},
    // Additional demonstration carriers. Dimensions describe their built
    // envelopes, not the envelopes of commercial VNA/PLC instruments.
    {Type::InAmp,"INAMP_IC",19.5f,7.6f,3.280f,7.62f},
    {Type::RfIc,"RF_IC",19.5f,7.6f,2.800f,7.62f},
    {Type::MsiIc,"MSI_IC",19.5f,7.6f,3.220f,7.62f},
    {Type::VinstPod,"VINST_POD",26,16,6.90f,10.16f},
    {Type::RfMod,"RF_MOD",26,16,4.96f,10.16f},
    {Type::PcbCoupon,"PCB_COUPON",26,16,2.001f,10.16f},
    {Type::PhysRig,"PHYS_RIG",26,16,8.35f,10.16f}
};
static_assert(std::size(examples)==styles.size());

bool has(const Surface& s,float x,float y,float z) {
    return std::any_of(s.vertices.begin(),s.vertices.end(),[&](const V& v) {
        const auto p=point(v);
        return near(p.x(),x)&&near(p.y(),y)&&near(p.z(),z);
    });
}
void verifyShape(const Example& e,const detail::Model& m) {
    const auto& tin=m.layer[Tin];
    const auto& gold=m.layer[Gold];
    const auto& mask=m.layer[Mask];
    const auto& anchor=m.layer[e.kind==Type::Sink?Trace:Tin];
    for (float sign:{-1.f,1.f})
        check("socket/solder anchor",e.kind==Type::Sink
              ?has(anchor,sign*e.anchor+.212f,-.42f,0)
              :has(anchor,sign*e.anchor+.205f,-.28f,0));
    switch (e.kind) {
    case Type::Mcu:
        for (int i=0;i<16;++i) {
            const float u=.5f*(i-7.5f);
            check("LQFP64 two edges of gull wing at 12 mm span",
                  has(tin,u-.11f,1.658f,6)&&has(tin,u+.11f,1.658f,6)&&
                  has(tin,-u+.11f,1.658f,-6)&&has(tin,-u-.11f,1.658f,-6)&&
                  has(tin,6,1.658f,-u+.11f)&&has(tin,6,1.658f,-u-.11f)&&
                  has(tin,-6,1.658f,u-.11f)&&has(tin,-6,1.658f,u+.11f));
        }
        break;
    case Type::Risc: case Type::Ecg: {
        const bool ecg=e.kind==Type::Ecg;
        const int n=ecg?5:12;
        const float r=(ecg?2.f:3.5f)+.24f;
        for (int i=0;i<n;++i) {
            const float u=.5f*(i-(n-1)*.5f);
            check("leadless package contact land, all sides",has(tin,u+.12f,1.756f,r)&&
                  has(tin,-u-.12f,1.756f,-r)&&has(tin,r,1.756f,-u+.12f)&&has(tin,-r,1.756f,u-.12f));
        }
        break;
    }
    case Type::Fpga: {
        // Test the actual equators at both sides of every ball, not just a draw count.
        std::set<std::pair<int,int>> xy;
        for (auto v:tin.vertices) {
            const auto p=point(v);
            if (near(p.y(),1.78f))
                xy.emplace(std::lround(1000*p.x()),std::lround(1000*p.z()));
        }
        int count=0;
        for (int i=-6800;i<=6800;i+=800)
            for (int j=-6800;j<=6800;j+=800)
                count+=xy.contains({i-230,j})&&xy.contains({i+230,j});
        check("CSG324: 18 x 18 solder ball centres",count==324);
        break;
    }
    case Type::Memory:
        for (int i=0;i<4;++i) {
            const float u=1.27f*(i-1.5f);
            check("SOIC8 lead pitch and 6 mm span",has(tin,u-.2f,1.658f,3)&&
                  has(tin,u+.2f,1.658f,3)&&has(tin,-u-.2f,1.658f,-3)&&has(tin,-u+.2f,1.658f,-3));
        }
        break;
    case Type::Plc:
        check("terminal pitch and height",has(m.layer[Accent],-3.04f-1.75f+1.54f,10.1f,-.4f)&&
              has(m.layer[Accent],-3.04f+1.75f+1.54f,10.1f,-.4f));
        break;
    case Type::Die: {
        int strands=0;
        for (const auto& v:gold.vertices) {
            const auto p=point(v);
            if (p.y()>2.28f) ++strands;
        }
        check("wire bonds stand clear of the die",strands>=32*6*3);
        break;
    }
    case Type::Sink:
        for (int i=0;i<6;++i) {
            const auto x=-9.f+i*3.6f;
            check("fin root and crest at both ends",has(mask,x-.38f,12.25f,8)&&
                  has(mask,x+.38f,12.25f,-8)&&has(mask,x+1.13f,3,8)&&has(mask,x-1.13f,3,-8));
        }
        break;
    case Type::InAmp: case Type::RfIc: case Type::MsiIc: {
        // Independent check of both banks on the assembled demo board.
        const bool ina=e.kind==Type::InAmp, rf=e.kind==Type::RfIc;
        const int perBank=ina?4:rf?5:8;
        const float centre=ina?-1.6f:rf?-2.2f:0.f;
        const float pitch=rf?.50f:1.27f;
        const float reach=rf?2.45f:3.f;
        const float half=rf?.11f:.20f;
        for (int i=0;i<perBank;++i) {
            const float u=centre+pitch*(i-(perBank-1)*.5f);
            for (float side:{-1.f,1.f})
                check("IC: two tip edges per stamped lead",has(tin,u-half,1.658f,side*reach)
                      &&has(tin,u+half,1.658f,side*reach));
            if(!rf)
                for(float side:{-1.f,1.f})
                    check("TI SOIC: 1.55 x .60 land, 5.40 mm row spacing",
                          has(tin,u-.30f,1.68f,side*1.925f)&&has(tin,u+.30f,1.68f,side*3.475f));
        }
        if (ina) {
            // Measure actual generated coordinates rather than formula constants.
            P lo(100,100,100),hi(-100,-100,-100);
            for (const auto& vertex:m.layer[Epoxy].vertices) {
                const auto p=point(vertex);
                if (p.x()>.9f || p.y()<1.60f) continue;
                for (int k=0;k<3;++k) {
                    lo[k]=std::min(lo[k],p[k]);
                    hi[k]=std::max(hi[k],p[k]);
                }
            }
            const P span=hi-lo;
            check("D0008A: mould length, width and height",near(span.x(),4.9f)
                &&near(span.z(),3.90f)&&near(span.y(),1.45f));
            for (int i=0;i<4;++i) for (float sign:{-1.f,1.f}) {
                float seat=100,entry=100;
                const float x=-1.6f+1.27f*(i-1.5f);
                for (const auto& vertex:tin.vertices) {
                    const auto p=point(vertex);
                    if(!near(std::abs(p.x()-x),.2f))continue;
                    if(near(p.z(),sign*3.f))seat=std::min(seat,p.y());
                    if(near(p.z(),sign*1.86f))entry=std::min(entry,p.y());
                }
                const float clearance=lo.y()-seat;
                check("D0008A: clearance 0.11-0.25 mm and <=1.75 mm high",
                    near(clearance,.147f)&&clearance>=.11f&&clearance<=.25f&&hi.y()-seat<=1.75f);
                check("D0008A: shoulder still enters mould",entry>lo.y()&&entry+.14f<hi.y());
            }
            for (float z:{-1.7f,1.7f})
                check("INA test lands",has(gold,6.75f,1.63f,z));
        }
        if (rf)
            check("DDS oscillator pin-one",has(gold,1.83f,2.77f,.9f));
        break;
    }
    case Type::VinstPod:
        for (float z:{-3.4f,3.4f}) {
            check("two coax dielectrics",has(m.layer[Ceramic],9.52f,5.78f,z));
            check("two coax contacts",has(gold,9.06f,5.90f,z));
        }
        check("separate sweep and display",has(m.layer[Silicon],3.1f,6.87f,4.4f)
              &&!m.layer[Accent].indices.empty());
        break;
    case Type::RfMod:
        for (float z:{-6.f,6.f})
            for(int i=-4;i<=4;++i)
                check("RF ground via with mask relief",has(gold,i*2.1f+.42f,1.65f,z)
                      &&has(m.layer[Epoxy],i*2.1f+.18f,1.70f,z));
        check("RF launch dielectric",has(m.layer[Ceramic],-8.85f,4.78f,0));
        break;
    case Type::PcbCoupon:
        check("exposed thermal land",has(gold,-2.10f,1.69f,2.10f)&&has(gold,2.10f,1.69f,-2.10f));
        for(int i=0;i<8;++i) {
            const float a=(i-3.5f)*.68f+.17f;
            for(float s:{-1.f,1.f})
                check("QFN test lands, 32 outer tips",has(gold,a,1.69f,s*3.875f)
                      &&has(gold,s*3.875f,1.69f,a));
        }
        break;
    case Type::PhysRig:
        for (float x:{-5.4f,5.4f})
            check("twin windings, upper and lower flanges",
                  has(m.layer[Accent],x+3.95f,3.95f,0)&&has(m.layer[Accent],x-3.95f,5.75f,0)
                  &&has(m.layer[Epoxy],x+4.3f,1.6f,0)&&has(m.layer[Epoxy],x-4.3f,7.55f,0));
        check("probe post",has(gold,.75f,6.8f,0)&&has(gold,0,7.60f,0));
        break;
    }
}
void run(QObject& owner,const Example& e) {
    std::cout<<e.name<<": ";
    detail::Model m(e.kind);
    size_t vertices=0, triangles=0, badIndices=0, badNormals=0, tiny=0, reversed=0;
    float x1=0,x2=0,h=0,z1=0,z2=0;
    std::vector<const Surface*> batches;
    for (const auto& s:m.layer) {
        if (s.indices.empty()) continue;
        batches.push_back(&s);
        vertices+=s.vertices.size();
        triangles+=s.indices.size()/3;
        check("16-bit indices / triangle alignment",s.vertices.size()<=65535&&s.indices.size()%3==0);
        for (const auto& v:s.vertices) {
            const auto p=point(v);
            x1=std::min(x1,p.x());x2=std::max(x2,p.x());
            z1=std::min(z1,p.z());z2=std::max(z2,p.z());h=std::max(h,p.y());
            badNormals+=!(std::isfinite(p.lengthSquared())&&near(normal(v).lengthSquared(),1));
        }
        for (size_t i=0;i+2<s.indices.size();i+=3) {
            const auto a=s.indices[i],b=s.indices[i+1],c=s.indices[i+2];
            if (std::max({a,b,c})>=s.vertices.size()) {++badIndices;continue;}
            const auto& va=s.vertices[a];
            const auto& vb=s.vertices[b];
            const auto& vc=s.vertices[c];
            const auto cross=P::crossProduct(point(vb)-point(va),point(vc)-point(va));
            if (cross.lengthSquared()<1.e-14f) ++tiny;
            else if (P::dotProduct(cross,normal(va)+normal(vb)+normal(vc))<=0) ++reversed;
        }
    }
    std::cout<<vertices<<" vertices, "<<triangles<<" triangles, "<<batches.size()
             <<" material batches; "<<x2-x1<<" x "<<z2-z1<<" mm; top "<<h
             <<" mm; invalid normals "<<badNormals<<"; tiny "<<tiny<<"; reversed "<<reversed<<'\n';
    check("finite, unit normals",!badNormals);
    check("valid triangles",!badIndices&&!tiny&&!reversed);
    check("envelope in mm",near(-2*x1,e.width)&&near(2*x2,e.width)&&
          near(-2*z1,e.depth)&&near(2*z2,e.depth)&&near(h,e.top));
    check("draw/mesh budget",batches.size()>=2&&batches.size()<=11&&vertices<65536);
    verifyShape(e,m);
    std::vector<const QQuick3DGeometry*> initial;
    for (int attempt=0;attempt<2;++attempt) {
        size_t i=0;
        visit(&owner,e.kind,[&](QQuick3DGeometry* g,FinishParameters p) {
            if (i>=batches.size()) {check("unexpected material",false);return;}
            const auto& s=*batches[i];
            const auto vb=g->vertexData(),ib=g->indexData();
            check("Qt buffer matches the checked surface",vb.size()==qsizetype(s.vertices.size()*sizeof(V))&&
                  ib.size()==qsizetype(s.indices.size()*sizeof(quint16))&&
                  !std::memcmp(vb.constData(),s.vertices.data(),size_t(vb.size()))&&
                  !std::memcmp(ib.constData(),s.indices.data(),size_t(ib.size())));
            check("PBR range",p.colour[0]=='#'&&p.metal>=0&&p.metal<=1&&
                  p.rough>0&&p.rough<=1&&p.coat>=0&&p.coat<=1);
            if (attempt==0) initial.push_back(g);
            else check("same Qt geometry after reload",i<initial.size()&&initial[i]==g);
            ++i;
        });
        check("complete material pass",i==batches.size());
    }
}
namespace view=lab3d::package_view;
struct Loose {
    const char* id;
    int legs;
    float pitch, width, row, height, wing;
};
// Independent mechanical dimensions; row is from tail to tail on PDIP,
// stamp to stamp on SMD. It is NOT the footprint's pad spacing.
constexpr Loose references[]={
    {"AD620",8,2.54f,9.27f,7.62f,3.30f,.48f},
    {"LM393",8,1.27f,4.90f,6.00f,1.45f,.40f},
    {"TDA2030A",5,1.70f,10.30f,6.80f,4.60f,.90f},
    {"CD4051B",16,2.54f,19.30f,7.62f,3.35f,.48f},
    {"AD9833",10,.50f,3.00f,4.90f,.85f,.22f},
    {"74LS74A",14,2.54f,19.30f,7.62f,3.35f,.48f},
    {"74LS193",16,2.54f,19.30f,7.62f,3.35f,.48f},
    {"74LS245",20,2.54f,24.33f,7.62f,3.55f,.48f}
};
void checkLoose(const view::Item& p,const Loose& ref) {
    std::cout<<"Inspect "<<p.code<<": ";
    const view::detail::Package part(p);
    const auto& tin=part.layer[Tin];
    const auto& body=part.layer[Epoxy];
    check("nominal lead count, pitch",p.pins==ref.legs&&near(p.pitch,ref.pitch));
    check("metal, mould and legible ink",!tin.indices.empty()&&!body.indices.empty()
          &&!part.layer[Silk].indices.empty());
    float x0=100,x1=-100,z0=100,z1=-100,y0=100,y1=-100;
    size_t invalid=0,count=0;
    for (const auto& s:part.layer) {
        if (s.indices.empty()) continue;
        check("preview index format",s.vertices.size()<=65535&&s.indices.size()%3==0);
        for (const auto& v:s.vertices) {
            const auto q=point(v);
            invalid+=!(std::isfinite(q.lengthSquared())&&near(normal(v).lengthSquared(),1.f));
            x0=std::min(x0,q.x());x1=std::max(x1,q.x());
            z0=std::min(z0,q.z());z1=std::max(z1,q.z());
            y0=std::min(y0,q.y());y1=std::max(y1,q.y());
        }
        for(size_t j=0;j+2<s.indices.size();j+=3) {
            ++count;
            const auto a=s.indices[j],b=s.indices[j+1],c=s.indices[j+2];
            if (std::max({a,b,c})>=s.vertices.size()) {++invalid;continue;}
            const V& va=s.vertices[a];const V& vb=s.vertices[b];const V& vc=s.vertices[c];
            const auto n=P::crossProduct(point(vb)-point(va),point(vc)-point(va));
            invalid+=n.lengthSquared()<1.e-14f||P::dotProduct(n,normal(va)+normal(vb)+normal(vc))<=0;
        }
    }
    std::cout<<x1-x0<<" x "<<z1-z0<<" x "<<y1-y0<<" mm, triangles "<<count<<" invalid "<<invalid<<'\n';
    check("preview normals, area and winding",count>0&&!invalid);
    check("width",near(x1-x0,ref.width));
    if (p.form==view::Shape::Pentawatt) {
        check("Pentawatt outline",near(z1-z0,25.30f)&&near(y0,0)&&near(y1,8.725f));
        for(int i=0;i<5;++i) {
            const float x=(i-2)*1.7f, y=i%2?4.50f:8.50f, z=i%2?11.55f:12.65f;
            check("staggered bank",has(tin,x-.45f,y-.225f,z)&&has(tin,x+.45f,y+.225f,z));
        }
        float bore=100.f;
        for(const auto& v:tin.vertices) {
            auto q=point(v);q.setY(0);q.setZ(q.z()+9.85f);
            bore=std::min(bore,q.length());
        }
        check("3.75 mm bore",near(2.f*bore,3.75f));
        return;
    }
    const bool dip=p.form==view::Shape::Dip;
    const float base=dip?.35f:p.pins==10?.10f:.14f;
    check("height incl. pin-one ink",near(y1,ref.height+base+(dip?.014f:.012f)));
    check("seat and span",near(y0,dip?-3.15f:0.f)&&near(z1-z0,ref.row+(dip?.2626f:0.f)));
    for(int i=0;i<ref.legs/2;++i) {
        const float x=ref.pitch*(i-(ref.legs/2-1)*.5f);
        for (float side:{-1.f,1.f}) {
            const float tip=side*(.5f*ref.row+(dip?.1313f:0.f));
            check("mechanical tip, both banks",has(tin,x-.5f*ref.wing,y0,tip)
                  &&has(tin,x+.5f*ref.wing,y0,tip));
        }
    }
}

void checkInspector(QObject& owner) {
    std::set<std::string> seen, families;
    std::set<const QQuick3DGeometry*> unique;
    check("null owner",view::preview(nullptr,view::amp,0).isEmpty());
    const qsizetype initial=owner.children().size();
    check("unknown id or variant never returns a substitute",
          view::preview(&owner,"",0).isEmpty()&&view::preview(&owner,"bad_id",0).isEmpty()
          &&view::preview(&owner,view::amp,-1).isEmpty()&&view::preview(&owner,view::amp,4).isEmpty());
    check("no allocation for rejected lookup",owner.children().size()==initial);
    for(const auto& ref:references) {
        const auto* spec=std::find_if(std::begin(view::parts),std::end(view::parts),[&](const auto& p){
            return std::strcmp(ref.id,p.code)==0;
        });
        check("loose part is present",spec!=std::end(view::parts));
        if(spec!=std::end(view::parts))checkLoose(*spec,ref);
    }
    for(const auto& p:view::parts) {
        check("one unique reference",seen.insert(p.code).second);
        if (!families.insert(p.family).second) continue;
        const auto list=view::options(p.family);
        check("family contains inspector entries",list.size()>0);
        for(int i=0;i<list.size();++i) {
            const auto* item=view::get(p.family,i);
            if (!item) {check("lookup",false);continue;}
            const auto got=view::preview(&owner,p.family,i);
            const auto size=got["extent"].value<P>(),centre=got["centre"].value<P>();
            const auto layers=got["layers"].toList();
            check("matching title and mechanical scope",list[i]==got["title"].toString()&&
                  got["code"]==item->code&&!got["scope"].toString().isEmpty()&&
                  !got["source"].toString().isEmpty()&&!got["outline"].toString().isEmpty());
            check("finite bounds in mm",size.x()>2&&size.y()>.5f&&size.z()>2&&size.length()<40
                  &&near(got["mm"].toFloat(),mm)&&centre.length()<15);
            check("multiple physical materials",layers.size()>=2&&layers.size()<=FinishCount);
            if (got.value("code").toString()==QLatin1String("LM393")) {
                const auto empty=view::withLocalCad(got,QCoreApplication::applicationDirPath()+"/no-such-cad");
                check("no CAD or license: no unverified URL and generic geometry available",
                      !empty.contains("cadUrl") && empty.value("layers").toList()==layers
                      && empty.value("outline").toString()==QLatin1String("SOIC-8"));
            } else {
                check("SOIC-8 CAD is exclusive to the LM393 demonstration",!got.contains("cadUrl"));
            }
            const auto second=view::preview(&owner,p.family,i)["layers"].toList();
            check("retains layer count",second.size()==layers.size());
            for(qsizetype j=0;j<layers.size();++j) {
                const auto m=layers[j].toMap();
                auto *g=m["mesh"].value<QQuick3DGeometry*>();
                check("distinct geometry from all other models",g&&unique.insert(g).second&&
                      g->parent()&&g->parent()!=&owner&&g->parent()->parent()==&owner);
                check("reuse on reopening",g&&j<second.size()&&g==second[j].toMap()["mesh"].value<QQuick3DGeometry*>());
                check("PBR constants",m["colour"].toString().startsWith('#')&&
                      m["metal"].toFloat()>=0&&m["metal"].toFloat()<=1&&m["coat"].toFloat()>=0
                      &&m["coat"].toFloat()<=1&&m["rough"].toFloat()>0&&m["rough"].toFloat()<=1);
            }
        }
        check("no fallback for past-end index",view::preview(&owner,p.family,list.size()).isEmpty());
    }
    check("complete mechanical viewer",seen.size()==23&&families.size()==14&&owner.children().size()==initial+23);
    for (const auto& ch:{"H","Y"}) {
        Surface glyph; glyph.stamp(ch);
        check("PHYS label has stroke geometry",!glyph.indices.empty());
    }
    // New RM-10 has a longer stamped leg. Also test the previous failure
    // in isolation: fixed folds became collinear on a .85-mm overhang.
    detail::Model tiny;
    tiny.gull(0,0.f,1.5f,2.35f,.24f);
    const auto& shell=tiny.layer[Tin];
    bool valid=!shell.indices.empty();
    for(const auto& v:shell.vertices) valid=valid&&near(normal(v).lengthSquared(),1.f);
    for(size_t i=0;i+2<shell.indices.size();i+=3) {
        const auto at=[&](size_t j){return point(shell.vertices[shell.indices[i+j]]);};
        valid=valid&&P::crossProduct(at(1)-at(0),at(2)-at(0)).lengthSquared()>1.e-14f;
    }
    check("regression: .85 mm short lead must not collapse",valid);
}
} // namespace

int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    QObject owner;
    for (auto e:examples) run(owner,e);
    checkInspector(owner);
    std::cout<<"carrier geometry: "<<checks-errors<<'/'<<checks<<" checks passed\n";
    return errors?1:0;
}
