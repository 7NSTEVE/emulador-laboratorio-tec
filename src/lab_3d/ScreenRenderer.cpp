#include "ScreenRenderer.h"
#include "LabBridge.h"
#include "ManifestLoader.h"
#include "PackageGeometry.h"
#include <QPainter>
#include <QPainterPath>
#include <QFont>
#include <algorithm>
#include <cmath>

namespace lab3d {
namespace {

QString fmtSi(double v, const QString& unit) {
    double av = std::fabs(v);
    if (av >= 1e3) return QString::number(v / 1e3, 'f', 2) + "k" + unit;
    if (av >= 1.0) return QString::number(v, 'f', 2) + unit;
    if (av >= 1e-3) return QString::number(v * 1e3, 'f', 0) + "m" + unit;
    return QString::number(v * 1e6, 'f', 0) + "u" + unit;
}

void drawSevenSegChar(QPainter& p, qreal x, qreal y, qreal w, qreal h, QChar ch,
                      const QColor& onCol, const QColor& offCol) {
    const qreal t = std::max(4.0, w * 0.16);
    const qreal hw = h * 0.5;
    QString active;
    switch (ch.toLatin1()) {
    case '0': active = "abcdef"; break;
    case '1': active = "bc"; break;
    case '2': active = "abged"; break;
    case '3': active = "abgcd"; break;
    case '4': active = "fgbc"; break;
    case '5': active = "afgcd"; break;
    case '6': active = "afgedc"; break;
    case '7': active = "abc"; break;
    case '8': active = "abcdefg"; break;
    case '9': active = "abcdfg"; break;
    case '-': active = "g"; break;
    case 'O': active = "abcdef"; break;
    case 'L': active = "fed"; break;
    default: break;
    }

    auto poly = [&](char key, const QVector<QPointF>& pts) {
        p.setBrush(active.contains(key) ? onCol : offCol);
        p.setPen(Qt::NoPen);
        p.drawPolygon(QPolygonF(pts));
    };
    poly('a', {{x + t, y}, {x + w - t, y}, {x + w - t * 1.4, y + t}, {x + t * 1.4, y + t}});
    poly('b', {{x + w, y + t * 0.5}, {x + w, y + hw - t * 0.5}, {x + w - t, y + hw - t}, {x + w - t, y + t * 1.3}});
    poly('c', {{x + w, y + hw + t * 0.5}, {x + w, y + h - t * 0.5}, {x + w - t, y + h - t * 1.3}, {x + w - t, y + hw + t}});
    poly('d', {{x + t, y + h}, {x + w - t, y + h}, {x + w - t * 1.4, y + h - t}, {x + t * 1.4, y + h - t}});
    poly('e', {{x, y + hw + t * 0.5}, {x, y + h - t * 0.5}, {x + t, y + h - t * 1.3}, {x + t, y + hw + t}});
    poly('f', {{x, y + t * 0.5}, {x, y + hw - t * 0.5}, {x + t, y + hw - t}, {x + t, y + t * 1.3}});
    poly('g', {{x + t, y + hw}, {x + t * 1.4, y + hw - t * 0.55}, {x + w - t * 1.4, y + hw - t * 0.55},
               {x + w - t, y + hw}, {x + w - t * 1.4, y + hw + t * 0.55}, {x + t * 1.4, y + hw + t * 0.55}});
}

QString cleanAtlasLabel(const std::string& raw) {
    QString s = QString::fromStdString(raw).simplified();
    if (s.isEmpty() || s == "a" || s == "ds" || s == "oo" || s == "A" || s == "=" || s == "e") return {};
    s.replace("AM&2", "1MΩ");
    s.replace("} AM&2", "1MΩ");
    s.replace("Impedance }", "Impedance");
    s.replace("GNI", "GND");
    s.replace("SettoO", "Set to 0");
    s.replace("Setto Defaults", "Set to Defaults");
    s.replace("Set to Os", "Set to 0s");
    s.replace("Vil kek", "V/I");
    s.replace("Measuremen", "Measurement");
    s.replace("Measurementt", "Measurement");
    s.replace("t} Measurement", "Measurement");
    s.replace("CH?", "CH2");
    s.replace("Pesiene", "Position");
    s.replace("Bus Bs", "Bus B1");
    s.replace("68Ans", "4.000ns");
    s.replace("108nU", "100mV");
    s.replace("188A", "100mV");
    s.replace("18us-diyv", "10us/div");
    s.replace("a.acau", "0.00V");
    s.replace("a.aaau", "0.00V");
    s.replace("#4) ", "");
    s.replace("A. 888", "0.00V");
    s.replace("Ss ", "");
    s.replace("SS) ", "");
    s.replace("1.4", "1.4V");
    s.replace("1.4VV", "1.4V");
    s.replace("-1.3U", "-1.3V");
    s.replace("5O.0x f/f 58.8%", "50.0%");
    s.replace("18.8%", "10.0%");
    if (s.size() > 26) {
        int mid = s.indexOf(' ', s.size() / 2 - 4);
        if (mid > 3 && mid < s.size() - 2) s[mid] = '\n';
    }
    return s;
}

} // namespace

// IMG_0071: typeset the silver inset, keypad and silk rather than embedding
// the photo, its reflections or the real display state into the scene.
QImage paintGeneratorLegends() {
    constexpr int px = 10;
    QImage image(300 * px, 110 * px, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.translate(150*px,110*px);
    auto box = [](double x, double y, double w, double h) {
        return QRectF((x-w/2)*px,(-y-h/2)*px,w*px,h*px);
    };
    auto glyph = [&](double x,double y,double w,double h,const QString& text,
                     double height, const QColor& color, bool italic=false) {
        QFont font("Arial"); font.setWeight(QFont::Bold); font.setItalic(italic);
        font.setPixelSize(int(height*px)); p.setFont(font); p.setPen(color);
        p.drawText(box(x,y,w,h),Qt::AlignCenter,text);
    };
    QLinearGradient face(0,-1050,0,-937);
    face.setColorAt(0,QColor("#44454B")); face.setColorAt(1,QColor("#333439"));
    p.setBrush(face); p.setPen(Qt::NoPen);
    p.drawRoundedRect(box(0,99,146,12.5),12,12);
    p.setPen(QPen(QColor("#17191D"),5));
    p.setBrush(QColor("#2C2C30"));
    p.drawPolygon(QPolygonF{{-747,-1046},{184,-1046},{195,-1020},{124,-946},{-747,-946}});
    QLinearGradient alloy(0,-1046,0,-946);
    alloy.setColorAt(0,QColor("#BDBEC1")); alloy.setColorAt(.45,QColor("#EEEDE7"));
    alloy.setColorAt(1,QColor("#C2C1BC"));
    p.setPen(Qt::NoPen); p.setBrush(alloy);
    p.drawPolygon(QPolygonF{{-745,-1042},{-336,-1042},{-399,-949},{-745,-949}});
    glyph(-56,99.6,39,9,"Hantek",6.8,QColor("#20234A"));
    glyph(-23,101.7,28,5,"HDG3000B",3.95,QColor("#E4E3DF"));
    glyph(-12,97.3,50,5,"Waveform Generator",4.2,QColor("#E4E3DF"));
    glyph(8,101.5,15,6,"FoX",5.3,QColor("#DDDCD6"),true);

    // Local panel plane, measured from the R7 GLB, labels verified in TEC IMG_0071.
    const QColor ivory("#DFDDD3"), ink("#181C20");
    // HDG_FRONT_RELIEF already covers the tiny atlas type. Painting opaque
    // masks a second time here left graphite blocks across the output keys.
    p.setPen(QPen(ivory,5,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin)); p.setBrush(Qt::NoBrush);
    p.drawPolyline(QPolygonF{{547,-966},{716,-966},{773,-904},{773,-463}});
    p.drawPolyline(QPolygonF{{168,-287},{168,-363},{202,-392},{343,-392},{378,-359},{511,-359},
                             {554,-392},{722,-392},{764,-353},{764,-273}});
    // The arrow caps occupy X=90..106 / 122..138 and Y=41..51 mm.
    // Keep the whole broken outline on the insert, outside their wells.
    p.drawPolyline(QPolygonF{{883,-525},{1058,-525},{1112,-484},{1168,-484},
                             {1222,-525},{1397,-525},{1397,-430},{1363,-394},
                             {1205,-394},{1140,-362},{1075,-394},{917,-394},
                             {883,-430},{883,-525}});
    p.setBrush(ivory); p.setPen(Qt::NoPen);
    p.drawPolygon(QPolygonF{{346,-393},{551,-393},{511,-358},{378,-358}});
    glyph(44.7,37.6,17,4,"Function",3.4,ink);
    p.save(); p.translate(788,-578); p.rotate(-90);
    p.fillRect(QRectF(-102,-20,204,40),ivory);
    glyph(0,0,19,4,"Edit",3.8,ink); p.restore();
    p.save(); p.translate(437,-60); p.rotate(28);
    p.fillRect(QRectF(-94,-20,188,40),ivory);
    glyph(0,0,18,4,"CH1/2",3.8,ink); p.restore();
    // The CH1/2 key has its own body in Main.qml, not painted furniture.
    // TEC IMG_0071: the right-hand outlet is a mirror, with the white "2"
    // outside its key. Both coloured trails return towards their BNC ring.
    glyph(113,24.0,13.2,3.6,"Output",3.45,ivory);
    for (int i=0;i<2;++i) {
        const QColor color(i?"#91C553":"#E6CB54");
        const double x=i?128.:98.;
        const double e=x*10, sign=i?-1.:1.;
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(color,8,Qt::SolidLine,Qt::SquareCap,Qt::RoundJoin));
        p.drawPolyline(QPolygonF{{e-96*sign,-369},{e+65*sign,-369},
                                 {e+97*sign,-343},{e+97*sign,-279},
                                 {e+63*sign,-256},{e+22*sign,-256},
                                 {e+22*sign,-245}});
        glyph(x-11.2*sign,30.6,5.,6.0,QString::number(i+1),4.0,ivory);
    }
    p.end();
    return image;
}

namespace {
// Local deterministic sequence: static surface finishes never consume the
// simulation's RNG. Values are used only when textures are built at startup.
struct FinishGrain {
    quint32 seed;
    int next() {
        seed = 1664525u * seed + 1013904223u;
        return int(seed >> 24);
    }
};
}

// Soft contact darkening for the static GLB bench. One px/mm; +x right, +z down.
// This layer retains the original laminated top's albedo and specular response.
QImage paintBenchShadows() {
    QImage image(2400, 1200, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    // Sparse stipple of the navy laminate (IMG_0090..0092), not a flat wash.
    // Inset from the rolled edge of MESA: do not extend over the bevel.
    FinishGrain grain{101};
    for (int y=8; y<image.height()-8; ++y) {
        auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x=8; x<image.width()-8; ++x) {
            const int n = grain.next();
            if (n<53) row[x] = qPremultiply(qRgba(9,14,33,8+(53-n)/2));
            else if (n>201) row[x] = qPremultiply(qRgba(123,136,170,5+(n-201)/3));
        }
    }
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    auto footprint = [&](double x, double z, double w, double d, double yaw,
                         double blur, double opacity) {
        p.save();
        p.translate(1150 + x, 620 + z);
        p.rotate(yaw);
        constexpr int layers = 24;
        const double alpha = 1 - std::pow(1 - opacity, 1.0 / layers);
        p.setBrush(QColor::fromRgbF(.014, .024, .051, alpha));
        for (int i = 0; i < layers; ++i) {
            const double t = (i + .5) / layers;
            const double pad = blur * (.92 * t * t + .08 * t);
            const double r = std::min({w * .14, d * .14, 12.}) + pad;
            p.drawRoundedRect(QRectF(-w/2-pad, -d/2-pad, w+2*pad, d+2*pad), r, r);
        }
        p.restore();
    };
    footprint(-100, -166, 375, 129, 0, 38, .56);        // GDS
    footprint(-740, -260, 302, 226, -17.19, 31, .52);  // HDG
    footprint(500, -44, 244, 255, 9.17, 75, .37);      // raised GDM
    footprint(474, 116, 271, 13, 9.17, 10, .68);       // stand
    footprint(-245, -112, 20, 21, 0, 7, .63);
    footprint(45, -112, 20, 21, 0, 7, .63);
    footprint(827, -30, 203, 306, 19.48, 34, .59);     // PSU
    // Broad diffuse contact and a thin grounding edge follow the green deck.
    footprint(-179.95,238.95,210,142,6,14,.59);
    footprint(-179.95,238.95,214.7,144.7,6,3.4,.62);
    // PAPEL: 210 x 280 mm, rotation +0.24 rad about Y. Top view reverses Y.
    footprint(-544.4, 355.7, 210, 280, -13.751, 3.4, .41);
    p.end();
    return image;
}

// Local coordinates on the flat part of the 215 x 145 mm carrier. Its 1.5 mm
// edge is left to the bevel in PB_PLACA_VERDE. No opaque patch over the sockets.
QImage paintBoardCarrier() {
    QImage img(848, 568, QImage::Format_RGB32);
    FinishGrain g{9091};
    for (int y=0; y<img.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x=0; x<img.width(); ++x) {
            const int v = (g.next() + g.next() - 256) / 32;
            const int edge = std::min({x, img.width()-1-x, y, img.height()-1-y});
            const int roll = std::max(0, 9-edge);
            row[x] = qRgb(21+v-roll, 123+v-roll*2, 77+v-roll);
        }
    }
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(4,4);
    p.setBrush(Qt::NoBrush);
    // Subtle mould witness line and occlusion along the edges of the white body.
    p.setPen(QPen(QColor(173,218,188,76),.23));
    p.drawRoundedRect(QRectF(35.3,14.3,175.7,113.4),2.4,2.4);
    p.setPen(QPen(QColor(5,43,31,86),.28));
    p.drawRoundedRect(QRectF(35.6,14.6,175.1,112.8),2.2,2.2);
    p.setPen(Qt::NoPen);
    for (int i=0; i<10; ++i) {
        const double pad = .22 + i*.39;
        p.setBrush(QColor(0,18,12,26-2*i));
        p.drawRoundedRect(QRectF(38-pad,17-pad,172+2*pad,108+2*pad),1.6+pad,1.6+pad);
    }
    for (double cy : {35.,71.,107.}) {
        // Actual post axis x = -102 mm, in the carrier frame x = -92 mm.
        QRadialGradient contact(14,cy,13);
        contact.setColorAt(0., QColor(0,16,12,210));
        contact.setColorAt(.65, QColor(0,16,12,164));
        contact.setColorAt(1., QColor(0,16,12,0));
        p.setBrush(contact);
        p.drawEllipse(QPointF(14,cy),13,13);
    }
    p.end();
    return img;
}

// The room mesh and its supports are built by tools/scene_mechanics.py. Keep
// the old tile grout visible: this local mask only attenuates under the table.
QImage paintBenchFloorContact() {
    QImage img(800,560,QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setPen(Qt::NoPen);
    p.translate(400,280);
    p.scale(.2,.2);  // mm relative to the tabletop centre
    for (int i=0; i<16; ++i) {
        const double pad = 42.*i;
        p.setBrush(QColor(10,15,24,10-i/2));
        p.drawRoundedRect(QRectF(-1030-pad,-450-pad,2060+pad*2,900+pad*2),200+pad,200+pad);
    }
    for (double x : {-1080.,1080.}) for (double z : {-495.,495.}) {
        QRadialGradient foot(x,z,148);
        foot.setColorAt(0.,QColor(4,8,13,228));
        foot.setColorAt(.22,QColor(4,8,13,180));
        foot.setColorAt(.5,QColor(4,8,13,53));
        foot.setColorAt(1.,QColor(4,8,13,0));
        p.setBrush(foot);
        p.drawEllipse(QPointF(x,z),148,148);
    }
    p.end();
    return img;
}

// Warm painted wall behind the bench, below the existing extruded window,
// trunking and skirting. Only diffuse albedo and local recesses are painted.
QImage paintWorkshopWall() {
    QImage img(1344,630,QImage::Format_RGB32);
    FinishGrain g{72};
    for (int y=0; y<img.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x=0; x<img.width(); ++x) {
            const int v = (g.next()+g.next()-256)/45;
            row[x] = qRgb(190+v,185+v,170+v);
        }
    }
    QPainter p(&img);
    p.scale(img.width()/8400.,img.height()/3940.);
    p.translate(4200,3180);
    p.setPen(Qt::NoPen);
    // Millimetres from the lab origin with screen y increasing towards floor.
    for (int i=0; i<12; ++i) {
        const double d = 2.5+i*6.5;
        p.setBrush(QColor(37,31,22,13-i));
        p.drawRoundedRect(QRectF(533-d,-1822-d,3234+2*d,1707+2*d),d,d);
        p.drawRect(QRectF(-4200,192-d,8400,104+2*d));
        p.drawRect(QRectF(-4200,652-d,8400,110+d));
    }
    QLinearGradient toe(0,200,0,666);
    toe.setColorAt(0,QColor(43,39,32,0));
    toe.setColorAt(1,QColor(43,39,32,47));
    p.fillRect(QRectF(-4200,200,8400,470),toe);
    for (int s : {-1,1}) {
        QLinearGradient corner(s*4160.,0,s*3710.,0);
        corner.setColorAt(0,QColor(43,39,32,75));
        corner.setColorAt(1,QColor(43,39,32,0));
        p.fillRect(QRectF(s>0?3710.:-4200.,-3180,490,3940),corner);
    }
    p.end();
    return img;
}

// Local +Z is normal to the legend. The registered GLB dark contact discs
// are 80 micrometres below it. Add a short four-sided funnel, not a solid
// pin or a second pick plane. Four sides x three quads per side x 1,764,
// all drawn in one batch. The finish colours below are linear, not sRGB.
QQuick3DGeometry* BoardRecesses::geometry() {
    if (m_mesh) return m_mesh;
    struct Section { float halfWidth, height, tilt, r, g, b; };
    constexpr Section profile[] = {
        {.955f,  .018f,  .17f, .54f, .532f, .505f}, // outer roll
        {.810f,  .160f,  .00f, .62f, .612f, .582f}, // crown
        {.543f,  .036f, -.59f, .20f, .192f, .175f}, // countersink
        {.414f, -.055f, -.83f, .035f,.034f, .031f}  // throat, 25 um above contact
    };
    struct Vertex { float x,y,z,nx,ny,nz,r,g,b,a; };
    constexpr int count = 28*63;
    static_assert(count*32 < 65536);
    std::vector<Vertex> verts;
    std::vector<quint16> indices;
    verts.reserve(count*32);
    indices.reserve(count*72);
    float xMin=1.f, yMin=1.f, xMax=-1.f, yMax=-1.f;
    for (int lane=0; lane<28; ++lane) {
        const float cy = float(lane<20 ? m_frame.columnY(lane) : m_frame.railY[lane-20]);
        for (int col=0; col<63; ++col) {
            const float cx = float(m_frame.row0X + col*m_frame.pitch - .008);
            for (int side=0; side<4; ++side) {
                const float dx = side==0 ? 1.f : side==2 ? -1.f : 0.f;
                const float dy = side==1 ? 1.f : side==3 ? -1.f : 0.f;
                const auto base = quint16(verts.size());
                for (auto s : profile) {
                    const float h = s.halfWidth*.001f;
                    for (float sign : {-1.f,1.f}) {
                        const float x=cx+h*(dx-sign*dy), y=cy+h*(dy+sign*dx);
                        xMin=std::min(xMin,x); yMin=std::min(yMin,y);
                        xMax=std::max(xMax,x); yMax=std::max(yMax,y);
                        verts.push_back({x,y,s.height*.001f,dx*s.tilt,dy*s.tilt,
                                         std::sqrt(1.f-s.tilt*s.tilt),s.r,s.g,s.b,1.f});
                    }
                }
                for (int k=0; k<6; k+=2) {
                    const auto a=quint16(base+k), b=quint16(a+1), c=quint16(a+2), d=quint16(a+3);
                    indices.insert(indices.end(),{a,b,d,a,d,c});
                }
            }
        }
    }
    // Reconnecting the mesh after switching view/quality reuses the same
    // buffers with the existing Quick 3D upload-rearm path.
    auto* mesh = new package::ReusableGeometry;
    mesh->QObject::setParent(this);
    QQmlEngine::setObjectOwnership(mesh,QQmlEngine::CppOwnership);
    using A = QQuick3DGeometry::Attribute;
    mesh->setPrimitiveType(QQuick3DGeometry::PrimitiveType::Triangles);
    mesh->setStride(sizeof(Vertex));
    mesh->setVertexData(QByteArray(reinterpret_cast<const char*>(verts.data()),qsizetype(verts.size()*sizeof(Vertex))));
    mesh->setIndexData(QByteArray(reinterpret_cast<const char*>(indices.data()),qsizetype(indices.size()*sizeof(quint16))));
    mesh->addAttribute(A::PositionSemantic,0,A::F32Type);
    mesh->addAttribute(A::NormalSemantic,3*sizeof(float),A::F32Type);
    mesh->addAttribute(A::ColorSemantic,6*sizeof(float),A::F32Type);
    mesh->addAttribute(A::IndexSemantic,0,A::U16Type);
    mesh->setBounds(QVector3D(xMin,yMin,-.000056f),QVector3D(xMax,yMax,.000161f));
    m_mesh=mesh;
    return mesh;
}

// Registration overlay for the GLB. Transparent apertures leave the actual
// model visible. Coordinates are in mm relative to PB_CUERPO, not guessed UVs.
QImage paintBoardLegend(const BreadboardFrame& bb) {
    constexpr int px = 12;
    QImage img(172 * px, 108 * px, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.scale(px, px);
    p.setPen(Qt::NoPen);
    // IMG_0090/0091: warm injection-moulded ABS, separate bus strips and a
    // bevel at the rim. Keep every printed coordinate in the manifest frame.
    QLinearGradient shell(0,0,0,108);
    shell.setColorAt(0., QColor("#9C9992"));
    shell.setColorAt(.007, QColor("#D7D4CB"));
    shell.setColorAt(.019, QColor("#BFBEBA"));
    shell.setColorAt(.50, QColor("#C8C6C0"));
    shell.setColorAt(.981, QColor("#C1BFB8"));
    shell.setColorAt(.994, QColor("#DAD7D1"));
    shell.setColorAt(1., QColor("#9F9E99"));
    p.setBrush(shell);
    p.drawRoundedRect(QRectF(.28,.28,171.44,107.44),1.45,1.45);
    const auto x = [&](int i) { return 78.0 + 1000 * (bb.row0X + i * bb.pitch); };
    const auto y = [](double ordinate) { return 54.0 - ordinate * 1000.0; };
    const auto label = [&](double cx, double cy, QString text, QColor color, double h) {
        p.save();
        p.resetTransform();
        QFont font("Arial"); font.setBold(true); font.setPixelSize(qRound(px * h));
        p.setFont(font);
        p.setPen(color);
        p.drawText(QRectF((cx-2)*px,(cy-1.3)*px,4*px,2.6*px), Qt::AlignCenter, text);
        p.restore();
    };
    auto seam = [&](double cy) {
        QLinearGradient joint(0,cy-.44,0,cy+.44);
        joint.setColorAt(0., QColor(63,55,42,0));
        joint.setColorAt(.36, QColor(69,61,47,94));
        joint.setColorAt(.52, QColor(42,34,21,151));
        joint.setColorAt(.72, QColor(253,240,217,178));
        joint.setColorAt(1., QColor(253,240,217,0));
        p.fillRect(QRectF(.35,cy-.44,171.3,.88),joint);
    };
    // The two inner positive and negative rails are not stored consecutively.
    // Locate mould seams in the gaps left by their printed polarity lines.
    seam(.5*(y(bb.railY[1])+1.72+y(bb.columnY(0))));
    seam(.5*(y(bb.columnY(9))+y(bb.railY[4])-1.72));
    seam(.5*(y(bb.railY[2])+y(bb.railY[5])));
    seam(.5*(y(bb.railY[6])+1.72+y(bb.columnY(10))));
    seam(.5*(y(bb.columnY(19))+y(bb.railY[7])-1.72));
    const QColor legend("#272A2F");
    for (int strip : {0, 10}) {
        const double center = .5*(y(bb.columnY(strip+4)) + y(bb.columnY(strip+5)));
        QLinearGradient groove(0,center-1.3,0,center+1.3);
        groove.setColorAt(0.,QColor("#DFDCD3"));
        groove.setColorAt(.08,QColor("#646365"));
        groove.setColorAt(.20,QColor("#A5A3A1"));
        groove.setColorAt(.76,QColor("#BFBEB9"));
        groove.setColorAt(.90,QColor("#DBDAD4"));
        groove.setColorAt(1.,QColor("#ACA9A2"));
        p.fillRect(QRectF(1.6,center-1.3,168.8,2.6),groove);
        for (int c=0; c<10; ++c) {
            for (double edge : {x(0)-3.3,x(62)+2.7})
                label(edge, y(bb.columnY(strip+c)), QString(QChar('A'+c)), legend, 2.08);
        }
        for (int i=0; i<63; ++i) {
            if (i==0 || i==62 || (i+1)%5==0) {
                label(x(i), center, QString::number(i+1), legend, 2.04);
                // Short ink ticks align the number with the column, without
                // drawing through contacts or implying an electrical bridge.
                for (double direction : {-1.,1.})
                    p.fillRect(QRectF(x(i)-.095,center+1.79*direction-.22,.19,.44),
                               QColor(52,54,57,154));
            }
        }
    }
    for (int ri=0;ri<8;++ri) {
        // Positive above negative within each pair, even for legacy rail IDs.
        const bool positive = ri==0 || ri==4 || ri==5 || ri==7;
        const QColor color(positive ? "#B5232A" : "#154F93");
        const double pos = y(bb.railY[ri]) + (positive ? -1.72 : 1.72);
        for (int block : {0,21,42})
            p.fillRect(QRectF(x(block)-.51,pos-.22,x(block+20)-x(block)+1.02,.44),color);
        for (double edge : {x(0)-3.3,x(62)+2.7})
            label(edge,y(bb.railY[ri]),positive ? "+" : "-",color,2.6);
    }
    // Square lead-ins and a small nickel glint inside the recess. The open
    // centre stays within the octagonal disc (0.83 mm inradius) even at the
    // corners. Only the existing PB_SURFACE receives pointer events.
    QLinearGradient lip(-.37,-.90,.37,.90);
    lip.setColorAt(0.,QColor("#888785"));
    lip.setColorAt(.36,QColor("#ADACA7"));
    lip.setColorAt(.73,QColor("#C7C4BC"));
    lip.setColorAt(1.,QColor("#E6E3DC"));
    QLinearGradient insert(0,-.66,0,.66);
    insert.setColorAt(0.,QColor("#302E2B"));
    insert.setColorAt(.67,QColor("#4C4943"));
    insert.setColorAt(.85,QColor("#847A66"));
    insert.setColorAt(1.,QColor("#BBB29F"));
    for (int lane=0; lane<28; ++lane) {
        const double cy = y(lane<20 ? bb.columnY(lane) : bb.railY[lane-20]);
        for (int i=0; i<63; ++i) {
            p.save();
            p.translate(x(i),cy);
            p.setBrush(lip);
            p.drawRoundedRect(QRectF(-.89,-.89,1.78,1.78),.21,.21);
            p.setBrush(insert);
            p.drawRoundedRect(QRectF(-.65,-.66,1.30,1.32),.14,.14);
            p.setCompositionMode(QPainter::CompositionMode_Clear);
            p.drawRoundedRect(QRectF(-.49,-.50,.98,1.),.11,.11);
            p.restore();
        }
    }
    p.end();
    // Subtle nonperiodic resin grain. Restrict to fully opaque white resin:
    // untouched transparent centres, dark printing and rail pigments.
    FinishGrain grain{9192};
    for (int iy=0; iy<img.height(); ++iy) {
        auto* row = reinterpret_cast<QRgb*>(img.scanLine(iy));
        for (int ix=0; ix<img.width(); ++ix) {
            const QRgb c=row[ix];
            if (qAlpha(c)!=255 || qGreen(c)<146) continue;
            const int delta=(grain.next()+grain.next()-255)/51;
            row[ix]=qRgb(qRed(c)+delta,qGreen(c)+delta,qBlue(c)+delta);
        }
    }
    return img;
}

QImage paintScopeScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const LabBridge* panel) {
    const int W = 1600, H = 960;
    if (panel && !panel->gdsPower()) {
        QImage img(W, H, QImage::Format_ARGB32_Premultiplied);
        img.fill(QColor(7, 9, 13));
        QPainter pOff(&img);
        pOff.setPen(QPen(QColor(22, 26, 34), 2));
        pOff.drawRect(10, 8, W - 20, H - 16);
        return img;
    }

    QFont fLogo("Segoe UI", 19, QFont::Bold);
    QFont fMd("Segoe UI", 17, QFont::Bold);
    QFont fSm("Segoe UI", 15, QFont::Bold);
    QFont fXs("Segoe UI", 13);

    // Pixel rather than point sizes so live texture typography is independent of desktop DPI.
    fLogo.setPixelSize(31);
    fSm.setPixelSize(28);
    fXs.setPixelSize(24);
    fXs.setWeight(QFont::DemiBold);
    const bool mathMenu = panel && panel->mathMenu();
    const bool product = st.scope.mathMode == 3;
    const bool quotient = st.scope.mathMode == 4;
    const auto mathSign = product ? "×" : (quotient ? "÷" : (st.scope.mathMode == 1 ? "-" : "+"));
    const auto mathScale = product ? QString::number(st.scope.mathVdiv, 'g', 4) + " V²"
                                   : (quotient ? QString::number(st.scope.mathVdiv, 'g', 4)
                                               : fmtSi(st.scope.mathVdiv, "V"));
    using Measures = GdsMeasurements;
    const auto* measure = panel ? &panel->measures() : nullptr;
    const bool measuring = st.scope.measureMenu;
    const bool trigMenu = panel && panel->triggerMenu();
    const bool atlasOverlay = panel && panel->gdsAtlasOverlayActive() && panel->gdsMenuModel().isMenuOpen()
                              && !measuring && !mathMenu && !trigMenu;
    const bool atlasHelp = atlasOverlay && panel->gdsMenuModel().currentRoot() == "help";
    const bool atlasSide = atlasOverlay && !atlasHelp && panel->gdsMenuModel().isSideMenuOpen();
    const bool showMenu = (measuring && measure && measure->page != Measures::Page::None)
                          || (mathMenu && (st.scope.mathMode || st.scope.fftOn)) || atlasSide;
    const bool showMeasurements = measuring || (measure && measure->custom);
    const bool twoRows = measure && measure->readings.size() > 4;

    const gds1202b::GdsSettings* gdsSet = panel ? &panel->gdsMenuModel().settings() : nullptr;
    const std::string gratMode = gdsSet ? gdsSet->display.graticule : std::string("FULL");
    const int gratInt = gdsSet ? std::clamp(gdsSet->display.intensityGraticule, 0, 100) : 50;
    const int wfmInt = gdsSet ? std::clamp(gdsSet->display.intensityWaveform, 5, 100) : 50;
    const bool dotsMode = gdsSet && gdsSet->display.waveform == "DOTS";
    const bool zoomSplit = gdsSet && gdsSet->timebase.mode == "WINDOW" && !st.scope.xyMode;
    const bool defaultGrat = (gratMode == "FULL" && gratInt == 50);

    const int gx0 = 110, gy0 = 62, gx1 = showMenu ? 1280 : 1576, gy1 = twoRows ? 736 : 774;
    const int gw = gx1 - gx0, gh = gy1 - gy0;
    const qreal cx = (gx0 + gx1) * 0.5, cy = (gy0 + gy1) * 0.5;

    // Cache the static dark chassis, border and 10x8 dotted graticule per (showMenu, twoRows)
    // layout for default FULL@50% graticule; dynamically render custom graticule modes/intensity.
    const int cacheIdx = (showMenu ? 2 : 0) | (twoRows ? 1 : 0);
    static QImage s_gratCache[4];
    auto paintGraticuleBase = [&](QImage& bg, const std::string& gMode, int gIntensity) {
        bg.fill(QColor(3, 5, 11));
        QPainter pg(&bg);
        pg.setRenderHint(QPainter::Antialiasing, true);
        pg.setBrush(QColor(10, 18, 42));
        pg.setPen(QPen(QColor(42, 74, 150), 2));
        pg.drawRect(10, 8, W - 20, H - 104);
        pg.setBrush(QColor(1, 4, 9));
        pg.setPen(QPen(QColor(92, 134, 215), 2));
        pg.drawRect(gx0, gy0, gw, gh);
        const qreal gScale = std::clamp(gIntensity / 50.0, 0.0, 2.0);
        auto scaledCol = [&](int r, int g, int b) {
            return QColor(std::clamp(int(r * gScale), 0, 255),
                          std::clamp(int(g * gScale), 0, 255),
                          std::clamp(int(b * gScale), 0, 255));
        };
        if (gMode != "FRAME" && gIntensity > 0) {
            if (gMode == "FULL" || gMode == "GRID") {
                pg.setPen(Qt::NoPen);
                pg.setBrush(scaledCol(118, 153, 189));
                for (int i = 1; i < 10; ++i) {
                    qreal x = gx0 + gw * i / 10.0;
                    for (int y = gy0 + 8; y < gy1; y += 18) pg.drawEllipse(QPointF(x, y), 1.8, 1.8);
                }
                for (int i = 1; i < 8; ++i) {
                    qreal y = gy0 + gh * i / 8.0;
                    for (int x = gx0 + 8; x < gx1; x += 18) pg.drawEllipse(QPointF(x, y), 1.8, 1.8);
                }
            }
            if (gMode == "FULL" || gMode == "CROSS") {
                pg.setPen(QPen(scaledCol(149, 180, 211), 2));
                if (gMode == "CROSS") {
                    pg.drawLine(QPointF(gx0, cy), QPointF(gx1, cy));
                    pg.drawLine(QPointF(cx, gy0), QPointF(cx, gy1));
                }
                for (int i = 1; i < 50; ++i) {
                    qreal x = gx0 + gw * i / 50.0;
                    pg.drawLine(QPointF(x, cy - 4), QPointF(x, cy + 4));
                }
                for (int i = 1; i < 40; ++i) {
                    qreal y = gy0 + gh * i / 40.0;
                    pg.drawLine(QPointF(cx - 4, y), QPointF(cx + 4, y));
                }
            }
        }
        pg.end();
    };
    QImage img;
    if (defaultGrat) {
        if (s_gratCache[cacheIdx].isNull()) {
            QImage bg(W, H, QImage::Format_ARGB32_Premultiplied);
            paintGraticuleBase(bg, "FULL", 50);
            s_gratCache[cacheIdx] = std::move(bg);
        }
        img = s_gratCache[cacheIdx];
    } else {
        img = QImage(W, H, QImage::Format_ARGB32_Premultiplied);
        paintGraticuleBase(img, gratMode, gratInt);
    }
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    auto yOfIn = [&](double v, double vd, qreal topY, qreal boxH) {
        double vc = std::max(-4.0 * vd, std::min(4.0 * vd, v));
        return (topY + boxH * 0.5) - vc / vd * (boxH / 8.0);
    };
    auto yOf = [&](double v, double vd) {
        return yOfIn(v, vd, gy0, gh);
    };

    const qreal wfmAlphaScale = std::clamp(wfmInt / 50.0, 0.25, 1.5);
    auto tintWfm = [&](QColor c, qreal alphaMul = 1.0) {
        const qreal a = std::clamp((c.alphaF() * alphaMul) * wfmAlphaScale, 0.12, 1.0);
        c.setAlphaF(a);
        return c;
    };

    // Optional APP Digital Filter applied to displayed CH1/CH2 traces
    auto maybeFilter = [&](const std::vector<double>& in, double dt) -> std::vector<double> {
        if (!gdsSet || gdsSet->app.activeApp != "FILTER" || in.size() < 4) return in;
        const double fc = std::max(10.0, gdsSet->app.filterCutoffHz);
        const double effDt = (dt > 1e-12) ? dt : (st.scope.sdiv * 10.0 / std::max<size_t>(1, in.size() - 1));
        const double rc = 1.0 / (2.0 * 3.14159265358979323846 * fc);
        std::vector<double> res(in.size());
        if (gdsSet->app.filterType == "HIGHPASS") {
            const double alpha = rc / (rc + effDt);
            res[0] = 0.0;
            for (size_t i = 1; i < in.size(); ++i)
                res[i] = alpha * (res[i - 1] + in[i] - in[i - 1]);
        } else {
            const double alpha = effDt / (rc + effDt);
            res[0] = in[0];
            for (size_t i = 1; i < in.size(); ++i)
                res[i] = res[i - 1] + alpha * (in[i] - res[i - 1]);
        }
        return res;
    };

    auto drawVpoRect = [&](const std::vector<double>& samples, double vd, double position,
                           const QColor& core, const QColor& mid, const QColor& glow,
                           qreal rx0, qreal ry0, qreal rw, qreal rh, size_t idxStart, size_t idxEnd) {
        if (samples.size() < 2 || idxEnd <= idxStart + 1) return;
        const size_t count = idxEnd - idxStart;
        const qreal invN = rw / qreal(count - 1);
        if (dotsMode) {
            p.setPen(Qt::NoPen);
            p.setBrush(tintWfm(core));
            const size_t step = std::max<size_t>(1, count / 400);
            for (size_t i = idxStart; i < idxEnd; i += step) {
                const qreal x = rx0 + invN * qreal(i - idxStart);
                const qreal y = yOfIn(samples[i] + position * vd, vd, ry0, rh);
                p.drawEllipse(QPointF(x, y), 2.8, 2.8);
            }
            return;
        }
        QPolygonF poly;
        poly.reserve(static_cast<qsizetype>(std::min<size_t>(count, 2048)));
        qreal lastY = yOfIn(samples[idxStart] + position * vd, vd, ry0, rh);
        poly.append(QPointF(rx0, lastY));
        bool flatRun = false;
        qreal flatEndX = rx0, flatEndY = lastY;
        for (size_t i = idxStart + 1; i < idxEnd; ++i) {
            const qreal x = rx0 + invN * qreal(i - idxStart);
            const qreal y = yOfIn(samples[i] + position * vd, vd, ry0, rh);
            if (std::abs(y - lastY) < 0.05) {
                flatRun = true;
                flatEndX = x;
                flatEndY = y;
            } else {
                if (flatRun) {
                    poly.append(QPointF(flatEndX, flatEndY));
                    flatRun = false;
                }
                poly.append(QPointF(x, y));
                lastY = y;
            }
        }
        if (flatRun) poly.append(QPointF(flatEndX, flatEndY));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(tintWfm(glow), 10, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(poly);
        p.setPen(QPen(tintWfm(mid), 6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(poly);
        p.setPen(QPen(tintWfm(core), 3.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(poly);
        p.setPen(QPen(tintWfm(QColor(238, 255, 255), 0.9), 1.6));
        p.drawPolyline(poly);
    };
    auto drawVpo = [&](const std::vector<double>& samples, double vd, double position,
                       const QColor& core, const QColor& mid, const QColor& glow) {
        drawVpoRect(samples, vd, position, core, mid, glow, gx0, gy0, gw, gh, 0, samples.size());
    };

    auto resolveTraceColor = [](const std::string& hex, const char* fallback) {
        QColor c(QString::fromStdString(hex));
        return c.isValid() ? c : QColor(fallback);
    };
    const QColor ch1Color = resolveTraceColor(st.scope.ch1ColorHex, "#ffe050");
    const QColor ch2Color = resolveTraceColor(st.scope.ch2ColorHex, "#62d3ff");
    const QColor mathColor = resolveTraceColor(st.scope.mathColorHex, "#ff91cf");
    auto midCol = [](const QColor& c) { return c.darker(155); };
    auto haloCol = [](const QColor& c) { QColor h = c.darker(320); h.setAlpha(160); return h; };

    if (st.scope.xyMode && st.scope.ch1On && st.scope.ch2On && out.xyPoints.size() >= 2) {
        // Modo XY real GDS-1202B (X = CH1 en 10 div, Y = CH2 en 8 div — Lab 7B / Lab 9 curva I-V de diodo)
        const double vdX = std::max(1e-6, st.scope.vdiv1);
        const double vdY = std::max(1e-6, st.scope.vdiv2);
        QPainterPath xyPath;
        for (size_t i = 0; i < out.xyPoints.size(); ++i) {
            const double vx = std::clamp(out.xyPoints[i].first + st.scope.offset1Div * vdX, -5.0 * vdX, 5.0 * vdX);
            const double vy = std::clamp(out.xyPoints[i].second + st.scope.offset2Div * vdY, -4.0 * vdY, 4.0 * vdY);
            const qreal px = cx + (vx / vdX) * (gw / 10.0);
            const qreal py = cy - (vy / vdY) * (gh / 8.0);
            if (i == 0) xyPath.moveTo(px, py);
            else xyPath.lineTo(px, py);
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(haloCol(ch1Color), 9.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(xyPath);
        p.setPen(QPen(midCol(ch1Color), 4.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(xyPath);
        p.setPen(QPen(ch1Color.lighter(115), 1.8));
        p.drawPath(xyPath);
        p.setBrush(QColor(12, 30, 56, 220));
        p.setPen(QPen(QColor(98, 220, 255), 2));
        p.drawRoundedRect(gx0 + 16, gy0 + 12, 250, 40, 6, 6);
        p.setFont(fXs);
        p.setPen(QColor(135, 245, 225));
        p.drawText(gx0 + 28, gy0 + 39, QString("XY  X:CH1  Y:CH2 (%1 pts)").arg(static_cast<qulonglong>(out.xyPoints.size())));
    } else {
        auto buildCalWave = [&]() {
            std::vector<double> cal(500);
            const double freq = gdsSet ? std::max(1000.0, gdsSet->utility.probeCompFreqHz) : 1000.0;
            const double duty = gdsSet ? std::clamp(gdsSet->utility.probeCompDutyPct / 100.0, 0.05, 0.95) : 0.5;
            const double span = std::max(1e-7, st.scope.sdiv * 10.0);
            const double dcMean = 2.0 * duty;
            for (size_t i = 0; i < cal.size(); ++i) {
                if (st.scope.coupling1 == 2) { cal[i] = 0.0; continue; } // GND
                const double t = (static_cast<double>(i) / 499.0) * span;
                double v = (std::fmod(t * freq, 1.0) < duty) ? 2.0 : 0.0;
                if (st.scope.coupling1 == 1) v -= dcMean; // AC coupling removes DC mean
                if (st.scope.invert1) v = -v;
                cal[i] = v;
            }
            if (st.scope.bwLimit && cal.size() >= 3) {
                for (size_t i = 1; i + 1 < cal.size(); ++i)
                    cal[i] = 0.25 * cal[i - 1] + 0.5 * cal[i] + 0.25 * cal[i + 1];
            }
            return cal;
        };
        const std::vector<double> ch1Draw = (st.scope.ch1On && panel && panel->gdsProbeCompConnected())
            ? buildCalWave()
            : maybeFilter(out.ch1Acq.samples, out.ch1Acq.dt);
        const std::vector<double> ch2Draw = maybeFilter(out.ch2Acq.samples, out.ch2Acq.dt);

        // Optional persistence ghost layer (Display -> Persistence > 0.3s or Infinite)
        static QImage s_persistLayer;
        static int s_persistW = 0, s_persistH = 0;
        const bool persistActive = gdsSet && (gdsSet->display.persistenceInf || gdsSet->display.persistenceS > 0.30);
        if (persistActive) {
            if (s_persistLayer.isNull() || s_persistW != gw || s_persistH != gh) {
                s_persistLayer = QImage(gw, gh, QImage::Format_ARGB32_Premultiplied);
                s_persistLayer.fill(Qt::transparent);
                s_persistW = gw; s_persistH = gh;
            } else if (!gdsSet->display.persistenceInf) {
                QPainter pp(&s_persistLayer);
                pp.setCompositionMode(QPainter::CompositionMode_DestinationIn);
                const int keepAlpha = std::clamp(int(255.0 * (1.0 - 0.12 / std::max(0.2, gdsSet->display.persistenceS))), 120, 245);
                pp.fillRect(s_persistLayer.rect(), QColor(0, 0, 0, keepAlpha));
            }
            p.drawImage(gx0, gy0, s_persistLayer);
        } else if (!s_persistLayer.isNull()) {
            s_persistLayer.fill(Qt::transparent);
        }

        if (zoomSplit) {
            // Split-screen Zoom: Top 28% overview with window shade, Bottom 70% zoomed window
            const qreal topH = gh * 0.28;
            const qreal botY = gy0 + topH + 10.0;
            const qreal botH = gh - topH - 10.0;
            const double ratio = std::clamp(gdsSet->timebase.windowScale / std::max(1e-12, st.scope.sdiv), 0.05, 0.95);
            const double centerFrac = std::clamp(0.5 + gdsSet->timebase.windowPosition / std::max(1e-12, st.scope.sdiv * 10.0), ratio * 0.5, 1.0 - ratio * 0.5);
            const double f0 = std::clamp(centerFrac - ratio * 0.5, 0.0, 1.0 - ratio);
            const double f1 = std::clamp(f0 + ratio, f0 + 0.02, 1.0);
            p.setPen(QPen(QColor(82, 134, 225), 2));
            p.drawLine(QPointF(gx0, gy0 + topH + 5), QPointF(gx1, gy0 + topH + 5));
            p.fillRect(QRectF(gx0, gy0, gw * f0, topH), QColor(0, 0, 0, 120));
            p.fillRect(QRectF(gx0 + gw * f1, gy0, gw * (1.0 - f1), topH), QColor(0, 0, 0, 120));
            p.setPen(QPen(QColor(255, 224, 80), 2, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRectF(gx0 + gw * f0, gy0 + 2, gw * (f1 - f0), topH - 4));
            auto drawZoomPair = [&](const std::vector<double>& samp, double vd, double off, const QColor& col) {
                if (samp.size() < 4) return;
                drawVpoRect(samp, vd, off, col, midCol(col), haloCol(col), gx0, gy0, gw, topH, 0, samp.size());
                const size_t i0 = std::min<size_t>(samp.size() - 2, size_t(f0 * samp.size()));
                const size_t i1 = std::clamp<size_t>(size_t(f1 * samp.size()), i0 + 2, samp.size());
                drawVpoRect(samp, vd, off, col, midCol(col), haloCol(col), gx0, botY, gw, botH, i0, i1);
            };
            if (st.scope.ch2On) drawZoomPair(ch2Draw, st.scope.vdiv2, st.scope.offset2Div, ch2Color);
            if (st.scope.ch1On) drawZoomPair(ch1Draw, st.scope.vdiv1, st.scope.offset1Div, ch1Color);
            p.setFont(fXs);
            p.setBrush(QColor(12, 30, 62, 225));
            p.setPen(QPen(QColor(110, 185, 255), 1.5));
            p.drawRoundedRect(gx0 + 12, int(botY) + 8, 320, 34, 6, 6);
            p.setPen(QColor(255, 232, 120));
            p.drawText(gx0 + 22, int(botY) + 31, QString("ZOOM %1/div%2").arg(fmtSi(gdsSet->timebase.windowScale, "s"))
                       .arg(gdsSet->timebase.playingZoom ? "  [PLAY]" : ""));
        } else {
            if (st.scope.ch2On && !ch2Draw.empty()) {
                drawVpo(ch2Draw, st.scope.vdiv2, st.scope.offset2Div,
                        ch2Color, midCol(ch2Color), haloCol(ch2Color));
            }
            if (st.scope.ch1On && !ch1Draw.empty()) {
                drawVpo(ch1Draw, st.scope.vdiv1, st.scope.offset1Div,
                        ch1Color, midCol(ch1Color), haloCol(ch1Color));
            }
            if (!out.mathSamples.empty()) {
                drawVpo(out.mathSamples,st.scope.mathVdiv,st.scope.mathY,
                        mathColor, midCol(mathColor), haloCol(mathColor));
            }
            if (panel) {
                const auto drawRefTrace = [&](int slot, const QColor& core, const QColor& mid, const QColor& halo) {
                    const auto& r = panel->scopeRef(slot);
                    if (!r.valid || !r.visible || r.samples.empty()) return;
                    const double vd = (r.sourceChannel == 1) ? st.scope.vdiv1 : st.scope.vdiv2;
                    const double off = (r.sourceChannel == 1) ? st.scope.offset1Div : st.scope.offset2Div;
                    drawVpo(r.samples, vd, off, core, mid, halo);
                };
                drawRefTrace(1, QColor(232, 240, 250), QColor(150, 174, 204), QColor(68, 92, 122, 145));
                drawRefTrace(2, QColor(255, 224, 162), QColor(188, 152, 92), QColor(96, 72, 34, 145));
                drawRefTrace(3, QColor(184, 244, 198), QColor(112, 184, 132), QColor(42, 96, 58, 145));
                drawRefTrace(4, QColor(230, 196, 255), QColor(156, 118, 196), QColor(78, 52, 112, 145));
            }
        }
        if (persistActive && st.scope.ch1On && ch1Draw.size() >= 2) {
            QPainter pp(&s_persistLayer);
            pp.setRenderHint(QPainter::Antialiasing, true);
            QPolygonF pPoly;
            const qreal invN = qreal(gw) / qreal(ch1Draw.size() - 1);
            for (size_t i = 0; i < ch1Draw.size(); i += std::max<size_t>(1, ch1Draw.size() / 400)) {
                pPoly.append(QPointF(invN * qreal(i), yOf(ch1Draw[i] + st.scope.offset1Div * st.scope.vdiv1, st.scope.vdiv1) - gy0));
            }
            QColor pCol = ch1Color; pCol.setAlpha(72);
            pp.setPen(QPen(pCol, 2.0));
            pp.drawPolyline(pPoly);
        }
    }
    // GDS-1000B manual pp. 24-25, 38; TEC display detail 05.
    struct Ref { bool visible; double div; QColor color; QString name; };
    const Ref refs[] = {
        {st.scope.ch1On, st.scope.offset1Div, ch1Color, "1"},
        {st.scope.ch2On, st.scope.offset2Div, ch2Color, "2"},
        {!out.mathSamples.empty(), st.scope.mathY, mathColor, "M"},
        {panel && panel->scopeRef1Active(),
         (panel && panel->scopeRef(1).sourceChannel == 1) ? st.scope.offset1Div : st.scope.offset2Div,
         QColor("#e6eef8"), "R1"},
        {panel && panel->scopeRef2Active(),
         (panel && panel->scopeRef(2).sourceChannel == 1) ? st.scope.offset1Div : st.scope.offset2Div,
         QColor("#ffe0a6"), "R2"},
        {panel && panel->scopeRef3Active(),
         (panel && panel->scopeRef(3).sourceChannel == 1) ? st.scope.offset1Div : st.scope.offset2Div,
         QColor("#b8f4c6"), "R3"},
        {panel && panel->scopeRef4Active(),
         (panel && panel->scopeRef(4).sourceChannel == 1) ? st.scope.offset1Div : st.scope.offset2Div,
         QColor("#e6c4ff"), "R4"}
    };
    p.save();
    p.setFont(fSm);
    for (int i = 0; i < 7; ++i) {
        const auto& ref = refs[i];
        if (!ref.visible || !(std::abs(ref.div) <= 4.0)) continue;
        const qreal y = cy - ref.div * gh / 8.0;
        const qreal top = std::clamp(y - 19., qreal(gy0), qreal(gy1 - 38));
        const qreal x = 4 + (i % 3) * 35;
        p.setPen(Qt::NoPen);
        p.setBrush(ref.color);
        p.drawPolygon(QPolygonF{{x,top},{x+28,top},{x+34,y},
                               {x+28,top+38},{x,top+38}});
        p.setPen(QColor("#07111b"));
        p.drawText(QRectF(x,top,28,38),Qt::AlignCenter,ref.name);
    }
    if (panel && (panel->scopeRef1Active() || panel->scopeRef2Active() || panel->scopeRef3Active() || panel->scopeRef4Active())) {
        const QString summary = panel->scopeRefCompareSummary();
        if (!summary.isEmpty()) {
            p.setFont(fXs);
            const QFontMetrics fm(fXs);
            const int bw = std::min(gw - 24, fm.horizontalAdvance(summary) + 24);
            const int bx = gx1 - bw - 10;
            const int by = gy0 + 10;
            p.setBrush(QColor(12, 24, 44, 224));
            p.setPen(QPen(QColor(210, 226, 248), 1.5));
            p.drawRoundedRect(bx, by, bw, 32, 6, 6);
            p.setPen(QColor(235, 244, 255));
            p.drawText(QRect(bx + 10, by, bw - 20, 32), Qt::AlignVCenter | Qt::AlignLeft, summary);
        }
    }
    p.restore();
    if (st.scope.cursorsOn) {
        qreal x1 = gx0 + (st.scope.cx1Div + 5.0) / 10.0 * gw;
        qreal x2 = gx0 + (st.scope.cx2Div + 5.0) / 10.0 * gw;
        qreal y1 = cy - st.scope.cy1Div * (gh / 8.0);
        qreal y2 = cy - st.scope.cy2Div * (gh / 8.0);
        const auto* cur=panel ? &panel->gdsMenuModel().settings().cursor : nullptr;
        const bool selecting=atlasOverlay && panel->gdsMenuModel().currentRoot()=="cursor";
        const auto bar=[&](bool vertical, int mask, qreal pos) {
            const bool active=selecting && vertical==cur->verticalTarget() && (cur->selection & mask);
            const auto color=vertical ? QColor(120,235,190) : QColor(255,195,72);
            p.setPen(QPen(color,active ? 3. : 2.,active ? Qt::SolidLine : Qt::DashLine));
            if (vertical) p.drawLine(QPointF(gx0,pos),QPointF(gx1,pos));
            else p.drawLine(QPointF(pos,gy0),QPointF(pos,gy1));
        };
        if (lab::cursorHasX(st.scope)) { bar(false,1,x1); bar(false,2,x2); }
        if (lab::cursorHasY(st.scope)) { bar(true,1,y1); bar(true,2,y2); }
        p.setBrush(QColor(12, 22, 46, 220));
        p.setPen(QPen(QColor(120, 180, 240), 1));
        p.drawRect(gx0 + 14, gy0 + 12, 450, 52);
        p.setFont(fXs);
        p.setPen(QColor(255, 224, 130));
        if (lab::cursorHasX(st.scope)) {
            const QString time=out.cursorTimeValid ? fmtSi(out.cursorDeltaT,"s") : QStringLiteral("---");
            const QString hz=out.cursorFreqValid ? fmtSi(out.cursorFreqHz,"Hz") : QStringLiteral("---");
            QString text=QStringLiteral("dT=%1  1/dT=%2").arg(time,hz);
            if (cur && cur->hUnit=="HZ") text=QStringLiteral("1/dT=%1  dT=%2").arg(hz,time);
            if (cur && (cur->hUnit=="RATIO" || cur->hUnit=="PHASE")) {
                const bool phase=cur->hUnit=="PHASE";
                const double span=st.scope.cx2Div-st.scope.cx1Div;
                text=QStringLiteral("dX=")+(out.cursorTimeValid && cur->refH!=0.
                    ? QString::number(span/cur->refH*(phase ? 360. : 100.),'g',6)+(phase ? "°" : "%")
                    : QStringLiteral("---"));
            }
            p.drawText(gx0+22,gy0+34,text);
        }
        if (lab::cursorHasY(st.scope)) {
            p.setPen(QColor(150,245,200));
            QString value=out.cursorYValid ?
                QString::number(out.cursorDeltaY,'g',6)+(out.cursorSquared ? QStringLiteral(" V²") : QStringLiteral(" V")) :
                QStringLiteral("--- (%1)").arg(QString::fromStdString(out.cursorStatus));
            if (out.cursorYValid && cur && cur->vUnit=="PERCENT")
                value=cur->refV!=0. ? QString::number((st.scope.cy2Div-st.scope.cy1Div)/cur->refV*100.,'g',6)+"%"
                                    : QStringLiteral("---");
            p.drawText(gx0+22,gy0+56,QStringLiteral("%1  dY=%2")
                .arg(QString::fromStdString(st.scope.cursorSource)).arg(value));
        }
    }

    // FFT overlay cuando fftOn está activo (respeta fuente CH1/CH2, ventana y escala dB / Vrms)
    if (st.scope.fftOn && out.ch1Fft.magDb.size() >= 4) {
        const auto& db = out.ch1Fft.magDb;
        QPainterPath fp;
        const bool lin = st.scope.fftLinear;
        for (size_t i = 0; i < db.size(); ++i) {
            qreal x = gx0 + gw * qreal(i) / qreal(db.size() - 1);
            double norm = lin
                ? std::clamp(std::pow(10.0, db[i] / 20.0) / std::max(0.2, st.scope.vdiv1 * 2.0), 0.0, 1.0)
                : std::clamp((db[i] + 80.0) / 90.0, 0.0, 1.0);
            qreal y = gy1 - 12 - norm * (gh * 0.48);
            if (i == 0) fp.moveTo(x, y); else fp.lineTo(x, y);
        }
        p.setPen(QPen(QColor(246, 130, 198), 2.5));
        p.drawPath(fp);
        static constexpr const char* kWinNames[4] = {"Hanning", "Hamming", "Blackman", "Rect"};
        p.setFont(fXs);
        p.setBrush(QColor(26, 16, 44, 220));
        p.setPen(QPen(QColor(246, 130, 198), 1.5));
        p.drawRoundedRect(gx0 + 14, gy1 - 54, 540, 38, 6, 6);
        p.setPen(QColor(255, 200, 232));
        p.drawText(gx0 + 24, gy1 - 28, QString("FFT CH%1 · %2 · %3 · Pico %4 (%5 dB)")
            .arg(st.scope.fftSource == 2 ? 2 : 1)
            .arg(kWinNames[std::clamp(st.scope.fftWindow, 0, 3)])
            .arg(lin ? "Vrms" : "dB")
            .arg(out.ch1Fft.peakFreq > 0 ? fmtSi(out.ch1Fft.peakFreq, "Hz") : QString("--"))
            .arg(out.ch1Fft.peakDb, 0, 'f', 1));
    }

    // Bus Serial Decode overlay (B1: UART / I2C / SPI / CAN / LIN) + Event Table
    if (gdsSet && gdsSet->bus.display) {
        const auto& bus = gdsSet->bus;
        const auto& src = out.ch1Acq.samples;
        struct BusFrame { int x0, x1; QString label; QColor bg; };
        std::vector<BusFrame> frames;
        if (src.size() >= 16) {
            const double thr = bus.threshold1V;
            const int nFrames = 5;
            for (int f = 0; f < nFrames; ++f) {
                const size_t i0 = (src.size() * static_cast<size_t>(f)) / static_cast<size_t>(nFrames);
                const size_t i1 = (src.size() * static_cast<size_t>(f + 1)) / static_cast<size_t>(nFrames);
                unsigned byteVal = 0;
                for (int b = 0; b < 8; ++b) {
                    const size_t idx = std::min(src.size() - 1, i0 + ((i1 - i0) * static_cast<size_t>(b)) / 8);
                    if (src[idx] > thr) byteVal |= (1u << b);
                }
                const int fx0 = gx0 + (gw * f) / nFrames + 4;
                const int fx1 = gx0 + (gw * (f + 1)) / nFrames - 4;
                QString lbl;
                if (bus.type == "I2C") lbl = (f == 0) ? QString("W:0x%1").arg(byteVal >> 1, 2, 16, QChar('0')).toUpper()
                                                      : QString("D:0x%1").arg(byteVal, 2, 16, QChar('0')).toUpper();
                else if (bus.type == "SPI") lbl = QString("M:0x%1").arg(byteVal, 2, 16, QChar('0')).toUpper();
                else if (bus.type == "CAN") lbl = (f == 0) ? QString("ID:0x%1").arg(byteVal, 3, 16, QChar('0')).toUpper()
                                                           : QString("D%1:%2").arg(f).arg(byteVal, 2, 16, QChar('0')).toUpper();
                else if (bus.type == "LIN") lbl = (f == 0) ? "SYNC:55" : QString("0x%1").arg(byteVal, 2, 16, QChar('0')).toUpper();
                else lbl = QString("0x%1").arg(byteVal, 2, 16, QChar('0')).toUpper();
                frames.push_back({fx0, fx1, lbl, (f == 0) ? QColor(34, 96, 130, 220) : QColor(24, 72, 92, 220)});
            }
        }
        const int by0 = gy1 - 92;
        p.setFont(fXs);
        p.setBrush(QColor(18, 42, 62, 225));
        p.setPen(QPen(QColor(82, 220, 200), 2));
        p.drawRoundedRect(gx0 + 6, by0, 120, 36, 6, 6);
        p.setPen(QColor(145, 255, 232));
        p.drawText(QRect(gx0 + 10, by0, 112, 36), Qt::AlignCenter, "B1 " + QString::fromStdString(bus.type));
        for (const auto& fr : frames) {
            const int fx0 = std::max(gx0 + 132, fr.x0);
            if (fr.x1 - fx0 < 40) continue;
            QPolygonF hex{{qreal(fx0 + 10), qreal(by0)}, {qreal(fr.x1 - 10), qreal(by0)},
                          {qreal(fr.x1), qreal(by0 + 18)}, {qreal(fr.x1 - 10), qreal(by0 + 36)},
                          {qreal(fx0 + 10), qreal(by0 + 36)}, {qreal(fx0), qreal(by0 + 18)}};
            p.setBrush(fr.bg);
            p.setPen(QPen(QColor(102, 232, 212), 1.8));
            p.drawPolygon(hex);
            p.setPen(Qt::white);
            p.drawText(QRect(fx0 + 8, by0, fr.x1 - fx0 - 16, 36), Qt::AlignCenter, fr.label);
        }
        if (bus.eventTable && !frames.empty()) {
            const int tx = gx0 + 18, ty = gy0 + 16, tw = 420, th = 42 + int(frames.size()) * 32;
            p.setBrush(QColor(10, 22, 46, 236));
            p.setPen(QPen(QColor(96, 220, 205), 2));
            p.drawRoundedRect(tx, ty, tw, th, 8, 8);
            p.setPen(QColor(150, 245, 230));
            p.drawText(tx + 12, ty + 28, QString("Event Table · B1 %1 (%2 bps)").arg(QString::fromStdString(bus.type)).arg(bus.baudRate));
            p.setPen(QColor(232, 242, 255));
            for (size_t i = 0; i < frames.size(); ++i) {
                const double tMs = (st.scope.sdiv * 10.0 * double(i) / double(frames.size())) * 1e3;
                p.drawText(tx + 14, ty + 62 + int(i) * 32, QString("#%1   %2 ms   %3").arg(i + 1).arg(tMs, 0, 'f', 3).arg(frames[i].label));
            }
        }
    }

    // APP Overlays: DVM, Go-NoGo, Digital Filter, DataLog
    if (gdsSet && gdsSet->app.activeApp != "NONE") {
        const auto& app = gdsSet->app;
        if (app.activeApp == "DVM") {
            const auto& acq = (app.dvmSource == 2) ? out.ch2Acq : out.ch1Acq;
            const bool conn = (app.dvmSource == 2) ? out.ch2Connected : out.ch1Connected;
            const double val = (app.dvmMode == "DC") ? acq.stats.mean
                             : (app.dvmMode == "DCACRMS" ? acq.stats.rms : acq.stats.rms);
            const QRect dvmBox(gx1 - 370, gy0 + 14, 354, 114);
            p.setBrush(QColor(10, 26, 52, 238));
            p.setPen(QPen(app.dvmSource == 2 ? ch2Color : ch1Color, 2.5));
            p.drawRoundedRect(dvmBox, 10, 10);
            p.setFont(fXs);
            p.setPen(QColor(180, 212, 246));
            p.drawText(dvmBox.x() + 14, dvmBox.y() + 28, QString("APP DVM · CH%1 · %2").arg(app.dvmSource).arg(QString::fromStdString(app.dvmMode)));
            p.setFont(fLogo);
            p.setPen(app.dvmSource == 2 ? ch2Color : ch1Color);
            p.drawText(dvmBox.x() + 14, dvmBox.y() + 74, conn ? QString("%1 V").arg(val, 0, 'f', 3) : QString("--- V"));
            p.setFont(fXs);
            p.setPen(QColor(160, 232, 200));
            p.drawText(dvmBox.x() + 14, dvmBox.y() + 102, conn && acq.stats.freq > 0.1 ? QString("Freq: %1").arg(fmtSi(acq.stats.freq, "Hz")) : QString("Freq: --"));
        } else if (app.activeApp == "GONOGO") {
            const double limV = std::max(0.1, st.scope.vdiv1 * 3.8 * (1.0 - app.goNoGoTolPct * 0.005));
            const qreal yTop = yOf(limV, st.scope.vdiv1);
            const qreal yBot = yOf(-limV, st.scope.vdiv1);
            p.fillRect(QRectF(gx0, gy0, gw, std::max<qreal>(4.0, yTop - gy0)), QColor(220, 50, 50, 48));
            p.fillRect(QRectF(gx0, yBot, gw, std::max<qreal>(4.0, gy1 - yBot)), QColor(220, 50, 50, 48));
            p.setPen(QPen(app.goNoGoPass ? QColor(80, 235, 130) : QColor(255, 88, 72), 2, Qt::DashLine));
            p.drawLine(QPointF(gx0, yTop), QPointF(gx1, yTop));
            p.drawLine(QPointF(gx0, yBot), QPointF(gx1, yBot));
            p.setBrush(QColor(12, 24, 48, 232));
            p.setPen(QPen(app.goNoGoPass ? QColor(80, 235, 130) : QColor(255, 88, 72), 2));
            p.drawRoundedRect(gx1 - 360, gy0 + 14, 344, 72, 8, 8);
            p.setFont(fXs);
            p.setPen(app.goNoGoPass ? QColor(110, 245, 150) : QColor(255, 110, 96));
            p.drawText(gx1 - 346, gy0 + 42, QString("GO-NOGO: %1 (±%2%)").arg(app.goNoGoPass ? "PASS" : "FAIL").arg(app.goNoGoTolPct, 0, 'f', 1));
            p.setPen(QColor(224, 236, 255));
            p.drawText(gx1 - 346, gy0 + 72, QString("Pass: %1   Fail: %2").arg(app.goNoGoPassed).arg(app.goNoGoFailed));
        } else if (app.activeApp == "FILTER") {
            p.setBrush(QColor(12, 28, 56, 228));
            p.setPen(QPen(QColor(110, 210, 255), 2));
            p.drawRoundedRect(gx1 - 340, gy0 + 14, 324, 40, 6, 6);
            p.setFont(fXs);
            p.setPen(QColor(160, 235, 255));
            p.drawText(gx1 - 328, gy0 + 41, QString("FILTER %1 · fc=%2").arg(QString::fromStdString(app.filterType), fmtSi(app.filterCutoffHz, "Hz")));
        } else if (app.activeApp == "DATALOG") {
            p.setBrush(QColor(34, 14, 26, 230));
            p.setPen(QPen(QColor(255, 96, 96), 2));
            p.drawRoundedRect(gx1 - 300, gy0 + 14, 284, 40, 6, 6);
            p.setFont(fXs);
            p.setPen(QColor(255, 130, 120));
            p.drawText(gx1 - 288, gy0 + 41, QString("● DATALOG %1 (#%2)").arg(app.dataLogOn ? "REC" : "PAUSA").arg(app.dataLogCount));
        }
    }

    // Measure Display All / Statistics overlays
    if (measure && measure->displayAll) {
        const QRect box(gx0 + 14, gy0 + 14, std::min(gw - 28, 1120), 270);
        p.setBrush(QColor(8, 18, 40, 232));
        p.setPen(QPen(QColor(96, 152, 238), 2));
        p.drawRoundedRect(box, 8, 8);
        p.setFont(fXs);
        p.setPen(QColor(255, 224, 80));
        p.drawText(box.x() + 14, box.y() + 28, QString("Display All · CH%1 · Gating: %2 · High-Low: %3")
            .arg(measure->source).arg(measure->gatingLabel(), measure->highLowLabel()));
        const int colW = (box.width() - 28) / 4;
        for (int m = 0; m < int(gds1202b::MeasType::Count) && m < 28; ++m) {
            const int col = m % 4, row = m / 4;
            const auto val = Measures::read({measure->source, Measures::Metric(m), measure->source2}, st.scope, out, measure);
            const QString txt = Measures::name(Measures::Metric(m)) + ": " +
                (val ? fmtSi(*val, Measures::unit(Measures::Metric(m))) : QString("--"));
            p.setPen(QColor(225, 238, 255));
            p.drawText(QRect(box.x() + 14 + col * colW, box.y() + 40 + row * 31, colW - 8, 30),
                       Qt::AlignLeft | Qt::AlignVCenter, txt);
        }
    } else if (measure && measure->statisticsOn && !measure->readings.empty()) {
        const int rowsN = std::min<int>(int(measure->readings.size()), 4);
        const int bh = 36 + rowsN * 30;
        const QRect box(gx0 + 14, gy1 - bh - 10, std::min(gw - 28, 1100), bh);
        p.setBrush(QColor(8, 18, 40, 232));
        p.setPen(QPen(QColor(96, 152, 238), 2));
        p.drawRoundedRect(box, 8, 8);
        p.setFont(fXs);
        p.setPen(QColor(168, 212, 255));
        p.drawText(box.x() + 14, box.y() + 26, "Statistics       Value         Mean          Min           Max          StdDev      N");
        for (int i = 0; i < rowsN; ++i) {
            const auto& e = measure->readings[static_cast<size_t>(i)];
            const auto val = Measures::read(e, st.scope, out, measure);
            const auto stRec = (static_cast<size_t>(i) < measure->stats.size())
                ? measure->stats[static_cast<size_t>(i)] : Measures::StatAccum{};
            const auto u = Measures::unit(e.metric);
            p.setPen(refs[std::clamp(e.source - 1, 0, 2)].color);
            const QString line = QString("%1 %2   %3   %4   %5   %6   %7   %8")
                .arg(e.source == 3 ? "M" : QString("CH%1").arg(e.source))
                .arg(Measures::name(e.metric), -10)
                .arg(val ? fmtSi(*val, u) : QString("--"), -10)
                .arg(stRec.count > 0 ? fmtSi(stRec.mean, u) : QString("--"), -10)
                .arg(stRec.count > 0 ? fmtSi(stRec.minVal, u) : QString("--"), -10)
                .arg(stRec.count > 0 ? fmtSi(stRec.maxVal, u) : QString("--"), -10)
                .arg(stRec.count > 0 ? fmtSi(stRec.stdDev(), u) : QString("--"), -10)
                .arg(stRec.count);
            p.drawText(box.x() + 14, box.y() + 56 + i * 30, line);
        }
    }

    // Ref details box (Ref -> Details)
    if (gdsSet && gdsSet->refDetailsOpen && panel) {
        const QRect refBox(gx0 + 18, gy0 + 18, 430, 175);
        p.setBrush(QColor(10, 22, 48, 236));
        p.setPen(QPen(QColor(210, 226, 248), 2));
        p.drawRoundedRect(refBox, 8, 8);
        p.setFont(fXs);
        p.setPen(QColor(255, 224, 80));
        p.drawText(refBox.x() + 12, refBox.y() + 28, "Reference Waveforms (R1..R4)");
        for (int s = 1; s <= 4; ++s) {
            const auto& r = panel->scopeRef(s);
            p.setPen(r.valid && r.visible ? QColor(145, 245, 195) : QColor(180, 196, 218));
            const QString line = r.valid
                ? QString("R%1: %2 · CH%3 · %4 Vpp (%5)")
                    .arg(s).arg(r.visible ? "ON" : "OFF").arg(r.sourceChannel)
                    .arg(r.vpp, 0, 'f', 2).arg(fmtSi(r.sdiv, "s/d"))
                : QString("R%1: Empty").arg(s);
            p.drawText(refBox.x() + 14, refBox.y() + 58 + (s - 1) * 28, line);
        }
    }

    // Utility -> System Info dialog
    if (gdsSet && gdsSet->utility.systemInfoOpen) {
        const QRect infoBox(340, 170, 920, 390);
        p.setBrush(QColor(10, 22, 50, 244));
        p.setPen(QPen(QColor(110, 178, 255), 3));
        p.drawRoundedRect(infoBox, 12, 12);
        p.setFont(fLogo);
        p.setPen(QColor(255, 224, 80));
        p.drawText(infoBox.x() + 28, infoBox.y() + 50, "GW Instek GDS-1202B — System Information");
        p.setFont(fSm);
        p.setPen(QColor(232, 242, 255));
        p.drawText(infoBox.adjusted(28, 84, -28, -24), Qt::AlignLeft | Qt::AlignTop,
            QString("Model:            GDS-1202B (200 MHz, 1 GSa/s, 2 Channels)\n"
                    "Firmware:         %1\n"
                    "Serial Number:    %2\n"
                    "Input Impedance:  1 MΩ // 14 pF (fixed)\n"
                    "Probe Comp:       %3 · Duty %4%\n"
                    "USB Device Port:  %5\n"
                    "Language:         %6")
                .arg(QString::fromStdString(gdsSet->firmwareVersion),
                     QString::fromStdString(gdsSet->serial),
                     fmtSi(gdsSet->utility.probeCompFreqHz, "Hz"))
                .arg(gdsSet->utility.probeCompDutyPct, 0, 'f', 0)
                .arg(QString::fromStdString(gdsSet->utility.usbDevicePort),
                     QString::fromStdString(gdsSet->utility.language)));
    }

    // Superposición opcional de diagrama de Bode (magnitud dB + fase °) cuando el usuario activa Mostrar en GDS-1202B
    if (panel && panel->scopeBodeOverlay() && panel->lastAcSweep().ok && panel->lastAcSweep().points.size() >= 2) {
        const auto& ac = panel->lastAcSweep();
        p.save();
        p.setClipRect(QRectF(gx0, gy0, gw, gh));
        p.fillRect(QRectF(gx0, gy0, gw, gh), QColor(5, 11, 22, 232));
        // Rejilla logarítmica ligera
        p.setPen(QPen(QColor(35, 58, 86), 1));
        for (int i = 1; i < 10; ++i) p.drawLine(gx0 + gw * i / 10, gy0, gx0 + gw * i / 10, gy1);
        for (int i = 1; i < 8; ++i) p.drawLine(gx0, gy0 + gh * i / 8, gx1, gy0 + gh * i / 8);

        const double logMin = std::log10(std::max(1e-3, ac.points.front().freqHz));
        const double logMax = std::log10(std::max(ac.points.front().freqHz * 1.1, ac.points.back().freqHz));
        double dbMin = -60.0, dbMax = 20.0;
        for (const auto& pt : ac.points) {
            if (std::isfinite(pt.magDb)) { dbMin = std::min(dbMin, pt.magDb - 5.0); dbMax = std::max(dbMax, pt.magDb + 5.0); }
        }
        QPainterPath magPath, phPath;
        for (std::size_t i = 0; i < ac.points.size(); ++i) {
            const auto& pt = ac.points[i];
            const double fx = (std::log10(std::max(1e-3, pt.freqHz)) - logMin) / std::max(1e-9, logMax - logMin);
            const double x = gx0 + fx * gw;
            const double fyM = 1.0 - (std::clamp(pt.magDb, dbMin, dbMax) - dbMin) / std::max(1.0, dbMax - dbMin);
            const double yM = gy0 + fyM * gh;
            const double fyP = 1.0 - (std::clamp(pt.phaseDeg, -180.0, 180.0) + 180.0) / 360.0;
            const double yP = gy0 + fyP * gh;
            if (i == 0) { magPath.moveTo(x, yM); phPath.moveTo(x, yP); }
            else { magPath.lineTo(x, yM); phPath.lineTo(x, yP); }
        }
        p.setPen(QPen(QColor("#FFE030"), 3.0));
        p.drawPath(magPath);
        p.setPen(QPen(QColor("#40E0FF"), 2.2, Qt::DashLine));
        p.drawPath(phPath);

        p.setFont(fSm);
        p.setPen(QColor("#FFE030"));
        p.drawText(gx0 + 18, gy0 + 34, QString("BODE AC  |H(jf)| dB  (fc -3dB: %1)")
            .arg(ac.cutoffMinus3DbHz > 0.0 ? fmtSi(ac.cutoffMinus3DbHz, "Hz") : QString("--")));
        p.setPen(QColor("#40E0FF"));
        p.drawText(gx0 + 18, gy0 + 66, QString("Fase deg  (-180..+180)   f0: %1")
            .arg(ac.resonanceHz > 0.0 ? fmtSi(ac.resonanceHz, "Hz") : QString("--")));
        p.restore();
    }

    // Barra superior GW INSTEK (H07: puntos reales + frecuencia de muestreo real + estado de disparo)
    p.setFont(fLogo);
    p.setPen(QColor(224, 236, 255));
    p.drawText(26, 44, "GW INSTEK");
    p.setFont(fXs);
    p.setPen(QColor(175, 200, 235));
    const QString fsTxt = out.ch1Acq.sampleRateHz > 0.0 ? fmtSi(out.ch1Acq.sampleRateHz, "Sa/s") : QString("0 Sa/s");
    static const char* const acqNames[] = {"Sample", "PeakDet", "Average", "HiRes"};
    const int acqIdx = st.scope.acqMode > 0 ? std::clamp(st.scope.acqMode, 0, 3) : (st.scope.highResAcq ? 3 : 0);
    p.drawText(228, 42, QString("%1 pts  %2  %3%4").arg(static_cast<qulonglong>(out.ch1Acq.recordLength))
        .arg(fsTxt).arg(acqNames[acqIdx]).arg(st.scope.xyMode ? "  XY" : ""));
    const QString trigTxt = !st.scope.run ? "Stop" : st.scope.singleArmed ? "Armed" : (out.triggerCrossed ? "Trig'd" : (st.scope.trigMode == 1 ? "Armed" : "Auto"));
    p.setPen(st.scope.run ? (out.ch1Acq.triggered ? QColor(115, 240, 150) : QColor(245, 210, 105)) : QColor(255, 118, 96));
    p.drawText(770, 42, trigTxt);
    if (out.ch1Acq.aliased) {
        p.setPen(QColor(255, 105, 85));
        p.drawText(890, 42, "ALIASED");
    }
    p.setPen(!out.ch1Connected ? QColor(255, 175, 95) : QColor(255, 224, 80));
    const QString rinTxt = (st.scope.probe1 == "off") ? "OPEN"
        : (st.scope.probe1 == "10x" ? "10MOhm//10pF" : (st.scope.probe1 == "bnc" ? "1MOhm//14pF" : "1MOhm//46pF"));
    p.drawText(1040, 42, QString("%1 / %2 | Scr %3x%4").arg(QString::fromStdString(st.scope.probe1)).arg(rinTxt).arg(st.scope.screenAttn1)
        .arg(panel && panel->gdsProbeCompConnected() ? " | CAL 2Vpp" : ""));

    // Insignias de estado inferiores (CH1 amarillo, CH2 cian)
    p.setFont(fSm);
    p.setPen(QColor(255, 224, 80));
    if (showMeasurements) {
        // Four columns, up to two rows. TEC IMG_0088, manual pp. 49-51.
        p.save();
        p.setFont(fSm);
        if (measure) {
            int n = 0;
            for (auto entry : measure->readings) {
                const QString label = entry.source == 3 ? "M" : QString::number(entry.source);
                const auto value = Measures::read(entry,st.scope,out);
                const auto unit = Measures::unit(entry.metric);
                const bool squared = entry.source == 3 && product && unit == "V";
                const auto reading = !value ? QString("--") : (squared
                    ? QString::number(*value, 'g', 4) + " V²" : fmtSi(*value, unit));
                const auto name = Measures::name(entry.metric);
                const QRect area(20 + (n%4)*390,gy1 + 2 + (n/4)*38,385,38);
                p.setPen(refs[entry.source-1].color);
                p.drawText(area,Qt::AlignLeft | Qt::AlignVCenter,label + "  " + name + "  " + reading);
                ++n;
            }
        }
        p.restore();
    } else if (st.scope.mathMode) {
        p.drawText(76,808,st.scope.ch1On && out.ch1Connected?QString("CH1  %1 Vpp").arg(out.ch1Acq.stats.vpp,0,'f',3):QString("CH1  --"));
        p.setPen(QColor(98,211,255));
        p.drawText(384,808,st.scope.ch2On && out.ch2Connected?QString("CH2  %1 Vpp").arg(out.ch2Acq.stats.vpp,0,'f',3):QString("CH2  --"));
        p.setPen(QColor(255,145,207));
        QString reading = out.mathSamples.empty()
            ? QString("M: CH1 / CH2 --")
            : QString("M  CH%1 %2 CH%3   %4 %5    %6/div").arg(st.scope.mathA)
                .arg(mathSign).arg(st.scope.mathB)
                .arg(out.mathStats.vpp,0,'g',4).arg(product ? "V²pp" : "Vpp").arg(mathScale);
        p.drawText(700,808,reading);
        if (out.phaseValid) {
            p.setPen(QColor(180,225,243));
            p.drawText(1290,808,QString("2/1  %1%2").arg(out.phase21Deg,0,'f',2).arg(QChar(0xb0)));
        }
        p.setPen(QColor(255,224,80));
    } else {
        // A disconnected input has no measured voltage. Do not show a synthetic
        // zero or keep CH1 statistics on screen after the channel is turned off.
        const auto showStats = [&](int ch, const lab::ScopeAcqResult& acq,
                                   bool enabled, bool connected, const QRect& area) {
            p.setPen(ch == 1 ? ch1Color : ch2Color);
            QString reading = QString("CH%1  ").arg(ch);
            if (!enabled) reading += "Off";
            else if (!connected || acq.samples.empty()) reading += "--";
            else {
                reading += QString("%1 Vpp   %2 Vrms   %3")
                    .arg(acq.stats.vpp, 0, 'g', 4).arg(acq.stats.rms, 0, 'g', 4)
                    .arg(acq.stats.freq > 0. ? fmtSi(acq.stats.freq, "Hz") : "--");
                if (area.width() > 1000)
                    reading += QString("   Mean %1 V").arg(acq.stats.mean, 0, 'g', 5);
            }
            p.drawText(area, Qt::AlignLeft | Qt::AlignVCenter, reading);
        };
        const bool dual = st.scope.ch1On && st.scope.ch2On;
        if (st.scope.ch1On || !st.scope.ch2On)
            showStats(1,out.ch1Acq,st.scope.ch1On,out.ch1Connected,{76,776,dual ? 720 : 1490,38});
        if (st.scope.ch2On)
            showStats(2,out.ch2Acq,true,out.ch2Connected,{dual ? 810 : 76,776,dual ? 760 : 1490,38});
    }
    // Separate channel scale readouts from the timebase and trigger settings.
    auto scaleTag = [&](int x, const Ref& ref, double vdiv) {
        p.setPen(Qt::NoPen);
        p.setBrush(ref.visible ? ref.color : QColor("#64768b"));
        p.drawRoundedRect(QRectF(x,816,36,36),8,8);
        p.setPen(QColor("#07111b"));
        p.drawText(QRectF(x,816,36,36),Qt::AlignCenter,ref.name);
        p.setPen(ref.visible ? ref.color : QColor("#a2b0bc"));
        p.drawText(x+48,845,ref.visible ? fmtSi(vdiv,"V")+"/div" : QString("Off"));
    };
    scaleTag(76,refs[0],st.scope.vdiv1);
    scaleTag(336,refs[1],st.scope.vdiv2);
    p.save();
    p.setFont(fXs);
    p.setPen(QColor("#e5efff"));
    p.drawText(QRect(592,815,420,40), Qt::AlignLeft | Qt::AlignVCenter,
               QString("Time %1/div   HPos %2d").arg(fmtSi(st.scope.sdiv,"s")).arg(st.scope.hPosDiv,0,'f',2));
    p.setPen(st.scope.trigSource==2 ? ch2Color : ch1Color);
    const QString source=panel ? QString::fromStdString(panel->gdsMenuModel().settings().trigger.source)
                               : (st.scope.trigSource==3 ? QStringLiteral("EXT") : (st.scope.trigSource==4 ? QStringLiteral("LINE") : QString("CH%1").arg(st.scope.trigSource)));
    const QString slopeGlyph = st.scope.trigSlope == 1 ? QString(QChar(0x2193))
                             : (st.scope.trigSlope == 2 ? QString(QChar(0x2195)) : QString(QChar(0x2191)));
    p.drawText(QRect(1016,815,290,40), Qt::AlignLeft | Qt::AlignVCenter,
               QString("Trig %1 %2 %3V").arg(source, slopeGlyph).arg(st.scope.trigLevel,0,'f',2));
    // F Counter is independent from the frequency measurement rows above.
    const auto counter=panel ? panel->gdsMenuModel().scpi().triggerCounter() : out.triggerCounter;
    p.setPen(counter.valid() ? QColor("#e5efff") : QColor("#a2b0bc"));
    p.drawText(QRect(1310,815,256,40), Qt::AlignRight | Qt::AlignVCenter,
               QString("F  %1").arg(QString::fromStdString(gds1202b::formatTriggerCounter(counter))));
    p.restore();

    if (showMenu) {
        p.setBrush(QColor(14, 28, 62));
        p.setPen(QPen(QColor(82, 134, 225), 2));
        p.drawRoundedRect(1296, gy0, 280, gh, 8, 8);
        QString items[5];
        int selectedRow = -1;
        if (measuring && measure) {
            if (measure->page == Measures::Page::Add) {
                items[0] = "V/I\n" + Measures::name(Measures::kVoltageMetrics[std::clamp(measure->voltage, 0, int(Measures::kVoltageMetrics.size()) - 1)]);
                items[1] = "Time\n" + Measures::name(Measures::kTimeMetrics[std::clamp(measure->time, 0, int(Measures::kTimeMetrics.size()) - 1)]);
                items[2] = "Delay\n" + Measures::name(Measures::kDelayMetrics[std::clamp(measure->delay, 0, int(Measures::kDelayMetrics.size()) - 1)]);
                items[3] = "Source 1\n" + Measures::channel(measure->source);
                items[4] = "Source 2\n" + Measures::channel(measure->source2);
                if (measure->list == Measures::List::Voltage) selectedRow = 0;
                if (measure->list == Measures::List::Time) selectedRow = 1;
                if (measure->list == Measures::List::Delay) selectedRow = 2;
                if (measure->list == Measures::List::Source) selectedRow = 3;
                if (measure->list == Measures::List::Source2) selectedRow = 4;
            } else {
                items[0] = "Select\nMeasurement";
                items[1] = "Remove All";
                if (measure->list == Measures::List::Remove) selectedRow = 0;
            }
        }
        if (mathMenu && st.scope.fftOn) {
            static constexpr const char* kWinNames[4] = {"Hanning", "Hamming", "Blackman", "Rect"};
            items[0] = QString("FFT Source\nCH%1").arg(st.scope.fftSource == 2 ? 2 : 1);
            items[1] = QString("Window\n%1").arg(kWinNames[std::clamp(st.scope.fftWindow, 0, 3)]);
            items[2] = QString("Vertical\n%1").arg(st.scope.fftLinear ? "Vrms (Lin)" : "dB (Log)");
            items[3] = QString("Position\n%1 div").arg(st.scope.mathY, 0, 'f', 1);
            items[4] = "Scale\n20 dB/div";
        } else if (mathMenu) {
            items[0]=QString("Source 1\nCH%1").arg(st.scope.mathA);
            items[1]=QString("Operator\n%1").arg(mathSign);
            items[2]=QString("Source 2\nCH%1").arg(st.scope.mathB);
            items[3]=QString("Position\n%1 div").arg(st.scope.mathY,0,'f',2);
            items[4]=QString("Unit/div\n%1").arg(mathScale);
        }
        if (atlasSide) {
            const auto sSlots = panel->gdsMenuModel().sideSlots();
            const QString hdr = cleanAtlasLabel(panel->gdsMenuModel().sideHeader());
            if (!hdr.isEmpty()) {
                p.setBrush(QColor(32, 68, 138));
                p.setPen(Qt::NoPen);
                p.drawRoundedRect(1300, gy0 + 4, 272, 36, 6, 6);
                p.setPen(QColor(235, 245, 255));
                p.setFont(fXs);
                p.drawText(QRectF(1304, gy0 + 4, 264, 36), Qt::AlignCenter, hdr);
            }
            for (const auto& sl : sSlots) {
                if (sl.slot >= 1 && sl.slot <= 5) {
                    items[sl.slot - 1] = cleanAtlasLabel(sl.label);
                    if (sl.active) selectedRow = sl.slot - 1;
                }
            }
        }
        for (int i = 0; i < 5; ++i) {
            int y0 = atlasSide ? (gy0 + 46 + i * 130) : (twoRows ? 72+i*132 : (mathMenu ? 65+i*147 : 76+i*138));
            int bh = atlasSide ? 114 : 118;

            const bool selected=mathMenu?(panel->mathAdjust()>0 && i==panel->mathAdjust()+2):i==selectedRow;
            if (items[i].isEmpty()) continue;
            p.setBrush(selected ? QColor(34,92,188) : QColor(20,44,92));
            p.setPen(QPen(QColor(96, 152, 238), 2));
            p.drawRoundedRect(1310, y0, 252, bh, 6, 6);
            p.setPen(items[i].endsWith("--") ? QColor("#a2b0bc") : QColor(Qt::white));
            p.setFont(atlasSide ? fXs : fSm);
            p.drawText(QRectF(1316, y0 + 4, 240, bh - 8), Qt::AlignCenter | Qt::TextWordWrap, items[i]);
        }
        if (selectedRow >= 0 && measuring && measure) {
            const auto choices = measure->choices();
            const int rowH = 50;
            const int firstY = std::clamp(76 + selectedRow*138, gy0, gy1 - rowH*int(choices.size()));
            for (int i = 0; i < int(choices.size()); ++i) {
                const QRect row(977,firstY + i*rowH,318,rowH);
                p.setBrush(i == measure->index ? QColor(34,92,188) : QColor(20,44,92));
                p.setPen(QPen(QColor(96,152,238),2));
                p.drawRect(row);
                p.setPen(Qt::white);
                p.drawText(row,Qt::AlignCenter,choices.at(i));
            }
        }
    }

    // 7 Softkeys inferiores (reflejan CH1 o CH2 activo; inglés por defecto, español vía Utility->Language o :SYST:LANG)
    const bool esLang = panel && panel->gdsMenuModel().isSpanish();
    const int activeCh = (panel && panel->gdsActiveChannel() == 2) ? 2 : 1;
    const int activeIdx = activeCh - 1;
    const char* cplNames[] = {"DC", "AC", "GND"};
    const int cplVal = (activeCh == 2) ? st.scope.coupling2 : st.scope.coupling1;
    const bool invVal = (activeCh == 2) ? st.scope.invert2 : st.scope.invert1;
    const double offVal = (activeCh == 2) ? st.scope.offset2Div * st.scope.vdiv2 : st.scope.offset1Div * st.scope.vdiv1;
    const int attnVal = (activeCh == 2) ? st.scope.screenAttn2 : st.scope.screenAttn1;
    const QString bwTxt = gdsSet ? QString::fromStdString(gdsSet->ch[static_cast<size_t>(activeIdx)].bwLimit)
                                 : (st.scope.bwLimit ? QString("20MHz") : QString("Full"));
    const QString expTxt = (gdsSet && gdsSet->ch[static_cast<size_t>(activeIdx)].expand == "CENTER")
        ? (esLang ? QString("Por Centro") : QString("By Center"))
        : (esLang ? QString("Por Tierra") : QString("By Ground"));
    QString sks[7] = {
        QString(esLang ? "CH%1 Acopl.\n%2" : "CH%1 Coupling\n%2").arg(activeCh).arg(cplNames[std::clamp(cplVal, 0, 2)]),
        esLang ? "Impedancia\n1MΩ" : "Impedance\n1MΩ",
        QString(esLang ? "Invertir\n%1" : "Invert\n%1").arg(invVal ? "On" : "Off"),
        QString(esLang ? "Ancho Banda\n%1" : "Bandwidth\n%1").arg(bwTxt == "FULL" ? QString("Full") : bwTxt),
        QString(esLang ? "Expandir\n%1" : "Expand\n%1").arg(expTxt),
        QString(esLang ? "Posición\n%1V" : "Position\n%1V").arg(offVal, 0, 'f', 2),
        QString(esLang ? "Sonda\nVoltaje %1x" : "Probe\nVoltage %1x").arg(attnVal),
    };
    bool skActive[7] = {false, false, false, false, false, false, false};
    if (atlasOverlay) {
        for (int i = 0; i < 7; ++i) sks[i].clear();
        const auto bSlots = panel->gdsMenuModel().bottomSlots();
        for (const auto& sl : bSlots) {
            if (sl.slot >= 1 && sl.slot <= 7) {
                sks[sl.slot - 1] = cleanAtlasLabel(sl.label);
                skActive[sl.slot - 1] = sl.active;
            }
        }
    }
    if (mathMenu) {
        sks[0] = st.scope.mathMode ? QString("Dual Math\nCH%1%2CH%3").arg(st.scope.mathA).arg(mathSign).arg(st.scope.mathB) : "Dual\nMath";
        sks[1] = st.scope.fftOn ? QString("FFT\nCH%1 %2").arg(st.scope.fftSource == 2 ? 2 : 1).arg(st.scope.fftLinear ? "Lin" : "dB") : "FFT";
        sks[2] = gdsSet ? QString("Adv Math\n%1").arg(QString::fromStdString(gdsSet->math.defineExpr)) : "Adv Math";
        for (int i=3;i<7;++i) sks[i].clear();
    }
    if (trigMenu) {
        const auto& tr = gdsSet ? gdsSet->trigger : gds1202b::TriggerSettings{};
        static constexpr const char* kCplNames[5] = {"DC", "AC", "HFR", "LFR", "NRej"};
        const QString trigSrcStr = QString::fromStdString(tr.source);
        const QString slopeStr = st.scope.trigSlope == 1 ? (esLang ? "Bajada" : "Falling")
                               : (st.scope.trigSlope == 2 ? (esLang ? "Ambos" : "Either") : (esLang ? "Subida" : "Rising"));
        sks[0] = QString(esLang ? "Fuente\n%1" : "Source\n%1").arg(trigSrcStr);
        sks[1] = QString(esLang ? "Tipo\n%1" : "Type\n%1").arg(QString::fromStdString(tr.type));
        sks[2] = QString(esLang ? "Pendiente\n%1" : "Slope\n%1").arg(slopeStr);
        sks[3] = QString(esLang ? "Modo\n%1" : "Mode\n%1").arg(st.scope.trigMode == 0 ? "Auto" : "Normal");
        sks[4] = QString(esLang ? "Acopl.\n%1" : "Coupling\n%1").arg(kCplNames[std::clamp(st.scope.trigCoupling, 0, 4)]);
        sks[5] = QString("Holdoff\n%1").arg(fmtSi(std::max(4e-9, tr.holdoffS), "s"));
        sks[6] = QString(esLang ? "Nivel\n%1V" : "Level\n%1V").arg(st.scope.trigLevel, 0, 'f', 2);
    }
    if (measuring && measure) {
        sks[0] = esLang ? "Añadir\nMedida" : "Add\nMeasurement";
        sks[1] = esLang ? "Quitar\nMedida" : "Remove\nMeasurement";
        sks[2] = QString(esLang ? "Compuerta\n%1" : "Gating\n%1").arg(measure->gatingLabel());
        sks[3] = QString(esLang ? "Mostrar Todo\n%1" : "Display All\n%1").arg(measure->displayAll ? "On" : "Off");
        sks[4] = QString(esLang ? "Alto-Bajo\n%1" : "High-Low\n%1").arg(measure->highLowLabel());
        sks[5] = QString(esLang ? "Estadísticas\n%1" : "Statistics\n%1").arg(measure->statisticsOn ? "On" : "Off");
        sks[6] = QString(esLang ? "Ref.\n%1" : "Ref Levels\n%1").arg(measure->refLevelsLabel());
    }
    const qreal sw = (W - 24.0) / 7.0;
    for (int i = 0; i < 7; ++i) {
        qreal sx0 = 12 + i * sw + 4;
        const bool selected = (measuring && measure &&
            ((i == 0 && measure->page == Measures::Page::Add) ||
             (i == 1 && measure->page == Measures::Page::Remove) ||
             (i == 3 && measure->displayAll) ||
             (i == 5 && measure->statisticsOn)))
            || (mathMenu && ((i == 0 && st.scope.mathMode > 0) || (i == 1 && st.scope.fftOn)))
            || (atlasOverlay && skActive[i]);
        const bool disabled = sks[i].isEmpty();
        p.setBrush(disabled ? QColor(20,44,92) : selected ? QColor(232,240,255) : QColor(36,76,155));
        p.setPen(QPen(QColor(84, 136, 225), 2));
        p.drawRoundedRect(QRectF(sx0, 868, sw - 8, 82), 8, 8);
        p.setPen(disabled ? QColor("#a2b0bc") : selected ? QColor("#07111b") : QColor(232,240,255));
        p.setFont(atlasOverlay ? fXs : fSm);
        p.drawText(QRectF(sx0 + 6, 872, sw - 20, 74), Qt::AlignCenter | Qt::TextWordWrap, sks[i]);
    }

    // Pantalla completa de Help GDS-1202B (V1.32: se sale únicamente volviendo a pulsar Help)
    if (atlasHelp) {
        p.setBrush(QColor(12, 24, 52, 238));
        p.setPen(QPen(QColor(110, 175, 255), 3));
        p.drawRoundedRect(QRectF(140, 88, 1320, 640), 12, 12);
        p.setFont(fLogo);
        p.setPen(QColor(255, 224, 80));
        p.drawText(QRectF(180, 110, 1240, 48), Qt::AlignLeft | Qt::AlignVCenter,
                   esLang ? "GW Instek GDS-1202B — Sistema de Ayuda Interactiva (V1.32)"
                          : "GW Instek GDS-1202B — Interactive Help System (V1.32)");
        p.setFont(fSm);
        p.setPen(QColor(232, 242, 255));
        p.drawText(QRectF(180, 180, 1240, 420), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
                   esLang
                       ? "Pulse cualquier tecla del panel frontal para ver su descripción.\n\n"
                         "• Vertical: CH1 / CH2, V/div, Posición (pulsar para cero), Acoplamiento, Ancho Banda (Full/20M/100M)\n"
                         "• Horizontal: Time/div, HPos (pulsar para cero), Zoom, Play/Pause\n"
                         "• Disparo: Menú (Edge/Delay/Pulse/Video), 50%, Force-Trig, EXT (no disponible con CH1 y CH2 activos)\n"
                         "• Medida (36 ítems), Cursor, Math/FFT, Adquisición, Pantalla, Ref (R1-R4), Bus (UART/I2C/SPI/CAN/LIN)\n"
                         "• Guardar/Cargar (S1-S20 / CSV / PNG), Utilidad (Idioma EN/ES, USB-CDC, Comp. Sonda 2 Vpp), APP\n\n"
                         "Pulse Help nuevamente para salir de la ayuda."
                       : "Press any front-panel key to view its description.\n\n"
                         "• Vertical: CH1 / CH2, V/div, Position (Push-to-Zero), Coupling, BW Limit (Full/20M/100M)\n"
                         "• Horizontal: Time/div, HPos (Push-to-Zero), Zoom, Play/Pause\n"
                         "• Trigger: Menu (Edge/Delay/Pulse/Video), 50%, Force-Trig, EXT (unavailable when CH1 & CH2 both ON)\n"
                         "• Measure (36 items), Cursor, Math/FFT, Acquire, Display, Ref (R1-R4), Bus (UART/I2C/SPI/CAN/LIN)\n"
                         "• Save/Recall (S1-S20 / CSV / PNG), Utility (Language EN/ES, USB-CDC, Probe Comp 2 Vpp), APP\n\n"
                         "Press Help again to exit Help mode.");
    }

    // Aviso emergente GDS-1202B (ej. "Not supported for this model!", EXT Trigger constraint, Hardcopy)
    if (panel && !panel->gdsPopup().isEmpty()) {
        const QRectF box(320, 385, 960, 120);
        p.setBrush(QColor(18, 30, 62, 244));
        p.setPen(QPen(QColor(255, 198, 66), 3));
        p.drawRoundedRect(box, 12, 12);
        p.setFont(fSm);
        p.setPen(QColor(255, 244, 210));
        p.drawText(box.adjusted(24, 12, -24, -12), Qt::AlignCenter | Qt::TextWordWrap, panel->gdsPopup());
    }
    return img;
}

// GDM-834X pp. 66–68: the auxiliary VFD spells out the mode during
// readback. Draw the diagonals as phosphor bars rather than using a font
// dependent on screen DPI; plain seven-segment cells cannot draw M/X/N/R.
static void drawGdmReadback(QPainter& p, QString word, bool arrow, QColor on, QColor off) {
    const auto stroke=[&](double x,double y,double x1,double y1,bool lit) {
        p.setPen(QPen(lit ? on : off,4.6,Qt::SolidLine,Qt::FlatCap));
        p.drawLine(QLineF(x,y,x1,y1));
    };
    // Right-align three- and four-letter words in the same auxiliary cells.
    // The split center bar matters for the G of HIGH and the W of LOW.
    const int count=int(word.size());
    for (int i=0;i<count;++i) {
        const QChar ch=word.at(i);
        const qreal x=1012.+54.*(i+1-count);
        const auto lit=[&](const char* chars) { return QLatin1StringView(chars).contains(ch); };
        stroke(x+4,101,x+34,101,lit("AERGOPS"));
        const bool mid=lit("AERHPS-");
        if (ch=='G') {
            stroke(x+4,138,x+18,138,false);
            stroke(x+20,138,x+34,138,true);
        } else stroke(x+4,138,x+34,138,mid);
        stroke(x+4,175,x+34,175,lit("ELGOS"));
        stroke(x,104,x,136,lit("MNAERLHGOWPS"));
        stroke(x,140,x,172,lit("MNAERLHGOWP"));
        stroke(x+38,104,x+38,136,lit("MNARHOWP"));
        stroke(x+38,140,x+38,172,lit("MNAHGOWS"));
        stroke(x+4,104,x+18,136,lit("MNX"));
        stroke(x+34,104,x+20,136,lit("MX"));
        stroke(x+4,172,x+18,140,lit("XW"));
        stroke(x+34,172,x+20,140,lit("NXWR"));
        stroke(x+19,103,x+19,136,ch=='I');
        stroke(x+19,140,x+19,173,ch=='I');
    }
    if (arrow) {
        stroke(804,138,829,105,true); stroke(804,138,829,171,true);
        stroke(804,138,838,138,true); stroke(849,138,884,138,true);
        for (int i=0;i<3;++i) {
            const double a=1.0471975511965976*i;
            const double dx=9.*std::cos(a),dy=9.*std::sin(a);
            stroke(562.-dx,182.-dy,562.+dx,182.+dy,true);
        }
    }
}

static void drawGdmUnderline(QPainter& p,const lab::GdmReferencePanel& editor,QColor on) {
    const bool dot=editor.selected()==5;
    const double width=dot ? 16. : 56.;
    const double x=dot ? 68.+82.*editor.decimalAfter()+66. : 68.+82.*(1+editor.selected())+29.;
    p.setPen(QPen(on,5.,Qt::SolidLine,Qt::FlatCap));
    p.drawLine(QLineF(x-width/2.,209.,x+width/2.,209.));
}

// GDM-834X Rev D, p. 20; TEC IMG_0169: unlit anodes remain barely
// visible through the smoked red-purple cover. Static details never
// change a reading or light unsupported status icons.
static void drawGdmCell(QPainter& p,qreal x,qreal y,qreal w,qreal h,QChar ch,
                        const QColor& on,const QColor& off) {
    p.save();
    p.setPen(QPen(QColor(55,28,51),w*.054,Qt::SolidLine,Qt::FlatCap));
    for (int dy : {-1,1}) {
        const qreal edge=y+h*(dy<0 ? .122 : .878), inner=y+h*(dy<0 ? .434 : .566);
        p.drawLine(QLineF(x+w*.5,edge,x+w*.5,inner));
        for (int dx : {-1,1})
            p.drawLine(QLineF(x+w*(.5+.277*dx),edge,x+w*(.5+.05*dx),inner));
    }
    p.setBrush(off);
    p.setPen(Qt::NoPen);
    const qreal dot=w>45. ? 5.5 : 4.;
    p.drawEllipse(QPointF(x+w+(w>45. ? 8. : 7.),y+h-(w>45. ? 2. : 1.)),dot,dot);
    if (!ch.isSpace()) {
        // One local translucent halo. No full-frame blur, extra scene
        // pass or resident texture. Match the existing seven-segment mask.
        p.save();
        p.translate(x+w*.5,y+h*.5);
        p.scale(1.073,1.041);
        drawSevenSegChar(p,-w*.5,-h*.5,w,h,ch,QColor(58,174,215,32),Qt::transparent);
        p.restore();
    }
    drawSevenSegChar(p,x,y,w,h,ch,on,off);
    p.restore();
}

QImage paintDmmScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const LabBridge* panel) {
    const int W = 1200, H = 280;
    // Cache the static smoked-glass well and linear gradients once so recomputes avoid
    // repainting two full-width gradients on every tick.
    static QImage s_dmmBg;
    if (s_dmmBg.isNull()) {
        QImage bg(W, H, QImage::Format_ARGB32_Premultiplied);
        bg.fill(QColor(22, 14, 26));
        QPainter pb(&bg);
        pb.setRenderHint(QPainter::Antialiasing, true);
        // The subtle edge rolloff belongs to the well; room reflections
        // remain view-dependent on the actual QML glass material.
        QLinearGradient cavity(0,8,0,H-8);
        cavity.setColorAt(0.,QColor(20,10,23));
        cavity.setColorAt(.08,QColor(40,21,34));
        cavity.setColorAt(.47,QColor(30,12,26));
        cavity.setColorAt(.90,QColor(27,11,28));
        cavity.setColorAt(1.,QColor(13,6,17));
        pb.setBrush(cavity);
        pb.setPen(QPen(QColor(18,10,19),4));
        pb.drawRoundedRect(8,8,W-16,H-16,12,12);
        QLinearGradient edge(14,0,W-14,0);
        edge.setColorAt(0.,QColor(3,1,5,145));
        edge.setColorAt(.085,QColor(11,2,10,0));
        edge.setColorAt(.86,QColor(11,2,10,0));
        edge.setColorAt(1.,QColor(3,1,5,163));
        pb.fillRect(QRect(14,14,W-28,H-28),edge);
        pb.end();
        s_dmmBg = std::move(bg);
    }
    QImage img = s_dmmBg;
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QColor offC(55,27,54);
    if (panel && !panel->dmmPower()) {
        for (int idx = 0; idx < 6; ++idx) {
            drawGdmCell(p, 68 + idx * 82.0, 74, 58, 118, ' ', offC, offC);
            drawGdmCell(p, 750. + 54. * idx, 99, 38, 78, ' ', offC, offC);
        }
        return img;
    }

    // Preserve exact default phosphor RGB (95,196,237) at vfdLight == 5; dim smoothly for 1..4.
    const int lightLvl = std::clamp(st.dmm.vfdLight, 1, 5);
    const double lScale = (lightLvl == 5) ? 1.0 : (0.52 + 0.12 * (lightLvl - 1));
    const QColor onC(std::clamp(int(std::lround(95.0 * lScale)), 30, 255),
                     std::clamp(int(std::lround(196.0 * lScale)), 60, 255),
                     std::clamp(int(std::lround(237.0 * lScale)), 75, 255));

    if (panel && panel->dmmMenu().open()) {
        const QString pTxt = QString::fromStdString(panel->dmmMenu().primaryText());
        const QString sTxt = QString::fromStdString(panel->dmmMenu().secondaryText(st.dmm));
        QFont mFont("Segoe UI"); mFont.setWeight(QFont::Bold); mFont.setPixelSize(82);
        p.setFont(mFont);
        p.setPen(onC);
        p.drawText(QRect(68, 72, 560, 128), Qt::AlignVCenter | Qt::AlignLeft, pTxt);
        mFont.setPixelSize(54); p.setFont(mFont);
        p.drawText(QRect(740, 88, 430, 100), Qt::AlignVCenter | Qt::AlignRight, sTxt);
        mFont.setPixelSize(24); p.setFont(mFont);
        p.drawText(86, 46, "MENU");
        p.drawText(260, 46, QString::fromStdString(panel->dmmMenu().statusSummary(st.dmm)).left(64));
        return img;
    }

    const auto& reading = panel ? panel->displayedReading() : out.dmmMain;
    const bool mathSelect = panel && panel->dmmMath().selecting();
    QString numTxt = mathSelect ? QString::fromStdString(reading.formatted)
                   : (out.dmmConnected ? QString::fromStdString(reading.formatted) : QString("-----"));
    QString unitTxt = mathSelect ? QString()
                    : (out.dmmConnected ? QString::fromStdString(reading.unit) : QString::fromStdString(st.dmm.mode));
    if (mathSelect) {
        QFont mf("Segoe UI"); mf.setWeight(QFont::Bold); mf.setPixelSize(80);
        p.setFont(mf); p.setPen(onC);
        p.drawText(QRect(68, 72, 520, 126), Qt::AlignVCenter | Qt::AlignLeft, numTxt);
    } else {
        QString cleanNum;
        std::vector<int> dotsAfter;
        for (QChar ch : numTxt) {
            if (ch == '.') {
                if (!cleanNum.isEmpty()) dotsAfter.push_back(cleanNum.size() - 1);
            } else {
                cleanNum.append(ch);
            }
        }
        while (cleanNum.size() < 6) cleanNum.prepend(' ');
        if (cleanNum.size() > 6) { cleanNum="  -OL-"; dotsAfter.clear(); } // never truncate the most significant digit
        for (int idx = 0; idx < 6; ++idx) {
            qreal x = 68 + idx * 82.0;
            drawGdmCell(p,x,74,58,118,cleanNum[idx],onC,offC);
        }
        int shift = 6 - static_cast<int>(numTxt.size() - dotsAfter.size());
        for (int dpos : dotsAfter) {
            int col = dpos + std::max(0, shift);
            qreal px = 68 + col * 82.0 + 66;
            p.setBrush(onC);
            p.setPen(Qt::NoPen);
            p.drawEllipse(QPointF(px, 190), 5.5, 5.5);
        }
    }
    unitTxt.replace("uA","μA").replace("uF","μF").replace("us","μs");

    p.setPen(onC);
    QFont legend("Segoe UI"); legend.setWeight(QFont::DemiBold); legend.setPixelSize(37);
    p.setFont(legend);
    p.drawText(585,185,unitTxt);

    legend.setPixelSize(22); p.setFont(legend);
    p.setPen(onC);
    p.drawText(86, 46, QString::fromStdString(st.dmm.mode));
    p.drawText(485, 46, st.dmm.manualFullScale <= 0.0 ? "AUTO" : "MAN");
    p.drawText(565, 46, QString(QChar(st.dmm.detRate)));
    if (panel && panel->dmmShift()) p.drawText(300, 46, "SHIFT");
    if (st.dmm.highJack) p.drawText(395, 46, "10A");
    // The off segments are the very same electrodes as the active ones.
    // Keep the lower annunciators clear of REL#'s decimal underline (209).
    const auto annunciator=[&](int x,int y,const QString& label,bool lit) {
        p.setPen(lit ? onC : offC);
        p.drawText(x,y,label);
    };
    const bool record=panel && st.dmm.minMaxActive;
    const bool mathOn = panel && panel->dmmMathActive();
    const bool secLit = panel && (panel->dmmSecond() || (record && panel->dmmPeak().showing())
                                  || panel->dmmReference().showing() || panel->dmmLevel().showingRef());
    annunciator(610,46,"HOLD",st.dmm.hold);
    annunciator(708,46,"2ND",secLit);
    annunciator(80,244,"EXT",st.dmm.trigExt);
    annunciator(160,244,"RMT",st.dmm.remoteMode);
    annunciator(244,244,"MATH",mathOn);
    annunciator(354,244,"MAX",record && !panel->dmmPeak().minimum());
    annunciator(432,244,"MIN",record && panel->dmmPeak().minimum());
    annunciator(509,244,"REL",st.dmm.rel);
    annunciator(635,244,"COMP",panel && panel->dmmCompare().active());
    annunciator(758,244,"10G",st.dmm.highInputZ);
    p.setPen(onC);

    // Numeric auxiliary VFD, not a screenshot: range or dual reading.
    QString digits, units, title;
    const QString mode=QString::fromStdString(st.dmm.mode);
    const bool counter = mode=="FREQ" || mode=="PERIOD";
    if (panel && mathOn) {
        const auto& mp = panel->dmmMath();
        drawGdmReadback(p, QString::fromLatin1(mp.auxWord()), false, onC, offC);
        if (mp.editing()) {
            const bool dot = mp.selected() == 5;
            const double width = dot ? 16. : 56.;
            const double x = dot ? 68. + 82. * mp.decimalAfter() + 66. : 68. + 82. * (1 + mp.selected()) + 29.;
            p.setPen(QPen(onC, 5., Qt::SolidLine, Qt::FlatCap));
            p.drawLine(QLineF(x - width / 2., 209., x + width / 2., 209.));
        }
        return img;
    }
    if (panel && out.dmmConnected && panel->dmmCompare().active()) {
        using Compare=lab::GdmComparePanel;
        const auto& cmp=panel->dmmCompare();
        if (cmp.editing() && lab::gdmRecordSample(out.dmmMain,out.dmmConnected)) {
            drawGdmReadback(p,cmp.stage()==Compare::Stage::Upper ? "HIGH" : "LOW",false,onC,offC);
            drawGdmUnderline(p,cmp.editor(),onC);
        } else {
            const auto result=cmp.classify(st.dmm,out.dmmMain,out.dmmConnected);
            drawGdmReadback(p,QString::fromLatin1(Compare::resultName(result)),false,onC,offC);
        }
        return img;
    }
    if (panel && out.dmmConnected && (panel->dmmReference().editing() || panel->dmmReference().showing())) {
        const auto& relative=panel->dmmReference();
        drawGdmReadback(p,"REL",relative.showing(),onC,offC);
        if (relative.editing()) drawGdmUnderline(p,relative,onC);
        return img;
    }
    if (panel && st.dmm.minMaxActive && panel->dmmPeak().showing() &&
        lab::gdmRecordSample(out.dmmMain,out.dmmConnected)) {
        drawGdmReadback(p,panel->dmmPeak().minimum() ? "MIN" : "MAX",true,onC,offC);
        return img;
    }
    if (panel && panel->dmmLevel().active() && out.dmmConnected) {
        const auto& level=panel->dmmLevel();
        const auto& aux=level.secondary();
        title=level.showingRef() ? "dBm REF" : level.relative() ? mode : QStringLiteral("REF");
        digits=QString::fromStdString(aux.formatted);
        units=QString::fromStdString(aux.unit);
    } else if (st.dmm.hold) { digits=QString::number(st.dmm.holdPct,'g',3); units="%"; }
    else if (!st.dmm.secondary.empty() && out.dmmConnected) {
        title=QString("%1%2").arg(panel && panel->dmmSecond() ? "2ND " : "",QString::fromStdString(st.dmm.secondary));
        digits=QString::fromStdString(out.dmmSub.formatted);
        units=QString::fromStdString(out.dmmSub.unit);
    } else if (panel && panel->dmmSecond()) title=counter ? mode : "2ND ?";
    else if (out.dmmConnected && reading.fullScale>0.) {
        title="RANGE";
        double fs=reading.fullScale;
        if (mode=="DCI" || mode=="ACI" || mode=="DCACI") {
            if (fs<.001) {fs*=1e6;units="μA";} else if (fs<1.) {fs*=1e3;units="mA";} else units="A";
        } else if (mode=="CAP") {
            if(fs<1e-6) {fs*=1e9; units="nF";} else {fs*=1e6; units="μF";}
        } else if (mode=="OHM" || mode=="CONT") {
            if(fs>=1e6) {fs*=1e-6;units="MΩ";} else if(fs>=1000.) {fs*=.001;units="kΩ";} else units="Ω";
        } else if(fs<1.) {fs*=1000.; units="mV";} else units="V";
        digits=QString::number(fs,'g',4);
    } else if (!out.dmmConnected) title=out.jackMismatch ? "JACK" : ((st.dmm.fuseOpen && st.dmm.lowJack) || (st.dmm.fuse12AOpen && st.dmm.highJack)) ? "FUSE" : "OPEN";
    units.replace("us","μs");
    p.setPen(onC);
    legend.setPixelSize(24); p.setFont(legend);
    p.drawText(832,50,title);
    p.drawText(QRect(1080,110,116,85), Qt::AlignVCenter|Qt::AlignLeft, units);
    const int point=digits.indexOf('.');
    digits.remove('.');
    if (digits.size()>6) digits="-OL-";
    const int pad=6-int(digits.size());
    digits=digits.rightJustified(6,' ');
    for (int i=0;i<6;++i) {
        const qreal x=750.+54.*i;
        drawGdmCell(p,x,99,38,78,digits[i],onC,offC);
        if(point>0 && i==pad+point-1) {
            p.setBrush(onC); p.setPen(Qt::NoPen);
            p.drawEllipse(QPointF(x+45.,176.),4.,4.);
        }
    }
    return img;
}

QImage paintHantekScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const QString& selected, const LabBridge* panel) {
    const int W = 1200, H = 720;
    if (!st.genPower) {
        QImage img(W, H, QImage::Format_ARGB32_Premultiplied);
        img.fill(QColor(23, 24, 26));
        return img;
    }
    static QImage s_hanBg;
    if (s_hanBg.isNull()) {
        QImage bg(W, H, QImage::Format_ARGB32_Premultiplied);
        QPainter pb(&bg);
        QLinearGradient panelTone(0,0,0,H);
        panelTone.setColorAt(0,QColor("#141621")); panelTone.setColorAt(1,QColor("#30354F"));
        pb.fillRect(bg.rect(),panelTone);
        pb.end();
        s_hanBg = std::move(bg);
    }
    QImage img = s_hanBg;
    const bool second = panel && panel->hanChannel() == 2;
    const auto& channel = second ? st.gen2 : st.gen;
    const auto& preview = second ? out.genPreview2 : out.genPreview;
    const auto entry = panel ? panel->hanEntry() : QString();
    const auto menu = panel ? panel->hanMenu() : QString();
    const QColor yellow("#FBF098"), cyan("#76B9E9");
    const QColor accent = second ? cyan : yellow;
    const QColor ink("#171C28"), white("#FBFBFC"), select("#128AD7");
    const bool period=panel && panel->hanPeriod();
    const bool square=channel.wave=="square";
    const int digit=panel ? panel->hanDigit() : 0;
    const auto help=panel ? panel->hanHelp() : QString();
    QPainter p(&img);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    // The 140 x 58 mm model aperture is wider than this pixel buffer. Compensate
    // horizontally and fit to pixels, not OS-dependent points or screen DPI.
    auto font = [&](int height, bool bold=true) {
        QFont f("Segoe UI"); f.setPixelSize(height); f.setStretch(76); f.setBold(bold);
        p.setFont(f);
    };
    auto text = [&](const QRect& r,const QString& s,int size,const QColor& c,bool bold=true) {
        font(size,bold);
        while (size>20 && p.fontMetrics().boundingRect(r,Qt::AlignLeft|Qt::AlignVCenter,s).width()>r.width())
            font(--size,bold);
        p.setPen(c); p.drawText(r,Qt::AlignLeft|Qt::AlignVCenter,s);
    };
    p.setPen(Qt::NoPen);
    p.setBrush(second ? QColor("#878462") : yellow);
    p.drawRoundedRect(10,10,333,109,19,19);
    p.setBrush(second ? cyan : QColor("#5D8FBD"));
    p.drawRoundedRect(346,10,333,109,19,19);
    p.fillRect(10,89,333,20,second ? QColor("#878462") : yellow);
    p.fillRect(346,89,333,20,second ? cyan : QColor("#5D8FBD"));
    p.fillRect(10,109,W-20,10,accent);
    text({42,10,290,99},"CH1",72,second ? QColor("#484838") : ink);
    text({378,10,290,99},"CH2",72,second ? ink : QColor("#30466E"));
    const QString frequency=period ? QString::number(1./std::max(.1,channel.freq),'f',9)
                                   : QString::number(channel.freq,'f',3);
    struct Row {QString key,label,value,unit;};
    std::vector<Row> rows;
    if (menu == "mod") {
        rows.push_back({"modmode", "Mod Type", QString::fromStdString(channel.modMode).toUpper(), ""});
        rows.push_back({"modsrc", "Source", QString::fromStdString(channel.trigSource), ""});
        rows.push_back({"modshape", "Shape", QString::fromStdString(channel.modShape), ""});
        rows.push_back({"modfreq", "Mod Freq", QString::number(channel.modFreqHz, 'f', 1), "Hz"});
        if (channel.modMode == "fm")
            rows.push_back({"moddepth", "FM Dev", QString::number(channel.fmDevHz, 'f', 1), "Hz"});
        else if (channel.modMode == "fsk" || channel.modMode == "3fsk" || channel.modMode == "4fsk")
            rows.push_back({"moddepth", "Hop Freq", QString::number(channel.fskHopFreqHz, 'f', 1), "Hz"});
        else if (channel.modMode == "pm")
            rows.push_back({"moddepth", "PM Dev", QString::number(channel.pmDevDeg, 'f', 1), "deg"});
        else if (channel.modMode == "pwm")
            rows.push_back({"moddepth", "PWM Dev", QString::number(channel.pwmDevDuty * 100.0, 'f', 1), "%"});
        else
            rows.push_back({"moddepth", "Depth", QString::number(channel.modDepthPct, 'f', 1), "%"});
    } else if (menu == "sweep") {
        rows.push_back({"swon", "Sweep", channel.sweepOn ? "ON" : "OFF", ""});
        rows.push_back({"swtype", "Type", channel.sweepLog ? "Log" : "Linear", ""});
        rows.push_back({"swstart", "Start", QString::number(channel.sweepStartHz, 'f', 1), "Hz"});
        rows.push_back({"swstop", "Stop", QString::number(channel.sweepStopHz, 'f', 1), "Hz"});
        rows.push_back({"swtime", "Time", QString::number(channel.sweepTimeS, 'f', 3), "s"});
    } else if (menu == "burst") {
        rows.push_back({"bon", "Burst", channel.burstOn ? "ON" : "OFF", ""});
        rows.push_back({"bmode", "Mode", QString::fromStdString(channel.burstMode), ""});
        rows.push_back({"bcyc", "Cycles", QString::number(channel.burstCycles), "cyc"});
        rows.push_back({"bper", "Period", QString::number(channel.burstPeriodS * 1e3, 'f', 3), "ms"});
        rows.push_back({"btrig", "Trigger", QString::fromStdString(channel.trigSource), ""});
    } else if (menu == "counter") {
        rows.push_back({"cnton", "Counter", st.genCounterOn ? "ON" : "OFF", "80 MHz"});
        rows.push_back({"cntf", "Freq", out.genCounterValid ? fmtSi(out.genCounterHz, "Hz") : QString("---"), ""});
        rows.push_back({"cntp", "Period", out.genCounterValid ? fmtSi(out.genCounterPeriodS, "s") : QString("---"), ""});
        rows.push_back({"cntd", "Duty", out.genCounterValid ? QString::number(out.genCounterDutyPct, 'f', 1) : QString("--"), "%"});
        rows.push_back({"cntc", "Coupl/HFR", QString("%1 / %2").arg(st.genCounterAcCoupling ? "AC" : "DC", st.genCounterHfReject ? "HFR" : "OFF"), ""});
    } else if (menu == "store") {
        const int slot = panel ? panel->hanStoreSlot() : 1;
        rows.push_back({"slot", "Slot", QString("S%1 (de 10)").arg(slot), ""});
        rows.push_back({"ch1s", "CH1", QString("%1 %2").arg(QString::fromStdString(st.gen.wave), fmtSi(st.gen.freq, "Hz")), ""});
        rows.push_back({"ch2s", "CH2", QString("%1 %2").arg(QString::fromStdString(st.gen2.wave), fmtSi(st.gen2.freq, "Hz")), ""});
        rows.push_back({"hint", "Acción", "F3 Store · F4 Recall", ""});
    } else if (menu == "sysinfo") {
        rows.push_back({"mod", "Model", panel ? panel->genVariant() : QString("HDG3000B"), ""});
        rows.push_back({"bw", "Max Freq", QString::number((panel ? panel->hanMaxFreqHz() : 100e6) / 1e6, 'f', 0), "MHz"});
        rows.push_back({"clk", "10MHz Clk", st.genClockExt ? "EXT" : "INT", ""});
        rows.push_back({"st", "Startup", st.genStartupLast ? "Last" : "Default", ""});
        rows.push_back({"br", "Light", QString("%1 / 5").arg(st.genBrightness), ""});
    } else if (channel.wave == "dc") {
        rows.push_back({"offset", "DC Offset", QString::number(channel.offset, 'f', 3), "V"});
    } else if (channel.wave == "noise") {
        rows.push_back({"vpp", "Amplitude", QString::number(channel.vpp, 'f', 3), "Vpp"});
        rows.push_back({"offset", "Offset", QString::number(channel.offset, 'f', 3), "V"});
    } else {
        rows.push_back({"freq", period ? "Period" : "Frequency", frequency, period ? "s" : "Hz"});
        rows.push_back({"vpp", "Amplitude", QString::number(channel.vpp, 'f', 3), "Vpp"});
        rows.push_back({"offset", "Offset", QString::number(channel.offset, 'f', 3), "V"});
        if (channel.wave == "pulse") {
            rows.push_back({"duty", "Duty", QString::number(100. * channel.duty, 'f', 1), "%"});
            rows.push_back({"edge", "Edge", QString::number(std::max(5.0, channel.leadEdgeS * 1e9), 'f', 1), "ns"});
        } else if (channel.wave == "harmonic") {
            rows.push_back({"harmorder", "Order", QString::number(channel.harmonicOrder), ""});
            rows.push_back({"harmtype", "Type", QString::fromStdString(channel.harmonicType), ""});
        } else {
            rows.push_back({"phase", "Phase", QString::number(channel.phaseDeg, 'f', 2), "deg"});
            if (square) rows.push_back({"duty", "Duty", QString::number(100. * channel.duty, 'f', 1), "%"});
            else if (channel.wave == "ramp") rows.push_back({"symmetry", "Symmetry", QString::number(100. * channel.rampSymmetry, 'f', 1), "%"});
            else if (channel.wave == "arb") rows.push_back({"arb", "Arb", QString::fromStdString(channel.arbPreset), ""});
        }
    }
    if (panel && panel->hanTrigFlash()) {
        p.fillRect(695, 16, 220, 44, QColor("#E05A2B"));
        text({705, 16, 200, 44}, "TRIG!", 36, white);
    } else if (st.genCounterOn && menu != "counter") {
        text({695, 16, 480, 44}, QString("CNT: %1").arg(out.genCounterValid ? fmtSi(out.genCounterHz, "Hz") : QString("---")), 36, accent);
    } else if (channel.syncOut) {
        text({700, 16, 220, 44}, "SYNC ON", 34, accent);
    }
    for (int i = 0; i < int(rows.size()) && i < 5; ++i) {
        const int y=148+i*74;
        const bool active=selected==rows[static_cast<size_t>(i)].key;
        if (active) p.fillRect(16,y,642,70,select);
        text({23,y,222,70},rows[static_cast<size_t>(i)].label,52,white);
        QString number=rows[static_cast<size_t>(i)].value;
        if (active && !entry.isEmpty()) number=entry+"_";
        const QString value=number+(active && !entry.isEmpty()?"":(rows[static_cast<size_t>(i)].unit.isEmpty()?"":" "+rows[static_cast<size_t>(i)].unit));
        int size=52;
        font(size);
        while (size>20 && p.fontMetrics().horizontalAdvance(value)>391) font(--size);
        if (active && entry.isEmpty() && menu.isEmpty()) {
            const int point=int(number.indexOf('.'));
            const int cursor=point-digit-(digit>=0?1:0);
            const auto metric=p.fontMetrics();
            if (cursor>=0 && cursor<number.size() && number[cursor].isDigit()) {
                p.fillRect(253+metric.horizontalAdvance(number.left(cursor)),y+3,
                           metric.horizontalAdvance(number[cursor])+2,64,QColor("#CA364D"));
            } else if (cursor<0 || (cursor==0 && number.startsWith('-'))) {
                text({701,18,469,75},QString("Step %1 %2").arg(std::pow(10.,digit),0,'g',6).arg(rows[static_cast<size_t>(i)].unit),42,accent);
            }
        }
        text({254,y,396,70},value,size,white);
    }
    constexpr int x0=673, y0=149, x1=1184, y1=534;
    p.fillRect(x0,y0,x1-x0,y1-y0,QColor("#101420"));
    // A one-period source preview from the real two-period engine trace;
    // this is not a measurement of load voltage.
    if (preview.size()>=2 && channel.on) {
        QPainterPath path;
        const double peak=std::max(1.e-9,channel.vpp/2.);
        for (int j=0;j<=240;++j) {
            const double index=(preview.size()-1)*.5*j/240.;
            const auto k=static_cast<size_t>(index);
            const double u=index-k;
            const double value=(1.-u)*preview[k]+u*preview[std::min(k+1,preview.size()-1)];
            const double x=x0+36+(x1-x0-58)*j/240.;
            const double y=(y1+y0)*.5-std::clamp((value-channel.offset)/peak,-1.,1.)*(y1-y0)*.365;
            if (!j) path.moveTo(x,y); else path.lineTo(x,y);
        }
        p.setPen(QPen(accent,7,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        p.setBrush(Qt::NoBrush); p.drawPath(path);
        if (selected=="vpp") {
            p.setPen(QPen(cyan,5));
            p.drawLine(x0+19,y0+50,x0+19,y1-50);
            for (int y : {y0+50,y1-50}) p.drawLine(x0+8,y,x0+30,y);
        }
    } else text({x0+80,y0,400,y1-y0},"Output OFF",56,QColor("#AAB2BF"));
    QString wave=QString::fromStdString(channel.wave);
    if (!wave.isEmpty()) wave[0]=wave[0].toUpper();
    QString runTag = "Conti";
    if (channel.burstOn) runTag = QString("Burst(%1)").arg(channel.burstCycles);
    else if (channel.sweepOn) runTag = channel.sweepLog ? "Sweep-Log" : "Sweep-Lin";
    else if (channel.modMode != "none" && !channel.modMode.empty())
        runTag = QString::fromStdString(channel.modMode).toUpper();
    p.fillRect(10,542,W-20,65,accent);
    text({20,542,W-40,65},QString("%1, %2, Ref: %3, %4").arg(wave,channel.on?"ON":"OFF",
         channel.load50?"50 Ω":"HighZ",runTag),48,ink,false);
    const auto keys=panel?panel->hanSoftkeys():QStringList{"Return","Frequency","Amplitude","Offset","Phase",""};
    for (int i=0;i<6;++i) {
        const int x=10+i*197;
        const bool active=i>0 && static_cast<size_t>(i-1)<rows.size() && selected==rows[static_cast<size_t>(i-1)].key && menu.isEmpty() && entry.isEmpty();
        p.fillRect(x,608,194,104,active?select:QColor("#435B94"));
        text({x+8,610,180,98},keys[i],38,white);
    }
    if (!help.isEmpty()) {
        p.fillRect(22,146,1156,367,ink);
        text({58,157,1060,84},"Ayuda · ? para salir",51,accent);
        font(52); p.setPen(white);
        p.drawText(QRect(58,248,1060,246),Qt::AlignLeft|Qt::AlignTop|Qt::TextWordWrap,help);
    }
    if (st.genBrightness < 5) {
        const int dimAlpha = std::clamp((5 - std::clamp(st.genBrightness, 1, 5)) * 34, 0, 140);
        p.fillRect(img.rect(), QColor(0, 0, 0, dimAlpha));
    }
    return img;
}
QImage paintPsuScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const LabBridge* panel) {
    const int W = 1200, H = 760;
    QImage img(W, H, QImage::Format_ARGB32_Premultiplied);
    img.fill(QColor(8, 10, 14));
    if (panel && !panel->psuPower()) { img.fill(QColor(23, 24, 26)); return img; }
    const bool viewSet = panel && panel->psuSetView();
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    // Single-colour negative LCD; proportions from the GPE-2323 front view.
    // This is a display change only: never alter the circuit or round a setpoint.
    const bool four = !panel || panel->psuFourDigits();
    const bool selectingOutput = panel && panel->psuSetup()==LabBridge::PsuSetup::Startup;
    const bool hideDot = panel && panel->psuSetup()==LabBridge::PsuSetup::Resolution && !panel->psuBlinkOn();
    const QColor segOn(239,248,255), segOff(12,16,22);
    p.setPen(QPen(segOn,4));
    p.drawLine(115,6,115,577);
    p.drawLine(16,294,W-16,294);
    p.setPen(QPen(segOn,10));
    p.drawLine(16,577,W-16,577);
    auto caption = [&](QRect bounds, int pixels, const QString& text, QColor tint) {
        QFont face("Segoe UI");
        face.setPixelSize(pixels);
        face.setWeight(QFont::DemiBold);
        p.setFont(face);
        p.setPen(tint);
        p.drawText(bounds,Qt::AlignCenter,text);
    };

    const double v1Set = st.psu.voltage;
    const double i1Set = st.psu.ilimit;
    const double v2Set = (st.psu.mode == 0) ? st.psu.ch2Voltage : st.psu.voltage;
    const double i2Set = (st.psu.mode != 2) ? st.psu.ch2Ilimit : st.psu.ilimit;
    const double v1 = (!viewSet && st.psu.on && st.psu.ch1On) ? out.psuVout : v1Set;
    const double i1 = (!viewSet && st.psu.on && st.psu.ch1On) ? out.psuIout : i1Set;
    const double v2 = (!viewSet && st.psu.on && st.psu.ch2On) ? out.psuCh2Vout : v2Set;
    const double i2 = (!viewSet && st.psu.on && st.psu.ch2On) ? out.psuCh2Iout : i2Set;

    struct Row { QString ch; double v; double i; bool cc; bool active; };
    const Row rows[2] = {
        {"1", v1, i1, out.psuCC, st.psu.on && st.psu.ch1On},
        {"2", v2, i2, panel ? panel->psuCh2PanelCC() : (st.psu.mode==2 || out.psuCh2CC),
         st.psu.on && st.psu.ch2On},
    };
    auto numeric = [&](int x, int y, double value, int decimals, bool blankPoint) {
        const int digits = four ? 4 : 3;
        QString text=QString::number(std::fabs(value),'f',decimals);
        if (!std::isfinite(value) || text.size()>digits+1) text=QString(digits,'-');
        else text=text.rightJustified(digits+1,'0');
        if (!four) x+=113;
        for (const QChar ch : text) {
            if (ch=='.') {
                if (!blankPoint) p.fillRect(x-25,y+143,16,16,segOn);
            } else {
                drawSevenSegChar(p,x,y,78,159,ch,segOn,segOff);
                x+=113;
            }
        }
    };

    for (int r=0;r<2;++r) {
        const auto& row=rows[r];
        const int y=8+r*281;
        p.setPen(Qt::NoPen);
        p.setBrush(segOn);
        p.drawEllipse(30,y+39,60,60);
        caption({30,y+38,60,60},43,row.ch,QColor(5,11,19));
        if (!row.active || viewSet) caption({180,y,180,74},50,"Set",segOn);
        // The CC icon in PARALLEL is a panel convention for CH2 (manual p.42).
        if (row.active) caption({365,y,175,74},50,row.cc ? "CC" : "CV",segOn);
        numeric(150,y+85,row.v,four ? 2 : 1,r==0 && hideDot);
        numeric(695,y+85,row.i,four ? 3 : 2,false);
        caption({571,y+170,74,90},74,"V",segOn);
        caption({1117,y+170,74,90},74,"A",segOn);
    }

    if (st.psu.mode) caption({25,606,325,127},60,st.psu.mode==1 ? "SER" : "PARA",segOn);
    if (panel && panel->psuFineStep()) caption({385,646,210,96},46,"FINE",segOn);
    if (panel && panel->psuLocked()) caption({647,646,190,96},53,"Lock",segOn);
    if (!selectingOutput || panel->psuBlinkOn()) {
        const bool indicator = selectingOutput ? panel->psuStartupOn() : st.psu.on;
        caption({995,602,194,146},83,indicator ? "ON" : "OFF",segOn);
    }
    return img;
}

QString cleanAtlasLabel(const std::string& raw) {
    QString s = QString::fromStdString(raw).simplified();
    if (s.isEmpty() || s == "a" || s == "ds" || s == "oo" || s == "A" || s == "=" || s == "e") return {};
    s.replace("AM&2", "1MΩ");
    s.replace("} AM&2", "1MΩ");
    s.replace("Impedance }", "Impedance");
    s.replace("GNI", "GND");
    s.replace("SettoO", "Set to 0");
    s.replace("Setto Defaults", "Set to Defaults");
    s.replace("Set to Os", "Set to 0s");
    s.replace("Vil kek", "V/I");
    s.replace("Measuremen", "Measurement");
    s.replace("Measurementt", "Measurement");
    s.replace("t} Measurement", "Measurement");
    s.replace("CH?", "CH2");
    s.replace("Pesiene", "Position");
    s.replace("Bus Bs", "Bus B1");
    s.replace("68Ans", "4.000ns");
    s.replace("108nU", "100mV");
    s.replace("188A", "100mV");
    s.replace("18us-diyv", "10us/div");
    s.replace("a.acau", "0.00V");
    s.replace("a.aaau", "0.00V");
    s.replace("#4) ", "");
    s.replace("A. 888", "0.00V");
    s.replace("Ss ", "");
    s.replace("SS) ", "");
    s.replace("1.4", "1.4V");
    s.replace("1.4VV", "1.4V");
    s.replace("-1.3U", "-1.3V");
    s.replace("5O.0x f/f 58.8%", "50.0%");
    s.replace("18.8%", "10.0%");
    if (s.size() > 26) {
        int mid = s.indexOf(' ', s.size() / 2 - 4);
        if (mid > 3 && mid < s.size() - 2) s[mid] = '\n';
    }
    return s;
}

} // namespace lab3d
