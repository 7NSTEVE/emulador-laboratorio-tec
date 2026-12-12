#include "ScreenRenderer.h"
#include "LabBridge.h"
#include "ManifestLoader.h"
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

} // namespace

// Soft contact darkening for the static GLB bench only. Top view: one px/mm,
// +x right, +z down. Keep footprints in sync if moving the chassis in Blender.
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
    const QColor ivory("#E4E2D9"), ink("#181C20"), graphite("#34353B");
    // The old atlas also has tiny captions. Mask just their ink before the
    // re-lettered, larger panel plane; leave printed lines and controls clear.
    p.fillRect(box(30.4,39.3,15.,3.4),graphite);
    p.fillRect(box(74.9,58.,5.4,4.4),graphite);
    p.fillRect(box(105.2,26.2,15.,4.6),graphite);
    p.setPen(QPen(ivory,5,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin)); p.setBrush(Qt::NoBrush);
    p.drawPolyline(QPolygonF{{547,-966},{716,-966},{773,-904},{773,-463}});
    p.drawPolyline(QPolygonF{{168,-287},{168,-363},{202,-392},{343,-392},{378,-359},{511,-359},
                             {554,-392},{722,-392},{764,-353},{764,-273}});
    p.drawPolyline(QPolygonF{{894,-520},{936,-520},{994,-486},{1240,-486},{1292,-520},{1386,-520},
                             {1386,-422},{1302,-401},{1188,-401},{1122,-366},{1064,-401},{940,-401},{894,-428},{894,-520}});
    p.setBrush(ivory); p.setPen(Qt::NoPen);
    p.drawPolygon(QPolygonF{{346,-393},{551,-393},{511,-358},{378,-358}});
    glyph(44.7,37.6,17,4,"Function",3.4,ink);
    p.save(); p.translate(788,-578); p.rotate(-90);
    p.fillRect(QRectF(-102,-20,204,40),ivory);
    glyph(0,0,19,4,"Edit",3.8,ink); p.restore();
    p.save(); p.translate(437,-60); p.rotate(28);
    p.fillRect(QRectF(-94,-20,188,40),ivory);
    glyph(0,0,18,4,"CH1/2",3.8,ink); p.restore();
    auto capButton = [&](double x,double y,double w,double h,const QString& label,bool dark,bool green) {
        const QColor bright(green?"#82DF80":dark?"#47474B":"#FFFFF9");
        const QColor bottom(green?"#37AB52":dark?"#242427":"#D6D4CB");
        QLinearGradient gradient(0,(-y-h*.5)*px,0,(-y+h*.5)*px);
        gradient.setColorAt(0,bright); gradient.setColorAt(1,bottom);
        p.setBrush(gradient); p.setPen(QPen(bottom.darker(135),3));
        p.drawRoundedRect(box(x,y,w,h),19,19);
        if (!label.isEmpty()) {
            double size=label.size()<=2 ? 5.3 : label.size()>5 ? 3.55 : 4.05;
            glyph(x,y,w,h,label,size,dark?ivory:ink);
        }
    };
    capButton(26,6,15,8,"",true,false);
    capButton(-138,84,11.7,8,"P",false,false);
    capButton(-138,66,11.7,8,"?",false,false);
    capButton(98,46,14,8,"◀",true,false);
    capButton(130,46,14,8,"▶",true,false);
    capButton(26,31,14.8,8.1,"Wave",false,true);
    capButton(26,18,14.8,8.1,"Setting",false,true);
    capButton(45.5,28,14.8,8.1,"Sweep",false,true);
    capButton(45.5,15,14.8,8.1,"Utility",false,true);
    capButton(65,31,14.8,8.1,"Mod",false,true);
    capButton(65,18,14.8,8.1,"Burst",false,true);
    capButton(65,6,14.8,8.1,"Trigger",false,true);
    glyph(113,24.7,16,5,"Output",4.0,ivory);
    for (int i=0;i<12;++i) {
        const double x=26+19.5*(i%3), y=86-13.5*(i/3);
        const QString key=i==9 ? "." : i==11 ? "+/-" : QString::number(i==10 ? 0 : i+1);
        QRadialGradient cap((x-1)*px,(-y-1)*px,6.6*px);
        cap.setColorAt(0,QColor("#3E3E40")); cap.setColorAt(.76,QColor("#28282A"));
        cap.setColorAt(1,QColor("#141518"));
        p.setBrush(cap); p.setPen(Qt::NoPen); p.drawEllipse(box(x,y,12.7,9.4));
        glyph(x,y,13,9,key,i==11 ? 4.1 : 5.5,QColor("#FAF9F2"));
    }
    for (int i=0;i<2;++i) {
        const QColor color(i?"#81D657":"#F3D967");
        const double x=i?128:98;
        const double e=x*10;
        p.setBrush(Qt::NoBrush); p.setPen(QPen(color,6));
        p.drawPolyline(QPolygonF{{e-108,-365},{e+38,-365},{e+90,-339},{e+90,-267},{e+57,-247}});
        glyph(x-11.3,31,6,7,QString::number(i+1),4.25,color);
    }
    p.end();
    return image;
}

QImage paintBenchShadows() {
    QImage image(2400, 1200, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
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
    footprint(-180, 239, 210, 142, 6, 12, .66);        // breadboard
    p.end();
    return image;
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
    p.setBrush(QColor("#C4C1B6"));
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
    const QColor legend("#292929");
    for (int strip : {0, 10}) {
        const double center = .5*(y(bb.columnY(strip+4)) + y(bb.columnY(strip+5)));
        QLinearGradient groove(0,center-1.3,0,center+1.3);
        groove.setColorAt(0.,QColor("#7E7D76"));
        groove.setColorAt(.36,QColor("#A29F97"));
        groove.setColorAt(1.,QColor("#D9D5CA"));
        p.fillRect(QRectF(1.6,center-1.3,168.8,2.6),groove);
        for (int c=0; c<10; ++c) {
            for (double edge : {x(0)-3.3,x(62)+2.7})
                label(edge, y(bb.columnY(strip+c)), QString(QChar('A'+c)), legend, 1.95);
        }
        for (int i=0; i<63; ++i) {
            if (i==0 || i==62 || (i+1)%5==0)
                label(x(i), center, QString::number(i+1), legend, 1.9);
        }
    }
    for (int ri=0;ri<8;++ri) {
        // Positive above negative within each pair, even for legacy rail IDs.
        const bool positive = ri==0 || ri==4 || ri==5 || ri==7;
        const QColor color(positive ? "#B11E20" : "#124784");
        const double pos = y(bb.railY[ri]) + (positive ? -1.72 : 1.72);
        for (int block : {0,21,42})
            p.fillRect(QRectF(x(block)-.44,pos-.17,x(block+20)-x(block)+.88,.34),color);
        for (double edge : {x(0)-3.3,x(62)+2.7})
            label(edge,y(bb.railY[ri]),positive ? "+" : "-",color,2.6);
    }
    // A shallow lip around each aperture. Do not paint over the GLB centres.
    for (int lane=0; lane<28; ++lane) {
        const double cy = y(lane<20 ? bb.columnY(lane) : bb.railY[lane-20]);
        for (int i=0; i<63; ++i) {
            const QPointF at(x(i),cy);
            p.setCompositionMode(QPainter::CompositionMode_SourceOver);
            p.setBrush(QColor("#D9D5CB")); p.drawEllipse(at+QPointF(0,.09),.98,.98);
            p.setBrush(QColor("#847E74")); p.drawEllipse(at,.91,.91);
            p.setCompositionMode(QPainter::CompositionMode_Clear);
            p.drawEllipse(at,.71,.71);
        }
    }
    p.end();
    return img;
}

QImage paintScopeScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const LabBridge* panel) {
    const int W = 1600, H = 960;
    QImage img(W, H, QImage::Format_RGBA8888);
    img.fill(QColor(3, 5, 11));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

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
    using Measures = GdsMeasurements;
    const auto* measure = panel ? &panel->measures() : nullptr;
    const bool measuring = st.scope.measureMenu;
    const bool showMenu = (measuring && measure && measure->page != Measures::Page::None) || (mathMenu && st.scope.mathMode);
    const bool showMeasurements = measuring || (measure && measure->custom);
    const bool twoRows = measure && measure->readings.size() > 4;
    p.setBrush(QColor(10, 18, 42));
    p.setPen(QPen(QColor(42, 74, 150), 2));
    p.drawRect(10, 8, W - 20, H - 104);

    const int gx0 = 110, gy0 = 62, gx1 = showMenu ? 1280 : 1576, gy1 = twoRows ? 736 : 774;
    const int gw = gx1 - gx0, gh = gy1 - gy0;
    const qreal cx = (gx0 + gx1) * 0.5, cy = (gy0 + gy1) * 0.5;
    p.setBrush(QColor(1, 4, 9));
    p.setPen(QPen(QColor(92, 134, 215), 2));
    p.drawRect(gx0, gy0, gw, gh);

    // Retícula punteada 10x8
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(118, 153, 189));
    for (int i = 1; i < 10; ++i) {
        qreal x = gx0 + gw * i / 10.0;
        for (int y = gy0 + 8; y < gy1; y += 18) p.drawEllipse(QPointF(x, y), 1.8, 1.8);
    }
    for (int i = 1; i < 8; ++i) {
        qreal y = gy0 + gh * i / 8.0;
        for (int x = gx0 + 8; x < gx1; x += 18) p.drawEllipse(QPointF(x, y), 1.8, 1.8);
    }
    p.setPen(QPen(QColor(149, 180, 211), 2));
    for (int i = 1; i < 50; ++i) {
        qreal x = gx0 + gw * i / 50.0;
        p.drawLine(QPointF(x, cy - 4), QPointF(x, cy + 4));
    }
    for (int i = 1; i < 40; ++i) {
        qreal y = gy0 + gh * i / 40.0;
        p.drawLine(QPointF(cx - 4, y), QPointF(cx + 4, y));
    }

    auto yOf = [&](double v, double vd) {
        double vc = std::max(-4.0 * vd, std::min(4.0 * vd, v));
        return cy - vc / vd * (gh / 8.0);
    };

    auto drawVpo = [&](const std::vector<double>& samples, double vd, double position,
                       const QColor& core, const QColor& mid, const QColor& glow) {
        if (samples.size() < 2) return;
        QPainterPath path;
        for (size_t i = 0; i < samples.size(); ++i) {
            qreal x = gx0 + gw * qreal(i) / qreal(samples.size() - 1);
            qreal y = yOf(samples[i] + position*vd, vd);
            if (i == 0) path.moveTo(x, y);
            else path.lineTo(x, y);
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(glow, 10, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
        p.setPen(QPen(mid, 6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
        p.setPen(QPen(core, 3.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
        p.setPen(QPen(QColor(238, 255, 255), 1.6));
        p.drawPath(path);
    };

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
        p.setPen(QPen(QColor(30, 170, 210, 140), 9.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(xyPath);
        p.setPen(QPen(QColor(110, 245, 220), 4.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(xyPath);
        p.setPen(QPen(QColor(255, 252, 210), 1.8));
        p.drawPath(xyPath);
        p.setBrush(QColor(12, 30, 56, 220));
        p.setPen(QPen(QColor(98, 220, 255), 2));
        p.drawRoundedRect(gx0 + 16, gy0 + 12, 250, 40, 6, 6);
        p.setFont(fXs);
        p.setPen(QColor(135, 245, 225));
        p.drawText(gx0 + 28, gy0 + 39, QString("XY  X:CH1  Y:CH2 (%1 pts)").arg(static_cast<qulonglong>(out.xyPoints.size())));
    } else {
        if (st.scope.ch2On && !out.ch2Acq.samples.empty()) {
            drawVpo(out.ch2Acq.samples, st.scope.vdiv2, st.scope.offset2Div,
                    QColor(74, 208, 255), QColor(28, 125, 188), QColor(10, 56, 98, 160));
        }
        if (st.scope.ch1On && !out.ch1Acq.samples.empty()) {
            drawVpo(out.ch1Acq.samples, st.scope.vdiv1, st.scope.offset1Div,
                    QColor(255, 224, 62), QColor(168, 142, 24), QColor(72, 60, 12, 160));
        }
        if (!out.mathSamples.empty()) {
            drawVpo(out.mathSamples,st.scope.mathVdiv,st.scope.mathY,
                    QColor(255,127,209),QColor(185,75,145),QColor(100,25,83,160));
        }
    }
    // GDS-1000B manual pp. 24-25, 38; TEC display detail 05.
    // Only the trace displacement sets zero, never the measured mean.
    // Adjacent references get separate lanes, not a fake vertical offset.
    const QColor ch1Color("#ffe050"), ch2Color("#62d3ff"), mathColor("#ff91cf");
    struct Ref { bool visible; double div; QColor color; QString name; };
    const Ref refs[] = {
        {st.scope.ch1On, st.scope.offset1Div, ch1Color, "1"},
        {st.scope.ch2On, st.scope.offset2Div, ch2Color, "2"},
        {!out.mathSamples.empty(), st.scope.mathY, mathColor, "M"}
    };
    p.save();
    p.setFont(fSm);
    for (int i = 0; i < 3; ++i) {
        const auto& ref = refs[i];
        if (!ref.visible || !(std::abs(ref.div) <= 4.0)) continue;
        const qreal y = cy - ref.div * gh / 8.0;
        // The midpoint of the arrow remains on the graticule even at +/-4 div.
        const qreal top = std::clamp(y - 19., qreal(gy0), qreal(gy1 - 38));
        const qreal x = 4 + i * 35;
        p.setPen(Qt::NoPen);
        p.setBrush(ref.color);
        p.drawPolygon(QPolygonF{{x,top},{x+28,top},{x+34,y},
                               {x+28,top+38},{x,top+38}});
        p.setPen(QColor("#07111b"));
        p.drawText(QRectF(x,top,28,38),Qt::AlignCenter,ref.name);
    }
    p.restore();
    if (st.scope.cursorsOn) {
        qreal x1 = gx0 + (st.scope.cx1Div + 5.0) / 10.0 * gw;
        qreal x2 = gx0 + (st.scope.cx2Div + 5.0) / 10.0 * gw;
        qreal y1 = cy - st.scope.cy1Div * (gh / 8.0);
        qreal y2 = cy - st.scope.cy2Div * (gh / 8.0);
        p.setPen(QPen(QColor(255, 195, 72), 2, Qt::DashLine));
        p.drawLine(QPointF(x1, gy0), QPointF(x1, gy1));
        p.drawLine(QPointF(x2, gy0), QPointF(x2, gy1));
        p.setPen(QPen(QColor(120, 235, 190), 2, Qt::DashLine));
        p.drawLine(QPointF(gx0, y1), QPointF(gx1, y1));
        p.drawLine(QPointF(gx0, y2), QPointF(gx1, y2));
        p.setBrush(QColor(12, 22, 46, 220));
        p.setPen(QPen(QColor(120, 180, 240), 1));
        p.drawRect(gx0 + 14, gy0 + 12, 450, 52);
        p.setFont(fXs);
        p.setPen(QColor(255, 224, 130));
        p.drawText(gx0 + 22, gy0 + 34, QString("dT=%1  1/dT=%2").arg(fmtSi(out.cursorDeltaT, "s")).arg(fmtSi(out.cursorFreqHz, "Hz")));
        p.setPen(QColor(150, 245, 200));
        p.drawText(gx0 + 22, gy0 + 56, QString("dV=%1 V").arg(out.cursorDeltaV, 0, 'f', 3));
    }

    // FFT overlay cuando fftOn está activo
    if (st.scope.fftOn && out.ch1Fft.magDb.size() >= 4) {
        const auto& db = out.ch1Fft.magDb;
        QPainterPath fp;
        for (size_t i = 0; i < db.size(); ++i) {
            qreal x = gx0 + gw * qreal(i) / qreal(db.size() - 1);
            double norm = std::max(0.0, std::min(1.0, (db[i] + 80.0) / 90.0));
            qreal y = gy1 - 12 - norm * (gh * 0.42);
            if (i == 0) fp.moveTo(x, y); else fp.lineTo(x, y);
        }
        p.setPen(QPen(QColor(246, 130, 198), 2.5));
        p.drawPath(fp);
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
    p.drawText(1040, 42, QString("%1 / %2 | Scr %3x").arg(QString::fromStdString(st.scope.probe1)).arg(rinTxt).arg(st.scope.screenAttn1));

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
                const auto reading = value ? fmtSi(*value,Measures::unit(entry.metric)) : QString("--");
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
            ? QString("M: CH1 + CH2 required")
            : QString("M  CH%1 %2 CH%3   %4 Vpp    %5/div").arg(st.scope.mathA)
                .arg(st.scope.mathMode==1?"-":(st.scope.mathMode==2?"+":"×")).arg(st.scope.mathB)
                .arg(out.mathStats.vpp,0,'f',3).arg(fmtSi(st.scope.mathVdiv,"V"));
        p.drawText(700,808,reading);
        if (out.phaseValid) {
            p.setPen(QColor(180,225,243));
            p.drawText(1290,808,QString("2/1  %1%2").arg(out.phase21Deg,0,'f',2).arg(QChar(0xb0)));
        }
        p.setPen(QColor(255,224,80));
    } else p.drawText(76, 808, out.ch1Connected
        ? QString("1 Mean %1V   1 Vpp %2V   1 RMS %3V   f %4")
              .arg(out.ch1Acq.stats.mean, 0, 'f', 3)
              .arg(out.ch1Acq.stats.vpp, 0, 'f', 3)
              .arg(out.ch1Acq.stats.rms, 0, 'f', 3)
              .arg(out.ch1Acq.stats.freq > 0 ? QString::number(out.ch1Acq.stats.freq, 'f', 1) + "Hz" : QString("--"))
        : QString("1 DESCONECTADO (0.000V entrada)"));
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
    scaleTag(384,refs[1],st.scope.vdiv2);
    p.setPen(QColor("#e5efff"));
    p.drawText(700,845,QString("Time %1/div    HPos %2d")
                   .arg(fmtSi(st.scope.sdiv,"s")).arg(st.scope.hPosDiv,0,'f',2));
    p.setPen(st.scope.trigSource == 2 ? ch2Color : ch1Color);
    p.drawText(1210,845,QString("Trig %1 %2 %3V").arg(st.scope.trigSource)
                  .arg(st.scope.trigSlope ? QChar(0x2193) : QChar(0x2191))
                  .arg(st.scope.trigLevel,0,'f',2));

    if (showMenu) {
        p.setBrush(QColor(14, 28, 62));
        p.setPen(QPen(QColor(82, 134, 225), 2));
        p.drawRoundedRect(1296, gy0, 280, gh, 8, 8);
        QString items[5];
        int selectedRow = -1;
        if (measuring && measure) {
            if (measure->page == Measures::Page::Add) {
                items[0] = "V/I\n" + Measures::name(Measures::Metric(measure->voltage));
                items[1] = "Time\n" + Measures::name(Measures::Metric(Measures::Frequency + measure->time));
                items[2] = "Delay\n--";
                items[3] = "Source 1\n" + Measures::channel(measure->source);
                items[4] = "Source 2\n--";
                if (measure->list == Measures::List::Voltage) selectedRow = 0;
                if (measure->list == Measures::List::Time) selectedRow = 1;
                if (measure->list == Measures::List::Source) selectedRow = 3;
            } else {
                items[0] = "Select\nMeasurement";
                items[1] = "Remove All";
                if (measure->list == Measures::List::Remove) selectedRow = 0;
            }
        }
        if (mathMenu) {
            items[0]=QString("Source 1\nCH%1").arg(st.scope.mathA);
            items[1]=QString("Operator\n%1").arg(st.scope.mathMode==1?"-":"+");
            items[2]=QString("Source 2\nCH%1").arg(st.scope.mathB);
            items[3]=QString("Position\n%1 div").arg(st.scope.mathY,0,'f',2);
            items[4]=QString("Unit/div\n%1").arg(fmtSi(st.scope.mathVdiv,"V"));
        }
        for (int i = 0; i < 5; ++i) {
            int y0 = twoRows ? 72+i*132 : (mathMenu ? 65+i*147 : 76+i*138);

            const bool selected=mathMenu?(panel->mathAdjust()>0 && i==panel->mathAdjust()+2):i==selectedRow;
            if (items[i].isEmpty()) continue;
            p.setBrush(selected ? QColor(34,92,188) : QColor(20,44,92));
            p.setPen(QPen(QColor(96, 152, 238), 2));
            p.drawRoundedRect(1310, y0, 252, 118, 6, 6);
            p.setPen(items[i].endsWith("--") ? QColor("#a2b0bc") : QColor(Qt::white));
            p.setFont(fSm);
            p.drawText(QRectF(1310,y0,252,118),Qt::AlignCenter,items[i]);
        }
        if (selectedRow >= 0) {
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

    // 7 Softkeys inferiores
    const char* cplNames[] = {"DC", "AC", "GND"};
    QString sks[7] = {
        QString("Coupling\n%1").arg(cplNames[std::max(0, std::min(2, st.scope.coupling1))]),
        "Impedance\n1MOhm",
        QString("Invert\n%1").arg(st.scope.invert1 ? "On" : "Off"),
        QString("Bandwidth\n%1").arg(st.scope.bwLimit ? "20MHz" : "Full"),
        "Expand\nBy Ground",
        QString("Position\n%1V").arg(st.scope.offset1Div * st.scope.vdiv1, 0, 'f', 2),
        QString("Probe\nVoltage %1x").arg(st.scope.screenAttn1),
    };
    if (mathMenu) {
        sks[0]=st.scope.mathMode?"Math\nOn":"Math";
        sks[1]=st.scope.fftOn?"FFT\nCH1":"FFT";
        for (int i=2;i<7;++i) sks[i].clear();
    }
    if (panel && panel->triggerMenu()) {
        sks[0] = QString("Source\nCH%1").arg(st.scope.trigSource);
        sks[1] = "Edge";
        sks[2] = QString("Slope\n%1").arg(st.scope.trigSlope == 0 ? "Rising" : "Falling");
        sks[3] = QString("Mode\n%1").arg(st.scope.trigMode == 0 ? "Auto" : "Normal");
        sks[4] = ""; sks[5] = ""; sks[6] = "Return";
    }
    if (measuring) {
        sks[0] = "Add\nMeasurement"; sks[1] = "Remove\nMeasurement";
        sks[2] = "Gating\nScreen"; sks[3] = "Display All\n--"; sks[4] = "High-Low\n--";
        sks[5] = "Statistics\n--"; sks[6] = "Reference\nLevels --";
    }
    const qreal sw = (W - 24.0) / 7.0;
    for (int i = 0; i < 7; ++i) {
        qreal sx0 = 12 + i * sw + 4;
        const bool selected = measuring && measure &&
            ((i == 0 && measure->page == Measures::Page::Add) || (i == 1 && measure->page == Measures::Page::Remove));
        const bool disabled = measuring && i >= 2;
        p.setBrush(disabled ? QColor(20,44,92) : selected ? QColor(232,240,255) : QColor(36,76,155));
        p.setPen(QPen(QColor(84, 136, 225), 2));
        p.drawRoundedRect(QRectF(sx0, 868, sw - 8, 82), 8, 8);
        p.setPen(disabled ? QColor("#a2b0bc") : selected ? QColor("#07111b") : QColor(232,240,255));
        p.setFont(fSm);
        p.drawText(QRectF(sx0 + 6, 874, sw - 20, 72), Qt::AlignCenter, sks[i]);
    }
    return img;
}

QImage paintDmmScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const LabBridge* panel) {
    const int W = 1200, H = 280;
    QImage img(W, H, QImage::Format_RGBA8888);
    img.fill(QColor(22, 14, 26));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    p.setBrush(QColor(34, 24, 42));
    p.setPen(QPen(QColor(18, 12, 22), 4));
    p.drawRoundedRect(8, 8, W - 16, H - 16, 12, 12);

    const auto& reading = panel ? panel->displayedReading() : out.dmmMain;
    QString numTxt = out.dmmConnected ? QString::fromStdString(reading.formatted) : QString("-----");
    QString unitTxt = out.dmmConnected ? QString::fromStdString(reading.unit) : QString::fromStdString(st.dmm.mode);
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
    unitTxt.replace("uA","μA").replace("uF","μF").replace("us","μs");

    const QColor onC(124, 218, 255), offC(52, 28, 54);
    for (int idx = 0; idx < 6; ++idx) {
        qreal x = 68 + idx * 82.0;
        drawSevenSegChar(p, x, 74, 58, 118, cleanNum[idx], onC, offC);
    }
    int shift = 6 - static_cast<int>(numTxt.size() - dotsAfter.size());
    for (int dpos : dotsAfter) {
        int col = dpos + std::max(0, shift);
        qreal px = 68 + col * 82.0 + 66;
        p.setBrush(onC);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(px, 190), 5.5, 5.5);
    }

    p.setPen(onC);
    p.setFont(QFont("Segoe UI", 34, QFont::Bold));
    p.drawText(585, 185, unitTxt);

    p.setFont(QFont("Segoe UI", 16, QFont::Bold));
    p.setPen(QColor(186, 228, 242));
    p.drawText(86, 46, QString::fromStdString(st.dmm.mode));
    p.drawText(485, 46, st.dmm.manualFullScale <= 0.0 ? "AUTO" : "MAN");
    if (panel && panel->dmmShift()) p.drawText(300, 46, "SHIFT");
    if (st.dmm.hold) p.drawText(610, 46, "HOLD");
    if (st.dmm.rel) p.drawText(720, 46, "REL");

    // Numeric auxiliary VFD, not a screenshot: range or dual reading.
    QString digits, units, title;
    const QString mode=QString::fromStdString(st.dmm.mode);
    const bool counter = mode=="FREQ" || mode=="PERIOD";
    if (st.dmm.hold) { digits=QString::number(st.dmm.holdPct,'g',3); units="%"; }
    else if (!st.dmm.secondary.empty() && out.dmmConnected) {
        title=QString("%1%2").arg(panel && panel->dmmSecond() ? "2ND " : "",QString::fromStdString(st.dmm.secondary));
        digits=QString::fromStdString(out.dmmSub.formatted);
        units=QString::fromStdString(out.dmmSub.unit);
    } else if (panel && panel->dmmSecond()) title=counter ? mode : "2ND ?";
    else if (out.dmmConnected && reading.fullScale>0.) {
        title="RANGE";
        double fs=reading.fullScale;
        if (mode=="DCI" || mode=="ACI") {
            if (fs<.001) {fs*=1e6;units="μA";} else if (fs<1.) {fs*=1e3;units="mA";} else units="A";
        } else if (mode=="CAP") {
            if(fs<1e-6) {fs*=1e9; units="nF";} else {fs*=1e6; units="μF";}
        } else if (mode=="OHM" || mode=="CONT") {
            if(fs>=1e6) {fs*=1e-6;units="MΩ";} else if(fs>=1000.) {fs*=.001;units="kΩ";} else units="Ω";
        } else if(fs<1.) {fs*=1000.; units="mV";} else units="V";
        digits=QString::number(fs,'g',4);
    } else if (!out.dmmConnected) title=out.jackMismatch ? "JACK" : st.dmm.fuseOpen && st.dmm.lowJack ? "FUSE" : "OPEN";
    units.replace("us","μs");
    p.setPen(onC);
    p.setFont(QFont("Segoe UI",20,QFont::Bold));
    p.drawText(832,50,title);
    p.drawText(QRect(1080,110,116,85), Qt::AlignVCenter|Qt::AlignLeft, units);
    const int point=digits.indexOf('.');
    digits.remove('.');
    if (digits.size()>6) digits="-OL-";
    const int pad=6-int(digits.size());
    digits=digits.rightJustified(6,' ');
    for (int i=0;i<6;++i) {
        const qreal x=750.+54.*i;
        drawSevenSegChar(p,x,99,38,78,digits[i],onC,offC);
        if(point>0 && i==pad+point-1) {
            p.setBrush(onC); p.setPen(Qt::NoPen);
            p.drawEllipse(QPointF(x+45.,176.),4.,4.);
        }
    }
    return img;
}

QImage paintHantekScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const QString& selected, const LabBridge* panel) {
    const int W = 1200, H = 720;
    QImage img(W, H, QImage::Format_RGBA8888);
    img.fill(QColor(22, 26, 36));
    if (!st.genPower) { img.fill(QColor(23, 24, 26)); return img; }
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
    QLinearGradient panelTone(0,0,0,H);
    panelTone.setColorAt(0,QColor("#141621")); panelTone.setColorAt(1,QColor("#30354F"));
    p.fillRect(img.rect(),panelTone);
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
    const Row rows[] = {
        {"freq",period?"Period":"Frequency",frequency,period?"s":"Hz"},
        {"vpp","Amplitude",QString::number(channel.vpp,'f',3),"Vpp"},
        {"offset","Offset",QString::number(channel.offset,'f',3),"V"},
        {"phase","Phase",QString::number(channel.phaseDeg,'f',2),"deg"},
        {"duty","Duty",QString::number(100.*channel.duty,'f',1),"%"}
    };
    for (int i=0;i<(square?5:4);++i) {
        const int y=148+i*74;
        const bool active=selected==rows[i].key;
        if (active) p.fillRect(16,y,642,70,select);
        text({23,y,222,70},rows[i].label,52,white);
        QString number=rows[i].value;
        if (active && !entry.isEmpty()) number=entry+"_";
        const QString value=number+(active && !entry.isEmpty()?"":" "+rows[i].unit);
        int size=52;
        font(size);
        while (size>20 && p.fontMetrics().horizontalAdvance(value)>391) font(--size);
        if (active && entry.isEmpty() && menu.isEmpty()) {
            // Red cursor indicates the actual power of ten, including units < 1.
            const int point=int(number.indexOf('.'));
            const int cursor=point-digit-(digit>=0?1:0);
            const auto metric=p.fontMetrics();
            if (cursor>=0 && cursor<number.size() && number[cursor].isDigit()) {
                p.fillRect(253+metric.horizontalAdvance(number.left(cursor)),y+3,
                           metric.horizontalAdvance(number[cursor])+2,64,QColor("#CA364D"));
            } else if (cursor<0 || (cursor==0 && number.startsWith('-'))) {
                text({701,18,469,75},QString("Step %1 %2").arg(std::pow(10.,digit),0,'g',6).arg(rows[i].unit),42,accent);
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
    p.fillRect(10,542,W-20,65,accent);
    text({20,542,W-40,65},QString("%1,%2,%3,Conti").arg(wave,channel.on?"ON":"OFF",
         channel.load50?"50 Ω":"HighZ"),48,ink,false);
    const auto keys=panel?panel->hanSoftkeys():QStringList{"Return","Frequency","Amplitude","Offset","Phase",""};
    for (int i=0;i<6;++i) {
        const int x=10+i*197;
        const bool active=i>0 && selected==rows[i-1].key && menu.isEmpty() && entry.isEmpty();
        p.fillRect(x,608,194,104,active?select:QColor("#435B94"));
        text({x+8,610,180,98},keys[i],38,white);
    }
    if (!help.isEmpty()) {
        p.fillRect(22,146,1156,367,ink);
        text({58,157,1060,84},"Ayuda · ? para salir",51,accent);
        font(52); p.setPen(white);
        p.drawText(QRect(58,248,1060,246),Qt::AlignLeft|Qt::AlignTop|Qt::TextWordWrap,help);
    }
    return img;
}
QImage paintPsuScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const LabBridge* panel) {
    const int W = 1200, H = 760;
    QImage img(W, H, QImage::Format_RGBA8888);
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
    if (panel && panel->psuLocked()) caption({647,646,190,96},53,"Lock",segOn);
    if (!selectingOutput || panel->psuBlinkOn()) {
        const bool indicator = selectingOutput ? panel->psuStartupOn() : st.psu.on;
        caption({995,602,194,146},83,indicator ? "ON" : "OFF",segOn);
    }
    return img;
}

} // namespace lab3d
