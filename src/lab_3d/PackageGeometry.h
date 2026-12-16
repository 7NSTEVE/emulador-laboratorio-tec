#pragma once
// Normalized to the dimensions of Quick 3D's #Cylinder: Y spans -50..50,
// radial extent 50. Dynamic models supply the actual metre scale and orientation.
#include <QQuick3DGeometry>
#include <QQmlEngine>
#include <QVector3D>
#include <cmath>
#include <initializer_list>
#include <vector>
#include <string_view>

namespace lab3d::package {

// Repeater3D can release the last scene reference and then reuse the same
// geometry object. In Qt 6.8.3 a new backend node does not by itself mark
// the previously uploaded buffers dirty. Re-arm the upload only on creation:
// setVertexData shares the existing bytes and sets the flag; no update()
// or event is queued from the render sync.
class ReusableGeometry final : public QQuick3DGeometry {
protected:
    QSSGRenderGraphObject* updateSpatialNode(QSSGRenderGraphObject* node) override {
        if (!node) setVertexData(vertexData());
        return QQuick3DGeometry::updateSpatialNode(node);
    }
};

enum class Shape { Resistor, GlassDiode, EpoxyDisc, Lens, Rim, Sleeve, Stripe, Winding,
                   ProbeNose, ProbeGuard, CableBoot, BeveledBox, InkBand, LedFlange, Reflector,
                   Tab220, FlatBack92, Quartz, DipCap8, DipCap14, DipCap16, DipCap18, DipLeg,
                   Rectifier, CeramicPlug, SleevedDisc,
                   Print741, Print081, Print555, Print3914, PrintGate, Print7805,
                   PrintReg, PrintTriac, PrintIgbt, PrintNpn, PrintPnp, PrintNmos,
                   PrintPmos, PrintJfet, PrintScr, PrintOp, Print104 };

namespace detail {
struct Station { float t, r; };
struct Vertex { float x,y,z,nx,ny,nz; };

struct Surface {
    std::vector<Vertex> vertices;
    std::vector<quint16> indices;
    static constexpr float pi = 3.14159265f;

    // Adjacent rings have duplicated angular seams, so the same indexing
    // works for a complete body and for the partial sweep of the printed band.
    void connect(int sectors, bool bottomPole = false, bool topPole = false) {
        const int base = static_cast<int>(vertices.size()) - 2*(sectors+1);
        for (int k=0; k<sectors; ++k) {
            const auto a=static_cast<quint16>(base+k);
            const auto b=static_cast<quint16>(a+sectors+1);
            const auto c=static_cast<quint16>(b+1);
            const auto d=static_cast<quint16>(a+1);
            if (!topPole) indices.insert(indices.end(), {a,b,c});
            if (!bottomPole) indices.insert(indices.end(), {a,c,d});
        }
    }

    void turn(std::initializer_list<Station> profile, bool stripe = false) {
        const int sectors = stripe ? 8 : 40;
        const float half = stripe ? pi/8 : pi;
        for (auto s=profile.begin(); s!=profile.end(); ++s) {
            const auto prev = s==profile.begin() ? s : s-1;
            const auto next = s+1==profile.end() ? s : s+1;
            const float dy=2.f*(next->t-prev->t), dr=next->r-prev->r;
            const auto inverse=1.f/std::sqrt(dy*dy+dr*dr);
            for (int k=0; k<=sectors; ++k) {
                const float angle=half*(2.f*k/sectors-1.f);
                const float x=std::cos(angle), z=std::sin(angle);
                vertices.push_back({50*s->r*x, 100*s->t-50, 50*s->r*z,
                                    dy*x*inverse, -dr*inverse, dy*z*inverse});
            }
            if (s!=profile.begin()) connect(sectors,prev->r==0,s->r==0);
        }
    }

    // Same ±50 bounds as #Cube. Separate corner arcs and rolled top and
    // bottom edges catch reflections without rounding the broad flat faces.
    void beveledBox() {
        constexpr int steps=5, sectors=4*(steps+1);
        constexpr float corner=6.f, roll=2.1f;
        const auto ring=[&](float y,float radius,float ny,float nr,bool pole=false) {
            for (int k=0;k<=sectors;++k) {
                const int quadrant=(k%sectors)/(steps+1);
                const float a=.5f*pi*(quadrant+float(k%(steps+1))/steps);
                const float x=(quadrant==0 || quadrant==3) ? 50-corner : corner-50;
                const float z=quadrant<2 ? 50-corner : corner-50;
                const float u=std::cos(a),v=std::sin(a);
                vertices.push_back({pole?0.f:x+radius*u,y,pole?0.f:z+radius*v,nr*u,ny,nr*v});
            }
        };
        ring(-50,0,-1,0,true);
        for (int end : {-1,1}) {
            for (int i=0;i<=steps;++i) {
                const float a=.5f*pi*(end<0?steps-i:i)/steps;
                const float s=std::sin(a), c=std::cos(a);
                ring(end*(50-roll*(1-s)),corner-roll*(1-c),end*s,c);
                connect(sectors,end<0 && i==0);
            }
        }
        ring(50,0,1,0,true);
        connect(sectors,false,true);
    }

    // Flat facets share an edge in space, but not a normal. Keep stamps,
    // punched flanks and cap recesses sharp without additional draw calls.
    void quad(QVector3D a, QVector3D b, QVector3D c, QVector3D d) {
        const auto n=QVector3D::crossProduct(b-a,c-a).normalized();
        const auto i=static_cast<quint16>(vertices.size());
        for (const auto& p:{a,b,c,d})
            vertices.push_back({p.x(),p.y(),p.z(),n.x(),n.y(),n.z()});
        indices.insert(indices.end(),{i,quint16(i+1),quint16(i+2),i,quint16(i+2),quint16(i+3)});
    }

    // TO-220: the tab is 10 x 6.2 x 1.3 mm. A 3.60 mm bore goes all the
    // way through it; the rolled edge leaves the background visible.
    void mountingTab() {
        constexpr int segments=12;
        constexpr float c=46.f;
        const QVector3D corners[]={{50,-50,0},{50,c,0},{c,50,0},{-c,50,0},{-50,c,0},{-50,-50,0}};
        auto ring=[](const QVector3D& p,float radius,float z) {
            const auto v=QVector3D(p.x()*.10f,p.y()*.062f,0).normalized()*radius;
            return QVector3D(v.x()/.10f,v.y()/.062f,z);
        };
        const QVector3D dz(0,0,50);
        for (int edge=0;edge<6;++edge) {
            const auto& left=corners[edge];
            const auto& right=corners[(edge+1)%6];
            const int steps=(edge==1 || edge==3) ? 1 : segments;
            const auto lerp=[&](int k) { return (left*(steps-k)+right*k)/float(steps); };
            for (int j=0;j<steps;++j) {
                const auto a=lerp(j), b=lerp(j+1);
                quad(a-dz,b-dz,b+dz,a+dz);
                const auto ai=ring(a,1.8f,43),bi=ring(b,1.8f,43);
                const auto ao=ring(a,1.9f,50),bo=ring(b,1.9f,50);
                const QVector3D bore(0,0,86);
                quad(a+dz,b+dz,bo,ao);
                quad(ao,bo,bi,ai);
                quad(ai,bi,bi-bore,ai-bore);
                quad(ai-bore,bi-bore,bo-2*dz,ao-2*dz);
                quad(a-dz,ao-2*dz,bo-2*dz,b-dz);
            }
        }
    }

    // Non-circular package sections. X is the lead row and +Z faces
    // the observer. Form one closed shell, never a box intersecting a can.
    void moulding(bool crystal) {
        struct Sample {float x,z,nx,nz;};
        std::vector<Sample> rim;
        const auto arc=[&](float x,float z,float rx,float rz,float start,float sweep,int count) {
            for (int i=0;i<=count;++i) {
                const float a=start+sweep*float(i)/count;
                const float co=std::cos(a),si=std::sin(a);
                const auto n=QVector3D(co/rx,0,si/rz).normalized();
                rim.push_back({x+rx*co,z+rz*si,n.x(),n.z()});
            }
        };
        if (crystal) {
            arc(31.4f,0,18.6f,50,-pi*.5f,pi,16);
            arc(-31.4f,0,18.6f,50,pi*.5f,pi,16);
        } else {
            arc(0,13,50,63,-pi,pi,22);
            arc(46,45,4,5,0,pi*.5f,4);
            arc(-46,45,4,5,pi*.5f,pi*.5f,4);
        }
        const int count=static_cast<int>(rim.size());
        const auto section=[&](float y,float size,float ny,bool pole=false) {
            const float n=std::sqrt(1.f-ny*ny);
            for (int j=0;j<=count;++j) {
                const auto& p=rim[j%count];
                vertices.push_back({p.x*size,y,p.z*size,n*p.nx,ny,n*p.nz});
            }
            if (vertices.size()>rim.size()+1) connect(count,y==-50 && !pole,pole);
        };
        section(-50,0,-1,true);
        section(-50,.925f,-1); section(-49,.964f,-.77f); section(-47,.983f,-.35f);
        if (!crystal) {
            section(-2,.989f,-.05f); section(-1,1,-.34f);
            section(1,1,.34f); section(2,.989f,.05f);
        }
        section(39,.979f,.06f); section(45,.968f,.36f);
        section(48,.941f,.68f); section(49.5f,.907f,.94f); section(50,.865f,1);
        section(50,0,1,true);
    }

    // Semicircular orientation cut in the *upper mould* at pin 1.
    // Cap lengths vary by pin count; the notch itself stays 1.56 mm wide.
    void dipCap(float lengthMm) {
        constexpr float rz=.78f*100.f/6.08f;
        const float rx=.78f*100.f/lengthMm;
        const auto slice=[&](int i) {
            if (i<0 || i>16) return QVector3D(-50,0,i<0?-50.f:50.f);
            const float a=pi*(i/16.f-.5f);
            return QVector3D(-50+rx*std::cos(a),0,rz*std::sin(a));
        };
        const QVector3D dy(0,50,0);
        for (int i=-1;i<=16;++i) {
            const auto a=slice(i),b=slice(i+1);
            const QVector3D c(50,0,b.z()),d(50,0,a.z());
            quad(a+dy,b+dy,c+dy,d+dy);
            quad(a-dy,d-dy,c-dy,b-dy);
            quad(a-dy,b-dy,b+dy,a+dy);
            quad(d-dy,d+dy,c+dy,c-dy);
            if (i==-1) quad(a-dy,a+dy,d+dy,d-dy);
            if (i==16) quad(b-dy,c-dy,c+dy,b+dy);
        }
    }

    // A stamped lead with an actual quarter bend and a narrowed lower
    // shoulder. Local +Z is outwards, so one mesh serves both PDIP banks.
    void dipLeg() {
        struct Section {float yi,zi,yo,zo,half;};
        std::vector<Section> slices{{32,-50,50,-50,50}};
        for (int i=0;i<=6;++i) {
            const float a=.5f*pi*i/6.f;
            const float co=std::cos(a),si=std::sin(a);
            slices.push_back({22+10*co,9+15*si,22+28*co,9+41*si,50});
        }
        slices.insert(slices.end(),{{10,24,10,50,50},{-1,24,-1,50,37},{-50,24,-50,50,37}});
        const auto p=[](const Section& s,int k) {
            return QVector3D(k==0 || k==3 ? -s.half:s.half,k<2?s.yi:s.yo,k<2?s.zi:s.zo);
        };
        const auto& first=slices.front(); const auto& last=slices.back();
        quad(p(first,3),p(first,2),p(first,1),p(first,0));
        for (size_t j=1;j<slices.size();++j) {
            const auto& s=slices[j-1]; const auto& t=slices[j];
            for (int k=0;k<4;++k)
                quad(p(s,k),p(s,(k+1)%4),p(t,(k+1)%4),p(t,k));
        }
        quad(p(last,0),p(last,1),p(last,2),p(last,3));
    }

    // Single-pass ink on a flat local XY face, +Z normal. Cache only this
    // finite set of silk screens, never project names or arbitrary user text.
    // Each pair of hex digits is a 5-bit row; contiguous ink is one quad.
    void stamp(std::string_view text) {
        const auto rows=[](char ch)->std::string_view {
            switch (ch) {
            case '0': return "0E11131519110E"; case '1': return "040C040404040E";
            case '3': return "1E01010E01011E"; case '4': return "02060A121F0202";
            case '5': return "1F10101E01011E"; case '7': return "1F010204080808";
            case '8': return "0E11110E11110E"; case '9': return "0E11110F01010E";
            case 'A': return "0E11111F111111"; case 'B': return "1E11111E11111E";
            case 'C': return "0F10101010100F"; case 'E': return "1F10101E10101F";
            case 'F': return "1F10101E101010"; case 'G': return "0F10101711110F";
            case 'I': return "0E04040404040E"; case 'J': return "0702020212120C";
            case 'L': return "1010101010101F"; case 'M': return "111B1515111111";
            case 'N': return "11191915131311"; case 'O': return "0E11111111110E";
            case 'P': return "1E11111E101010"; case 'R': return "1E11111E141211";
            case 'S': return "0F10100E01011E"; case 'T': return "1F040404040404";
            case '2': return "0E11010204081F"; case '6': return "0608101E11110E";
            case 'D': return "1E11111111111E"; case 'Q': return "0E11111115120D";
            case 'U': return "1111111111110E"; case 'V': return "11111111110A04";
            case 'H': return "1111111F111111"; case 'Y': return "11110A04040404";
            default: return "00000000000000";
            }
        };
        constexpr auto hex=[](char c){ return c<='9' ? c-'0' : c-'A'+10; };
        const float sx=100.f/float(text.size()*6-1),sy=100.f/7.f;
        int start=0;
        for (char ch:text) {
            const auto glyph=rows(ch);
            for (int row=0;row<7;++row) {
                const int mask=hex(glyph[row*2])*16+hex(glyph[row*2+1]);
                const float y=50-row*sy;
                for (int i=0;i<5;) {
                    if (!(mask & (16>>i))) { ++i; continue; }
                    const float l=-50+(start+i)*sx;
                    do { ++i; } while (i<5 && (mask & (16>>i)));
                    const float r=-50+(start+i)*sx;
                    quad({l,y-sy,0},{r,y-sy,0},{r,y,0},{l,y,0});
                }
            }
            start+=6;
        }
    }

    void winding() {
        // One continuous enamelled winding, not floating disconnected rings.
        // Turn count is illustrative, never an input to the electrical model.
        constexpr int turns=10, steps=turns*32, sectors=10;
        // Compensate for the axial scale of the 11 x 4.5 mm package; a
        // circular section in local space would intersect its neighbours.
        constexpr float radius=43.7f, wire=5.65f, travel=88.f;
        constexpr float stretch=(11.f*.844f)/4.5f;
        for (int i=0; i<=steps; ++i) {
            const float t=static_cast<float>(i)/steps, a=2*pi*turns*t;
            const QVector3D radial(std::cos(a),0,std::sin(a));
            const auto centre=radial*radius+QVector3D(0,travel*(t-.5f),0);
            const auto tangent=QVector3D(-radial.z(),travel*stretch/(2*pi*turns*radius),radial.x());
            const auto side=QVector3D::crossProduct(radial,tangent).normalized();
            for (int k=0; k<=sectors; ++k) {
                const float phi=2*pi*k/sectors;
                const auto n=radial*std::cos(phi)+side*std::sin(phi);
                const auto v=centre+QVector3D(n.x(),n.y()/stretch,n.z())*wire;
                const auto normal=QVector3D(n.x(),n.y()*stretch,n.z()).normalized();
                vertices.push_back({v.x(),v.y(),v.z(),normal.x(),normal.y(),normal.z()});
            }
            if (i) connect(sectors);
        }
    }

    void build(Shape shape) {
        switch (shape) {
        case Shape::Print741: stamp("LM741"); break;
        case Shape::Print081: stamp("TL081"); break;
        case Shape::Print555: stamp("NE555"); break;
        case Shape::Print3914: stamp("LM3914"); break;
        case Shape::PrintGate: stamp("GATE"); break;
        case Shape::Print7805: stamp("7805"); break;
        case Shape::PrintReg: stamp("REG"); break;
        case Shape::PrintTriac: stamp("TRIAC"); break;
        case Shape::PrintIgbt: stamp("IGBT"); break;
        case Shape::PrintNpn: stamp("NPN"); break;
        case Shape::PrintPnp: stamp("PNP"); break;
        case Shape::PrintNmos: stamp("NMOS"); break;
        case Shape::PrintPmos: stamp("PMOS"); break;
        case Shape::PrintJfet: stamp("JFET"); break;
        case Shape::PrintScr: stamp("SCR"); break;
        case Shape::PrintOp: stamp("OP"); break;
        case Shape::Print104: stamp("104"); break;
        case Shape::Tab220: mountingTab(); break;
        case Shape::FlatBack92: moulding(false); break;
        case Shape::Quartz: moulding(true); break;
        case Shape::DipCap8: dipCap(9.64f); break;
        case Shape::DipCap14: dipCap(18.96f); break;
        case Shape::DipCap16: dipCap(18.96f); break;
        case Shape::DipCap18: dipCap(22.34f); break;
        case Shape::DipLeg: dipLeg(); break;
        case Shape::Rectifier:
            turn({{0,0},{0,.50f},{.007f,.66f},{.007f,.85f},{.016f,.93f},{.042f,.986f},
                  {.062f,.995f},{.075f,1},{.925f,1},{.938f,.995f},{.958f,.986f},
                  {.984f,.93f},{.993f,.85f},{.993f,.66f},{1,.50f},{1,0}});
            break;
        case Shape::CeramicPlug:
            turn({{0,0},{0,.49f},{.02f,.62f},{.22f,.70f},{.4f,.85f},{.48f,1},{1,1},{1,0}});
            break;
        case Shape::SleevedDisc:
            turn({{0,0},{0,.90f},{.025f,.975f},{.095f,1},{.93f,1},{1,.974f},
                  {1,.917f},{.96f,.888f},{.84f,.87f},{.83f,0}});
            break;
        case Shape::Resistor:
            // DIN0207: raised end shoulders (D2.50), lacquer waist (D2.25).
            turn({{0,0},{0,.49f},{.004f,.64f},{.016f,.79f},{.036f,.90f},{.061f,.97f},
                  {.098f,1},{.21f,1},{.236f,.992f},{.264f,.939f},{.293f,.905f},
                  {.32f,.90f},{.68f,.90f},{.707f,.905f},{.736f,.939f},{.764f,.992f},
                  {.79f,1},{.902f,1},{.939f,.97f},{.964f,.90f},{.984f,.79f},{.996f,.64f},{1,.49f},{1,0}});
            break;
        case Shape::GlassDiode:
            turn({{0,0},{0,.51f},{.012f,.71f},{.038f,.89f},{.072f,.98f},{.10f,1},
                  {.90f,1},{.928f,.98f},{.962f,.89f},{.988f,.71f},{1,.51f},{1,0}});
            break;
        case Shape::EpoxyDisc:
            turn({{0,0},{.006f,.52f},{.025f,.745f},{.080f,.88f},{.185f,.953f},
                  {.32f,.989f},{.5f,1},{.68f,.989f},{.815f,.953f},{.92f,.88f},
                  {.975f,.745f},{.994f,.52f},{1,0}});
            break;
        case Shape::Lens:
            // 2.45 mm hemisphere on a 7.64 mm epoxy casting.
            turn({{0,0},{0,.96f},{.011f,.993f},{.024f,1},{.646f,1},{.6793f,1},
                  {.7107f,.9952f},{.7419f,.9808f},{.7724f,.9569f},{.802f,.9239f},
                  {.8305f,.8819f},{.8575f,.8315f},{.8828f,.773f},{.9061f,.7071f},
                  {.9272f,.6344f},{.946f,.5556f},{.9621f,.4714f},{.9756f,.3827f},
                  {.9862f,.2903f},{.9938f,.1951f},{.9985f,.098f},{1,0}});
            break;
        case Shape::LedFlange:
            turn({{0,0},{0,.94f},{.025f,.976f},{.09f,.996f},{.16f,1},
                  {.85f,1},{.93f,.996f},{.98f,.976f},{1,.94f},{1,0}});
            // The flat on the rim indicates the cathode (+local X).
            for (auto& v:vertices) {
                if (v.x<=43.f) continue;
                v.x=43.f;
                v.nx=std::hypot(v.nx,v.nz);
                v.nz=0.f;
            }
            break;
        case Shape::Reflector:
            // The return pass cuts the recess: die on the floor, open rim.
            turn({{0,0},{0,.51f},{.05f,.61f},{.71f,.974f},{.81f,1},{.94f,1},
                  {1,.969f},{1,.919f},{.945f,.88f},{.405f,.49f},{.38f,.415f},{.38f,0}});
            break;
        case Shape::InkBand:
            // Thin ink overlaps the surface without an opaque disc through
            // the middle of a glass diode.
            turn({{0,.936f},{0,.985f},{.017f,.997f},{.049f,1},{.951f,1},
                  {.983f,.997f},{1,.985f},{1,.936f}});
            break;
        case Shape::BeveledBox:
            beveledBox();
            break;
        case Shape::Rim:
            turn({{0,0},{0,.936f},{.013f,.970f},{.052f,.993f},{.135f,1},{.865f,1},
                  {.948f,.993f},{.987f,.97f},{1,.936f},{1,0}});
            break;
        case Shape::Sleeve:
            turn({{0,0},{0,.93f},{.002f,.969f},{.009f,.992f},{.02f,1},
                  {.104f,1},{.123f,.986f},{.141f,.94f},{.16f,.919f},{.179f,.94f},
                  {.197f,.986f},{.216f,1},{.98f,1},{.991f,.992f},{.998f,.969f},{1,.93f},{1,0}});
            break;
        case Shape::Stripe:
            turn({{.02f,1},{.104f,1},{.123f,.986f},{.141f,.94f},{.16f,.919f},
                  {.179f,.94f},{.197f,.986f},{.216f,1},{.98f,1}},true);
            break;
        case Shape::ProbeNose:
            // Insulating shroud: narrow at the steel pin, flared toward the grip.
            turn({{0,0},{0,.35f},{.012f,.39f},{.040f,.42f},{.23f,.53f},{.54f,.78f},
                  {.79f,.94f},{.94f,.997f},{.971f,1},{.995f,.99f},{1,.95f},{1,0}});
            break;
        case Shape::ProbeGuard:
            turn({{0,0},{0,.56f},{.013f,.79f},{.066f,.92f},{.15f,.978f},{.28f,1},
                  {.69f,1},{.80f,.985f},{.9f,.935f},{.96f,.81f},{1,.58f},{1,0}});
            break;
        case Shape::CableBoot:
            // Integral strain relief with rounded crests and recessed grooves.
            turn({{0,0},{0,.95f},{.025f,1},{.17f,1},{.2f,.96f},{.215f,.83f},
                  {.26f,.83f},{.28f,.95f},{.41f,.93f},{.43f,.8f},{.475f,.8f},
                  {.495f,.90f},{.61f,.86f},{.63f,.75f},{.675f,.75f},{.695f,.84f},
                  {.8f,.8f},{.82f,.69f},{.865f,.69f},{.88f,.75f},{.96f,.73f},
                  {.997f,.68f},{1,.6f},{1,0}});
            break;
        case Shape::Winding:
            winding();
            break;
        }
    }
};
} // namespace detail

// A bounded cache per bridge. The C++ owner outlives the QML engine, including
// delegates waiting for deletion after a preset or component value changes.
inline QQuick3DGeometry* upload(QObject* owner, const QString& name, const detail::Surface& mesh) {
    QQuick3DGeometry* g=new ReusableGeometry;
    g->QObject::setParent(owner);
    g->setObjectName(name);
    QQmlEngine::setObjectOwnership(g, QQmlEngine::CppOwnership);
    using A=QQuick3DGeometry::Attribute;
    g->setPrimitiveType(QQuick3DGeometry::PrimitiveType::Triangles);
    g->setStride(sizeof(detail::Vertex));
    g->setVertexData(QByteArray(reinterpret_cast<const char*>(mesh.vertices.data()),
                                qsizetype(mesh.vertices.size()*sizeof(detail::Vertex))));
    g->setIndexData(QByteArray(reinterpret_cast<const char*>(mesh.indices.data()),
                               qsizetype(mesh.indices.size()*sizeof(quint16))));
    g->addAttribute(A::PositionSemantic, 0, A::F32Type);
    g->addAttribute(A::NormalSemantic, 3*sizeof(float), A::F32Type);
    g->addAttribute(A::IndexSemantic, 0, A::U16Type);
    g->setBounds(QVector3D(-50,-50,-50),QVector3D(50,50,50));
    return g;
}

inline QQuick3DGeometry* geometry(QObject* owner, Shape shape) {
    const auto name=QStringLiteral("labPackage%1").arg(static_cast<int>(shape));
    if (auto* cached=owner->findChild<QQuick3DGeometry*>(name, Qt::FindDirectChildrenOnly))
        return cached;
    detail::Surface mesh;
    mesh.build(shape);
    return upload(owner,name,mesh);
}

} // namespace lab3d::package
