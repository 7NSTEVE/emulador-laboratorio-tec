// Emulador de laboratorio de electrónica TEC EL-2110 — Escritorio 2D canónico (lab_gui.exe).
// Decisión D2: comparte el 100 % del modelo físico, metrológico, JSON, SPICE, KiCad 10
// y catálogo de 10 prácticas EL-2110 con lab_3d.exe y lab_cli.exe vía labengine (lab_circuit.h).
// Instrumentos confirmados:
//   GW Instek GDS-1202B (CH1 amarillo #FFE030, CH2 cian #40E0FF, Math magenta #FF55D4)
//   GW Instek GDM-8341 (50,000 cuentas VFD dual)
//   GW Instek GPE-2323 (fuente DC dual 2 x 32 V / 3 A, Indep / Series / Parallel)
//   Hantek serie HDG3000B (variante exacta pendiente de etiqueta trasera — D4)
#include <QtWidgets>
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "lab_circuit.h"
#include "bench_display_nets.h"
#include "ngspice_backend.h"
#include "control/control_engine.h"
#include "curriculum/tec_curriculum_catalog.h"
#include "digital/vcd_parser.h"
#include "digital/verilog_runner.h"
#include "dsp/em_engine.h"
#include "dsp/signals_engine.h"
#include "electronics/ads1115_bpm.h"
#include "electronics/tec_labs_catalog.h"
#include "importers/ggb_importer.h"
#include "importers/matlab_subset.h"
#include "importers/ms14_importer.h"
#include "importers/pdsprj_importer.h"
#include "importers/slx_importer.h"
#include "importers/stl_inspector.h"
#include "mcu/riscv_cpu.h"
#include "schematics/kicad_exporter.h"
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace lab;

namespace {

QString formatSI(double v, const QString& unit) {
    if (!std::isfinite(v)) return "—";
    if (std::fabs(v)<1.e-12) return "0 "+unit;
    double av = std::fabs(v);
    struct P { double f; const char* p; };
    static const P pre[] = {{1e9,"G"},{1e6,"M"},{1e3,"k"},{1,""},{1e-3,"m"},{1e-6,"µ"},{1e-9,"n"},{1e-12,"p"}};
    for (const auto& pr : pre) {
        if (av >= pr.f * 0.9999 || pr.f == 1e-12) {
            double scaled = v / pr.f;
            QString s = QString::number(scaled, 'f', 3);
            while (s.contains('.') && (s.endsWith('0') || s.endsWith('.'))) s.chop(1);
            if (s == "-0") s = "0";
            return s + " " + pr.p + unit;
        }
    }
    return QString::number(v) + " " + unit;
}

struct VfdWidget : QWidget {
    QString mainText = "----";
    QString subText;
    QString modeText = "DCV";
    QString statusText;

    explicit VfdWidget(QWidget* p = nullptr) : QWidget(p) { setMinimumHeight(74); }
    void paintEvent(QPaintEvent*) override {
        QPainter qp(this);
        qp.setRenderHint(QPainter::Antialiasing);
        qp.fillRect(rect(), QColor(14, 10, 22));
        qp.setPen(QColor(56, 72, 96));
        qp.drawRect(rect().adjusted(0, 0, -1, -1));
        qp.setPen(QColor(82, 232, 184));
        qp.setFont(QFont("Consolas", 23, QFont::Bold));
        qp.drawText(QRect(10, 6, width() - 190, 36), Qt::AlignVCenter | Qt::AlignLeft, mainText);
        qp.setPen(QColor(255, 200, 92));
        qp.setFont(QFont("Consolas", 11, QFont::Bold));
        qp.drawText(QRect(10, 44, std::max(120, width() - 300), 24), Qt::AlignVCenter | Qt::AlignLeft, subText);
        qp.setPen(QColor(160, 215, 255));
        qp.setFont(QFont("Consolas", 11, QFont::Bold));
        qp.drawText(QRect(width() - 180, 8, 170, 24), Qt::AlignRight | Qt::AlignVCenter, modeText);
        qp.setPen(QColor(255, 130, 120));
        qp.setFont(QFont("Segoe UI", 9, QFont::Bold));
        qp.drawText(QRect(width() - 290, 44, 280, 22), Qt::AlignRight | Qt::AlignVCenter, statusText);
    }
};

struct ScopeDisplay2D : QWidget {
    LabBenchState state;
    LabBenchOutput out;

    ScopeDisplay2D() { setMinimumSize(355, 240); }

    void paintEvent(QPaintEvent*) override {
        QPainter qp(this);
        qp.setRenderHint(QPainter::Antialiasing);
        QRect grid(16, 28, width() - 32, height() - 92);
        qp.fillRect(rect(), QColor(20, 22, 27));
        qp.fillRect(grid, QColor(5, 9, 18));

        // Graticula 10x8
        qp.setPen(QColor(40, 62, 92));
        for (int i = 1; i < 10; ++i) {
            double x = grid.left() + grid.width() * i / 10.0;
            qp.drawLine(QPointF(x, grid.top()), QPointF(x, grid.bottom()));
        }
        for (int i = 1; i < 8; ++i) {
            double y = grid.top() + grid.height() * i / 8.0;
            qp.drawLine(QPointF(grid.left(), y), QPointF(grid.right(), y));
        }
        qp.setPen(QColor(92, 132, 188));
        qp.drawRect(grid);

        qp.save();qp.setClipRect(grid);
        const auto& sc = state.scope;
        const double cy = grid.center().y();
        const double cx = grid.center().x();

        if (sc.xyMode && !out.xyPoints.empty()) {
            qp.setPen(QPen(QColor(72, 240, 210), 1.8));
            QPainterPath path;
            bool first = true;
            for (const auto& pt : out.xyPoints) {
                double xDiv = std::clamp(pt.first / std::max(1e-6, sc.vdiv1), -5.0, 5.0);
                double yDiv = std::clamp(pt.second / std::max(1e-6, sc.vdiv2), -4.0, 4.0);
                double px = cx + xDiv * (grid.width() / 10.0);
                double py = cy - yDiv * (grid.height() / 8.0);
                if (first) { path.moveTo(px, py); first = false; }
                else path.lineTo(px, py);
            }
            qp.drawPath(path);
        } else {
            auto drawWave = [&](const std::vector<double>& y, double vdiv, double offsetDiv, QColor col) {
                if (y.size() < 2) return;
                qp.setPen(QPen(col, 1.8));
                QPainterPath path;
                const size_t n = y.size();
                for (size_t i = 0; i < n; ++i) {
                    double x = grid.left() + grid.width() * static_cast<double>(i) / static_cast<double>(n - 1);
                    double divY = std::clamp(y[i] / std::max(1e-6, vdiv) + offsetDiv, -4.3, 4.3);
                    double py = cy - divY * (grid.height() / 8.0);
                    if (i == 0) path.moveTo(x, py);
                    else path.lineTo(x, py);
                }
                qp.drawPath(path);
            };
            // Colores canónicos GW Instek GDS-1202B: CH1 = Amarillo, CH2 = Cian, Math = Magenta
            if (sc.ch1On && out.ch1Connected) drawWave(out.ch1Acq.samples, sc.vdiv1, sc.offset1Div, QColor("#FFE030"));
            if (sc.ch2On && out.ch2Connected) drawWave(out.ch2Acq.samples, sc.vdiv2, sc.offset2Div, QColor("#40E0FF"));
            if (sc.mathMode > 0 && !out.mathSamples.empty()) drawWave(out.mathSamples, sc.mathVdiv, sc.mathY, QColor("#FF55D4"));
        }

        qp.restore();
        // Cabecera
        qp.setPen(Qt::white);
        qp.setFont(QFont("Segoe UI", 9, QFont::Bold));
        static const char* kAcq[4] = {"Muestra", "Pico", "Media", "Alta res."};
        qp.drawText(16, 18, QString("200 MHz  /  1 GS/s   ·   %1   ·   %2")
                    .arg(sc.xyMode ? "XY" : "YT")
                    .arg(kAcq[std::clamp(sc.acqMode, 0, 3)]));
        qp.setPen(sc.run ? QColor("#30D158") : QColor("#FF453A"));
        qp.drawText(width() - 96, 18, sc.run ? (out.ch1Acq.triggered ? "DISPARO" : "AUTO") : "PAUSA");

        qp.setFont(QFont("Consolas",9));
        auto textRow=[&](int y, QColor col,QString value){
            qp.setPen(col);
            qp.drawText(16,height()-y,qp.fontMetrics().elidedText(value,Qt::ElideRight,width()-30));
        };
        auto trace=[&](int channel,bool enabled,bool connected,double scale,const auto& acq,const std::string& probe) {
            QString title=QString("CH%1   ").arg(channel);
            if(!enabled) return title+"Oculto";
            if(!connected)return title+"Sin conexión";
            return title+formatSI(scale,"V")+"/div  ·  "+QString::fromStdString(probe)+"  ·  "+
                   formatSI(acq.stats.vpp,"V")+" pp  ·  "+(acq.stats.freq>.1?formatSI(acq.stats.freq,"Hz"):"f: —");
        };
        textRow(47,"#FFE030",trace(1,sc.ch1On,out.ch1Connected,sc.vdiv1,out.ch1Acq,sc.probe1));
        textRow(29,"#40E0FF",trace(2,sc.ch2On,out.ch2Connected,sc.vdiv2,out.ch2Acq,sc.probe2));
        if(sc.xyMode && !out.xyPoints.empty()) textRow(11,"#60efcd","XY    X: CH1   ·   Y: CH2");
        else if(sc.mathMode>0 && !out.mathSamples.empty()) {
            QString op=sc.mathMode==1?"−":sc.mathMode==2?"+":"×";
            textRow(11,"#FF55D4",QString("MATH  CH%1 %2 CH%3  ·  %4/div  ·  %5/div")
                            .arg(sc.mathA).arg(op).arg(sc.mathB).arg(formatSI(sc.mathVdiv,sc.mathMode==3?"V²":"V")).arg(formatSI(sc.sdiv,"s")));
        } else textRow(11,"#b3cada",formatSI(sc.sdiv,"s")+"/div   ·   Disparo: "+formatSI(sc.trigLevel,"V"));
    }
};

struct BreadboardCanvas2D : QWidget {
    const LabBenchState* state = nullptr;
    const LabBenchOutput* out = nullptr;
    bool overview=false, hideWires=false;
    int selected=-1;
    double zoom=1.;
    QPointF pan, dragStart;
    std::function<void(int)> selectPart, editPart;
    std::string hovered;
    QMap<QString, QPointF> terminals;
    QVector<QRectF> bodies;
    QTransform world;
    QRectF visible;
    static constexpr double step=18.;
    static constexpr int rails[8]={0,1,15,33,16,18,19,34};
    BreadboardCanvas2D() {
        setMinimumSize(300,180);
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        setAccessibleName("Protoboard interactiva");
        setToolTip("Rueda: ampliar · Arrastre: mover · Doble clic: editar valor · Inicio: encuadrar");
    }
    void fit() { zoom=1; pan={}; update(); }
    static QPointF hole(int c,int r) {
        return {step*r, step*(3.+(c/10)*18+(c%10)+(c%10>=5?2:0))};
    }
    QPointF ptOf(const std::string& ep) const {
        auto key=QString::fromStdString(ep);
        auto s=key.split(':');
        if (s.size()>=3 && s[0]=="H") return hole(std::clamp(s[1].toInt(),0,19),std::clamp(s[2].toInt(),0,62));
        if (s.size()>=3 && s[0]=="RAIL") return {step*std::clamp(s[2].toInt(),0,62),step*rails[std::clamp(s[1].toInt(),0,7)]};
        return terminals.value(key);
    }
    QString shortTerminal(QString t) const {
        t.replace("PSU_CH1_","V1 ").replace("PSU_CH2_","V2 ").replace("PSU_","V1 ");
        t.replace("POS","+").replace("NEG","−").replace("GEN_OUT","GEN 1").replace("GEN2_OUT","GEN 2");
        t.replace("GEN_GND","GND").replace("GEN2_GND","GND 2");
        return t;
    }
    int partAt(QPointF p) const {
        for (int i=int(bodies.size())-1;i>=0;--i) if (bodies[i].contains(p)) return i;
        return -1;
    }
    void wheelEvent(QWheelEvent* e) override {
        const double last=zoom;
        zoom=std::clamp(zoom*std::pow(1.18,e->angleDelta().y()/120.),.65,6.);
        const QPointF v=e->position()-QRectF(rect()).center();
        pan=v-(v-pan)*(zoom/last); update(); e->accept();
    }
    void keyPressEvent(QKeyEvent* e) override {
        if(e->key()==Qt::Key_Home) fit();
        else if(e->key()==Qt::Key_Plus || e->key()==Qt::Key_Equal) {zoom=std::min(6.,zoom*1.2);update();}
        else if(e->key()==Qt::Key_Minus) {zoom=std::max(.65,zoom/1.2);update();}
        else if(e->key()==Qt::Key_Return && selected>=0 && editPart) editPart(selected);
        else QWidget::keyPressEvent(e);
    }
    void mousePressEvent(QMouseEvent* e) override {
        dragStart=e->position(); int part=partAt(world.inverted().map(dragStart));
        if (part>=0 && selectPart) selectPart(part);
    }
    void mouseDoubleClickEvent(QMouseEvent* e) override {
        int part=partAt(world.inverted().map(e->position()));
        if (part>=0 && editPart) editPart(part);
        else fit();
    }
    void leaveEvent(QEvent*) override { hovered.clear(); update(); }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (!state) return;
        if (e->buttons() & Qt::LeftButton) {
            pan+=e->position()-dragStart;dragStart=e->position();hovered.clear();update();return;
        }
        QPointF p=world.inverted().map(e->position());
        auto r=qRound(p.x()/step);
        std::string next;
        if (r>=0 && r<=62) {
            for(int c=0;c<20;++c)
                if (QLineF(p,hole(c,r)).length()<8) next="H:"+std::to_string(c)+":"+std::to_string(r);
            for(int i=0;i<8;++i)
                if (std::abs(p.y()-step*rails[i])<8) next="RAIL:"+std::to_string(i)+":"+std::to_string(r);
        }
        if (next!=hovered) {
            hovered=next;
            if (!next.empty()) QToolTip::showText(e->globalPosition().toPoint(),
                    QString::fromStdString(endpointLabel(next)+"  ·  "+BoardNets(*state).node(next)),this);
            else QToolTip::hideText();
            update();
        }
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(),QColor("#142334")); if(!state) return;
        BoardNets nets(*state);
        bool first=false,second=false;
        int lo=63,hi=-1;
        terminals.clear(); bodies.clear();
        auto track=[&](const std::string& ep) {
            if(ep.empty())return;
            if(ep.rfind("H:",0)==0 || ep.rfind("RAIL:",0)==0) {
                auto pt=ptOf(ep);int r=qRound(pt.x()/step);
                lo=std::min(lo,r);hi=std::max(hi,r);
                if(pt.y()>=18*step) second=true; else first=true;
            } else terminals.insert(QString::fromStdString(ep),QPointF());
        };
        for(const auto& w:state->wires){track(w.a);track(w.b);}
        for(const auto& c:state->comps){track(c.a);track(c.b);track(c.c);track(c.d);track(c.e);}
        auto& sc=state->scope;
        if(sc.probe1!="off"){track(sc.tip1);track(sc.gnd1);}
        if(sc.probe2!="off"){track(sc.tip2);track(sc.gnd2);}
        track(state->dmm.probeR);track(state->dmm.probeB);
        if (overview || hi<0){lo=0;hi=62;first=second=true;}
        else {
            int margin=std::max(2,(26-hi+lo)/2);
            lo=std::max(0,lo-margin);hi=std::min(62,hi+margin);
        }
        double top=first?0:18*step,bottom=second?34*step:16*step;
        const double left=step*(lo-1.65),right=step*(hi+1.65);
        const double pad=terminals.isEmpty()?0:86;
        visible=QRectF(left-pad-8,top-26,right-left+pad+16,bottom-top+52);
        const double scale=std::min(width()/visible.width(),height()/visible.height())*zoom;
        world=QTransform();world.translate(width()*.5+pan.x(),height()*.5+pan.y());
        world.scale(scale,scale);world.translate(-visible.center().x(),-visible.center().y());
        p.setTransform(world);
        auto font=[&](int sz,bool bold=true) {
            QFont f("Segoe UI");f.setPixelSize(sz);f.setBold(bold);p.setFont(f);
        };
        auto box=[&](QRectF r,QColor col,double radius) {
            p.setPen(Qt::NoPen);p.setBrush(col);p.drawRoundedRect(r,radius,radius);
        };
        const auto hoveredNet=hovered.empty()?std::string():nets.node(hovered);
        auto socket=[&](QPointF pos,const std::string& ep) {
            const bool match=!hovered.empty() && nets.node(ep)==hoveredNet;
            const QRectF q(pos-QPointF(3.8,3.8),QSizeF(7.6,7.6));
            if(match) box(q.adjusted(-4,-4,4,4),QColor("#22bfd2"),4);
            box(q,QColor("#b0bac1"),1.5);
            box(q.adjusted(1.2,1.5,-1.2,-.8),match?QColor("#033945"):QColor("#46505b"),1);
        };
        for(int b=0;b<2;++b){
            if((!first&&b==0)||(!second&&b==1)) continue;
            const double y=b*18*step;
            QRectF board(left,y-15,right-left,16*step+30);
            box(board.translated(0,4),QColor("#728a95"),8);
            box(board,QColor("#edf1f2"),8);
            box(QRectF(left+4,y+7.8*step,right-left-8,1.4*step),QColor("#d1dbe1"),4);
            font(12);
            for(int c=b*10;c<b*10+10;c++){
                p.setPen(QColor("#33465b"));
                for(double x : {left+4,right-22})
                    p.drawText(QRectF(x,hole(c,0).y()-9,18,18),Qt::AlignCenter,QString(QChar('a'+c%10)));
                for(int r=lo;r<=hi;r++)
                    socket(hole(c,r),"H:"+std::to_string(c)+":"+std::to_string(r));
            }
            font(11);
            for(int r=lo;r<=hi;++r) {
                if (r!=0 && r!=62 && (r+1)%5) continue;
                p.setPen(QColor("#405977"));
                for(double yy:{2.})p.drawText(QRectF(r*step-10,y+yy*step-8,20,16),Qt::AlignCenter,QString::number(r+1));
            }
            for(int i=0;i<8;i++){
                if(rails[i]/18!=b)continue;
                bool pos=(i==0 || i==4 || i==5 || i==7);
                QColor color(pos?"#c94143":"#106ab7");
                double yy=step*rails[i];
                p.setPen(color);
                for(double x : {left+4,right-22})p.drawText(QRectF(x,yy-9,18,18),Qt::AlignCenter,pos?"+":"−");
                for(int r=lo;r<=hi;++r) socket({r*step,yy},"RAIL:"+std::to_string(i)+":"+std::to_string(r));
                for(int seg=0;seg<3;seg++){
                    int l=std::max(lo,21*seg),h=std::min(hi,21*seg+20);
                    if(l>h)continue;
                    double yy2=yy+((rails[i]%18==0||rails[i]%18==15)?-7:7);
                    p.setPen(QPen(color,2));p.drawLine(QPointF(l*step-4,yy2),QPointF(h*step+4,yy2));
                }
            }
        }
        int idx=0; font(13);
        for(auto it=terminals.begin();it!=terminals.end();++it) {
            const double yy=top+25+(bottom-top-50)*(idx++ + .5)/terminals.size();
            it.value()={left-12,yy};
            QRectF target(left-86,yy-13,72,26);
            box(target,QColor("#30455d"),6);
            p.setPen(Qt::white);p.drawText(target,Qt::AlignCenter,p.fontMetrics().elidedText(shortTerminal(it.key()),Qt::ElideRight,68));
        }
        static const QColor colors[]={"#bd3343","#202a35","#e1a30c","#168967","#285ce0"};
        for(const auto& w:state->wires) {
            QPointF a=ptOf(w.a),b=ptOf(w.b);
            bool active=!hovered.empty() && nets.node(w.a)==hoveredNet;
            auto color=colors[std::clamp(w.color,0,4)];
            if(!hideWires || active) {
                QPainterPath path(a);
                if(a.x()<left || b.x()<left) {
                    auto bend=QPointF((a.x()+b.x())*.5,std::min(a.y(),b.y())-21);
                    path.quadTo(bend,b);
                } else path.quadTo((a+b)*.5+QPointF(0,-15),b);
                p.setBrush(Qt::NoBrush);p.setPen(QPen(QColor(24,34,49,72),6,Qt::SolidLine,Qt::RoundCap));
                p.drawPath(path.translated(1,2));
                p.setPen(QPen(active?QColor("#03bfcd"):color,4.4,Qt::SolidLine,Qt::RoundCap));
                p.drawPath(path);
            }
            p.setBrush(color);p.setPen(QPen(QColor("#fafafa"),1));p.drawEllipse(a,4.,4.);p.drawEllipse(b,4.,4.);
        }
        QVector<QRectF> occupied;
        struct Label { QPointF point; QString text; QColor bg,fg; };
        QVector<Label> labels;
        for(int i=0;i<int(state->comps.size());i++){
            const auto& c=state->comps[i];auto a=ptOf(c.a),b=ptOf(c.b);
            QPointF m=(a+b)*.5;
            p.setPen(QPen(QColor("#82909e"),3));p.drawLine(a,b);
            p.setPen(Qt::NoPen);p.setBrush(QColor("#667787"));p.drawEllipse(a,3.,3.);p.drawEllipse(b,3.,3.);
            p.save();p.translate(m);p.rotate(-QLineF(a,b).angle());
            bool diode=c.kind=="D"||c.kind=="ZENER";
            const double half=std::clamp(QLineF(a,b).length()*.37,6.,diode?14.:20.);
            const QRectF body(-half,-6,half*2,12);
            QColor color=c.kind=="R"?QColor("#e5c28e"):diode?QColor("#262d39"):
                         c.kind=="LED"?QColor(QString::fromStdString(c.ledHex)):
                         (c.kind=="CP"||c.kind=="C")?QColor("#22588f"):QColor("#474f62");
            if(!c.failure.empty())color=QColor("#b32338");
            if(i==selected)box(body.adjusted(-3,-2,3,2),QColor("#25b9d3"),5);
            QLinearGradient g(0,-6,0,6);g.setColorAt(0,color.darker(140));g.setColorAt(.35,color.lighter(140));g.setColorAt(1,color.darker(160));
            p.setBrush(g); p.setPen(QPen(color.darker(170),.8));p.drawRoundedRect(body,3,3);
            if(diode || c.kind=="CP"){
                box(QRectF(half-6,-6,4,12),QColor("#eef2ef"),.5);
                if(c.kind=="CP"){font(11);p.setPen(Qt::white);p.drawText(QRectF(-half,-8,12,16),Qt::AlignCenter,"+");}
            } else if(c.kind=="R" && c.nominal>0 && half>=11){
                static const QColor bands[]={"#13171d","#743721","#b22a27","#f47710","#f1c31e","#168547","#2a54b4","#7957ad","#838790","#ffffff","#cda338","#a7b2c3"};
                int exp=int(std::floor(std::log10(c.nominal)))-1;
                int digits=qRound(c.nominal/std::pow(10.,exp));
                const int tol=std::abs(c.tolPct-1)<1e-6?1:std::abs(c.tolPct-2)<1e-6?2:
                              std::abs(c.tolPct-5)<1e-6?10:std::abs(c.tolPct-10)<1e-6?11:-1;
                if(digits>=10 && digits<=99 && exp>=-2 && exp<=9 &&
                   std::abs(digits*std::pow(10.,exp)-c.nominal)<c.nominal*1e-6) {
                    int values[]={digits/10,digits%10,exp<0?9-exp:exp,tol};
                    for(int j=0;j<(tol<0?3:4);++j)box(QRectF((-0.75+j*.4+(j==3?.25:0))*half,-6,2.8,12),bands[values[j]],.4);
                }
            }
            auto br=world.inverted().mapRect(p.transform().mapRect(body));
            bodies.push_back(br.adjusted(-2,-2,2,2));occupied.push_back(bodies.last());
            p.restore();
            labels.push_back({m,QString::fromStdString(c.id),i==selected?QColor("#0b6890"):QColor("#233348"),Qt::white});
        }
        auto probe=[&](const std::string& ep,QColor col,QString title,QColor ink) {
            if(ep.empty())return;
            auto a=ptOf(ep);
            p.setPen(QPen(ink,1));p.setBrush(col);p.drawEllipse(a,4.7,4.7);
            occupied.push_back(QRectF(a-QPointF(5,5),QSizeF(10,10)));
            labels.push_back({a,title,col,ink});
        };
        if(sc.probe1!="off"){probe(sc.tip1,"#ffe054","CH1",Qt::black);probe(sc.gnd1,"#65758d","G1",Qt::white);}
        if(sc.probe2!="off"){probe(sc.tip2,"#32d7fa","CH2",Qt::black);probe(sc.gnd2,"#485569","G2",Qt::white);}
        probe(state->dmm.probeR,"#ac2034",state->dmm.lowJack?"mA":"V+",Qt::white);probe(state->dmm.probeB,"#172131","COM",Qt::white);
        font(12);
        for(const auto& label:labels) {
            double w=p.fontMetrics().horizontalAdvance(label.text)+10.;
            QRectF r;
            for(int k=0;k<72 && r.isEmpty();++k){
                double a=6.28318530718*(k%8)/8.;
                auto xy=label.point+QPointF(std::cos(a)*(w*.5+12+16*(k/8)),std::sin(a)*(19+16*(k/8)));
                auto q=QRectF(xy-QPointF(w*.5,8),QSizeF(w,16));
                if(q.left()<left+19||q.right()>right-19||q.top()<top-15||q.bottom()>bottom+15)continue;
                if(std::none_of(occupied.begin(),occupied.end(),[&](const QRectF& t){return q.intersects(t);})) r=q;
            }
            if(r.isEmpty())continue;
            occupied.push_back(r.adjusted(-2,-2,2,2));
            p.setPen(QPen(label.bg.darker(128),1.2));
            p.drawLine(label.point+(r.center()-label.point)*.3,r.center());
            box(r,label.bg,3);p.setPen(label.fg);p.drawText(r,Qt::AlignCenter,label.text);
        }
    }
};

// Gráfica vectorial 2D compacta para Bode/AC, Control y Señales en lab_gui (paridad D2)
struct CurvePlot2D : QWidget {
    QString title;
    QString summary;
    QString xLabel, primaryLabel, secondaryLabel;
    QString provenance;
    std::vector<double> xs, ys, ys2;
    bool logX = false;
    bool commonScale = false;
    bool smithMode = false;
    double swrRadius = 0.0;
    std::size_t cursor = 0;
    QPushButton* tableButton = nullptr;

    CurvePlot2D() {
        setMinimumHeight(210);
        setFocusPolicy(Qt::StrongFocus);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    bool hasCurve() const { return xs.size() >= 2 && xs.size() == ys.size(); }
    bool hasSecond() const { return hasCurve() && xs.size() == ys2.size(); }
    static QString number(double x) {
        return std::isfinite(x) ? QString::number(x, 'g', 7) : QStringLiteral("—");
    }
    QString cursorText() const {
        if (!hasCurve() || cursor >= xs.size()) return {};
        return QString("%1 %2  ·  %3 %4").arg(xLabel, number(xs[cursor]), primaryLabel, number(ys[cursor]))
            + (hasSecond() ? QString("  ·  %1 %2").arg(secondaryLabel, number(ys2[cursor])) : QString{});
    }
    void refresh() {
        if (!hasCurve() || cursor >= xs.size()) cursor = 0;
        if (tableButton) tableButton->setEnabled(hasCurve());
        setAccessibleName(title);
        const QString info = QStringList{provenance, summary, cursorText()}.filter(QRegularExpression(".+")).join("\n");
        setAccessibleDescription(info);
        setToolTip(info);
        update();
    }
    void clearCurve(const QString& newTitle, const QString& message) {
        xs.clear(); ys.clear(); ys2.clear(); provenance.clear();
        smithMode = false; logX = false; commonScale = false;
        cursor = 0; swrRadius = 0.;
        xLabel.clear(); primaryLabel.clear(); secondaryLabel.clear();
        title = newTitle; summary = message;
        refresh();
    }
    void keyPressEvent(QKeyEvent* event) override {
        if (hasCurve()) {
            switch(event->key()) {
                case Qt::Key_Left: if (cursor > 0) --cursor; break;
                case Qt::Key_Right: if (cursor+1 < xs.size()) ++cursor; break;
                case Qt::Key_Home: cursor = 0; break;
                case Qt::Key_End: cursor = xs.size()-1; break;
                default: QWidget::keyPressEvent(event); return;
            }
            refresh();
            event->accept();
        } else QWidget::keyPressEvent(event);
    }
    QPushButton* makeTableButton() {
        tableButton = new QPushButton("Tabla de datos");
        tableButton->setEnabled(false);
        connect(tableButton, &QPushButton::clicked, this, [this] {
            if (!hasCurve()) return;
            QDialog dlg(this);
            dlg.setWindowTitle(title);
            auto* box = new QVBoxLayout(&dlg);
            auto* legend = new QLabel(&dlg);
            legend->setTextFormat(Qt::PlainText);
            legend->setWordWrap(true);
            legend->setText(provenance.isEmpty() ? summary : provenance + "\n" + summary);
            box->addWidget(legend);
            auto* table = new QTableWidget(int(xs.size()), hasSecond() ? 3 : 2, &dlg);
            table->setAccessibleName("Muestras de " + title);
            table->setEditTriggers(QAbstractItemView::NoEditTriggers);
            table->setSelectionBehavior(QAbstractItemView::SelectRows);
            table->setSelectionMode(QAbstractItemView::SingleSelection);
            table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
            table->setAlternatingRowColors(true);
            QStringList headers{xLabel, primaryLabel};
            if (hasSecond()) headers << secondaryLabel;
            table->setHorizontalHeaderLabels(headers);
            for (int i = 0; i < table->rowCount(); ++i) {
                table->setItem(i, 0, new QTableWidgetItem(number(xs[i])));
                table->setItem(i, 1, new QTableWidgetItem(number(ys[i])));
                if (hasSecond()) table->setItem(i, 2, new QTableWidgetItem(number(ys2[i])));
            }
            table->setCurrentCell(int(cursor), 0);
            box->addWidget(table);
            connect(table, &QTableWidget::currentCellChanged, &dlg, [this](int row, int, int, int) {
                if (row >= 0 && row < int(xs.size())) { cursor = std::size_t(row); refresh(); }
            });
            auto* close = new QDialogButtonBox(QDialogButtonBox::Close);
            connect(close, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
            box->addWidget(close);
            dlg.resize(QSize(690, 480).boundedTo(screen()->availableGeometry().size()-QSize(40,80)));
            dlg.exec();
        });
        return tableButton;
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), QColor(18, 26, 38));
        p.setPen(hasFocus() ? QPen(QColor(255,211,94), 3.) : QPen(QColor(56, 76, 102)));
        p.drawRect(rect().adjusted(0, 0, -1, -1));
        p.setPen(QColor(225, 238, 252));
        p.setFont(QFont("Segoe UI", 9, QFont::DemiBold));
        p.drawText(10, 18, p.fontMetrics().elidedText(title, Qt::ElideRight, width()-20));
        if (!hasCurve()) {
            p.drawText(rect().adjusted(14,30,-14,-10), Qt::AlignCenter | Qt::TextWordWrap, summary);
            return;
        }

        const QRectF g(69, 29, std::max(40, width() - 86), std::max(40, height() - 99));
        p.fillRect(g, QColor(11, 18, 28));
        p.setPen(QColor(40, 58, 80));
        p.drawRect(g);

        if (smithMode && xs.size() >= 2 && ys.size() == xs.size()) {
            const QPointF c = g.center();
            const double R = std::min(g.width(), g.height()) * 0.44;
            p.setPen(QColor(82, 112, 148));
            p.drawEllipse(c, R, R);
            p.drawLine(QPointF(c.x() - R, c.y()), QPointF(c.x() + R, c.y()));
            for (double r : {0.5, 1.0, 2.0}) {
                const double rr = R / (1.0 + r);
                p.setPen(QColor(46, 68, 92));
                p.drawEllipse(QPointF(c.x() + R * (r / (1.0 + r)), c.y()), rr, rr);
            }
            if (swrRadius > 0.0) {
                p.setPen(QPen(QColor(240, 182, 90), 1.2, Qt::DashLine));
                p.drawEllipse(c, swrRadius * R, swrRadius * R);
            }
            QPainterPath path;
            for (std::size_t i = 0; i < xs.size(); ++i) {
                const QPointF pt(c.x() + xs[i] * R, c.y() - ys[i] * R);
                if (i == 0) path.moveTo(pt); else path.lineTo(pt);
            }
            p.setPen(QPen(QColor(96, 184, 255), 2.0));
            p.drawPath(path);
            p.setBrush(QColor(255,211,94));
            p.drawEllipse(QPointF(c.x()+xs[cursor]*R, c.y()-ys[cursor]*R), 4., 4.);
        } else if (xs.size() >= 2 && ys.size() == xs.size()) {
            double minX = logX ? std::log10(std::max(1e-4, xs.front())) : xs.front();
            double maxX = logX ? std::log10(std::max(1e-4, xs.back())) : xs.back();
            if (std::abs(maxX - minX) < 1e-9) { minX -= 1; maxX += 1; }
            const bool split = hasSecond() && !commonScale;
            const double h = split ? (g.height()-10.)/2. : g.height();
            const QRectF first(g.x(),g.y(),g.width(),h);
            const QRectF second(g.x(),g.bottom()-h,g.width(),h);
            auto mapX = [&](std::size_t i) {
                const double x = logX ? std::log10(std::max(1e-4, xs[i])) : xs[i];
                return g.left() + (x - minX)/(maxX - minX)*g.width();
            };
            auto drawSeries = [&](const std::vector<double>& yv, const QRectF& r, bool extra) {
                double loY = INFINITY, hiY = -INFINITY;
                const auto include = [&](const auto& v) {
                    for (double y : v) if (std::isfinite(y)) { loY = std::min(loY,y); hiY = std::max(hiY,y); }
                };
                include(yv);
                if (hasSecond() && commonScale) include(extra ? ys : ys2);
                if (!std::isfinite(loY) || !std::isfinite(hiY)) return;
                if (std::abs(hiY-loY) < 1e-12) { loY -= 1.; hiY += 1.; }
                const QColor color = extra ? QColor(103,226,181) : QColor(123,202,255);
                if (!extra || split) {
                    p.setPen(QColor(56, 76, 102)); p.drawRect(r);
                    p.drawLine(QPointF(r.left(),r.center().y()), QPointF(r.right(),r.center().y()));
                    p.setPen(color);
                    const auto axisText=[&](double v) { return QString::number(v,'g',3); };
                    p.drawText(QRectF(0,r.top(),63,17), Qt::AlignRight | Qt::AlignVCenter, axisText(hiY));
                    p.drawText(QRectF(0,r.bottom()-17,63,17), Qt::AlignRight | Qt::AlignVCenter, axisText(loY));
                    p.drawText(QRectF(0,r.center().y()-9,63,18), Qt::AlignRight | Qt::AlignVCenter,
                               extra ? secondaryLabel : primaryLabel);
                }
                QPainterPath path;
                bool start = true;
                for (std::size_t i = 0; i < xs.size(); ++i) {
                    if (!std::isfinite(yv[i]) || !std::isfinite(xs[i])) { start = true; continue; }
                    const double px = mapX(i);
                    const double py = r.bottom()-(yv[i]-loY)/(hiY-loY)*r.height();
                    // Never draw false vertical transitions across wrapped phase.
                    if (start || (logX && extra && std::abs(yv[i]-yv[i-1])>180.))
                        path.moveTo(px,py);
                    else path.lineTo(px,py);
                    start = false;
                }
                p.setPen(QPen(color, extra ? 1.6 : 2.0, extra ? Qt::DashLine : Qt::SolidLine));
                p.drawPath(path);
            };
            p.setFont(QFont("Consolas", 9));
            drawSeries(ys, first, false);
            if (hasSecond()) drawSeries(ys2, second, true);
            p.setPen(QPen(QColor(255,211,94),1.,Qt::DotLine));
            p.drawLine(QPointF(mapX(cursor),g.top()), QPointF(mapX(cursor),g.bottom()));
            p.setPen(QColor(180,205,232));
            p.drawText(QRectF(g.left(),g.bottom()+2,g.width(),18), Qt::AlignLeft, number(xs.front()));
            p.drawText(QRectF(g.left(),g.bottom()+2,g.width(),18), Qt::AlignHCenter, xLabel);
            p.drawText(QRectF(g.left(),g.bottom()+2,g.width(),18), Qt::AlignRight, number(xs.back()));
        }
        p.setPen(QColor(175, 200, 224));
        p.setFont(QFont("Consolas", 9));
        p.drawText(10, height()-29, p.fontMetrics().elidedText(summary, Qt::ElideRight, width()-20));
        p.setPen(QColor(255,211,94));
        p.drawText(10, height()-10, p.fontMetrics().elidedText(cursorText(), Qt::ElideRight, width()-20));
    }
};

class MainWindow2D : public QMainWindow {
public:
    LabBenchState state;
    LabBenchOutput out;

    ScopeDisplay2D* scopeDisp = nullptr;
    VfdWidget* dmmVfd = nullptr;
    BreadboardCanvas2D* boardCanvas = nullptr;
    QLabel* solverLbl = nullptr;
    QLabel* psuReadoutLbl = nullptr;
    QLabel* rubricLbl = nullptr;
    QTableWidget* diagTable = nullptr;
    QComboBox* presetCombo = nullptr;
    QComboBox* areaCombo = nullptr;
    QComboBox* labCombo = nullptr;
    CurvePlot2D* bodePlot = nullptr;
    QLabel* bodeContext = nullptr;
    CurvePlot2D* suitePlot = nullptr;
    QComboBox* suiteMode = nullptr;
    QPushButton* btnSweep = nullptr;
    QPushButton* btnRunSuite = nullptr;
    QTabWidget* tabs = nullptr;
    QPlainTextEdit* digitalLog = nullptr;
    QComboBox* solverCombo = nullptr;
    QComboBox* dmmModeCombo = nullptr;
    QComboBox* dmmJackCombo = nullptr;
    QPushButton* dmmLeads = nullptr;
    QPushButton* repair = nullptr;
    std::string parkedRed, parkedBlack;
    QComboBox* probeCombo = nullptr;
    QComboBox* genWaveCombo = nullptr;
    QDoubleSpinBox* psuCh1V = nullptr;
    QDoubleSpinBox* psuCh1I = nullptr;
    QDoubleSpinBox* psuCh2V = nullptr;
    QDoubleSpinBox* psuCh2I = nullptr;
    QComboBox* psuModeCombo = nullptr;
    QCheckBox* psuFineBox = nullptr;
    QCheckBox* psuSetViewBox = nullptr;
    QCheckBox* psuLockBox = nullptr;
    QComboBox* genChCombo = nullptr;
    QComboBox* genVariantCombo = nullptr;
    QDoubleSpinBox* genFreqSpin = nullptr;
    QDoubleSpinBox* genVppSpin = nullptr;
    QDoubleSpinBox* genOffSpin = nullptr;
    QDoubleSpinBox* genPhaseSpin = nullptr;
    QDoubleSpinBox* genDutySpin = nullptr;
    QCheckBox* genLoad50Box = nullptr;
    QComboBox* genModCombo = nullptr;
    QCheckBox* genSweepBox = nullptr;
    QCheckBox* genBurstBox = nullptr;
    QComboBox* probe2Combo = nullptr;
    QCheckBox* ch1Box = nullptr;
    QCheckBox* ch2Box = nullptr;
    QComboBox* coup1Combo = nullptr;
    QComboBox* coup2Combo = nullptr;
    QCheckBox* inv1Box = nullptr;
    QCheckBox* inv2Box = nullptr;
    QCheckBox* bwBox = nullptr;
    QComboBox* vdiv1Combo = nullptr;
    QComboBox* vdiv2Combo = nullptr;
    QComboBox* sdivCombo = nullptr;
    QDoubleSpinBox* trigSpin = nullptr;
    QComboBox* trigSlopeCombo = nullptr;
    QComboBox* mathCombo = nullptr;
    QCheckBox* fftBox = nullptr;
    QComboBox* acqCombo = nullptr;
    QCheckBox* runBox = nullptr;
    QCheckBox* dmmHoldBox = nullptr;
    QCheckBox* dmmRelBox = nullptr;
    QCheckBox* dmmMinMaxBox = nullptr;
    QComboBox* dmmRateCombo = nullptr;
    QCheckBox* psuOnBox = nullptr;
    QCheckBox* genOnBox = nullptr;
    QCheckBox* xyBox = nullptr;
    bool updatingUi = false;
    QCheckBox* darkBox = nullptr;
    QPushButton* rubricDetails = nullptr;
    QJsonObject preservedExtras; // Preserves schematicEditor & instanceFootprints from 3D saves
    // A drawing and its physical footprints travel with exactly one topology.
    // The parked endpoints belong to this same document, not the next one.
    struct Snapshot {
        LabBenchState bench;
        QJsonObject extras;
        std::string red, black;
    };
    bool hasTopology = false;
    std::vector<Snapshot> undoStack;
    std::vector<Snapshot> redoStack;
    std::optional<lab::electronics::TecLabEvaluation> rubric;
    QAction* undoAct = nullptr;
    QAction* redoAct = nullptr;
    void pushUndo() {
        undoStack.push_back({state, preservedExtras, parkedRed, parkedBlack});
        if (undoStack.size() > 64) undoStack.erase(undoStack.begin());
        redoStack.clear();
        if (undoAct) undoAct->setEnabled(!undoStack.empty());
        if (redoAct) redoAct->setEnabled(!redoStack.empty());
    }
    void restoreTopology(std::vector<Snapshot>& from, std::vector<Snapshot>& to) {
        if (from.empty()) return;
        to.push_back({state, preservedExtras, parkedRed, parkedBlack});
        auto next = std::move(from.back());
        from.pop_back();
        // Undoing a circuit change cannot replace or trip a meter fuse.
        next.bench.dmm.fuseOpen = state.dmm.fuseOpen;
        next.bench.dmm2.fuseOpen = state.dmm2.fuseOpen;
        state = std::move(next.bench);
        preservedExtras = std::move(next.extras);
        resetSelection();
        parkedRed = std::move(next.red);
        parkedBlack = std::move(next.black);
        recompute();
        if (undoAct) undoAct->setEnabled(!undoStack.empty());
        if (redoAct) redoAct->setEnabled(!redoStack.empty());
    }
    void undo2D() { restoreTopology(undoStack, redoStack); }
    void redo2D() { restoreTopology(redoStack, undoStack); }
    void appearance(bool dark) {
        const QString sheet=QString(R"(
            QMainWindow, QWidget#desk { background: %1; }
            QWidget { color:%2; font-family:"Segoe UI"; font-size:12px; }
            QGroupBox, QFrame#toolbar { background:%3; border:1px solid %4; border-radius:9px; }
            QGroupBox { margin-top:0px; padding:22px 2px 2px 2px; font-weight:600; }
            QGroupBox::title { subcontrol-origin:margin; left:11px; top:7px; color:%5; }
            QLabel#brand { font-size:14px; color:%5; font-weight:700; }
            QLabel#quiet { color:%6; font-size:11px; }
            QComboBox,QDoubleSpinBox,QPushButton,QToolButton,QLineEdit {
                min-height:21px; border-radius:4px; border:1px solid %4;
                background:%7; color:%2; padding:1px 6px; }
            QComboBox:hover,QDoubleSpinBox:hover,QPushButton:hover,QToolButton:hover { border-color:%5; }
            QComboBox:focus,QDoubleSpinBox:focus,QPushButton:focus,QToolButton:focus { border:1px solid %5; }
            QPushButton:disabled { color:%6; background:%3; }
            QToolButton::menu-indicator { image:none; }
            QComboBox QAbstractItemView,QMenu,QToolTip {
                color:%2; background:%3; border:1px solid %4; selection-background-color:%5; selection-color:%3; }
            QMenu::item {padding:6px 18px;} QMenu::item:selected {background:%7;color:%5;}
            QCheckBox { spacing:5px; padding:1px; }
            QCheckBox::indicator { width:12px;height:12px;border:1px solid %6; border-radius:3px; background:%7; }
            QCheckBox::indicator:checked { background:#087e83; border:2px solid #68c0c0; width:10px; height:10px; }
            QTableWidget { background:%3; alternate-background-color:%7; border:1px solid %4; border-radius:6px;
                           selection-background-color:#126e7e; selection-color:#ffffff; }
            QTableWidget::item {padding-left:4px; padding-right:4px;}
            QHeaderView::section {background:%7; color:%6; padding:4px; font-size:11px; font-weight:600;
                                   border:0; border-bottom:1px solid %4; }
            QSplitter::handle {background:%1;}
            QSplitter::handle:hover {background:%5;}
            QTabWidget::pane { background:%3; border:1px solid %4; border-radius:6px; top:-1px; }
            QTabBar::tab { background:%7; color:%6; border:1px solid %4; border-bottom:none;
                           border-top-left-radius:5px; border-top-right-radius:5px;
                           padding:5px 12px; margin-right:2px; font-weight:500; }
            QTabBar::tab:!selected { background:%1; color:%6; margin-top:2px; }
            QTabBar::tab:!selected:hover { background:%7; color:%2; border-color:%5; }
            QTabBar::tab:selected { background:%3; color:%5; border-color:%5; font-weight:600; }
            QTabBar::tab:selected:focus { border:2px solid %5; padding:4px 11px; }
            QDialog {background:%3;}
            QPlainTextEdit {background:%7; color:%2; border:1px solid %4; selection-color:%3; selection-background-color:%5;}
            QPlainTextEdit:focus {border-color:%5;}
        )").arg(dark?"#0c1520":"#edf2f6",dark?"#e3edf7":"#122f42",dark?"#182636":"#ffffff",
                dark?"#354658":"#d2dee8",dark?"#6be1d6":"#036970",dark?"#b9cbdc":"#486579",
                dark?"#213348":"#f5f8fb");
        setStyleSheet(sheet);
    }
    void editComponent(int i) {
        if(i<0 || i>=int(state.comps.size())) return;
        auto& c=state.comps[i];
        QString unit; double factor=1.;
        if(c.kind=="R") unit="Ω";
        else if(c.kind=="C"||c.kind=="CP") { unit="µF"; factor=1e6; }
        else if(c.kind=="L") { unit="mH"; factor=1e3; }
        else {
            QMessageBox::information(this,QString::fromStdString(c.id),
                QString::fromStdString(c.kind+"  "+c.subtype+"\n"+endpointLabel(c.a)+"  →  "+endpointLabel(c.b)));
            return;
        }
        bool ok=false;
        double val=QInputDialog::getDouble(this,QString::fromStdString(c.id),
            "Valor nominal ("+unit+")",c.nominal*factor,.000001,1e9,6,&ok);
        if(!ok)return;
        pushUndo();
        const auto ratio=c.nominal>0?c.actual/c.nominal:1.;
        c.nominal=val/factor;c.actual=c.nominal*ratio;
        recompute();
    }

    MainWindow2D() {
        setWindowTitle("Emulador de Electrónica  |  Suite de Laboratorio  ·  Consola 2D");
        auto* central = new QWidget(this);
        central->setObjectName("desk");
        setCentralWidget(central);
        auto* root = new QVBoxLayout(central);
        root->setContentsMargins(10, 9, 10, 7);
        root->setSpacing(7);
        auto* bar=new QFrame;
        bar->setObjectName("toolbar");
        auto* topRow = new QHBoxLayout(bar);
        topRow->setContentsMargins(10,7,10,7);
        topRow->setSpacing(8);
        auto* brand=new QLabel("LAB   /   2D");
        brand->setObjectName("brand");
        topRow->addWidget(brand);
        root->addWidget(bar);

        presetCombo = new QComboBox();
        presetCombo->addItems({
            "0 · Divisor de 10 V", "1 · RC tau=1s", "2 · Puente Wheatstone",
            "3 · Rectificador 1N4148", "4 · Límite corriente CC", "5 · Dos cargas de 50 Ω",
            "6 · Corriente en serie", "7 · Error de conexión", "8 · LED y polaridad",
            "9 · LED RGB", "10 · Lab 8 / RC", "11 · Sensor NTC",
            "12 · Mesa vacía", "13 · RC Paso 5V", "14 · Lab 8 Completo + Math"
        });
        connect(presetCombo, QOverload<int>::of(&QComboBox::activated), [this](int idx) { loadPreset(idx); });

        areaCombo = new QComboBox();
        areaCombo->addItem("Todas (01–09)", QString());
        for (const auto& a : lab::curriculum::tecAreasCatalog()) {
            areaCombo->addItem(QString::fromStdString(a.name), QString::fromStdString(a.code));
        }
        labCombo = new QComboBox();
        auto refillLabs = [this](const QString& areaCode) {
            labCombo->clear();
            labCombo->addItem("Seleccionar práctica", QString());
            for (const auto& exp : lab::curriculum::tecCurriculumCatalog()) {
                if (exp.benchKind != lab::curriculum::BenchKind::BreadboardCircuit &&
                    exp.benchKind != lab::curriculum::BenchKind::AcBodeBench) continue;
                if (!areaCode.isEmpty() && exp.areaCode != areaCode.toStdString()) continue;
                labCombo->addItem(QString("%1 · %2").arg(QString::fromStdString(exp.courseCode),
                                                         QString::fromStdString(exp.title)),
                                  QString::fromStdString(exp.id));
            }
        };
        refillLabs(QString());
        connect(areaCombo, QOverload<int>::of(&QComboBox::activated), [this, refillLabs](int idx) {
            refillLabs(areaCombo->itemData(idx).toString());
        });
        connect(labCombo, QOverload<int>::of(&QComboBox::activated), [this](int idx) {
            QString lid = labCombo->itemData(idx).toString();
            if (!lid.isEmpty()) loadTecLab(lid);
            else labCombo->setCurrentIndex(std::max(0,labCombo->findData(QString::fromStdString(state.tecLabId))));
        });

        solverCombo = new QComboBox();
        solverCombo->addItems({"mna", "ngspice", "crosscheck"});
        connect(solverCombo, QOverload<int>::of(&QComboBox::activated), [this](int) {
            state.solverBackend = solverCombo->currentText().toStdString();
            recompute();
        });

        presetCombo->setPlaceholderText("Práctica");
        for(auto* box:{presetCombo,areaCombo,labCombo}) {
            box->setMinimumContentsLength(13);
            box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            box->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
            box->setMinimumWidth(125);
        }
        presetCombo->setAccessibleName("Montaje de ejemplo");
        areaCombo->setAccessibleName("Área curricular de la práctica");
        labCombo->setAccessibleName("Práctica");
        solverCombo->setAccessibleName("Motor de simulación");
        auto* fileMenu=new QMenu(this);
        auto add=[&](QString name, QKeySequence key, void(MainWindow2D::*fn)()) {
            auto* a=fileMenu->addAction(name);
            a->setShortcut(key);addAction(a);
            connect(a,&QAction::triggered,this,fn);
        };
        add("Abrir banco JSON",QKeySequence::Open,&MainWindow2D::loadJson);
        add("Guardar banco JSON",QKeySequence::Save,&MainWindow2D::saveJson);
        add("Importar archivo técnico (.ms14/.slx/.m/.vcd/.asm/.ggb/.stl)…",{},&MainWindow2D::importTecArtifact);
        fileMenu->addSeparator();
        add("Exportar a KiCad 10…",{},&MainWindow2D::exportKiCad);
        add("Exportar esquema SVG…",{},&MainWindow2D::exportSvg);
        add("Exportar a SPICE…",{},&MainWindow2D::exportSpice);
        add("Exportar informe HTML/MD…",{},&MainWindow2D::exportReport);
        fileMenu->addSeparator();
        undoAct = fileMenu->addAction("Deshacer");
        undoAct->setShortcut(QKeySequence::Undo); undoAct->setEnabled(false); addAction(undoAct);
        connect(undoAct, &QAction::triggered, this, &MainWindow2D::undo2D);
        redoAct = fileMenu->addAction("Rehacer");
        redoAct->setShortcut(QKeySequence::Redo); redoAct->setEnabled(false); addAction(redoAct);
        connect(redoAct, &QAction::triggered, this, &MainWindow2D::redo2D);
        auto* file=new QToolButton;
        file->setText("Archivo  ▾");file->setMenu(fileMenu);file->setPopupMode(QToolButton::InstantPopup);
        repair=new QPushButton("Reparar fallos");
        connect(repair,&QPushButton::clicked,this,[this]{lab::repairAllFaults(state);recompute();});
        topRow->addWidget(file);
        topRow->addWidget(presetCombo,2);
        topRow->addWidget(areaCombo,2);
        topRow->addWidget(labCombo,3);
        topRow->addWidget(new QLabel("Motor"));
        topRow->addWidget(solverCombo);
        topRow->addWidget(repair);
        darkBox=new QCheckBox("Oscuro");
        connect(darkBox,&QCheckBox::toggled,this,&MainWindow2D::appearance);
        topRow->addWidget(darkBox);
        auto* full=new QShortcut(QKeySequence(Qt::Key_F11),this);
        connect(full,&QShortcut::activated,this,[this]{if(isFullScreen())showNormal();else showFullScreen();});

        // Panel principal: instrumentos arriba + protoboard y diagnósticos abajo
        auto* midSplit = new QSplitter(Qt::Horizontal);

        // Izquierda: GDS-1202B + GDM-8341
        auto* leftPanel = new QWidget();
        auto* leftLay = new QVBoxLayout(leftPanel);
        leftLay->setContentsMargins(0, 0, 0, 0);

        auto* scopeGrp = new QGroupBox("Osciloscopio   /   GW Instek GDS-1202B");
        auto* scopeLay = new QVBoxLayout(scopeGrp);
        scopeDisp = new ScopeDisplay2D();
        scopeDisp->setAccessibleName("Osciloscopio GDS-1202B");
        scopeLay->addWidget(scopeDisp);
        auto* scopeCtrls = new QHBoxLayout();
        ch1Box = new QCheckBox("CH1");
        connect(ch1Box, &QCheckBox::toggled, [this](bool v) { if (!updatingUi) { state.scope.ch1On = v; recompute(false); } });
        probeCombo = new QComboBox();
        probeCombo->setAccessibleName("Sonda del canal 1");
        probeCombo->addItems({"off", "bnc", "1x", "10x"});
        connect(probeCombo, QOverload<int>::of(&QComboBox::activated), [this](int) {
            state.scope.probe1 = probeCombo->currentText().toStdString();
            state.scope.screenAttn1 = (state.scope.probe1 == "10x") ? 10 : 1;
            recompute();
        });
        ch2Box = new QCheckBox("CH2");
        connect(ch2Box, &QCheckBox::toggled, [this](bool v) { if (!updatingUi) { state.scope.ch2On = v; recompute(false); } });
        probe2Combo = new QComboBox();
        probe2Combo->setAccessibleName("Sonda del canal 2");
        probe2Combo->addItems({"off", "bnc", "1x", "10x"});
        connect(probe2Combo, QOverload<int>::of(&QComboBox::activated), [this](int) {
            state.scope.probe2 = probe2Combo->currentText().toStdString();
            state.scope.screenAttn2 = (state.scope.probe2 == "10x") ? 10 : 1;
            recompute();
        });
        coup1Combo = new QComboBox(); coup1Combo->addItems({"DC", "AC", "GND"});
        coup1Combo->setToolTip("Acoplamiento CH1");
        connect(coup1Combo, QOverload<int>::of(&QComboBox::activated), [this](int idx) { state.scope.coupling1 = idx; recompute(false); });
        coup2Combo = new QComboBox(); coup2Combo->addItems({"DC", "AC", "GND"});
        coup2Combo->setToolTip("Acoplamiento CH2");
        connect(coup2Combo, QOverload<int>::of(&QComboBox::activated), [this](int idx) { state.scope.coupling2 = idx; recompute(false); });
        inv1Box = new QCheckBox("Inv1");
        connect(inv1Box, &QCheckBox::toggled, [this](bool v) { if (!updatingUi) { state.scope.invert1 = v; recompute(false); } });
        inv2Box = new QCheckBox("Inv2");
        connect(inv2Box, &QCheckBox::toggled, [this](bool v) { if (!updatingUi) { state.scope.invert2 = v; recompute(false); } });
        bwBox = new QCheckBox("BW 20M");
        connect(bwBox, &QCheckBox::toggled, [this](bool v) { if (!updatingUi) { state.scope.bwLimit = v; recompute(false); } });
        scopeCtrls->addWidget(ch1Box);
        scopeCtrls->addWidget(probeCombo);
        scopeCtrls->addWidget(coup1Combo);
        scopeCtrls->addWidget(inv1Box);
        scopeCtrls->addWidget(ch2Box);
        scopeCtrls->addWidget(probe2Combo);
        scopeCtrls->addWidget(coup2Combo);
        scopeCtrls->addWidget(inv2Box);
        scopeCtrls->addWidget(bwBox);
        scopeCtrls->addStretch();
        scopeLay->addLayout(scopeCtrls);

        auto* scopeCtrls2 = new QHBoxLayout();
        static const double kVdivVals[] = {0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0};
        vdiv1Combo = new QComboBox();
        vdiv2Combo = new QComboBox();
        for (double v : kVdivVals) {
            const QString lbl = v < 1.0 ? QString("%1mV").arg(qRound(v * 1000.0)) : QString("%1V").arg(v, 0, 'g', 3);
            vdiv1Combo->addItem(lbl, v);
            vdiv2Combo->addItem(lbl, v);
        }
        vdiv1Combo->setToolTip("Escala vertical CH1 (V/div)");
        vdiv2Combo->setToolTip("Escala vertical CH2 (V/div)");
        connect(vdiv1Combo, QOverload<int>::of(&QComboBox::activated), [this](int) { state.scope.vdiv1 = vdiv1Combo->currentData().toDouble(); recompute(false); });
        connect(vdiv2Combo, QOverload<int>::of(&QComboBox::activated), [this](int) { state.scope.vdiv2 = vdiv2Combo->currentData().toDouble(); recompute(false); });
        static const double kSdivVals[] = {1e-6, 5e-6, 1e-5, 5e-5, 1e-4, 2e-4, 5e-4, 1e-3, 2e-3, 5e-3, 1e-2, 5e-2, 0.1, 0.5};
        sdivCombo = new QComboBox();
        for (double s : kSdivVals) sdivCombo->addItem(formatSI(s, "s"), s);
        sdivCombo->setToolTip("Base de tiempo (s/div)");
        connect(sdivCombo, QOverload<int>::of(&QComboBox::activated), [this](int) { state.scope.sdiv = sdivCombo->currentData().toDouble(); recompute(false); });
        trigSpin = new QDoubleSpinBox(); trigSpin->setRange(-20.0, 20.0); trigSpin->setDecimals(2); trigSpin->setSingleStep(0.25); trigSpin->setSuffix(" V");
        trigSpin->setToolTip("Nivel de disparo (Trigger)");
        connect(trigSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this](double v) { if (!updatingUi) { state.scope.trigLevel = v; recompute(false); } });
        trigSlopeCombo = new QComboBox(); trigSlopeCombo->addItems({"↑", "↓", "↕"});
        trigSlopeCombo->setToolTip("Flanco de disparo");
        connect(trigSlopeCombo, QOverload<int>::of(&QComboBox::activated), [this](int idx) { state.scope.trigSlope = idx; recompute(false); });
        mathCombo = new QComboBox(); mathCombo->addItems({"Math Off", "1−2", "1+2", "1×2", "1÷2"});
        connect(mathCombo, QOverload<int>::of(&QComboBox::activated), [this](int idx) { state.scope.mathMode = idx; if (idx > 0) state.scope.fftOn = false; recompute(false); });
        fftBox = new QCheckBox("FFT");
        connect(fftBox, &QCheckBox::toggled, [this](bool v) { if (!updatingUi) { state.scope.fftOn = v; recompute(false); } });
        acqCombo = new QComboBox(); acqCombo->addItems({"Sample", "Peak", "Avg", "HiRes"});
        connect(acqCombo, QOverload<int>::of(&QComboBox::activated), [this](int idx) { state.scope.acqMode = idx; state.scope.highResAcq = (idx == 3); recompute(false); });
        xyBox = new QCheckBox("XY");
        connect(xyBox, &QCheckBox::toggled, [this](bool v) { if (!updatingUi) { state.scope.xyMode = v; recompute(false); } });
        runBox = new QCheckBox("Run");
        connect(runBox, &QCheckBox::toggled, [this](bool v) { if (!updatingUi) { state.scope.run = v; recompute(false); } });
        auto* btnSingle = new QPushButton("Single");
        connect(btnSingle, &QPushButton::clicked, [this] { state.scope.run = false; recompute(false); });
        auto* btnAuto = new QPushButton("Autoset");
        connect(btnAuto, &QPushButton::clicked, [this] {
            double v = std::max(0.5, std::max(out.ch1Acq.stats.vpp, std::fabs(out.ch1DisplayedDc)));
            static const double steps[] = {0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0};
            for (double vd : steps) if (vd * 3.2 >= v) { state.scope.vdiv1 = vd; break; }
            recompute(false);
        });
        auto* btnDef = new QPushButton("Default");
        connect(btnDef, &QPushButton::clicked, [this] {
            state.scope.ch1On = true; state.scope.ch2On = false; state.scope.run = true;
            state.scope.vdiv1 = 2.0; state.scope.vdiv2 = 2.0; state.scope.sdiv = 0.001;
            state.scope.coupling1 = 0; state.scope.coupling2 = 0; state.scope.invert1 = state.scope.invert2 = false;
            state.scope.bwLimit = false; state.scope.mathMode = 0; state.scope.fftOn = false; state.scope.xyMode = false;
            state.scope.acqMode = 0; state.scope.trigLevel = 0.0; state.scope.trigSlope = 0;
            recompute(false);
        });
        scopeCtrls2->addWidget(vdiv1Combo);
        scopeCtrls2->addWidget(vdiv2Combo);
        scopeCtrls2->addWidget(sdivCombo);
        scopeCtrls2->addWidget(trigSpin);
        scopeCtrls2->addWidget(trigSlopeCombo);
        scopeCtrls2->addWidget(mathCombo);
        scopeCtrls2->addWidget(fftBox);
        scopeCtrls2->addWidget(acqCombo);
        scopeCtrls2->addWidget(xyBox);
        scopeCtrls2->addWidget(runBox);
        scopeCtrls2->addWidget(btnSingle);
        scopeCtrls2->addWidget(btnAuto);
        scopeCtrls2->addWidget(btnDef);
        scopeLay->addLayout(scopeCtrls2);
        leftLay->addWidget(scopeGrp, 3);

        auto* dmmGrp = new QGroupBox("Multímetro   /   GW Instek GDM-8341");
        auto* dmmLay = new QVBoxLayout(dmmGrp);
        dmmVfd = new VfdWidget();
        dmmVfd->setAccessibleName("Lectura del multímetro GDM-8341");
        dmmLay->addWidget(dmmVfd);
        auto* dmmRow = new QHBoxLayout();
        dmmModeCombo = new QComboBox();
        dmmModeCombo->setAccessibleName("Función del multímetro");
        dmmModeCombo->addItems({"DCV", "ACV", "DCI", "ACI", "OHM", "CONT", "DIODE", "CAP", "FREQ", "PERIOD", "DBM", "DCACV", "DCACI"});
        connect(dmmModeCombo, QOverload<int>::of(&QComboBox::activated), [this](int) {
            state.dmm.mode = dmmModeCombo->currentText().toStdString();
            recompute();
        });
        dmmRow->addWidget(new QLabel("Función:"));
        dmmRow->addWidget(dmmModeCombo);
        dmmJackCombo = new QComboBox();
        dmmJackCombo->addItems({"V/Ω", "0.5 A", "12 A"});
        dmmJackCombo->setAccessibleName("Borne de la punta roja");
        dmmJackCombo->setToolTip("Borne rojo del GDM virtual (V/Ω, 0.5 A fusible T0.5A, 12 A shunt 0.01 Ω)");
        connect(dmmJackCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
            state.dmm.lowJack = (idx == 1);
            state.dmm.highJack = (idx == 2);
            recompute();
        });
        dmmRow->addWidget(dmmJackCombo);
        dmmHoldBox = new QCheckBox("HOLD");
        connect(dmmHoldBox, &QCheckBox::toggled, [this](bool v) { if (!updatingUi) { state.dmm.hold = v; recompute(false); } });
        dmmRelBox = new QCheckBox("REL");
        connect(dmmRelBox, &QCheckBox::toggled, [this](bool v) {
            if (!updatingUi) {
                state.dmm.rel = v;
                if (v && out.dmmConnected) state.dmm.relRef = out.dmmMain.value;
                recompute(false);
            }
        });
        dmmMinMaxBox = new QCheckBox("MIN/MAX");
        connect(dmmMinMaxBox, &QCheckBox::toggled, [this](bool v) {
            if (!updatingUi) {
                state.dmm.minMaxActive = v;
                if (v) { state.dmm.minVal = 1e30; state.dmm.maxVal = -1e30; }
                recompute(false);
            }
        });
        dmmRateCombo = new QComboBox(); dmmRateCombo->addItems({"S", "M", "F"});
        dmmRateCombo->setToolTip("Velocidad de muestreo (Slow / Medium / Fast)");
        connect(dmmRateCombo, QOverload<int>::of(&QComboBox::activated), [this](int idx) {
            state.dmm.detRate = (idx == 0) ? 'S' : (idx == 2 ? 'F' : 'M');
            recompute(false);
        });
        dmmRow->addWidget(dmmHoldBox);
        dmmRow->addWidget(dmmRelBox);
        dmmRow->addWidget(dmmMinMaxBox);
        dmmRow->addWidget(dmmRateCombo);
        dmmRow->addStretch();
        dmmLeads = new QPushButton();
        connect(dmmLeads, &QPushButton::clicked, this, [this] {
            // Swap back the exact contacts of this bench, including a lone probe.
            std::swap(state.dmm.probeR, parkedRed);
            std::swap(state.dmm.probeB, parkedBlack);
            recompute();
        });
        dmmRow->addWidget(dmmLeads);
        dmmLay->addLayout(dmmRow);
        dmmVfd->setMaximumHeight(90);
        leftLay->addWidget(dmmGrp);
        midSplit->addWidget(leftPanel);

        // Derecha: GPE-2323 + Hantek HDG3000B serie + Protoboard 2D + Tabla de diagnósticos
        auto* rightPanel = new QWidget();
        auto* rightLay = new QVBoxLayout(rightPanel);
        rightLay->setContentsMargins(0, 0, 0, 0);

        auto* srcRow = new QHBoxLayout();
        auto* psuGrp = new QGroupBox("Fuente   /   GPE-2323");
        auto* psuForm = new QFormLayout(psuGrp);
        auto* psuTopRow = new QHBoxLayout();
        psuOnBox = new QCheckBox("Salida");
        connect(psuOnBox, &QCheckBox::toggled, [this](bool v) { if (!updatingUi) { state.psu.on = v; recompute(); } });
        psuModeCombo = new QComboBox(); psuModeCombo->addItems({"Indep", "Serie", "Paralelo"});
        connect(psuModeCombo, QOverload<int>::of(&QComboBox::activated), [this](int idx) {
            state.psu.mode = idx;
            state.psu.on = false;
            recompute();
        });
        psuTopRow->addWidget(psuOnBox);
        psuTopRow->addWidget(psuModeCombo);
        psuCh1V = new QDoubleSpinBox(); psuCh1V->setRange(0, 32); psuCh1V->setDecimals(2); psuCh1V->setSingleStep(0.5); psuCh1V->setSuffix(" V");
        connect(psuCh1V, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this](double v) { if (!updatingUi) { state.psu.voltage = v; recompute(); } });
        psuCh1I = new QDoubleSpinBox(); psuCh1I->setRange(0.01, 3.0); psuCh1I->setDecimals(3); psuCh1I->setSingleStep(0.05); psuCh1I->setSuffix(" A");
        connect(psuCh1I, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this](double v) { if (!updatingUi) { state.psu.ilimit = v; recompute(); } });
        psuCh2V = new QDoubleSpinBox(); psuCh2V->setRange(0, 32); psuCh2V->setDecimals(2); psuCh2V->setSingleStep(0.5); psuCh2V->setSuffix(" V");
        connect(psuCh2V, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this](double v) { if (!updatingUi) { state.psu.ch2Voltage = v; recompute(); } });
        psuCh2I = new QDoubleSpinBox(); psuCh2I->setRange(0.01, 3.0); psuCh2I->setDecimals(3); psuCh2I->setSingleStep(0.05); psuCh2I->setSuffix(" A");
        connect(psuCh2I, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this](double v) { if (!updatingUi) { state.psu.ch2Ilimit = v; recompute(); } });
        auto* psuOptRow = new QHBoxLayout();
        psuFineBox = new QCheckBox("Fino");
        connect(psuFineBox, &QCheckBox::toggled, [this](bool v) {
            const double vStep = v ? 0.01 : 0.5;
            const double iStep = v ? 0.001 : 0.05;
            psuCh1V->setSingleStep(vStep); psuCh2V->setSingleStep(vStep);
            psuCh1I->setSingleStep(iStep); psuCh2I->setSingleStep(iStep);
        });
        psuSetViewBox = new QCheckBox("SetView");
        connect(psuSetViewBox, &QCheckBox::toggled, [this](bool) { if (!updatingUi) recompute(false); });
        psuLockBox = new QCheckBox("Lock");
        connect(psuLockBox, &QCheckBox::toggled, [this](bool v) {
            psuCh1V->setEnabled(!v); psuCh1I->setEnabled(!v);
            psuCh2V->setEnabled(!v); psuCh2I->setEnabled(!v);
        });
        psuOptRow->addWidget(psuFineBox);
        psuOptRow->addWidget(psuSetViewBox);
        psuOptRow->addWidget(psuLockBox);
        psuReadoutLbl = new QLabel();
        psuForm->addRow(psuTopRow);
        psuForm->addRow("CH1 V / I:", [&]{ auto* w = new QWidget(); auto* l = new QHBoxLayout(w); l->setContentsMargins(0,0,0,0); l->addWidget(psuCh1V); l->addWidget(psuCh1I); return w; }());
        psuForm->addRow("CH2 V / I:", [&]{ auto* w = new QWidget(); auto* l = new QHBoxLayout(w); l->setContentsMargins(0,0,0,0); l->addWidget(psuCh2V); l->addWidget(psuCh2I); return w; }());
        psuForm->addRow(psuOptRow);
        psuReadoutLbl->setObjectName("quiet");
        psuReadoutLbl->setWordWrap(true);
        psuForm->addRow(psuReadoutLbl);
        srcRow->addWidget(psuGrp, 1);

        auto* genGrp = new QGroupBox("Generador   /   Hantek HDG3000B");
        auto* genForm = new QFormLayout(genGrp);
        auto activeGen = [this]() -> GenState& { return (genChCombo && genChCombo->currentIndex() == 1) ? state.gen2 : state.gen; };
        auto* genTopRow = new QHBoxLayout();
        genChCombo = new QComboBox(); genChCombo->addItems({"CH1", "CH2"});
        connect(genChCombo, QOverload<int>::of(&QComboBox::activated), [this](int) { recompute(false); });
        genOnBox = new QCheckBox("Salida");
        connect(genOnBox, &QCheckBox::toggled, [this, activeGen](bool v) { if (!updatingUi) { activeGen().on = v; recompute(); } });
        genLoad50Box = new QCheckBox("50 Ω");
        connect(genLoad50Box, &QCheckBox::toggled, [this, activeGen](bool v) { if (!updatingUi) { activeGen().load50 = v; recompute(); } });
        genVariantCombo = new QComboBox();
        for (int mhz : {15, 30, 60, 80, 100}) genVariantCombo->addItem(QString("%1 MHz").arg(mhz), mhz);
        genVariantCombo->setCurrentIndex(2); // 60 MHz por defecto
        connect(genVariantCombo, QOverload<int>::of(&QComboBox::activated), [this](int) {
            genFreqSpin->setMaximum(genVariantCombo->currentData().toDouble() * 1e6);
        });
        genTopRow->addWidget(genChCombo);
        genTopRow->addWidget(genOnBox);
        genTopRow->addWidget(genLoad50Box);
        genTopRow->addWidget(genVariantCombo);
        genWaveCombo = new QComboBox();
        genWaveCombo->setAccessibleName("Forma de onda del generador");
        const QStringList names={"Senoidal","Cuadrada","Triangular","Rampa","Pulso","Ruido","Arb","Armónica","Continua"};
        const QStringList codes={"sine","square","triangle","ramp","pulse","noise","arb","harmonic","dc"};
        for(int i=0;i<names.size();++i)genWaveCombo->addItem(names[i],codes[i]);
        connect(genWaveCombo, QOverload<int>::of(&QComboBox::activated), [this, activeGen](int) {
            activeGen().wave = genWaveCombo->currentData().toString().toStdString();
            recompute();
        });
        genFreqSpin = new QDoubleSpinBox(); genFreqSpin->setRange(0.1, 60e6); genFreqSpin->setDecimals(2); genFreqSpin->setSuffix(" Hz");
        connect(genFreqSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this, activeGen](double v) { if (!updatingUi) { activeGen().freq = v; recompute(); } });
        genVppSpin = new QDoubleSpinBox(); genVppSpin->setRange(0.01, 20.0); genVppSpin->setDecimals(2); genVppSpin->setSuffix(" Vpp");
        connect(genVppSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this, activeGen](double v) { if (!updatingUi) { activeGen().vpp = v; recompute(); } });
        genOffSpin = new QDoubleSpinBox(); genOffSpin->setRange(-10.0, 10.0); genOffSpin->setDecimals(2); genOffSpin->setSuffix(" V");
        connect(genOffSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this, activeGen](double v) { if (!updatingUi) { activeGen().offset = v; recompute(); } });
        genPhaseSpin = new QDoubleSpinBox(); genPhaseSpin->setRange(0.0, 360.0); genPhaseSpin->setDecimals(1); genPhaseSpin->setSuffix(" °");
        connect(genPhaseSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this, activeGen](double v) { if (!updatingUi) { activeGen().phaseDeg = v; recompute(); } });
        genDutySpin = new QDoubleSpinBox(); genDutySpin->setRange(1.0, 99.0); genDutySpin->setDecimals(1); genDutySpin->setSuffix(" %");
        connect(genDutySpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this, activeGen](double v) { if (!updatingUi) { activeGen().duty = v / 100.0; recompute(); } });
        auto* genAdvRow = new QHBoxLayout();
        genModCombo = new QComboBox();
        const QStringList modCodes = {"none","am","dsbam","fm","pm","ask","fsk","3fsk","4fsk","psk","bpsk","qpsk","osk","pwm"};
        for (const QString& mc : modCodes) genModCombo->addItem(mc == "none" ? "Mod Off" : mc.toUpper(), mc);
        connect(genModCombo, QOverload<int>::of(&QComboBox::activated), [this, activeGen](int) {
            activeGen().modMode = genModCombo->currentData().toString().toStdString();
            if (activeGen().modMode != "none") { activeGen().sweepOn = false; activeGen().burstOn = false; }
            recompute();
        });
        genSweepBox = new QCheckBox("Sweep");
        connect(genSweepBox, &QCheckBox::toggled, [this, activeGen](bool v) {
            if (!updatingUi) { activeGen().sweepOn = v; if (v) { activeGen().modMode = "none"; activeGen().burstOn = false; } recompute(); }
        });
        genBurstBox = new QCheckBox("Burst");
        connect(genBurstBox, &QCheckBox::toggled, [this, activeGen](bool v) {
            if (!updatingUi) { activeGen().burstOn = v; if (v) { activeGen().modMode = "none"; activeGen().sweepOn = false; } recompute(); }
        });
        auto* btnGenTrig = new QPushButton("Trig");
        connect(btnGenTrig, &QPushButton::clicked, [this, activeGen] { ++activeGen().manualTrigSeq; recompute(); });
        genAdvRow->addWidget(genModCombo);
        genAdvRow->addWidget(genSweepBox);
        genAdvRow->addWidget(genBurstBox);
        genAdvRow->addWidget(btnGenTrig);
        genForm->addRow(genTopRow);
        genForm->addRow("Onda / Freq:", [&]{ auto* w = new QWidget(); auto* l = new QHBoxLayout(w); l->setContentsMargins(0,0,0,0); l->addWidget(genWaveCombo); l->addWidget(genFreqSpin); return w; }());
        genForm->addRow("Vpp / Offset:", [&]{ auto* w = new QWidget(); auto* l = new QHBoxLayout(w); l->setContentsMargins(0,0,0,0); l->addWidget(genVppSpin); l->addWidget(genOffSpin); return w; }());
        genForm->addRow("Fase / Duty:", [&]{ auto* w = new QWidget(); auto* l = new QHBoxLayout(w); l->setContentsMargins(0,0,0,0); l->addWidget(genPhaseSpin); l->addWidget(genDutySpin); return w; }());
        genForm->addRow(genAdvRow);
        psuOnBox->setAccessibleName("Salida de la fuente GPE-2323");
        genOnBox->setAccessibleName("Salida del generador, canal 1");
        psuCh1V->setAccessibleName("Tensión de la fuente, canal 1");
        psuCh1I->setAccessibleName("Límite de corriente, canal 1");
        psuCh2V->setAccessibleName("Tensión de la fuente, canal 2");
        psuCh2I->setAccessibleName("Límite de corriente, canal 2");
        genFreqSpin->setAccessibleName("Frecuencia del generador");
        genVppSpin->setAccessibleName("Amplitud pico a pico del generador");
        srcRow->addWidget(genGrp, 1);
        rightLay->addLayout(srcRow);

        auto* boardRow=new QHBoxLayout;
        auto* title=new QLabel("Protoboard");
        title->setObjectName("brand");
        boardRow->addWidget(title);
        boardRow->addStretch();
        auto* allBoard=new QCheckBox("Vista completa");
        auto* clean=new QCheckBox("Ocultar cables");
        auto* reset=new QPushButton("Encuadrar");
        boardCanvas = new BreadboardCanvas2D();
        connect(allBoard,&QCheckBox::toggled,this,[this](bool v){boardCanvas->overview=v;boardCanvas->fit();});
        connect(clean,&QCheckBox::toggled,this,[this](bool v){boardCanvas->hideWires=v;boardCanvas->update();});
        connect(reset,&QPushButton::clicked,this,[this]{boardCanvas->fit();});
        for(auto* c:{allBoard,clean})boardRow->addWidget(c);
        boardRow->addWidget(reset);
        rightLay->addLayout(boardRow);
        auto* vertical=new QSplitter(Qt::Vertical);
        vertical->setChildrenCollapsible(false);
        vertical->addWidget(boardCanvas);
        diagTable = new QTableWidget(0, 7);
        diagTable->setAccessibleName("Mediciones de componentes: punto de operación DC y valor RMS");
        diagTable->setHorizontalHeaderLabels({"ID", "Tipo", "V DC (op.)", "I DC (op.)", "V RMS", "I RMS", "Estado"});
        for(int i:{2,3})diagTable->horizontalHeaderItem(i)->setToolTip("Punto de operación DC del modelo. No es la media del transitorio.");
        for(int i:{4,5})diagTable->horizontalHeaderItem(i)->setToolTip("RMS total (AC + DC) sobre muestras del transitorio tras el primer 10 %. I RMS solo para ramas resistivas.");
        diagTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        diagTable->horizontalHeader()->setMinimumSectionSize(58);
        diagTable->verticalHeader()->hide();
        diagTable->verticalHeader()->setDefaultSectionSize(23);
        diagTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        diagTable->setSelectionMode(QAbstractItemView::SingleSelection);
        diagTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
        diagTable->setShowGrid(false);diagTable->setAlternatingRowColors(true);
        diagTable->setMinimumHeight(76);
        diagTable->setToolTip("Doble clic en R, L o C para cambiar su valor nominal. Guion: magnitud no disponible.");
        connect(diagTable,&QTableWidget::cellDoubleClicked,this,[this](int row,int){editComponent(row);});
        connect(diagTable,&QTableWidget::currentCellChanged,this,[this](int row,int,int,int){boardCanvas->selected=row; boardCanvas->update();});
        boardCanvas->selectPart=[this](int row){diagTable->setCurrentCell(row,0);};
        boardCanvas->editPart=[this](int row){editComponent(row);};
        vertical->addWidget(diagTable);
        vertical->setSizes({380,175});

        // Pestañas compactas D2: Protoboard (defecto) · Bode / AC · Control & Señales · Digital / RISC-V
        tabs = new QTabWidget();
        tabs->tabBar()->setAccessibleName("Estaciones de trabajo 2D");
        tabs->addTab(vertical, "Protoboard y Diagnóstico");

        auto* bodeTab = new QWidget();
        auto* bodeLay = new QVBoxLayout(bodeTab);
        bodePlot = new CurvePlot2D();
        bodePlot->clearCurve("Diagrama de Bode AC", "Ejecute un barrido para ver la magnitud y la fase.");
        bodeContext = new QLabel();
        bodeContext->setTextFormat(Qt::PlainText);
        bodeContext->setTextInteractionFlags(Qt::TextSelectableByKeyboard | Qt::TextSelectableByMouse);
        bodeContext->setWordWrap(true);
        bodeContext->hide();
        btnSweep = new QPushButton("Ejecutar barrido AC (10 Hz – 1 MHz)");
        connect(btnSweep, &QPushButton::clicked, this, [this] {
            lab::BenchAcProvenance origin;
            const auto ac = lab::solveBenchAC(state, 10.0, 1e6, 100, {}, state.solverBackend == "ngspice", &origin);
            const QString requested = QString::fromStdString(state.solverBackend);
            const QString used = ac.ok && !origin.backend.empty() ? QString::fromStdString(origin.backend) : QStringLiteral("ninguno");
            QString context = QString("Solicitado: %1 · AC ejecutado: %2 · Fuente: %3 · Salida: %4 · Referencia: %5")
                .arg(requested, used, QString::fromStdString(origin.sourceId),
                     QString::fromStdString(origin.outputEndpoint), QString::fromStdString(origin.referenceNode));
            if (!origin.fallbackReason.empty()) context += "\nSustitución: " + QString::fromStdString(origin.fallbackReason);
            else if (requested == "crosscheck") context += "\nEste barrido AC no es una comparación entre motores.";
            bodePlot->clearCurve("Bode AC · magnitud y fase", {});
            bodePlot->provenance = context;
            bodeContext->setText(context);
            bodeContext->show();
            if (!ac.ok || ac.points.size() < 2) {
                bodePlot->summary = ac.error.empty() ? QStringLiteral("Barrido sin muestras suficientes.") : QString::fromStdString(ac.error);
                bodePlot->refresh();
                return;
            }
            bodePlot->logX = true;
            bodePlot->xLabel = "Hz (log)";
            bodePlot->primaryLabel = "dB";
            bodePlot->secondaryLabel = "°";
            for (const auto& pt : ac.points) {
                bodePlot->xs.push_back(pt.freqHz);
                bodePlot->ys.push_back(pt.magDb);
                bodePlot->ys2.push_back(pt.phaseDeg);
            }
            const auto hz = [](double f) { return f > 0. && std::isfinite(f) ? formatSI(f, "Hz") : QStringLiteral("—"); };
            bodePlot->summary = QString("Corte relativo: %1 · Pico muestreado: %2 · %3 pts")
                .arg(hz(ac.cutoffMinus3DbHz), hz(ac.resonanceHz)).arg(ac.points.size());
            if (ac.qualityFactorQ > 0.) bodePlot->summary += QString(" · Q=%1").arg(ac.qualityFactorQ,0,'g',4);
            bodePlot->refresh();
        });
        auto* bodeActions = new QHBoxLayout();
        bodeActions->addWidget(btnSweep,1);
        bodeActions->addWidget(bodePlot->makeTableButton());
        bodeLay->addLayout(bodeActions);
        bodeLay->addWidget(bodeContext);
        bodeLay->addWidget(bodePlot, 1);
        tabs->addTab(bodeTab, "Bode / AC");

        auto* suiteTab = new QWidget();
        auto* suiteLay = new QVBoxLayout(suiteTab);
        auto* suiteBar = new QHBoxLayout();
        suiteMode = new QComboBox();
        suiteMode->setAccessibleName("Ejemplo de Control y Señales");
        suiteMode->addItems({"Control: TRMS 33-942 (PID)", "Control: Motor DC (Escalón)", "Señales: FFT / PSD", "Comms: AM-DSB-SC", "EM: Carta de Smith (100+j50 Ω)", "Energía: Panel FV (I-V / P-V)", "Comunidad: ADS1115 PPG 72 BPM"});
        btnRunSuite = new QPushButton("Calcular ejemplo");
        suitePlot = new CurvePlot2D();
        const auto clearExample = [this] {
            suitePlot->clearCurve(suiteMode->currentText(), "Pulse «Calcular ejemplo» para esta selección.\nLas demostraciones tienen parámetros propios, independientes de la placa.");
        };
        connect(suiteMode, &QComboBox::currentIndexChanged, this, clearExample);
        clearExample();
        connect(btnRunSuite, &QPushButton::clicked, this, [this] {
            const int idx = suiteMode->currentIndex();
            suitePlot->clearCurve(suiteMode->currentText(), {});
            suitePlot->provenance = "Ejemplo con parámetros propios, independiente del banco.";
            suitePlot->xLabel = "t (s)";
            suitePlot->primaryLabel = "Salida";
            if (idx == 0) {
                const auto p = lab::control::plantTrms33942();
                const auto r = lab::control::simulateClosedLoopPid(p.tf, p.suggestedPid, p.suggestedTEnd, 0.01);
                suitePlot->title = "TRMS 33-942 · Respuesta PID";
                suitePlot->xs = r.t; suitePlot->ys = r.y;
                suitePlot->summary = QString("tr=%1s · ts=%2s · Mp=%3% · yss=%4").arg(r.info.riseTime,0,'f',2).arg(r.info.settlingTime,0,'f',2).arg(r.info.overshootPct,0,'f',1).arg(r.info.steadyState,0,'f',3);
            } else if (idx == 1) {
                const auto p = lab::control::plantDcMotor();
                const auto r = lab::control::simulateStep(p.tf, p.suggestedTEnd, 240);
                suitePlot->title = "Motor DC · Respuesta al Escalón";
                suitePlot->xs = r.t; suitePlot->ys = r.y;
                suitePlot->summary = QString("yss=%1 · ts=%2s").arg(r.info.steadyState,0,'f',4).arg(r.info.settlingTime,0,'f',2);
            } else if (idx == 2) {
                const auto t = lab::dsp::timeAxis(1024.0, 512, false);
                const auto sp = lab::dsp::computeSpectrum(lab::dsp::genMultitone(t, {50.0, 200.0}, {1.5, 0.7}), 1024.0);
                suitePlot->title = "Espectro FFT / PSD (Hann)";
                suitePlot->xLabel = "Hz"; suitePlot->primaryLabel = "dB";
                suitePlot->xs = sp.freqHz; suitePlot->ys = sp.magDb;
                suitePlot->summary = QString("Pico: %1 Hz (%2 dB)").arg(sp.peakFreqHz,0,'f',1).arg(sp.peakDb,0,'f',1);
            } else if (idx == 3) {
                const auto am = lab::dsp::simulateAmDsbSc();
                suitePlot->title = "AM · Demodulada (azul) y mensaje (discontinua), escala común";
                suitePlot->primaryLabel = "Demod."; suitePlot->secondaryLabel = "Mensaje";
                suitePlot->commonScale = true;
                suitePlot->xs = am.t; suitePlot->ys = am.demodulated; suitePlot->ys2 = am.message;
                suitePlot->summary = QString("Correlación recuperación: %1 · fc=%2 Hz").arg(am.recoveryCorrelation,0,'f',4).arg(am.fcHz,0,'f',0);
            } else if (idx == 4) {
                const auto tl = lab::dsp::analyzeTransmissionLine({50.0, {100.0, 50.0}, 0.25, 300e6, 1.0, 0.0});
                suitePlot->title = "Carta de Smith (Z0=50 Ω, ZL=100+j50 Ω)";
                suitePlot->smithMode = true; suitePlot->swrRadius = tl.swrCircleRadius;
                suitePlot->xLabel = "Re Γ"; suitePlot->primaryLabel = "Im Γ";
                suitePlot->xs = tl.smithArcRe; suitePlot->ys = tl.smithArcIm;
                suitePlot->summary = QString("VSWR=%1 · RL=%2 dB · Zin=%3%4j%5 Ω").arg(tl.vswr,0,'f',2).arg(tl.returnLossDb,0,'f',1).arg(tl.zIn.real(),0,'f',1).arg(tl.zIn.imag()>=0?"+":"-").arg(std::abs(tl.zIn.imag()),0,'f',1);
            } else if (idx == 5) {
                lab::Element pv; pv.id = "PV1"; pv.kind = lab::Element::Kind::PvCell;
                pv.a = "pv_p"; pv.b = "0"; pv.iPhoto = 3.2; pv.irradianceWm2 = 1000.0;
                pv.tempC = 25.0; pv.cellsSeries = 36.0; pv.rSeries = 0.35; pv.rShunt = 200.0;
                const auto c = lab::sweepPvCurve(pv, 60);
                suitePlot->title = "Panel Fotovoltaico · Curvas I-V y P-V (1000 W/m²)";
                suitePlot->xLabel = "V"; suitePlot->primaryLabel = "A"; suitePlot->secondaryLabel = "W";
                for (const auto& pt : c.points) { suitePlot->xs.push_back(pt.voltageV); suitePlot->ys.push_back(pt.currentA); suitePlot->ys2.push_back(pt.powerW); }
                suitePlot->summary = QString("Voc=%1 V · Isc=%2 A · Pmpp=%3 W · FF=%4%").arg(c.vocV,0,'f',2).arg(c.iscA,0,'f',2).arg(c.pmppW,0,'f',1).arg(c.fillFactor*100.0,0,'f',1);
            } else {
                lab::electronics::PpgSynthParams sp; sp.targetBpm = 72.0;
                const auto r = lab::electronics::simulateAndAnalyzePpg(sp);
                suitePlot->title = "ADS1115 16-bit · PPG Educativo Sintético";
                suitePlot->primaryLabel = "V";
                suitePlot->xs = r.timeS; suitePlot->ys = r.filteredVolts;
                suitePlot->summary = QString("BPM=%1 · Est. educativa: %2/%3 mmHg (Notch 60 Hz)").arg(r.estimatedBpm,0,'f',1).arg(r.systolicMmHg,0,'f',0).arg(r.diastolicMmHg,0,'f',0);
            }
            suitePlot->refresh();
        });
        suiteBar->addWidget(suiteMode, 1);
        suiteBar->addWidget(btnRunSuite);
        suiteBar->addWidget(suitePlot->makeTableButton());
        suiteLay->addLayout(suiteBar);
        suiteLay->addWidget(suitePlot, 1);
        tabs->addTab(suiteTab, "Control y Señales");

        auto* digTab = new QWidget();
        auto* digLay = new QVBoxLayout(digTab);
        auto* digBar = new QHBoxLayout();
        auto* btnRv = new QPushButton("Ejecutar RISC-V (fibonacci)");
        auto* btnVl = new QPushButton("Simular Verilog (suma)");
        digitalLog = new QPlainTextEdit();
        digitalLog->setAccessibleName("Resultados de RISC-V y Verilog");
        digitalLog->setReadOnly(true);
        digitalLog->setFont(QFont("Consolas", 9));
        connect(btnRv, &QPushButton::clicked, this, [this] {
            lab::mcu::RiscvCpu cpu; std::string err;
            cpu.assemble(".text\nli t0,7\nli t1,0\nli t2,1\nL: beq t0,zero,D\nadd t3,t1,t2\nmv t1,t2\nmv t2,t3\naddi t0,t0,-1\nj L\nD: mv a0,t1\nli a7,1\necall\nli a7,10\necall\n", err);
            const auto rr = cpu.run(5000);
            digitalLog->setPlainText(QString("RISC-V RV32IM · ciclos=%1 · RAW=%2 · Flush=%3\nSalida ecall: %4\na0=%5")
                .arg(rr.cycles).arg(rr.rawForwardCount).arg(rr.branchFlushCount)
                .arg(QString::fromStdString(rr.consoleOut)).arg(cpu.reg(10)));
        });
        connect(btnVl, &QPushButton::clicked, this, [this] {
            const auto r = lab::digital::runVerilogSource(
                "`timescale 1ns/1ps\nmodule suma(input [3:0] a, input [3:0] b, output [4:0] y); assign y = a + b; endmodule\n"
                "module tb; reg [3:0] a, b; wire [4:0] y; suma dut(.a(a),.b(b),.y(y));\n"
                "initial begin a=4'd7; b=4'd9; #10; $display(\"7+9=%d\", y); $finish; end endmodule\n");
            digitalLog->setPlainText(QString("Verilog RTL nativo · ok=%1 · endTime=%2\n%3")
                .arg(r.ok ? "true" : "false").arg(r.endTime).arg(QString::fromStdString(r.consoleLog)));
        });
        digBar->addWidget(btnRv);
        digBar->addWidget(btnVl);
        digBar->addStretch();
        digLay->addLayout(digBar);
        digLay->addWidget(digitalLog, 1);
        tabs->addTab(digTab, "Digital / RISC-V");

        rightLay->addWidget(tabs, 1);
        midSplit->setChildrenCollapsible(false);

        midSplit->addWidget(rightPanel);
        midSplit->setSizes({540, 860});
        root->addWidget(midSplit, 1);

        // Barra inferior: estado solver + rúbrica
        auto* footRow = new QHBoxLayout();
        solverLbl = new QLabel();
        rubricLbl = new QLabel();
        rubricLbl->setTextFormat(Qt::PlainText);
        rubricLbl->setWordWrap(true);
        rubricLbl->setMinimumWidth(160);
        solverLbl->setTextFormat(Qt::PlainText);
        footRow->addWidget(solverLbl, 1);
        footRow->addWidget(rubricLbl, 2);
        root->addLayout(footRow);

        rubricDetails=new QPushButton("Ver criterios");
        footRow->addWidget(rubricDetails);
        connect(rubricDetails,&QPushButton::clicked,this,[this] {
            QDialog box(this);
            box.setWindowTitle("Criterios de la práctica");
            auto* layout = new QVBoxLayout(&box);
            auto* details = new QPlainTextEdit(&box);
            details->setAccessibleName("Resultado, mediciones y tolerancias");
            details->setReadOnly(true);
            details->setPlainText(rubricText());
            layout->addWidget(details);
            auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &box);
            connect(buttons, &QDialogButtonBox::rejected, &box, &QDialog::reject);
            layout->addWidget(buttons);
            box.resize(QSize(630, 460).boundedTo(screen()->availableGeometry().size()-QSize(40,80)));
            box.exec();
        });
        appearance(false);
        resize(QSize(1440,900).boundedTo(screen()->availableGeometry().size()-QSize(35,70)));
        loadPreset(0);
    }

    void loadTopology(LabBenchState next, QJsonObject extras = {}) {
        // The empty bench is a document too. Always record the outgoing one
        // before installing incoming metadata, even for JSON -> JSON.
        if (hasTopology) pushUndo();
        hasTopology = true;
        // Switching circuits must not repair the instrument or transplant parked leads.
        next.dmm.fuseOpen = next.dmm.fuseOpen || state.dmm.fuseOpen;
        next.dmm2.fuseOpen = next.dmm2.fuseOpen || state.dmm2.fuseOpen;
        state = std::move(next);
        preservedExtras = std::move(extras);
        resetSelection();
        recompute();
    }

    void loadPreset(int id) {
        loadTopology(lab::makePresetBench(std::clamp(id, 0, 14)));
    }

    void loadTecLab(const QString& labId) {
        auto res = lab::curriculum::makeCurriculumBench(labId.toStdString());
        if (res) {
            loadTopology(std::move(*res));
            return;
        }
        labCombo->setCurrentIndex(std::max(0, labCombo->findData(QString::fromStdString(state.tecLabId))));
        statusBar()->showMessage(QString::fromStdString(res.error()), 10000);
    }

    QString rubricText() const {
        if (!rubric) return "No hay una práctica activa.";
        const auto& ev = *rubric;
        const auto info = lab::curriculum::findCurriculumExperiment(ev.labId);
        if (!info || ev.totalCount == 0) return QString::fromStdString(ev.summary);
        QStringList lines{QString::fromStdString(ev.title), QString::fromStdString(ev.summary)};
        for (const auto& c : ev.checks) {
            const auto target = std::find_if(info->rubricTargets.begin(), info->rubricTargets.end(),
                [&](const auto& t) { return t.metricId == c.metricId; });
            QString allowed;
            if (target != info->rubricTargets.end()) {
                // Match each evaluator's absolute/relative tolerance, including zero references.
                const auto limit = info->legacyTecLabId.empty()
                    ? std::max(target->absTolerance, std::max(std::abs(c.expected), 1e-9)*target->tolerancePct/100.)
                    : std::max({target->absTolerance, std::abs(c.expected)*target->tolerancePct/100., 1e-9});
                allowed = QString(" ± %1").arg(limit, 0, 'g', 6);
            }
            const auto measured = std::isfinite(c.measured) ? QString::number(c.measured,'g',7) : QStringLiteral("No disponible");
            lines << QString("%1 · %2\nMedido: %3 %4   |   Referencia: %5%6 %4")
                .arg(c.passed ? "Cumple" : "Revisar").arg(QString::fromStdString(c.label))
                .arg(measured, QString::fromStdString(c.unit), QString::number(c.expected,'g',7), allowed);
        }
        return lines.join("\n\n");
    }

    void importTecArtifact() {
        const QString p = QFileDialog::getOpenFileName(
            this, "Importar archivo técnico", "",
            "Archivos técnicos (*.ms14 *.pdsprj *.slx *.m *.v *.vcd *.asm *.ggb *.stl);;Todos (*)");
        if (p.isEmpty()) return;
        const QByteArray u8 = p.toUtf8();
        const std::filesystem::path fsp(std::u8string(reinterpret_cast<const char8_t*>(u8.constData()), static_cast<std::size_t>(u8.size())));
        const QString ext = QFileInfo(p).suffix().toLower();
        QString msg;
        if (ext == "ms14") {
            const auto r = lab::importers::importMs14(fsp);
            if (r.ok && !r.bench.comps.empty()) loadTopology(r.bench);
            msg = QString("Multisim .ms14 · ok=%1 · componentes=%2 · mapeados=%3 · SHA-256=%4")
                      .arg(r.ok).arg(r.components.size()).arg(r.mapped.size()).arg(QString::fromStdString(r.sha256.substr(0, 16)));
        } else if (ext == "slx") {
            const auto m = lab::importers::parseSlxFile(fsp);
            msg = QString("Simulink .slx · estado=%1 · bloques=%2 · SHA-256=%3")
                      .arg(QString::fromStdString(m.status)).arg(m.flatBlocks.size()).arg(QString::fromStdString(m.sha256.substr(0, 16)));
        } else if (ext == "ggb") {
            const auto d = lab::importers::parseGgbFile(fsp);
            msg = QString("GeoGebra .ggb (%1) · elementos=%2 · expresiones=%3 · miniatura=%4x%5")
                      .arg(QString::fromStdString(d.version)).arg(d.elements.size()).arg(d.expressions.size()).arg(d.thumbnailWidth).arg(d.thumbnailHeight);
        } else if (ext == "stl") {
            const auto s = lab::importers::inspectStlFile(fsp);
            msg = QString("STL (%1) · triángulos=%2 · dimensiones=%3×%4×%5 mm · vol=%6 cm³")
                      .arg(QString::fromStdString(s.format)).arg(s.triangleCount)
                      .arg(s.sizeMm[0],0,'f',1).arg(s.sizeMm[1],0,'f',1).arg(s.sizeMm[2],0,'f',1).arg(s.volumeMm3/1000.0,0,'f',1);
        } else if (ext == "asm") {
            lab::mcu::RiscvCpu cpu; std::string err;
            const bool ok = cpu.loadFile(fsp, err);
            if (ok) cpu.run(50000);
            msg = ok ? QString("RISC-V .asm ejecutado · ciclos=%1 · salida=%2").arg(cpu.cycleCount()).arg(QString::fromStdString(cpu.consoleOutput()))
                     : QString::fromStdString(err);
        } else {
            msg = QString("Archivo inspeccionado: ") + QFileInfo(p).fileName();
        }
        QMessageBox::information(this, "Importación", msg);
    }

    void resetSelection() {
        parkedRed.clear();
        parkedBlack.clear();
        diagTable->setCurrentCell(-1,-1);
        boardCanvas->selected=-1; boardCanvas->hovered.clear(); boardCanvas->fit();
    }
    void applyDivisorLoad(int mode) {
        // 0=off, 1=1x, 2=10x
        state.scope.probe1 = (mode == 1) ? "1x" : ((mode == 2) ? "10x" : "off");
        state.scope.screenAttn1 = (mode == 2) ? 10 : 1;
        recompute();
    }

    void recompute(bool invalidateBode = true) {
        if (invalidateBode && (bodePlot->hasCurve() || !bodePlot->provenance.isEmpty())) {
            bodePlot->clearCurve("Bode AC · banco modificado", "El barrido anterior ya no corresponde al banco. Ejecute otro barrido.");
            bodeContext->clear();
            bodeContext->hide();
        }
        out = lab::advanceBench(state);
        updatingUi = true;
        const QString lab=QString::fromStdString(state.tecLabId);
        presetCombo->setCurrentIndex(!lab.isEmpty() || state.presetId<0 || state.presetId>=presetCombo->count()?-1:state.presetId);
        presetCombo->setPlaceholderText(lab.isEmpty()?"Personalizado":"Práctica");
        labCombo->setCurrentIndex(std::max(0,labCombo->findData(lab)));
        labCombo->setToolTip(labCombo->currentText());
        presetCombo->setToolTip(presetCombo->currentText());
        solverCombo->setCurrentText(QString::fromStdString(state.solverBackend));
        ch1Box->setChecked(state.scope.ch1On);
        probeCombo->setCurrentText(QString::fromStdString(state.scope.probe1));
        ch2Box->setChecked(state.scope.ch2On);
        probe2Combo->setCurrentText(QString::fromStdString(state.scope.probe2));
        coup1Combo->setCurrentIndex(std::clamp(state.scope.coupling1, 0, 2));
        coup2Combo->setCurrentIndex(std::clamp(state.scope.coupling2, 0, 2));
        inv1Box->setChecked(state.scope.invert1);
        inv2Box->setChecked(state.scope.invert2);
        bwBox->setChecked(state.scope.bwLimit);
        auto selectNearestCombo = [](QComboBox* cb, double target) {
            int best = 0; double bestErr = 1e99;
            for (int i = 0; i < cb->count(); ++i) {
                const double e = std::fabs(cb->itemData(i).toDouble() - target);
                if (e < bestErr) { bestErr = e; best = i; }
            }
            cb->setCurrentIndex(best);
        };
        selectNearestCombo(vdiv1Combo, state.scope.vdiv1);
        selectNearestCombo(vdiv2Combo, state.scope.vdiv2);
        selectNearestCombo(sdivCombo, state.scope.sdiv);
        trigSpin->setValue(state.scope.trigLevel);
        trigSlopeCombo->setCurrentIndex(std::clamp(state.scope.trigSlope, 0, 2));
        mathCombo->setCurrentIndex(std::clamp(state.scope.mathMode, 0, 4));
        fftBox->setChecked(state.scope.fftOn);
        acqCombo->setCurrentIndex(std::clamp(state.scope.acqMode, 0, 3));
        xyBox->setChecked(state.scope.xyMode);
        runBox->setChecked(state.scope.run);
        dmmModeCombo->setCurrentText(QString::fromStdString(state.dmm.mode));
        dmmJackCombo->setCurrentIndex(state.dmm.highJack ? 2 : (state.dmm.lowJack ? 1 : 0));
        dmmHoldBox->setChecked(state.dmm.hold);
        dmmRelBox->setChecked(state.dmm.rel);
        dmmMinMaxBox->setChecked(state.dmm.minMaxActive);
        dmmRateCombo->setCurrentIndex(state.dmm.detRate == 'S' ? 0 : (state.dmm.detRate == 'F' ? 2 : 1));
        const bool detached = dmmProbesDetached(state);
        const bool parked = !parkedRed.empty() || !parkedBlack.empty();
        dmmLeads->setText(!detached ? "Retirar puntas" : parked ? "Reconectar" : "Sin puntas");
        dmmLeads->setEnabled(!detached || parked);
        const bool fuseReady = canReplaceVirtualFuse(state);
        const bool boardFault = std::any_of(state.comps.begin(), state.comps.end(),
            [](const BenchComp& c){ return !c.failure.empty(); });
        const bool canRepairBoard = lab::canRepairBoardFaults(state);
        repair->setEnabled(fuseReady || canReplaceDmm2Fuse(state) || (boardFault && canRepairBoard));
        QStringList repairNotes;
        if ((state.dmm.fuseOpen || state.dmm.fuse12AOpen) && !fuseReady) repairNotes << "Para el fusible del GDM, retire ambas puntas.";
        if (state.dmm2.installed && state.dmm2.fuseOpen && !canReplaceDmm2Fuse(state))
            repairNotes << "Para el segundo fusible, retire ambas puntas del GDM 2.";
        if (boardFault && !canRepairBoard) repairNotes << "Apague las salidas para reparar los fallos de la placa en modo Real.";
        repair->setToolTip(repairNotes.isEmpty() ? QStringLiteral("Reparar fallos del banco virtual") : repairNotes.join("\n"));
        psuOnBox->setChecked(state.psu.on);
        psuModeCombo->setCurrentIndex(std::clamp(state.psu.mode, 0, 2));
        psuCh1V->setValue(state.psu.voltage);
        psuCh1I->setValue(state.psu.ilimit);
        psuCh2V->setValue(state.psu.ch2Voltage);
        psuCh2I->setValue(state.psu.ch2Ilimit);
        const auto& gCur = (genChCombo && genChCombo->currentIndex() == 1) ? state.gen2 : state.gen;
        genOnBox->setChecked(gCur.on);
        genLoad50Box->setChecked(gCur.load50);
        genWaveCombo->setCurrentIndex(std::max(0, genWaveCombo->findData(QString::fromStdString(gCur.wave))));
        genFreqSpin->setValue(gCur.freq);
        genVppSpin->setValue(gCur.vpp);
        genOffSpin->setValue(gCur.offset);
        genPhaseSpin->setValue(gCur.phaseDeg);
        genDutySpin->setValue(gCur.duty * 100.0);
        genModCombo->setCurrentIndex(std::max(0, genModCombo->findData(QString::fromStdString(gCur.modMode))));
        genSweepBox->setChecked(gCur.sweepOn);
        genBurstBox->setChecked(gCur.burstOn);
        updatingUi = false;

        scopeDisp->state = state;
        scopeDisp->out = out;
        scopeDisp->setToolTip("CH1 DC: "+scopeReading(false,false)+"  ·  CH2 DC: "+scopeReading(true,false)+
            "\nDisparo: "+formatSI(state.scope.trigLevel,"V"));
        scopeDisp->setAccessibleDescription(scopeDisp->toolTip());
        scopeDisp->update();

        if (out.dmmConnected)
            dmmVfd->mainText = QString::fromStdString(out.dmmMain.formatted) + " " + QString::fromStdString(out.dmmMain.unit);
        else if (detached) dmmVfd->mainText = "SIN PUNTAS";
        else if (state.dmm.probeR.empty() || state.dmm.probeB.empty()) dmmVfd->mainText = "1 PUNTA";
        else if (out.jackMismatch) dmmVfd->mainText = "BORNE";
        else if (state.dmm.highJack && state.dmm.fuse12AOpen) dmmVfd->mainText = "FUSIBLE 12A";
        else if (state.dmm.lowJack && state.dmm.fuseOpen) dmmVfd->mainText = "FUSIBLE mA";
        else dmmVfd->mainText = "ABIERTO";
        dmmVfd->subText = out.dmmSub.formatted.empty()
            ? ""
            : (QString::fromStdString(out.dmmSub.formatted) + " " + QString::fromStdString(out.dmmSub.unit));
        if ((state.dmm.fuseOpen || state.dmm.fuse12AOpen) && !out.dmmConnected)
            dmmVfd->subText = fuseReady ? "Reparar fallos" : "Retire puntas";
        dmmVfd->modeText = QString::fromStdString(state.dmm.mode);
        QStringList dmmFlags;
        if (state.dmm.fuseOpen || state.dmm.fuse12AOpen) dmmFlags << "FUSIBLE";
        else if (out.jackMismatch) dmmFlags << "REVISE ENTRADA";
        else dmmFlags << "50 000 cuentas";
        if (state.dmm.hold) dmmFlags << "HOLD";
        if (state.dmm.rel) dmmFlags << "REL";
        if (state.dmm.minMaxActive) dmmFlags << "MIN/MAX";
        dmmFlags << QString("Rate %1").arg(QChar(state.dmm.detRate));
        dmmVfd->statusText = dmmFlags.join(" · ");
        dmmVfd->setAccessibleDescription(dmmVfd->modeText + " · " + dmmVfd->mainText + " · " +
                                         dmmVfd->subText + " · " + dmmVfd->statusText);
        dmmVfd->update();

        const bool sv = psuSetViewBox && psuSetViewBox->isChecked();
        psuReadoutLbl->setText(QString("%1CH1 %2 V / %3 (%4) | CH2 %5 V / %6")
                               .arg(sv ? "[SET] " : "")
                               .arg(sv ? state.psu.voltage : out.psuVout, 0, 'f', 2)
                               .arg(formatSI(sv ? state.psu.ilimit : out.psuIout, "A"))
                               .arg(out.psuCC ? "CC" : "CV")
                               .arg(sv ? state.psu.ch2Voltage : out.psuCh2Vout, 0, 'f', 2)
                               .arg(formatSI(sv ? state.psu.ch2Ilimit : out.psuCh2Iout, "A")));

        boardCanvas->state = &state;
        boardCanvas->out = &out;
        boardCanvas->update();

        const BoardNets nets(state);
        diagTable->setRowCount(static_cast<int>(state.comps.size()));
        for (size_t i = 0; i < state.comps.size(); ++i) {
            const auto& c = state.comps[i];
            const auto* d = (i < out.compDiags.size()) ? &out.compDiags[i] : nullptr;
            bool valid=d && !d->openBranch && !c.pinADisconnected && !c.pinBDisconnected && c.lifted.empty() && c.failure.empty();
            double rms=valid?nets.rms(c,out):NAN;
            double resistance=NAN;
            if(c.kind=="R")resistance=c.actual>0?c.actual:c.nominal;
            else if(c.kind=="FUSE")resistance=.05;
            else if(d && (c.kind=="NTC" || c.kind=="LDR"))resistance=d->sensorOhms;
            if(std::isfinite(resistance))resistance=std::max(.001,resistance);
            const auto id=c.kind=="POT"?c.id+"_A":c.id;
            auto di=out.dc.currents.find(id);
            QString details=QString::fromStdString(c.kind+"  "+c.subtype+"  ·  "+endpointLabel(c.a)+" → "+endpointLabel(c.b));
            if(c.kind=="R" || c.kind=="C" || c.kind=="CP" || c.kind=="L")
                details+="   ·   "+formatSI(c.nominal,c.kind=="R"?"Ω":c.kind=="L"?"H":"F");
            auto column=[&](int j,QString text) {
                auto* item=new QTableWidgetItem(text);
                item->setToolTip(details+"\n"+diagTable->horizontalHeaderItem(j)->toolTip());
                item->setTextAlignment(Qt::AlignCenter);
                diagTable->setItem(int(i),j,item);
            };
            column(0,QString::fromStdString(c.id));column(1,QString::fromStdString(c.kind));
            column(2,valid&&out.dc.ok?formatSI(d->voltageV,"V"):"—");
            column(3,valid&&out.dc.ok&&di!=out.dc.currents.end()?formatSI(di->second,"A"):"—");
            column(4,std::isfinite(rms)?formatSI(rms,"V"):"—");
            column(5,std::isfinite(rms)&&resistance>0?formatSI(rms/resistance,"A"):"—");
            column(6,!c.failure.empty()?"Fallo: "+QString::fromStdString(c.failure):
                       !d?"—":!valid?"Abierto":QString("%1 °C").arg(d->thermal.tempC,0,'f',1));
        }
        rubricDetails->setVisible(!state.tecLabId.empty());

        solverLbl->setText(QString("Motor: %1   /   %2")
                           .arg(QString::fromStdString(out.solverCheck.active))
                           .arg(lab::probeNgspice().available ? QString::fromStdString(lab::probeNgspice().version) : "no"));
        rubric.reset();
        if (!state.tecLabId.empty()) {
            // This evaluator also delegates EL-2110 to its original catalog.
            rubric = lab::curriculum::evaluateCurriculumExperiment(state.tecLabId, state, out);
            const auto& ev = *rubric;
            rubricLbl->setText(ev.totalCount > 0
                ? QString("Rúbrica: %1 (%2/%3)   ·   DC: operación   |   RMS: transitorio")
                    .arg(ev.passed ? "CUMPLE" : "REVISAR").arg(ev.passedCount).arg(ev.totalCount)
                : QString::fromStdString(ev.summary));
        } else if (out.ok && !out.nodeMidLabel.empty() && std::isfinite(out.nodeMidVoltage)) {
            rubricLbl->setText(QString("Nodo con carga (%1): %2 V")
                               .arg(QString::fromStdString(out.nodeMidLabel)).arg(out.nodeMidVoltage, 0, 'f', 4));
        } else rubricLbl->setText("Sin lectura de nodo disponible");
        rubricLbl->setToolTip(rubric ? QString::fromStdString(rubric->summary) : QString{});
    }

    // Keep the engine's original numeric serialization. Only the extension
    // envelope belongs to Qt; reparsing every SI value could change precision.
    QByteArray projectBytes() const {
        auto bytes = QByteArray::fromStdString(lab::benchStateToJson(state));
        if (!bytes.startsWith('{')) return {};
        if (!preservedExtras.isEmpty()) {
            const auto extra = QJsonDocument(preservedExtras).toJson(QJsonDocument::Compact);
            bytes.insert(1, extra.mid(1, extra.size()-2) + ",");
        }
        return bytes;
    }
    static QString saveBytes(const QString& path, const QByteArray& bytes) {
        if (bytes.isEmpty()) return QStringLiteral("No se generó ningún dato. El archivo anterior se conserva.");
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly)) return file.errorString();
        if (file.write(bytes) != bytes.size()) {
            const QString error = file.errorString();
            file.cancelWriting();
            return error;
        }
        if (!file.commit()) return file.errorString();
        return {};
    }
    void writeExport(const QString& path, const QByteArray& bytes) {
        const auto error = saveBytes(path, bytes);
        if (!error.isEmpty()) {
            QMessageBox::warning(this, "No se pudo guardar", error);
            return;
        }
        statusBar()->showMessage("Guardado: " + QDir::toNativeSeparators(path), 5000);
    }
    void saveJson() {
        const QString path = QFileDialog::getSaveFileName(this, "Guardar banco JSON", "banco.json", "JSON (*.json)");
        if (!path.isEmpty()) writeExport(path, projectBytes());
    }
    void loadJson() {
        QString p = QFileDialog::getOpenFileName(this, "Cargar banco JSON", "", "JSON (*.json)");
        if (p.isEmpty()) return;
        QFile f(p);
        if (!f.open(QIODevice::ReadOnly)) {
            QMessageBox::warning(this, "No se pudo abrir", f.errorString());
            return;
        }
        const auto bytes = f.readAll();
        QString error;
        if (f.error() != QFileDevice::NoError) error = f.errorString();
        else if (openBenchJson(bytes.toStdString(), &error)) return;
        QMessageBox::warning(this, "Se conserva el banco actual", error);
    }
    bool openBenchJson(const std::string& json, QString* error = nullptr) {
        const auto fail = [error](const QString& message) {
            if (error) *error = message;
            return false;
        };
        auto parsed = lab::parseBenchStateJson(json);
        if (!parsed) return fail(QString::fromStdString(parsed.error()));
        QJsonObject incoming;
        const QJsonDocument rawDoc = QJsonDocument::fromJson(QByteArray::fromStdString(json));
        if (!rawDoc.isObject()) return fail("No se pudo leer el documento de banco.");
        const auto rawObj = rawDoc.object();
        for (const auto& key : {QStringLiteral("schematicEditor"), QStringLiteral("instanceFootprints")}) {
            if (!rawObj.contains(key)) continue;
            if (!incoming.isEmpty() || !rawObj.value(key).isObject())
                return fail("El dibujo o sus huellas tienen un formato inválido o duplicado.");
            incoming.insert(key, rawObj.value(key));
        }
        loadTopology(std::move(*parsed), std::move(incoming));
        return true;
    }
    QString scopeReading(bool second, bool detail) const {
        const auto& acq = second ? out.ch2Acq : out.ch1Acq;
        if (!(second ? state.scope.ch2On : state.scope.ch1On)) return "Sin lectura";
        if (!(second ? out.ch2Connected : out.ch1Connected)) return "Sin conexión";
        if (!out.ok || acq.samples.empty()) return "Sin lectura";
        if (acq.aliased) return "Sin lectura fiable: aliasing";
        if (acq.clipped) return "Sin lectura fiable: señal recortada";
        const auto dc = formatSI(second ? out.ch2DisplayedDc : out.ch1DisplayedDc, "V");
        if (!detail) return dc;
        const auto hz = acq.stats.freq > 0 && std::isfinite(acq.stats.freq)
                      ? formatSI(acq.stats.freq, "Hz") : QStringLiteral("Frecuencia indeterminada");
        return QString("DC %1 · Vpp %2 · %3").arg(dc, formatSI(acq.stats.vpp, "V"), hz);
    }
    QString reportText(bool html) const {
        const auto info = lab::curriculum::findCurriculumExperiment(state.tecLabId);
        const auto heading = QString("Informe de laboratorio") +
            (info ? " · " + QString::fromStdString(info->courseCode) : QString{});
        // Reuse the current, loaded instrument display and rubric. Do not run a
        // second simulation, fill disconnected readings with zeros, or grade a demo.
        const auto activity = info ? QString::fromStdString(info->title+" ("+info->id+")")
            : state.tecLabId.empty() ? (state.presetId >= 0 ? QString("Montaje %1").arg(state.presetId) : QString("Personalizado"))
                                      : QString::fromStdString(state.tecLabId);
        const auto motor = QString("Solicitado: %1 · Activo: %2 · %3")
            .arg(QString::fromStdString(state.solverBackend),
                 out.solverCheck.active.empty() ? QStringLiteral("—") : QString::fromStdString(out.solverCheck.active),
                 out.ok ? QStringLiteral("Con solución") : QStringLiteral("Sin solución"));
        QString text = html ? QStringLiteral(
            "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\"><title>%1</title>"
            "<style>body{font:15px/1.45 'Segoe UI',sans-serif;max-width:1050px;margin:24px auto;padding:0 16px;color:#123}"
            "h1,h2{color:#0b4f6c}table{border-collapse:collapse;width:100%;font-size:13px}"
            "th,td{border:1px solid #cbd5e1;padding:6px;text-align:left}th{background:#f1f5f9}"
            "svg{max-width:100%;height:auto}pre{white-space:pre-wrap;font:inherit}</style></head><body>"
            "<h1>%1</h1>").arg(heading.toHtmlEscaped()) : "# "+heading+"\n\n";
        const auto plain = [html](const QString& s) {
            auto escaped = s.toHtmlEscaped();
            if (!html) {
                escaped.replace("\\","\\\\").replace("|","\\|").replace("[","\\[").replace("]","\\]")
                       .replace("*","\\*").replace("_","\\_").replace(QChar(u'`'), "&#96;");
            }
            return escaped;
        };
        const auto entry = [&](const QString& label, const QString& value) {
            const auto v = plain(value.simplified());
            text += html ? "<p><b>"+label+":</b> "+v+"</p>" : "- **"+label+":** "+v+"\n";
        };
        entry("Práctica / montaje", activity);
        entry("Motor del banco", motor);
        const auto supply = [&](bool enabled, bool connected, double v, double i, bool cc) -> QString {
            if (!enabled) return "Salida apagada";
            if (!out.ok) return "Sin lectura";
            if (!connected) return "Sin conexión";
            return formatSI(v,"V")+" / "+formatSI(i,"A")+(cc ? " (CC)" : " (CV)");
        };
        entry("GPE-2323 CH1", supply(state.psu.on && state.psu.ch1On, out.psuCh1Connected,
                                    out.psuVout, out.psuIout, out.psuCC));
        entry("GPE-2323 CH2", supply(state.psu.on && state.psu.ch2On, out.psuCh2Connected,
                                    out.psuCh2Vout, out.psuCh2Iout, out.psuCh2CC));
        entry("GDM-8341", out.ok ? dmmVfd->modeText+" · "+dmmVfd->mainText : QStringLiteral("Sin lectura"));
        entry("GDS-1202B CH1", scopeReading(false,true));
        entry("GDS-1202B CH2", scopeReading(true,true));
        if (bodePlot->hasCurve()) {
            entry("Barrido AC", bodePlot->provenance);
            entry("Muestra seleccionada", bodePlot->cursorText());
        }
        if (html) {
            const auto svg = lab::schematics::exportBenchSchematicSvg(state, &out, "Esquemático 2D");
            text += "<h2>Esquemático del banco</h2>"+QString::fromStdString(svg);
        }
        const QString explanation = "DC: punto de operación. RMS: transitorio (AC + DC). —: sin lectura disponible.";
        text += html ? "<h2>Componentes</h2><p>"+explanation+"</p><table>"
                     : "\n## Componentes\n\n"+explanation+"\n\n";
        const auto row = [&](const QStringList& values, bool header) {
            const QString tag = header ? "th" : "td";
            text += html ? "<tr>" : "|";
            for (const auto& value : values) {
                const auto v = plain(value.simplified());
                text += html ? "<"+tag+">"+v+"</"+tag+">" : " "+v+" |";
            }
            text += html ? "</tr>" : "\n";
            if (!html && header) text += "|" + QString("---|").repeated(values.size()) + "\n";
        };
        row({"ID","Tipo","Nominal","V DC","I DC","V RMS","I RMS","Potencia","Estado"}, true);
        for (int i=0; i<diagTable->rowCount(); ++i) {
            const auto& c = state.comps[i];
            const auto cell = [&](int col){ return diagTable->item(i,col)->text(); };
            const auto unit = c.kind=="R" ? "Ω" : (c.kind=="C"||c.kind=="CP") ? "F" : c.kind=="L" ? "H" : "";
            const auto nominal = *unit ? formatSI(c.nominal,unit) : QString::number(c.nominal,'g',7);
            const auto power = out.ok && i<int(out.compDiags.size()) && cell(2)!="—"
                             ? formatSI(out.compDiags[i].thermal.powerW,"W") : QStringLiteral("—");
            row({cell(0),cell(1),nominal,cell(2),cell(3),cell(4),cell(5),power,cell(6)}, false);
        }
        if (html) text += "</table>";
        if (rubric) {
            if (html) text += "<h2>Criterios</h2><pre>"+rubricText().toHtmlEscaped()+"</pre>";
            else text += "\n## Criterios\n\n    "+rubricText().replace("\n","\n    ")+"\n";
        }
        if (html) text += "</body></html>";
        return text;
    }
    void exportReport() {
        const auto p = QFileDialog::getSaveFileName(this, "Exportar informe de laboratorio", "informe_lab.html", "HTML imprimible (*.html);;Markdown (*.md)");
        if (p.isEmpty()) return;
        const bool html = p.endsWith(".html",Qt::CaseInsensitive) || p.endsWith(".htm",Qt::CaseInsensitive);
        writeExport(p, reportText(html).toUtf8());
    }
    std::string kiCadDocument() const {
        if (preservedExtras.isEmpty()) return lab::schematics::exportBenchKiCadSchematic(state, "Lab GUI");
        const auto envelope = preservedExtras.constBegin().value().toObject();
        const auto value = envelope.value("footprints");
        if (!value.isObject()) throw std::invalid_argument("Bloque de huellas no reconocido.");
        const auto fps = value.toObject();
        std::map<std::string, std::string> footprints;
        for (auto it = fps.constBegin(); it != fps.constEnd(); ++it)
            footprints.emplace(it.key().toStdString(), it.value().toString().toStdString());
        return lab::schematics::exportBenchKiCadSchematicWithFootprints(state, "Lab GUI", footprints);
    }
    void exportKiCad() {
        QString p = QFileDialog::getSaveFileName(this, "Exportar KiCad 10", "circuito.kicad_sch", "KiCad (*.kicad_sch)");
        if (p.isEmpty()) return;
        try {
            writeExport(p, QByteArray::fromStdString(kiCadDocument()));
        } catch (const std::exception& e) {
            QMessageBox::warning(this, "No se pudo exportar a KiCad", QString::fromUtf8(e.what()));
        }
    }
    void exportSvg() {
        QString p = QFileDialog::getSaveFileName(this, "Exportar Esquemático 2D SVG", "circuito.svg", "SVG (*.svg)");
        if (p.isEmpty()) return;
        writeExport(p, QByteArray::fromStdString(lab::schematics::exportBenchSchematicSvg(state, &out, "Lab GUI")));
    }
    void exportSpice() {
        QString p = QFileDialog::getSaveFileName(this, "Exportar Netlist SPICE", "circuito.cir", "SPICE (*.cir)");
        if (p.isEmpty()) return;
        writeExport(p, QByteArray::fromStdString(lab::exportBenchSpiceNetlist(state)));
    }
};

} // namespace

int main(int argc, char** argv) {
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QApplication app(argc, argv);
    MainWindow2D w;
    QStringList args = app.arguments();
    w.darkBox->setChecked(args.contains("--dark"));
    int sizeArg=args.indexOf("--size");
    if(sizeArg>=0 && sizeArg+1<args.size()) {
        auto parts=args[sizeArg+1].toLower().split("x");
        if(parts.size()==2) w.resize(std::clamp(parts[0].toInt(),750,3840),std::clamp(parts[1].toInt(),540,2160));
    }
    w.show();
    int pi = args.indexOf("--preset");
    if (pi >= 0 && pi + 1 < args.size()) w.loadPreset(args[pi + 1].toInt());
    int li = args.indexOf("--lab");
    if (li >= 0 && li + 1 < args.size()) w.loadTecLab(args[li + 1]);
    int di = args.indexOf("--demo-load");
    if (di >= 0 && di + 1 < args.size()) w.applyDivisorLoad(args[di + 1].toInt());
    int check = args.indexOf("--check-ui");
    if(check>=0 && check+1<args.size()) {
        const auto report=args[check+1];
        QTimer::singleShot(100,&w,[&w,report]{
            QJsonObject tests;
            auto key=[](QWidget* target,int k){
                QKeyEvent down(QEvent::KeyPress,k,Qt::NoModifier);
                QKeyEvent up(QEvent::KeyRelease,k,Qt::NoModifier);
                QApplication::sendEvent(target,&down);
                QApplication::sendEvent(target,&up);
            };
            const int labIdx=w.labCombo->findData("lab10_bridge_rectifier");
            w.labCombo->setCurrentIndex(labIdx-1);
            key(w.labCombo,Qt::Key_Down);
            tests["selector_lab10"]=labIdx>0 && w.labCombo->currentIndex()==labIdx &&
                w.presetCombo->currentIndex()==-1 && w.state.tecLabId=="lab10_bridge_rectifier";
            bool rl=false;
            BoardNets nets(w.state);
            for(int i=0;i<int(w.state.comps.size()) && i<int(w.out.compDiags.size());++i) {
                const auto& c=w.state.comps[i]; if(c.id!="RL")continue;
                const double v=nets.rms(c,w.out);
                const auto& diag=w.out.compDiags[i];
                rl=std::abs(v-c.actual*diag.currentA)<1e-6 && v>6. && v<8. &&
                    w.diagTable->item(i,4)->text()==formatSI(v,"V") &&
                    w.diagTable->item(i,5)->text()==formatSI(v/c.actual,"A") &&
                    w.diagTable->item(i,2)->text()=="0 V" && w.diagTable->item(i,3)->text()=="0 A";
            }
            tests["operating_point_vs_rms"]=rl;
            const auto originalReport = w.reportText(true);
            const auto originalMarkdown = w.reportText(false);
            tests["legacy_report_real_zero"] = w.rubric && w.rubric->totalCount>0 &&
                originalReport.contains("EL-2110") && originalReport.contains("<td>0 V</td><td>0 A</td>") &&
                originalMarkdown.contains("| 0 V | 0 A |") &&
                originalReport.contains(w.rubricText().toHtmlEscaped());
            w.presetCombo->setCurrentIndex(9);
            key(w.presetCombo,Qt::Key_Down);
            tests["selector_rc"]=w.state.presetId==10 && w.labCombo->currentIndex()==0 &&
                w.state.tecLabId.empty() && w.state.scope.mathMode==1 && !w.out.mathSamples.empty();
            auto* board=w.boardCanvas;
            const auto frame=board->grab();
            tests["layout_components"]=!frame.isNull() && !board->bodies.empty() && board->bodies.size()==int(w.state.comps.size());
            if(!board->bodies.empty()) {
                const auto pt=board->world.map(board->bodies.first().center());
                QMouseEvent click(QEvent::MouseButtonPress,pt,QPointF(board->mapToGlobal(pt.toPoint())),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(board,&click);
                tests["select_component"]=board->selected==0 && w.diagTable->currentRow()==0;
            } else tests["select_component"]=false;
            key(board,Qt::Key_Plus);
            tests["board_zoom"]=board->zoom>1;
            key(board,Qt::Key_Home);
            tests["board_reset"]=board->zoom==1;
            const bool dark=w.darkBox->isChecked();
            const auto style=w.styleSheet();
            key(w.darkBox,Qt::Key_Space);
            tests["theme_toggle"]=w.darkBox->isChecked()!=dark && style!=w.styleSheet();
            w.loadPreset(7);
            key(w.dmmJackCombo, Qt::Key_Down);
            tests["gdm_trip_7"] = w.state.dmm.fuseOpen && w.state.dmm.lowJack && !w.out.dmmConnected;
            w.loadTecLab("lab10_bridge_rectifier");
            const bool kept = w.state.tecLabId == "lab10_bridge_rectifier" && w.state.dmm.fuseOpen;
            auto single = makePresetBench(6);
            single.dmm.probeB.clear();
            const bool loaded = w.openBenchJson(benchStateToJson(single));
            const bool blocked = w.state.dmm.fuseOpen && !w.repair->isEnabled() && w.dmmVfd->mainText == "1 PUNTA";
            key(w.dmmLeads, Qt::Key_Space);
            const bool ready = w.repair->isEnabled() && dmmProbesDetached(w.state);
            key(w.dmmLeads, Qt::Key_Space);
            tests["gdm_json_single_probe"] = loaded && blocked && ready && w.state.dmm.fuseOpen &&
                !w.repair->isEnabled() && w.state.dmm.probeR == single.dmm.probeR && w.state.dmm.probeB.empty();
            w.loadPreset(6);
            const auto red = w.state.dmm.probeR;
            const auto black = w.state.dmm.probeB;
            key(w.repair, Qt::Key_Space);
            tests["gdm_latch_lab_6"] = kept && w.state.dmm.fuseOpen && !w.repair->isEnabled() &&
                !w.out.dmmConnected && !w.out.dc.currents.count("DMM_BURDEN");
            key(w.dmmLeads, Qt::Key_Space);
            tests["gdm_detach"] = dmmProbesDetached(w.state) && w.state.dmm.fuseOpen && w.repair->isEnabled();
            key(w.repair, Qt::Key_Space);
            tests["gdm_repair"] = !w.state.dmm.fuseOpen && !w.out.dmmConnected && !w.repair->isEnabled();
            key(w.dmmLeads, Qt::Key_Space);
            tests["gdm_reconnect"] = w.state.dmm.probeR == red && w.state.dmm.probeB == black &&
                w.out.dmmConnected && std::abs(w.out.dmmMain.value - .0151) < .0001;
            key(w.dmmLeads, Qt::Key_Space);
            w.loadPreset(12);
            tests["gdm_no_stale_leads"] = dmmProbesDetached(w.state) && !w.dmmLeads->isEnabled();
            tests["empty_no_fake_voltage"] = w.out.nodeMidLabel.empty() && !w.rubricLbl->text().contains("0.0000 V");
            const auto emptyReport = w.reportText(true);
            const auto emptyMarkdown = w.reportText(false);
            tests["empty_report_no_default_course"] = !emptyReport.contains("EL-2110") &&
                !emptyMarkdown.contains("EL-2110") && emptyReport.contains("Salida apagada") &&
                emptyReport.contains("GDS-1202B CH1:</b> Sin conexión") &&
                emptyMarkdown.contains("GDS-1202B CH1:** Sin conexión") &&
                !emptyReport.contains("Vpp 0 V") && !emptyMarkdown.contains("## Criterios");
            tests["named_station_controls"] = !w.areaCombo->accessibleName().isEmpty() &&
                !w.suiteMode->accessibleName().isEmpty() && !w.tabs->tabBar()->accessibleName().isEmpty();
            w.loadTecLab("cc_thevenin_maxpower");
            const auto task = lab::curriculum::findCurriculumExperiment("cc_thevenin_maxpower");
            tests["curriculum_criteria"] = task && w.rubric && w.rubric->totalCount > 0 &&
                w.rubric->totalCount == int(task->rubricTargets.size()) && !w.rubric->checks.empty() &&
                w.rubricText().contains(QString::fromStdString(w.rubric->checks.front().label)) &&
                !w.rubricLbl->text().contains("0/0");
            const auto courseHtml = w.reportText(true);
            const auto courseMd = w.reportText(false);
            const auto initialCriteria = w.rubricText();
            key(w.psuCh1V,Qt::Key_Down);
            const auto editedHtml = w.reportText(true);
            tests["curriculum_report_after_edit"] = courseHtml.contains("EL-2113") && courseMd.contains("EL-2113") &&
                !courseHtml.contains("EL-2110") && !courseMd.contains("EL-2110") &&
                courseHtml.contains(initialCriteria.toHtmlEscaped()) && courseMd.contains("## Criterios") &&
                initialCriteria!=w.rubricText() && editedHtml.contains(w.rubricText().toHtmlEscaped()) &&
                !editedHtml.contains(initialCriteria.toHtmlEscaped());
            // Inspect the actual modal reader, including both themes, without
            // waiting for manual interaction or reaching outside this process.
            const auto readableCriteria = [&w](bool darkTheme) {
                w.darkBox->setChecked(darkTheme);
                bool readable = false;
                QTimer inspect;
                inspect.setSingleShot(true);
                QObject::connect(&inspect, &QTimer::timeout, &w, [&] {
                    auto* dialog = w.findChild<QDialog*>(QString(), Qt::FindDirectChildrenOnly);
                    if (!dialog) return;
                    if (auto* reader = dialog->findChild<QPlainTextEdit*>()) {
                        const auto palette = reader->palette();
                        const auto luminance = [](QColor color) {
                            const auto linear = [](double c) {
                                return c <= .04045 ? c/12.92 : std::pow((c+.055)/1.055,2.4);
                            };
                            return .2126*linear(color.redF())+.7152*linear(color.greenF())+.0722*linear(color.blueF());
                        };
                        const auto a = luminance(palette.color(QPalette::Text));
                        const auto b = luminance(palette.color(QPalette::Base));
                        readable = reader->isReadOnly() && reader->toPlainText()==w.rubricText() &&
                            !reader->accessibleName().isEmpty() && (a>b)==darkTheme &&
                            (std::max(a,b)+.05)/(std::min(a,b)+.05) >= 4.5;
                    }
                    dialog->reject();
                });
                inspect.start(0);
                w.rubricDetails->click();
                inspect.stop();
                return readable;
            };
            tests["criteria_dark_contrast"] = readableCriteria(true);
            tests["criteria_light_contrast"] = readableCriteria(false);
            w.tabs->setCurrentIndex(2);
            w.suiteMode->setCurrentIndex(1);
            key(w.btnRunSuite, Qt::Key_Space);
            const bool motor = w.suitePlot->hasCurve() && w.suitePlot->title.contains("Motor");
            key(w.suiteMode, Qt::Key_Down);
            tests["suite_invalidates_stale_curve"] = motor && w.suiteMode->currentIndex()==2 &&
                w.suitePlot->xs.empty() && w.suitePlot->ys.empty() && w.suitePlot->ys2.empty() &&
                !w.suitePlot->tableButton->isEnabled() && !w.suitePlot->toolTip().contains("Motor");
            key(w.btnRunSuite, Qt::Key_Space);
            key(w.suitePlot, Qt::Key_End);
            tests["spectrum_keyboard_cursor"] = w.suitePlot->hasCurve() &&
                w.suitePlot->cursor+1==w.suitePlot->xs.size() && w.suitePlot->cursorText().contains("Hz");
            w.loadPreset(10);
            w.tabs->setCurrentIndex(1);
            key(w.btnSweep, Qt::Key_Space);
            const bool swept = w.bodePlot->hasSecond() && w.bodePlot->primaryLabel=="dB" &&
                w.bodePlot->secondaryLabel=="°" && w.bodePlot->tableButton->isEnabled() &&
                w.bodePlot->provenance.contains("AC ejecutado: mna_ac");
            tests["bode_units_and_engine"] = swept;
            const bool capturedAc = w.reportText(true).contains("AC ejecutado: mna_ac") &&
                                    w.reportText(false).contains("Muestra seleccionada");
            w.applyDivisorLoad(2);
            tests["report_excludes_stale_ac"] = capturedAc &&
                !w.reportText(true).contains("AC ejecutado:") && !w.reportText(false).contains("Muestra seleccionada");
            tests["bode_change_invalidates"] = swept && !w.bodePlot->hasCurve() && w.bodePlot->provenance.isEmpty() &&
                w.bodeContext->text().isEmpty() && !w.bodePlot->tableButton->isEnabled();
            w.tabs->setCurrentIndex(0);
            // Two distinct project extensions must never travel to a new topology.
            const auto fps = lab::schematics::supportedKiCadFootprintsForKind("R");
            const QString fp = fps.empty() ? QString{} : QString::fromStdString(fps.front());
            const QJsonObject physical{{"version",1},{"footprints",QJsonObject{{"R1",fp}}}};
            const QJsonObject drawing{{"version",1},{"footprints",QJsonObject{}},{"wires",QJsonArray{}},
                {"parts",QJsonArray{QJsonObject{{"id","R1"},{"kind","R"},{"u",0.5},{"v",0.4},{"turn",0},{"value",1000.},{"limitAmps",1.}}}}};
            const auto project = [](int preset, const QString& name, const QJsonObject& ext) {
                auto obj = QJsonDocument::fromJson(QByteArray::fromStdString(benchStateToJson(makePresetBench(preset)))).object();
                obj.insert(name, ext);
                return QJsonDocument(obj).toJson(QJsonDocument::Compact).toStdString();
            };
            const auto saved = [&w] { return QJsonDocument::fromJson(w.projectBytes()).object(); };
            const bool a = w.openBenchJson(project(0,"instanceFootprints",physical)) &&
                saved().value("instanceFootprints").toObject()==physical;
            bool footprintExported = false;
            try { footprintExported = a && !fp.isEmpty() && w.kiCadDocument().find(fp.toStdString())!=std::string::npos; }
            catch (const std::exception&) {}
            tests["kicad_instance_footprint"] = footprintExported;
            const bool b = w.openBenchJson(project(12,"schematicEditor",drawing)) &&
                saved().value("schematicEditor").toObject()==drawing && !saved().contains("instanceFootprints");
            const auto beforeError = w.projectBytes();
            tests["bad_load_atomic"] = b && !w.openBenchJson("{") && beforeError==w.projectBytes();
            w.loadPreset(6);
            const bool clean = w.preservedExtras.isEmpty() && !saved().contains("schematicEditor");
            w.undoAct->trigger();
            const bool restoredEmpty = saved().value("schematicEditor").toObject()==drawing && w.state.presetId==12;
            w.undoAct->trigger();
            const bool restoredA = saved().value("instanceFootprints").toObject()==physical && !saved().contains("schematicEditor");
            w.redoAct->trigger();
            const bool restoredB = saved().value("schematicEditor").toObject()==drawing && !saved().contains("instanceFootprints");
            w.redoAct->trigger();
            tests["isolated_document_undo_redo"] = a && b && clean && restoredEmpty && restoredA && restoredB &&
                w.state.presetId==6 && w.preservedExtras.isEmpty();
            QTemporaryDir scratch;
            bool safeWrite = false;
            if (scratch.isValid()) {
                const auto path = scratch.filePath("bench.json");
                QFile checkFile(path);
                safeWrite = MainWindow2D::saveBytes(path,beforeError).isEmpty() &&
                    !MainWindow2D::saveBytes(path,QByteArray{}).isEmpty() &&
                    checkFile.open(QIODevice::ReadOnly) && checkFile.readAll()==beforeError;
            }
            tests["atomic_file_write"] = safeWrite;
            bool pass=true;
            for(auto v:tests)pass=pass && v.toBool();
            QFile f(report);QDir().mkpath(QFileInfo(report).absolutePath());
            auto json=QJsonDocument(tests).toJson();
            if(!f.open(QIODevice::WriteOnly|QIODevice::Truncate) || f.write(json)!=json.size())pass=false;
            QApplication::exit(pass?0:2);
        });
        return app.exec();
    }
    int si = args.indexOf("--shot");
    if (si >= 0 && si + 1 < args.size()) {
        QString outPath = args[si + 1];
        QTimer::singleShot(900, &w, [&w, outPath] {
            QDir().mkpath(QFileInfo(outPath).absolutePath());
            QApplication::exit(w.grab().save(outPath)?0:2);
        });
    }
    return app.exec();
}
