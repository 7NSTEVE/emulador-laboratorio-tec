#pragma once
#include "PackageGeometry.h"
#include <array>
#include <algorithm>

// Mechanical examples on two-anchor demonstration carriers, not additional
// electrical pins or catalog SKU assertions. All construction dimensions are
// millimetres; only the last transform converts them to the scene's metres.
namespace lab3d::carrier {
enum class Type {
    Mcu, Risc, Fpga, Memory, Ecg, Plc, Die, Sink,
    InAmp, RfIc, MsiIc, VinstPod, RfMod, PcbCoupon, PhysRig
};

struct Style {
    float width, depth, stand, halfPitch;
    const char* mask;
    const char* tracks;
};
inline constexpr std::array<Style,15> styles{{
    {26,16,1.5f,10.16f,"#14523F","#28745A"},
    {26,16,1.5f,10.16f,"#801E29","#A93B38"},
    {26,16,1.5f,10.16f,"#18396B","#275685"},
    {19.5f,7.6f,1.4f,7.62f,"#24302D","#39534A"},
    {19.5f,7.6f,1.4f,7.62f,"#951D31","#B83D45"},
    {19.5f,7.6f,1.4f,7.62f,"#1B5547","#347662"},
    {19.5f,7.6f,1.4f,7.62f,"#243C5A","#3C5C78"},
    {22,16,1,7.62f,"#252C34","#3C444D"},
    {19.5f,7.6f,1.4f,7.62f,"#2F4838","#4D6D58"},
    {19.5f,7.6f,1.4f,7.62f,"#3C2359","#614186"},
    {19.5f,7.6f,1.4f,7.62f,"#164A32","#2B7351"},
    {26,16,1.5f,10.16f,"#1F242B","#37404C"},
    {26,16,1.5f,10.16f,"#134E4A","#237871"},
    {26,16,1.5f,10.16f,"#194578","#2F6CA8"},
    {26,16,1.5f,10.16f,"#5E3A24","#87583B"}
}};
inline constexpr Style style(Type k) { return styles[static_cast<size_t>(k)]; }

// Batch details by physical finish. Even the 324 solder balls, exposed leads,
// footprints, solder fillets and MLCC caps share ONE tin mesh per carrier.
enum Finish { Mask, Trace, Edge, Tin, Gold, Epoxy, Ceramic, Silk, Accent, Silicon,
              Oxide, FinishCount };
struct FinishParameters { const char* colour; double metal, rough, coat; };
inline FinishParameters material(Type k, Finish f) {
    const auto s=style(k);
    if (k==Type::Sink)
        return f==Mask ? FinishParameters{s.mask,.68,.38,.06}
                       : FinishParameters{s.tracks,.78,.28,.04};
    constexpr std::array<FinishParameters,FinishCount> palette{{
        {"",.04,.38,.24}, {"",.12,.33,.26}, {"#A28251",.02,.69,0},
        {"#BFC3C4",.82,.29,.06}, {"#DCAD57",.84,.25,.10},
        {"#202329",.025,.54,.01}, {"#C1A17D",.04,.42,.13},
        {"#D5D5C9",.01,.55,0}, {"#105D62",.03,.39,.16},
        {"#405478",.53,.21,.42}, {"#8A708E",.47,.27,.22}
    }};
    auto p=palette[f];
    if (f==Mask) p.colour=s.mask;
    if (f==Trace) p.colour=s.tracks;
    if (f==Accent && k==Type::Risc) p.colour="#97463C";
    if (f==Accent && k==Type::Ecg) p.colour="#5C242D";
    if (f==Accent && k==Type::VinstPod) { p.colour="#22D3EE"; p.metal=.05; p.rough=.20; }
    if (f==Accent && k==Type::PhysRig) { p.colour="#B86B35"; p.metal=.86; p.rough=.24; p.coat=.18; }
    if (f==Accent && k==Type::InAmp) { p.colour="#2563EB"; p.metal=.05; p.rough=.30; }
    return p;
}

namespace detail {
using P=QVector3D;
using Surface=package::detail::Surface;
using Station=package::detail::Station;
constexpr float pi=Surface::pi;
constexpr float boardTop=1.60f;
constexpr float unit=100.f/28.f; // ±14 mm available, same bounds as #Cube
struct Model {
    std::array<Surface,FinishCount> layer;

    static void place(Surface& dst,const Surface& src,P at,P scale) {
        const auto base=dst.vertices.size();
        Q_ASSERT(base+src.vertices.size()<=65535);
        for (const auto& v:src.vertices) {
            const auto p=at+P(v.x,v.y,v.z)*scale;
            const auto n=(P(v.nx,v.ny,v.nz)/scale).normalized();
            dst.vertices.push_back({p.x(),p.y(),p.z(),n.x(),n.y(),n.z()});
        }
        for (auto i:src.indices) dst.indices.push_back(quint16(base+i));
    }
    void mould(Finish f,P at,float w,float h,float d) {
        static const auto body=[](){ Surface s; s.beveledBox(); return s; }();
        place(layer[f],body,at,P(w,h,d)*.01f);
    }
    // Two long flat edges, top facing +Y; just a thin mask/silkscreen film.
    void line(Finish f,float y,float x,float z,float u,float v,float width) {
        const auto n=P(z-v,0,u-x).normalized()*(width*.5f);
        const P a(x,y,z),b(u,y,v);
        layer[f].quad(a+n,b+n,b-n,a-n);
    }
    void block(Finish f,P at,float w,float h,float d) {
        const P x(w*.5f,0,0),y(0,h*.5f,0),z(0,0,d*.5f);
        auto face=[&](P n,P a,P b) {
            auto p=at+n;
            layer[f].quad(p-a-b,p+a-b,p+a+b,p-a+b);
        };
        face(z,x,y);face(-z,y,x);face(x,y,z);face(-x,z,y);
        face(y,z,x);face(-y,x,z);
    }
    // Closed or open profile in (height,radius); the vertical axis is +Y.
    void lathe(Finish f,P at,std::initializer_list<Station> path,int steps=16) {
        auto& s=layer[f];
        for (auto i=path.begin();i!=path.end();++i) {
            const auto a=i==path.begin()?i:i-1, b=i+1==path.end()?i:i+1;
            const auto n=P(b->t-a->t,a->r-b->r,0).normalized();
            for (int j=0;j<=steps;++j) {
                const float angle=2.f*pi*j/steps, c=std::cos(angle), t=std::sin(angle);
                s.vertices.push_back({at.x()+i->r*c,at.y()+i->t,at.z()+i->r*t,
                                      c*n.x(),n.y(),t*n.x()});
            }
            if (i!=path.begin()) s.connect(steps,(i-1)->r==0,i->r==0);
        }
    }
    void disc(Finish f,P at,float radius,float height) {
        lathe(f,at,{{0,radius},{height*.75f,radius},{height,.88f*radius},{height,0}});
    }
    void mark(std::string_view label,P top,float width,float height) {
        Surface ink;
        ink.stamp(label);
        auto& s=layer[Silk];
        const auto base=s.vertices.size();
        for (const auto& v:ink.vertices)
            s.vertices.push_back({top.x()+v.x*.01f*width,top.y(),top.z()-v.y*.01f*height,0,1,0});
        for (auto i:ink.indices) s.indices.push_back(quint16(base+i));
    }
    void passive(float x,float z,bool dark=false) {
        // Nominal 1608 metric body. Separate end metallization and weld feet.
        block(dark?Epoxy:Ceramic,{x,2.045f,z},1.08f,.74f,.77f);
        for (float side:{-1.f,1.f}) {
            block(Tin,{x+side*.66f,2.04f,z},.28f,.8f,.8f);
            block(Tin,{x+side*.74f,1.65f,z},.50f,.10f,.88f);
        }
    }
    void carrierBoard(Type k) {
        const auto s=style(k);
        mould(Edge,{0,.80f,0},s.width,1.41f,s.depth);
        for (float y:{.055f,1.545f}) mould(Mask,{0,y,0},s.width,.11f,s.depth);
        for (float sign:{-1.f,1.f}) {
            const auto x=s.halfPitch*sign;
            // Match two actual underside supports, including the solder meniscus.
            disc(Gold,{x,1.598f,0},.81f,.035f);
            lathe(Tin,{x,1.631f,0},{{0,.62f},{.075f,.48f},{.14f,.34f},{.28f,.26f},
                                      {.36f,.25f},{.37f,0}});
            lathe(Tin,{x,0,0},{{-.28f,.205f},{-.15f,.30f},{-.03f,.48f},{0,.59f}});
            for (float z:{-1.f,1.f}) {
                // Registration cross and ENIG test lands are not virtual sockets.
                const float end=(s.width*.5f-1.07f)*sign;
                const float edge=(s.depth*.5f-.8f)*z;
                line(Silk,1.629f,end,edge,end-1.32f*sign,edge,.13f);
                line(Silk,1.629f,end,edge,end,edge-z*.65f,.13f);
                if (s.depth>8) {
                    for (int i=1;i<=2;++i) {
                        const auto zz=z*i*2.54f;
                        line(Trace,1.615f,end,zz,sign*8.1f,zz,.20f);
                        disc(Gold,{end,1.625f,zz},.58f,.036f);
                        disc(Epoxy,{end,1.661f,zz},.24f,.015f);
                    }
                } else {
                    line(Trace,1.615f,end,2*z,sign*5.7f,2*z,.19f);
                    disc(Gold,{end,1.624f,2*z},.42f,.039f);
                }
            }
        }
    }

    static P facePoint(int face,float u,float h,float v) {
        switch (face) {
        case 0: return {u,h,v};
        case 1: return {v,h,-u};
        case 2: return {-u,h,-v};
        default:return {-v,h,u};
        }
    }
    // Reflowed gull-wing lead. Its side wall and the folded shoulder share
    // their edge, not their shading normal. No exposed axial wires on QFN.
    enum class Foot { Generic, Soic, Loose };
    void gull(int side,float u,float edge,float tip,float width,
              float shoulder=1.f,Foot foot=Foot::Generic) {
        auto& s=layer[Tin];
        const auto pos=[&](float sign,float d,float y) {
            const float datum=foot==Foot::Loose?0.f:boardTop+.058f;
            return facePoint(side,u+sign*.5f*width,datum+(y-.058f)*shoulder,d);
        };
        // Keep successive folds strictly separated. A fixed heel and toe
        // overlap for a short lead and generate 4 zero-area faces per pin.
        const float stride=std::min(1.f,(tip-edge)/.95f);
        const Station steps[]={{.735f,edge-.09f},{.735f,edge+.16f*stride},
                               {.70f,edge+.23f*stride},{.61f,edge+.27f*stride},
                               {.20f,tip-.58f*stride},{.105f,tip-.53f*stride},
                               {.058f,tip-.43f*stride},{.058f,tip}};
        auto corners=[&](Station p) {
            return std::array<P,4>{pos(-1,p.r,p.t),pos(-1,p.r,p.t+.14f),
                                   pos(1,p.r,p.t+.14f),pos(1,p.r,p.t)};
        };
        auto a=corners(steps[0]);
        for (size_t i=1;i<std::size(steps);++i) {
            const auto b=corners(steps[i]);
            for (int j=0;j<4;++j) s.quad(a[j],b[j],b[(j+1)%4],a[(j+1)%4]);
            a=b;
        }
        s.quad(a[3],a[2],a[1],a[0]);
        if (foot==Foot::Loose) return;
        // TI D0008A / D0016A sample lands: 1.55 x .60, 5.40 row spacing.
        const float along=foot==Foot::Soic?1.55f:.89f;
        const float across=foot==Foot::Soic?.60f:width+.10f;
        const auto pad=facePoint(side,u,boardTop+.04f,foot==Foot::Soic?2.70f:tip-.11f);
        block(Tin,pad,side%2?along:across,.08f,side%2?across:along);
    }
    void chip(Type k) {
        const bool mem=k==Type::Memory, mcu=k==Type::Mcu, ecg=k==Type::Ecg;
        // Family outline only: TI D0008A, ST LQFP64, ADI CP-20-8 and TI RGZ.
        const float w=mem?4.90f:mcu?10.f:ecg?4.f:7.f;
        const float d=mem?3.90f:w;
        const float h=mem?1.42f:mcu?1.40f:ecg?.75f:.9f;
        const float foot=(mem||mcu)?.145f:.054f;
        const float y=boardTop+foot;
        const float leadWidth=mem?.40f:mcu?.22f:.24f;
        const int count=mem?4:mcu?16:ecg?5:12;
        const float pitch=mem?1.27f:.5f;
        const float toe=mem?3.f:mcu?6.f:d*.5f+.24f;
        mould(Epoxy,{0,y+h*.5f,0},w,h,d);
        disc(Trace,{-.37f*w,y+h-.008f,.34f*d},std::min(.34f,.052f*d),.022f);
        mark(mem?"MEM":mcu?"MCU":ecg?"ECG":"RV32",{0,y+h+.021f,0},w*.58f,w*.19f);
        for (int side=0;side<4;++side) {
            if (mem && side%2) continue;
            for (int i=0;i<count;++i) {
                const float u=(i-.5f*(count-1))*pitch;
                if (mem||mcu) gull(side,u,d*.5f,toe,leadWidth,1.f,mem?Foot::Soic:Foot::Generic);
                else {
                    const float l=.59f;
                    const auto p=facePoint(side,u,boardTop+.078f,toe-l*.5f);
                    block(Tin,p,side%2?l:leadWidth,.156f,side%2?leadWidth:l);
                }
                const float extent=mem?.43f:ecg?.82f:mcu?1.1f:2.7f;
                const float offset=(i%2==0?-.11f:.11f);
                const auto a=facePoint(side,u,0,toe-.09f);
                const auto b=facePoint(side,u,0,toe+extent*.54f);
                const auto c=facePoint(side,u+offset,0,toe+extent*.54f+.11f);
                const auto end=facePoint(side,u+offset,1.618f,toe+extent);
                line(Trace,1.613f,a.x(),a.z(),b.x(),b.z(),.105f);
                line(Trace,1.613f,b.x(),b.z(),c.x(),c.z(),.105f);
                line(Trace,1.613f,c.x(),c.z(),end.x(),end.z(),.105f);
                if (!mem && i%3==1) {
                    disc(Trace,end,.142f,.012f);
                    disc(Epoxy,end+P(0,.012f,0),.065f,.007f);
                }
            }
        }
    }
    void fpga() {
        // 18 x 18 at 0.80 mm on a 15 mm substrate (AMD PK381 family).
        // The body sits ON the ball array, leaving a real standoff.
        for (int ix=0;ix<18;++ix)
            for (int iz=0;iz<18;++iz)
                lathe(Tin,{(ix-8.5f)*.8f,boardTop,(iz-8.5f)*.8f},
                      {{0,.15f},{.075f,.213f},{.18f,.23f},{.29f,.209f},{.37f,.15f}},8);
        mould(Accent,{0,2.12f,0},15,.32f,15);
        mould(Epoxy,{0,2.76f,0},13.85f,.98f,13.85f);
        disc(Trace,{-5.62f,3.245f,5.62f},.42f,.035f);
        mark("FPGA",{0,3.268f,-.75f},6.95f,1.72f);
        mark("324",{0,3.268f,1.19f},2.47f,.86f);
    }
    void processor(Type k) {
        if (k==Type::Fpga) fpga(); else chip(k);
        const float lane=k==Type::Fpga?9.42f:k==Type::Mcu?8.23f:7.58f;
        for (float s:{-1.f,1.f}) {
            for (int i=0;i<3;++i) {
                const float x=s*lane,z=2.44f+i*1.47f;
                passive(x,z,i==1);
                line(Trace,1.617f,s*(lane-.56f),z,s*(lane-2.35f),z-1.79f,.14f);
                if (s<0) passive(x,-z,i!=1);
            }
            line(Trace,1.615f,s*10.16f,0,s*(lane-.65f),0,.24f);
        }
        // Seam of the oscillator can, white ceramic isolator and top face.
        const P pos(lane+.08f,boardTop,-3.95f);
        mould(Ceramic,pos+P(0,.18f,0),2.5f,.37f,3.25f);
        mould(Tin,pos+P(0,.397f,0),2.47f,.12f,3.21f);
        mould(Tin,pos+P(0,.66f,0),2.23f,.45f,2.98f);
        disc(Epoxy,pos+P(-.63f,.875f,.93f),.115f,.028f);
        for (float sign:{-1.f,1.f}) {
            line(Silk,1.626f,-10.65f,sign*6.8f,-7.98f,sign*6.8f,.15f);
            mark(sign<0?"A":"B",{10.23f,1.632f,sign*1.33f},.54f,.72f);
        }
    }

    void breakout(Type k) {
        chip(k);
        for (float s:{-1.f,1.f}) {
            for (int i=0;i<3;++i) {
                const float x=4.55f*s,z=(i-1)*1.72f;
                passive(x,z,k==Type::Memory?i==1:i!=1);
                line(Trace,1.616f,x+.57f*s,z,6.82f*s,z,.16f);
                if (i!=1) line(Trace,1.616f,6.82f*s,z,7.62f*s,z*.53f,.16f);
            }
            if (k==Type::Ecg) {
                for (float z:{-1.78f,1.78f})
                    disc(Gold,{s*6.56f,1.627f,z},.515f,.058f);
            } else {
                mark(s<0?"A":"B",{s*7.6f,1.635f,1.58f},.68f,.85f);
            }
        }
    }
    void plc() {
        // Two-position screw terminal on a demonstration carrier. The driver
        // slot is recessed between real cheeks, not a silk-screened cross.
        constexpr float centre=-3.04f, pitch=3.5f;
        constexpr float roof=boardTop+8.50f;
        mould(Accent,{centre,4.50f,-1.42f},7.28f,5.80f,4.16f);
        mould(Accent,{centre,2.02f,1.90f},7.28f,.84f,3.20f);
        mould(Accent,{centre,6.06f,1.90f},7.28f,2.60f,3.20f);
        for (int i=-1;i<=1;++i)
            block(Accent,{centre+i*pitch,3.60f,1.88f},.28f,2.36f,3.23f);
        for (float sign:{-1.f,1.f}) {
            const float x=centre+sign*pitch*.5f;
            block(Epoxy,{x,3.586f,.68f},3.19f,2.33f,.10f);
            block(Tin,{x,2.57f,1.89f},2.89f,.26f,2.40f);
            block(Tin,{x,4.43f,1.58f},2.38f,.36f,1.90f);
            // Raised annular moulding with a cylindrical well open at the top.
            const P p(x,7.34f,-.40f);
            lathe(Accent,p,{{0,1.73f},{2.47f,1.73f},{2.68f,1.68f},{roof-p.y(),1.54f},
                            {2.76f,1.38f},{2.69f,1.31f},{0,1.31f}},32);
            disc(Epoxy,p+P(0,.082f,0),1.30f,.22f);
            disc(Tin,p+P(0,.30f,0),1.16f,1.73f);
            const float yaw=sign>0?.51f:-.23f;
            auto rotated=[&](float u,float y,float v) {
                return p+P(u*std::cos(yaw)-v*std::sin(yaw),y,u*std::sin(yaw)+v*std::cos(yaw));
            };
            for (float t:{-1.f,1.f}) {
                // Each semi-disc of the screw above the slotted floor.
                constexpr float gap=.202f;
                auto point=[&](int i,float h,bool outer) {
                    const float angle=(i-10)*.5f*pi/10.f;
                    const float u=1.058f*std::sin(angle);
                    const float z=outer?std::sqrt(1.08f*1.08f-u*u):gap;
                    return rotated(t*u,h,t*z);
                };
                auto& s=layer[Tin];
                for (int i=0;i<20;++i) {
                    const auto a=point(i,2.36f,true),b=point(i+1,2.36f,true);
                    const auto c=point(i+1,2.36f,false),d=point(i,2.36f,false);
                    const P dz(0,.35f,0);
                    s.quad(a,b,c,d);
                    s.quad(a-dz,b-dz,b,a);
                    s.quad(c-dz,d-dz,d,c);
                }
            }
        }
        mould(Epoxy,{3.57f,4.165f,0},5.12f,5.13f,6.50f);
        mark("PLC",{3.57f,6.749f,0},3.84f,1.02f);
        line(Silk,6.75f,1.63f,-2.41f,5.51f,-2.41f,.18f);
        line(Silk,6.75f,1.63f,2.41f,5.51f,2.41f,.18f);
    }
    void bond(int side,float u) {
        // 25 µm envelope; no invented die map, pad identity or PDK.
        const auto a=facePoint(side,u,2.171f,1.955f);
        const auto b=facePoint(side,1.19f*u,1.708f,3.125f);
        const auto arm=facePoint(side,1,0,0);
        const auto c=a+P(0,.75f,0),d=b+P(0,.69f,0);
        auto& s=layer[Gold];
        constexpr int n=10, seg=6;
        for (int j=0;j<=n;++j) {
            const float v=j/float(n),w=1-v;
            const auto base=a*(w*w*w)+c*(3*v*w*w)+d*(3*w*v*v)+b*(v*v*v);
            const auto t=((c-a)*(w*w)+(d-c)*(2*w*v)+(b-d)*(v*v)).normalized();
            const auto across=P::crossProduct(arm,t).normalized();
            const auto along=P::crossProduct(t,across);
            for (int m=0;m<=seg;++m) {
                const float angle=m*2.f*pi/seg;
                const auto normal=along*std::cos(angle)+across*std::sin(angle);
                const auto pos=base+normal*.0125f;
                s.vertices.push_back({pos.x(),pos.y(),pos.z(),normal.x(),normal.y(),normal.z()});
            }
            if (j) s.connect(seg);
        }
        block(Gold,a-P(0,.022f,0),.192f,.055f,.192f);
        block(Gold,b-P(0,.04f,0),side%2?.53f:.26f,.115f,side%2?.26f:.53f);
    }
    void die() {
        mould(Epoxy,{0,1.732f,0},4.75f,.264f,4.75f);  // attach fillet
        block(Silicon,{0,1.995f,0},4.33f,.285f,4.33f);
        for (int side=0;side<4;++side)
            for (int i=0;i<8;++i) bond(side,(i-3.5f)*.44f);
        for (int i=0;i<8;++i) {
            const float x=-1.47f+i*.42f;
            block(i%3?Oxide:Trace,{x,2.157f,-.71f},.34f,.04f,1.6f);
            for (int j=0;j<4;++j)
                line(Gold,2.184f,x-.135f+j*.09f,-1.37f,x-.135f+j*.09f,-.09f,.023f);
        }
        for (float x:{-.84f,.84f}) {
            block(Oxide,{x,2.16f,.89f},1.59f,.046f,1.25f);
            for (int i=0;i<8;++i)
                line(Silicon,2.19f,x-.72f,.42f+i*.14f,x+.72f,.42f+i*.14f,.055f);
        }
        for (float side:{-1.f,1.f}) {
            for (int i=0;i<8;++i) {
                const float z=(i-3.5f)*.44f*1.19f;
                line(Trace,1.614f,side*3.24f,z,side*5.18f,z,.15f);
                line(Trace,1.614f,side*5.18f,z,side*6.16f,z*.54f,.15f);
                disc(Gold,{side*6.16f,1.622f,z*.54f},.114f,.026f);
            }
        }
    }

    void sink() {
        // One closed, tapered extrusion, with radiused roots and rolled
        // crests. Its channels remain open at both ends (no stacked boxes).
        auto& s=layer[Mask];
        const P depth(0,0,8);
        P prev(-11,2.79f,0);
        auto step=[&](float x,float y) {
            const P now(x,y,0), a(prev.x(),0,0), b(x,0,0);
            s.quad(prev+depth,now+depth,now-depth,prev-depth);
            s.quad(a+depth,b+depth,now+depth,prev+depth);
            s.quad(b-depth,a-depth,prev-depth,now-depth);
            prev=now;
        };
        step(-10.79f,3.f);
        for (int i=0;i<6;++i) {
            const float c=-9.f+3.6f*i;
            for (int sign:{-1,1}) {
                auto side=[&](float a,float b){step(c+sign*a,b);};
                constexpr std::array<std::array<float,2>,9> section{{
                    {1.13f,3.f},{.996f,3.027f},{.884f,3.103f},{.807f,3.215f},
                    {.78f,3.35f},{.56f,12.07f},{.536f,12.16f},{.47f,12.226f},{.38f,12.25f}
                }};
                for (int j=0;j<9;++j) {
                    const auto p=section[sign<0?j:8-j];
                    side(p[0],p[1]);
                }
            }
        }
        step(10.79f,3.f);step(11,2.79f);
        s.quad({-11,0,-8},{11,0,-8},{11,0,8},{-11,0,8});
        s.quad({-11,0,-8},{-11,0,8},{-11,2.79f,8},{-11,2.79f,-8});
        s.quad({11,0,8},{11,0,-8},{11,2.79f,-8},{11,2.79f,8});
        // Retaining bosses are mechanical only.
        for (float sign:{-1.f,1.f})
            lathe(Trace,{sign*7.62f,0,0},{{-.42f,.212f},{-.39f,.54f},{-.25f,.86f},{0,1.f}});
    }
    void inAmp() {
        // SOIC-8 instrumentation/comparator/audio IC + precision blue gain resistor + twin decoupling caps
        // D0008A standoff to lead seat = .93 - 1.45/2 - .058 = .147 mm.
        mould(Epoxy,{-1.6f,boardTop+.93f,0},4.90f,1.45f,3.90f);
        disc(Silk,{-3.3f,boardTop+1.66f,1.25f},.26f,.02f);
        mark("INA",{-1.6f,boardTop+1.68f,0},2.7f,.92f);
        for (int side : {0, 2}) {
            for (int i=0;i<4;++i) {
                const float u=(i-1.5f)*1.27f + (side==0?-1.6f:1.6f);
                gull(side,u,1.95f,3.0f,.40f,1.f,Foot::Soic);
            }
        }
        // Precision thin-film blue gain resistor RG & brass test studs on right side
        mould(Accent,{3.6f,boardTop+.65f,-1.1f},2.8f,1.05f,1.35f);
        for (float s:{-1.f,1.f}) block(Tin,{3.6f+s*1.45f,boardTop+.65f,-1.1f},.45f,1.10f,1.40f);
        passive(3.6f,1.55f,false);
        for (float z:{-1.7f,1.7f}) disc(Gold,{6.2f,boardTop+.03f,z},.55f,.06f);
    }
    void rfIc() {
        // PLL/DDS/Multiplier RF IC (MSOP-10) + metallic crystal oscillator can + LC pi-filter
        // ADI RM-10: 3.00 mm body, .50 mm pitch, 4.90 mm tip span.
        mould(Epoxy,{-2.2f,boardTop+.525f,0},3.0f,.85f,3.0f);
        disc(Silk,{-3.2f,boardTop+.952f,.95f},.16f,.012f);
        mark("DDS",{-2.2f,boardTop+.963f,0},2.2f,.80f);
        for (int side : {0, 2}) {
            for (int i=0;i<5;++i) {
                const float u=(i-2.f)*.50f + (side==0?-2.2f:2.2f);
                gull(side,u,1.5f,2.45f,.22f,.70f);
            }
        }
        // Quartz oscillator can right of IC
        const P cpos(2.55f,boardTop,-.2f);
        mould(Ceramic,cpos+P(0,.22f,0),3.2f,.44f,4.1f);
        mould(Tin,cpos+P(0,.78f,0),2.95f,.76f,3.85f);
        disc(Gold,cpos+P(-.9f,1.17f,1.1f),.18f,.03f);
        passive(5.6f,-1.4f,true);
        passive(5.6f,1.4f,false);
        line(Gold,1.62f,-5.5f,0,-3.8f,0,.35f);
        line(Gold,1.62f,4.2f,0,6.6f,0,.35f);
    }
    void msiIc() {
        // TI D0016A: SOIC-16, not PDIP. The marker stays on the mould.
        mould(Epoxy,{0,boardTop+.88f,0},9.9f,1.45f,3.90f);
        disc(Silk,{-3.8f,boardTop+1.607f,1.25f},.25f,.012f);
        mark("MSI16",{0.3f,boardTop+1.62f,0},5.6f,1.05f);
        for (int side : {0, 2}) {
            for (int i=0;i<8;++i) {
                const float u=(i-3.5f)*1.27f;
                gull(side,u,1.95f,3.f,.40f,1.f,Foot::Soic);
            }
        }
        for (float s:{-1.f,1.f}) {
            passive(s*6.2f,0,true);
            line(Trace,1.615f,s*5.0f,0,s*7.5f,0,.22f);
        }
    }
    void vinstPod() {
        // Compact pocket VNA/Logic/Spectrum analyzer pod: aluminum shell + OLED display + twin SMA barrels
        mould(Epoxy,{-1.6f,boardTop+2.6f,0},17.8f,5.1f,12.8f);
        // Recessed glossy OLED screen face on top left
        block(Silicon,{-3.0f,boardTop+5.18f,0},12.2f,.18f,8.8f);
        // Active bright cyan waveform/S11 sweep bar on screen
        line(Accent,boardTop+5.30f,-8.0f,2.2f,-4.5f,-1.8f,.45f);
        line(Accent,boardTop+5.30f,-4.5f,-1.8f,-0.5f,0.9f,.45f);
        line(Accent,boardTop+5.30f,-0.5f,0.9f,2.4f,-2.4f,.45f);
        mark("VNA",{5.0f,boardTop+5.20f,0},3.2f,1.1f);
        // Twin gold brass SMA coaxial ports protruding along right side
        for (float z : {-3.4f, 3.4f}) {
            mould(Gold,{8.8f,boardTop+2.4f,z},3.2f,2.6f,2.6f);
            disc(Gold,{8.8f,boardTop+3.72f,z},1.15f,.45f);
            disc(Ceramic,{8.8f,boardTop+4.18f,z},.72f,.12f);
            disc(Gold,{8.8f,boardTop+4.30f,z},.26f,.20f);
        }
    }
    void rfMod() {
        // High-frequency Rogers microstrip board: gold quarter-wave meander + ground-stitch via fence + SMA edge launch
        // Gold meander transmission line across top surface
        const float yCu = boardTop + .05f;
        line(Gold,yCu,-8.2f,0,-5.4f,0,.95f);
        for (int seg=0; seg<4; ++seg) {
            const float x0 = -5.4f + seg*3.2f;
            const float zTop = (seg%2==0) ? -4.2f : 4.2f;
            line(Gold,yCu,x0,0,x0,zTop,.95f);
            line(Gold,yCu,x0,zTop,x0+1.6f,zTop,.95f);
            line(Gold,yCu,x0+1.6f,zTop,x0+1.6f,0,.95f);
            line(Gold,yCu,x0+1.6f,0,x0+3.2f,0,.95f);
        }
        line(Gold,yCu,7.4f,0,9.8f,0,.95f);
        // Coplanar ground stitching via fence along north/south borders
        for (float z : {-6.0f, 6.0f}) {
            for (int i=-4; i<=4; ++i) {
                disc(Gold,{i*2.1f,yCu,z},.42f,.05f);
                disc(Epoxy,{i*2.1f,yCu+.05f,z},.18f,.02f);
            }
        }
        // Brass SMA launch block on left edge
        mould(Gold,{-9.8f,boardTop+1.6f,0},3.6f,3.1f,4.2f);
        disc(Ceramic,{-9.8f,boardTop+3.18f,0},.95f,.18f);
        mark("RF50",{8.4f,boardTop+.06f,-4.0f},3.6f,1.05f);
    }
    void pcbCoupon() {
        // 4-layer IPC-2221 fabrication/repair test coupon: bare ENIG QFN footprint + differential pair + silkscale ruler
        const float yCu = boardTop + .04f;
        // Central exposed ENIG QFN thermal pad & 32 surrounding perimeter gold lands
        block(Gold,{0,yCu+.02f,0},4.2f,.06f,4.2f);
        for (int side=0; side<4; ++side) {
            for (int i=0; i<8; ++i) {
                const float u=(i-3.5f)*.68f;
                const auto p=facePoint(side,u,yCu+.02f,3.35f);
                block(Gold,p,side%2?1.05f:.34f,.06f,side%2?.34f:1.05f);
            }
        }
        // Differential copper trace pair + 4-via Kelvin daisy chain on left & right
        for (float z : {-1.1f, 1.1f}) {
            line(Gold,yCu,-9.8f,z,-4.4f,z,.32f);
            line(Gold,yCu,4.4f,z,9.8f,z,.32f);
            disc(Tin,{-7.4f,yCu,z},.55f,.12f);
            disc(Tin,{7.4f,yCu,z},.55f,.12f);
        }
        // Silkscreen calibration ruler ticks along bottom edge
        for (int i=-5; i<=5; ++i)
            line(Silk,yCu+.02f,i*1.8f,5.4f,i*1.8f,6.7f,.18f);
        mark("IPC4L",{0,yCu+.03f,-5.5f},5.4f,1.25f);
    }
    void physRig() {
        // Physics II/III Helmholtz twin-coil & Hall/optical post module
        for (float x : {-5.4f, 5.4f}) {
            // Phenolic lower flange + copper-wound coil cylinder + upper flange
            disc(Epoxy,{x,boardTop,0},4.3f,.55f);
            lathe(Accent,{x,boardTop+.55f,0},{{0,3.6f},{1.8f,3.95f},{3.6f,3.95f},{5.4f,3.6f}},24);
            disc(Epoxy,{x,boardTop+5.95f,0},4.3f,.55f);
            disc(Epoxy,{x,boardTop+6.50f,0},2.1f,.25f);
        }
        // Central brass optical/Hall probe post between coils
        lathe(Gold,{0,boardTop,0},{{0,1.4f},{.6f,1.4f},{.8f,.75f},{5.2f,.75f},{5.6f,1.1f},{6.0f,0}},16);
        // Connecting copper leads to board terminals
        line(Gold,boardTop+.05f,-9.8f,0,-5.4f,0,.45f);
        line(Gold,boardTop+.05f,5.4f,0,9.8f,0,.45f);
        mark("PHYS",{0,boardTop+.06f,5.6f},4.6f,1.15f);
    }
    Model()=default;
    explicit Model(Type k) {
        if (k==Type::Sink) sink();
        else {
            carrierBoard(k);
            switch(k) {
            case Type::Mcu: case Type::Risc: case Type::Fpga: processor(k); break;
            case Type::Memory: case Type::Ecg: breakout(k); break;
            case Type::Plc: plc(); break;
            case Type::Die: die(); break;
            case Type::InAmp: inAmp(); break;
            case Type::RfIc: rfIc(); break;
            case Type::MsiIc: msiIc(); break;
            case Type::VinstPod: vinstPod(); break;
            case Type::RfMod: rfMod(); break;
            case Type::PcbCoupon: pcbCoupon(); break;
            case Type::PhysRig: physRig(); break;
            case Type::Sink: break;
            }
        }
        normalize();
    }
    void normalize() {
        for (auto& s:layer) {
            Q_ASSERT(s.vertices.size()<=65535);
            for (auto& v:s.vertices) { v.x*=unit; v.y*=unit; v.z*=unit; }
        }
    }
};
} // namespace detail

// Reuse immutable buffers across value edits, reloads and repeated parts.
// Only the first instance constructs the mesh. Cache bounded by styles × finishes.
template<class Emit>
void visit(QObject* owner,Type k,Emit&& emitLayer) {
    const auto prefix=QStringLiteral("labCarrier%1_").arg(static_cast<int>(k));
    const auto layers=owner->findChildren<QQuick3DGeometry*>(QString{},Qt::FindDirectChildrenOnly);
    bool cached=false;
    for (auto* g:layers) {
        const auto name=g->objectName();
        if (!name.startsWith(prefix)) continue;
        const auto i=name.mid(prefix.size()).toInt();
        if (i<0 || i>=FinishCount) continue;
        cached=true;
        emitLayer(g,material(k,Finish(i)));
    }
    if (cached) return;
    const detail::Model data(k);
    for (int i=0;i<FinishCount;++i) {
        const auto& surface=data.layer[i];
        if (!surface.indices.empty())
            emitLayer(package::upload(owner,prefix+QString::number(i),surface),material(k,Finish(i)));
    }
}
} // namespace lab3d::carrier
