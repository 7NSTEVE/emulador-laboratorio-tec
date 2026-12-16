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
        qp.drawText(QRect(10, 6, width() - 120, 36), Qt::AlignVCenter | Qt::AlignLeft, mainText);
        qp.setPen(QColor(255, 200, 92));
        qp.setFont(QFont("Consolas", 11, QFont::Bold));
        qp.drawText(QRect(10, 44, width() - 150, 24), Qt::AlignVCenter | Qt::AlignLeft, subText);
        qp.setPen(QColor(160, 215, 255));
        qp.setFont(QFont("Consolas", 11, QFont::Bold));
        qp.drawText(QRect(width() - 140, 8, 130, 24), Qt::AlignRight | Qt::AlignVCenter, modeText);
        qp.setPen(QColor(255, 130, 120));
        qp.setFont(QFont("Segoe UI", 9, QFont::Bold));
        qp.drawText(QRect(width() - 140, 44, 130, 22), Qt::AlignRight | Qt::AlignVCenter, statusText);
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
    std::vector<double> xs, ys, ys2;
    bool logX = false;
    bool smithMode = false;
    double swrRadius = 0.0;

    CurvePlot2D() { setMinimumHeight(180); }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), QColor(18, 26, 38));
        p.setPen(QColor(56, 76, 102));
        p.drawRect(rect().adjusted(0, 0, -1, -1));
        p.setPen(QColor(225, 238, 252));
        p.setFont(QFont("Segoe UI", 9, QFont::DemiBold));
        p.drawText(10, 18, title);

        const QRectF g(42, 26, std::max(40, width() - 56), std::max(40, height() - 56));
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
        } else if (xs.size() >= 2 && ys.size() == xs.size()) {
            double minX = logX ? std::log10(std::max(1e-4, xs.front())) : xs.front();
            double maxX = logX ? std::log10(std::max(1e-4, xs.back())) : xs.back();
            double minY = ys[0], maxY = ys[0];
            for (double y : ys) { if (std::isfinite(y)) { minY = std::min(minY, y); maxY = std::max(maxY, y); } }
            if (std::abs(maxX - minX) < 1e-9) { minX -= 1; maxX += 1; }
            if (std::abs(maxY - minY) < 1e-9) { minY -= 1; maxY += 1; }
            for (int i = 1; i < 4; ++i) {
                p.setPen(QColor(34, 50, 70));
                p.drawLine(QPointF(g.left(), g.top() + g.height() * i / 4.0), QPointF(g.right(), g.top() + g.height() * i / 4.0));
            }
            auto buildPath = [&](const std::vector<double>& yv, double loY, double hiY) {
                QPainterPath path;
                for (std::size_t i = 0; i < xs.size(); ++i) {
                    const double xv = logX ? std::log10(std::max(1e-4, xs[i])) : xs[i];
                    const double px = g.left() + (xv - minX) / (maxX - minX) * g.width();
                    const double py = g.top() + (1.0 - (std::clamp(yv[i], loY, hiY) - loY) / std::max(1e-9, hiY - loY)) * g.height();
                    if (i == 0) path.moveTo(px, py); else path.lineTo(px, py);
                }
                return path;
            };
            p.setPen(QPen(QColor(96, 184, 255), 2.0));
            p.drawPath(buildPath(ys, minY, maxY));
            if (ys2.size() == xs.size()) {
                double lo2 = ys2[0], hi2 = ys2[0];
                for (double y : ys2) { lo2 = std::min(lo2, y); hi2 = std::max(hi2, y); }
                if (std::abs(hi2 - lo2) < 1e-9) { lo2 -= 1; hi2 += 1; }
                p.setPen(QPen(QColor(88, 214, 163), 1.5, Qt::DashLine));
                p.drawPath(buildPath(ys2, lo2, hi2));
            }
        }
        p.setPen(QColor(175, 200, 224));
        p.setFont(QFont("Consolas", 9));
        p.drawText(10, height() - 9, summary);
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
    CurvePlot2D* suitePlot = nullptr;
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
    QDoubleSpinBox* genFreqSpin = nullptr;
    QDoubleSpinBox* genVppSpin = nullptr;
    QCheckBox* psuOnBox = nullptr;
    QCheckBox* genOnBox = nullptr;
    QCheckBox* xyBox = nullptr;
    bool updatingUi = false;
    QCheckBox* darkBox = nullptr;
    QPushButton* rubricDetails = nullptr;
    QJsonObject preservedExtras; // Preserves schematicEditor & instanceFootprints from 3D saves
    std::vector<LabBenchState> undoStack;
    std::vector<LabBenchState> redoStack;
    QAction* undoAct = nullptr;
    QAction* redoAct = nullptr;
    void pushUndo() {
        undoStack.push_back(state);
        if (undoStack.size() > 64) undoStack.erase(undoStack.begin());
        redoStack.clear();
        if (undoAct) undoAct->setEnabled(!undoStack.empty());
        if (redoAct) redoAct->setEnabled(!redoStack.empty());
    }
    void undo2D() {
        if (undoStack.empty()) return;
        redoStack.push_back(state);
        LabBenchState prev = std::move(undoStack.back());
        undoStack.pop_back();
        prev.dmm.fuseOpen = state.dmm.fuseOpen;
        state = std::move(prev);
        resetSelection();
        recompute();
        if (undoAct) undoAct->setEnabled(!undoStack.empty());
        if (redoAct) redoAct->setEnabled(!redoStack.empty());
    }
    void redo2D() {
        if (redoStack.empty()) return;
        undoStack.push_back(state);
        LabBenchState next = std::move(redoStack.back());
        redoStack.pop_back();
        next.dmm.fuseOpen = state.dmm.fuseOpen;
        state = std::move(next);
        resetSelection();
        recompute();
        if (undoAct) undoAct->setEnabled(!undoStack.empty());
        if (redoAct) redoAct->setEnabled(!redoStack.empty());
    }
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
            QDialog {background:%3;}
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
        for(auto* box:{presetCombo,labCombo}) {
            box->setMinimumContentsLength(13);
            box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            box->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
            box->setMinimumWidth(125);
        }
        presetCombo->setAccessibleName("Montaje de ejemplo");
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
        scopeLay->addWidget(scopeDisp);
        auto* scopeCtrls = new QHBoxLayout();
        probeCombo = new QComboBox();
        probeCombo->addItems({"off", "bnc", "1x", "10x"});
        connect(probeCombo, QOverload<int>::of(&QComboBox::activated), [this](int) {
            state.scope.probe1 = probeCombo->currentText().toStdString();
            state.scope.screenAttn1 = (state.scope.probe1 == "10x") ? 10 : 1;
            recompute();
        });
        xyBox = new QCheckBox("Modo XY");
        connect(xyBox, &QCheckBox::toggled, [this](bool v) {
            if (updatingUi) return;
            state.scope.xyMode = v;
            recompute();
        });
        auto* btnAuto = new QPushButton("Autoset");
        connect(btnAuto, &QPushButton::clicked, [this] {
            double v = std::max(0.5, std::max(out.ch1Acq.stats.vpp, std::fabs(out.ch1DisplayedDc)));
            static const double steps[] = {0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0};
            for (double vd : steps) if (vd * 3.2 >= v) { state.scope.vdiv1 = vd; break; }
            recompute();
        });
        scopeCtrls->addWidget(new QLabel("Sonda CH1:"));
        scopeCtrls->addWidget(probeCombo);
        scopeCtrls->addWidget(xyBox);
        scopeCtrls->addWidget(btnAuto);
        scopeCtrls->addStretch();
        scopeLay->addLayout(scopeCtrls);
        leftLay->addWidget(scopeGrp, 3);

        auto* dmmGrp = new QGroupBox("Multímetro   /   GW Instek GDM-8341");
        auto* dmmLay = new QVBoxLayout(dmmGrp);
        dmmVfd = new VfdWidget();
        dmmLay->addWidget(dmmVfd);
        auto* dmmRow = new QHBoxLayout();
        dmmModeCombo = new QComboBox();
        dmmModeCombo->addItems({"DCV", "ACV", "DCI", "ACI", "OHM", "CONT", "DIODE", "CAP", "FREQ", "PERIOD", "DBM", "DCACV"});
        connect(dmmModeCombo, QOverload<int>::of(&QComboBox::activated), [this](int) {
            state.dmm.mode = dmmModeCombo->currentText().toStdString();
            recompute();
        });
        dmmRow->addWidget(new QLabel("Función:"));
        dmmRow->addWidget(dmmModeCombo);
        dmmJackCombo = new QComboBox();
        dmmJackCombo->addItems({"V/Ω", "mA"});
        dmmJackCombo->setAccessibleName("Borne de la punta roja");
        dmmJackCombo->setToolTip("Borne rojo del GDM virtual, independiente de la función");
        connect(dmmJackCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
            state.dmm.lowJack = idx == 1;
            recompute();
        });
        dmmRow->addWidget(dmmJackCombo);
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
        psuOnBox = new QCheckBox("Salida");
        connect(psuOnBox, &QCheckBox::toggled, [this](bool v) { if (!updatingUi) { state.psu.on = v; recompute(); } });
        psuCh1V = new QDoubleSpinBox(); psuCh1V->setRange(0, 32); psuCh1V->setSingleStep(0.5); psuCh1V->setSuffix(" V");
        connect(psuCh1V, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this](double v) { if (!updatingUi) { state.psu.voltage = v; recompute(); } });
        psuCh1I = new QDoubleSpinBox(); psuCh1I->setRange(0.01, 3.0); psuCh1I->setSingleStep(0.05); psuCh1I->setSuffix(" A");
        connect(psuCh1I, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this](double v) { if (!updatingUi) { state.psu.ilimit = v; recompute(); } });
        psuCh2V = new QDoubleSpinBox(); psuCh2V->setRange(0, 32); psuCh2V->setSingleStep(0.5); psuCh2V->setSuffix(" V");
        connect(psuCh2V, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this](double v) { if (!updatingUi) { state.psu.ch2Voltage = v; recompute(); } });
        psuReadoutLbl = new QLabel();
        psuForm->addRow(psuOnBox);
        psuForm->addRow("CH1 V:", psuCh1V);
        psuForm->addRow("CH1 Ilim:", psuCh1I);
        psuForm->addRow("CH2 V:", psuCh2V);
        psuReadoutLbl->setObjectName("quiet");
        psuReadoutLbl->setWordWrap(true);
        psuForm->addRow(psuReadoutLbl);
        srcRow->addWidget(psuGrp, 1);

        auto* genGrp = new QGroupBox("Generador   /   Hantek HDG3000B");
        auto* genForm = new QFormLayout(genGrp);
        genOnBox = new QCheckBox("Salida CH1");
        connect(genOnBox, &QCheckBox::toggled, [this](bool v) { if (!updatingUi) { state.gen.on = v; recompute(); } });
        genWaveCombo = new QComboBox();
        const QStringList names={"Senoidal","Cuadrada","Triangular","Rampa","Pulso","Ruido","Continua"};
        const QStringList codes={"sine","square","triangle","ramp","pulse","noise","dc"};
        for(int i=0;i<names.size();++i)genWaveCombo->addItem(names[i],codes[i]);
        connect(genWaveCombo, QOverload<int>::of(&QComboBox::activated), [this](int) {
            state.gen.wave = genWaveCombo->currentData().toString().toStdString();
            recompute();
        });
        genFreqSpin = new QDoubleSpinBox(); genFreqSpin->setRange(0.1, 5e6); genFreqSpin->setDecimals(2); genFreqSpin->setSuffix(" Hz");
        connect(genFreqSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this](double v) { if (!updatingUi) { state.gen.freq = v; recompute(); } });
        genVppSpin = new QDoubleSpinBox(); genVppSpin->setRange(0.01, 20.0); genVppSpin->setDecimals(2); genVppSpin->setSuffix(" Vpp");
        connect(genVppSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this](double v) { if (!updatingUi) { state.gen.vpp = v; recompute(); } });
        genForm->addRow(genOnBox);
        genForm->addRow("Onda:", genWaveCombo);
        genForm->addRow("Frecuencia:", genFreqSpin);
        genForm->addRow("Amplitud:", genVppSpin);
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
        auto* tabs = new QTabWidget();
        tabs->addTab(vertical, "Protoboard y Diagnóstico");

        auto* bodeTab = new QWidget();
        auto* bodeLay = new QVBoxLayout(bodeTab);
        bodePlot = new CurvePlot2D();
        bodePlot->title = "Diagrama de Bode AC (MNA / ngspice)";
        bodePlot->logX = true;
        auto* btnSweep = new QPushButton("Ejecutar barrido AC (10 Hz – 1 MHz)");
        connect(btnSweep, &QPushButton::clicked, this, [this] {
            const auto ac = lab::solveBenchAC(state, 10.0, 1e6, 20, {}, state.solverBackend == "ngspice");
            bodePlot->xs.clear(); bodePlot->ys.clear(); bodePlot->ys2.clear();
            for (const auto& pt : ac.points) {
                bodePlot->xs.push_back(pt.freqHz);
                bodePlot->ys.push_back(pt.magDb);
                bodePlot->ys2.push_back(pt.phaseDeg);
            }
            bodePlot->summary = ac.ok
                ? QString("fc(-3dB)=%1 Hz · f0=%2 Hz · Q=%3 (%4 pts)")
                      .arg(ac.cutoffMinus3DbHz, 0, 'f', 1).arg(ac.resonanceHz, 0, 'f', 1)
                      .arg(ac.qualityFactorQ, 0, 'f', 2).arg(ac.points.size())
                : QString::fromStdString(ac.error);
            bodePlot->update();
        });
        bodeLay->addWidget(btnSweep);
        bodeLay->addWidget(bodePlot, 1);
        tabs->addTab(bodeTab, "Bode / AC");

        auto* suiteTab = new QWidget();
        auto* suiteLay = new QVBoxLayout(suiteTab);
        auto* suiteBar = new QHBoxLayout();
        auto* suiteMode = new QComboBox();
        suiteMode->addItems({"Control: TRMS 33-942 (PID)", "Control: Motor DC (Escalón)", "Señales: FFT / PSD", "Comms: AM-DSB-SC", "EM: Carta de Smith (100+j50 Ω)", "Energía: Panel FV (I-V / P-V)", "Comunidad: ADS1115 PPG 72 BPM"});
        auto* btnRunSuite = new QPushButton("Calcular");
        suitePlot = new CurvePlot2D();
        connect(btnRunSuite, &QPushButton::clicked, this, [this, suiteMode] {
            const int idx = suiteMode->currentIndex();
            suitePlot->smithMode = false; suitePlot->logX = false;
            suitePlot->xs.clear(); suitePlot->ys.clear(); suitePlot->ys2.clear();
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
                suitePlot->xs = sp.freqHz; suitePlot->ys = sp.magDb;
                suitePlot->summary = QString("Pico: %1 Hz (%2 dB)").arg(sp.peakFreqHz,0,'f',1).arg(sp.peakDb,0,'f',1);
            } else if (idx == 3) {
                const auto am = lab::dsp::simulateAmDsbSc();
                suitePlot->title = "AM-DSB-SC · Mensaje vs Demodulada";
                suitePlot->xs = am.t; suitePlot->ys = am.demodulated; suitePlot->ys2 = am.message;
                suitePlot->summary = QString("Correlación recuperación: %1 · fc=%2 Hz").arg(am.recoveryCorrelation,0,'f',4).arg(am.fcHz,0,'f',0);
            } else if (idx == 4) {
                const auto tl = lab::dsp::analyzeTransmissionLine({50.0, {100.0, 50.0}, 0.25, 300e6, 1.0, 0.0});
                suitePlot->title = "Carta de Smith (Z0=50 Ω, ZL=100+j50 Ω)";
                suitePlot->smithMode = true; suitePlot->swrRadius = tl.swrCircleRadius;
                suitePlot->xs = tl.smithArcRe; suitePlot->ys = tl.smithArcIm;
                suitePlot->summary = QString("VSWR=%1 · RL=%2 dB · Zin=%3%4j%5 Ω").arg(tl.vswr,0,'f',2).arg(tl.returnLossDb,0,'f',1).arg(tl.zIn.real(),0,'f',1).arg(tl.zIn.imag()>=0?"+":"-").arg(std::abs(tl.zIn.imag()),0,'f',1);
            } else if (idx == 5) {
                lab::Element pv; pv.id = "PV1"; pv.kind = lab::Element::Kind::PvCell;
                pv.a = "pv_p"; pv.b = "0"; pv.iPhoto = 3.2; pv.irradianceWm2 = 1000.0;
                pv.tempC = 25.0; pv.cellsSeries = 36.0; pv.rSeries = 0.35; pv.rShunt = 200.0;
                const auto c = lab::sweepPvCurve(pv, 60);
                suitePlot->title = "Panel Fotovoltaico · Curvas I-V y P-V (1000 W/m²)";
                for (const auto& pt : c.points) { suitePlot->xs.push_back(pt.voltageV); suitePlot->ys.push_back(pt.currentA); suitePlot->ys2.push_back(pt.powerW); }
                suitePlot->summary = QString("Voc=%1 V · Isc=%2 A · Pmpp=%3 W · FF=%4%").arg(c.vocV,0,'f',2).arg(c.iscA,0,'f',2).arg(c.pmppW,0,'f',1).arg(c.fillFactor*100.0,0,'f',1);
            } else {
                lab::electronics::PpgSynthParams sp; sp.targetBpm = 72.0;
                const auto r = lab::electronics::simulateAndAnalyzePpg(sp);
                suitePlot->title = "ADS1115 16-bit · PPG Educativo Sintético";
                suitePlot->xs = r.timeS; suitePlot->ys = r.filteredVolts;
                suitePlot->summary = QString("BPM=%1 · Est. educativa: %2/%3 mmHg (Notch 60 Hz)").arg(r.estimatedBpm,0,'f',1).arg(r.systolicMmHg,0,'f',0).arg(r.diastolicMmHg,0,'f',0);
            }
            suitePlot->update();
        });
        suiteBar->addWidget(suiteMode, 1);
        suiteBar->addWidget(btnRunSuite);
        suiteLay->addLayout(suiteBar);
        suiteLay->addWidget(suitePlot, 1);
        tabs->addTab(suiteTab, "Control y Señales");

        auto* digTab = new QWidget();
        auto* digLay = new QVBoxLayout(digTab);
        auto* digBar = new QHBoxLayout();
        auto* btnRv = new QPushButton("Ejecutar RISC-V (fibonacci)");
        auto* btnVl = new QPushButton("Simular Verilog (suma)");
        digitalLog = new QPlainTextEdit();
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
        footRow->addWidget(solverLbl, 1);
        footRow->addWidget(rubricLbl, 2);
        root->addLayout(footRow);

        rubricDetails=new QPushButton("Ver criterios");
        footRow->addWidget(rubricDetails);
        connect(rubricDetails,&QPushButton::clicked,this,[this] {
            auto info=lab::electronics::findTecLab(state.tecLabId);
            if(!info)return;
            const auto ev=lab::electronics::evaluateTecLab(state.tecLabId,state,out);
            QStringList lines;
            for(size_t i=0;i<ev.checks.size()&&i<info->targets.size();++i) {
                const auto& c=ev.checks[i];
                const auto& t=info->targets[i];
                const double delta=std::max({t.absTolerance,std::abs(c.expected)*t.tolerancePct/100.,1e-9});
                lines<<QString("%1 · %2\n%3 %4   |   Referencia: %5 ± %6 %4")
                    .arg(c.passed?"Cumple":"Revisar").arg(QString::fromStdString(c.label))
                    .arg(c.measured,0,'g',5).arg(QString::fromStdString(c.unit))
                    .arg(c.expected,0,'g',5).arg(delta,0,'g',5);
            }
            QMessageBox box(this);
            box.setWindowTitle("Criterios de la práctica");box.setTextFormat(Qt::PlainText);
            box.setText(lines.join("\n\n"));box.setInformativeText("Se compara la diferencia absoluta con la tolerancia indicada. La rúbrica no evalúa la interfaz.");
            box.exec();
        });
        appearance(false);
        resize(QSize(1440,900).boundedTo(screen()->availableGeometry().size()-QSize(35,70)));
        loadPreset(0);
    }

    void loadTopology(LabBenchState next) {
        if (!state.comps.empty() || !state.wires.empty()) pushUndo();
        // Switching circuits must not repair the instrument or transplant parked leads.
        next.dmm.fuseOpen = next.dmm.fuseOpen || state.dmm.fuseOpen;
        state = std::move(next);
        resetSelection();
        recompute();
    }

    void loadPreset(int id) {
        loadTopology(lab::makePresetBench(std::clamp(id, 0, 14)));
    }

    void loadTecLab(const QString& labId) {
        auto res = lab::electronics::makeTecLabBench(labId.toStdString());
        if (!res) res = lab::curriculum::makeCurriculumBench(labId.toStdString());
        if (res) loadTopology(std::move(*res));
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

    void recompute() {
        out = lab::advanceBench(state);
        updatingUi = true;
        const QString lab=QString::fromStdString(state.tecLabId);
        presetCombo->setCurrentIndex(!lab.isEmpty() || state.presetId<0 || state.presetId>=presetCombo->count()?-1:state.presetId);
        presetCombo->setPlaceholderText(lab.isEmpty()?"Personalizado":"Práctica");
        labCombo->setCurrentIndex(std::max(0,labCombo->findData(lab)));
        labCombo->setToolTip(labCombo->currentText());
        presetCombo->setToolTip(presetCombo->currentText());
        solverCombo->setCurrentText(QString::fromStdString(state.solverBackend));
        probeCombo->setCurrentText(QString::fromStdString(state.scope.probe1));
        xyBox->setChecked(state.scope.xyMode);
        dmmModeCombo->setCurrentText(QString::fromStdString(state.dmm.mode));
        dmmJackCombo->setCurrentIndex(state.dmm.lowJack ? 1 : 0);
        const bool detached = dmmProbesDetached(state);
        const bool parked = !parkedRed.empty() || !parkedBlack.empty();
        dmmLeads->setText(!detached ? "Retirar puntas" : parked ? "Reconectar" : "Sin puntas");
        dmmLeads->setEnabled(!detached || parked);
        const bool fuseReady = canReplaceVirtualFuse(state);
        const bool boardFault = std::any_of(state.comps.begin(), state.comps.end(),
            [](const BenchComp& c){ return !c.failure.empty(); });
        repair->setEnabled(fuseReady || boardFault);
        repair->setToolTip(state.dmm.fuseOpen && !fuseReady
            ? "El fusible de mA requiere retirar ambas puntas. Los fallos de la placa son independientes."
            : "Reparar los fallos del banco virtual");
        psuOnBox->setChecked(state.psu.on);
        psuCh1V->setValue(state.psu.voltage);
        psuCh1I->setValue(state.psu.ilimit);
        psuCh2V->setValue(state.psu.ch2Voltage);
        genOnBox->setChecked(state.gen.on);
        genWaveCombo->setCurrentIndex(genWaveCombo->findData(QString::fromStdString(state.gen.wave)));
        genFreqSpin->setValue(state.gen.freq);
        genVppSpin->setValue(state.gen.vpp);
        updatingUi = false;

        scopeDisp->state = state;
        scopeDisp->out = out;
        scopeDisp->setToolTip("CH1 DC: "+formatSI(out.ch1DisplayedDc,"V")+"  ·  CH2 DC: "+formatSI(out.ch2DisplayedDc,"V")+
            "\nDisparo: "+formatSI(state.scope.trigLevel,"V"));
        scopeDisp->update();

        if (out.dmmConnected)
            dmmVfd->mainText = QString::fromStdString(out.dmmMain.formatted) + " " + QString::fromStdString(out.dmmMain.unit);
        else if (detached) dmmVfd->mainText = "SIN PUNTAS";
        else if (state.dmm.probeR.empty() || state.dmm.probeB.empty()) dmmVfd->mainText = "1 PUNTA";
        else if (out.jackMismatch) dmmVfd->mainText = "BORNE";
        else if (state.dmm.lowJack && state.dmm.fuseOpen) dmmVfd->mainText = "FUSIBLE mA";
        else dmmVfd->mainText = "ABIERTO";
        dmmVfd->subText = out.dmmSub.formatted.empty()
            ? ""
            : (QString::fromStdString(out.dmmSub.formatted) + " " + QString::fromStdString(out.dmmSub.unit));
        if (state.dmm.fuseOpen && !out.dmmConnected)
            dmmVfd->subText = fuseReady ? "Reparar fallos" : "Retire puntas";
        dmmVfd->modeText = QString::fromStdString(state.dmm.mode);
        dmmVfd->statusText = state.dmm.fuseOpen ? "FUSIBLE" : (out.jackMismatch ? "REVISE ENTRADA" : "50 000 cuentas");
        dmmVfd->update();

        psuReadoutLbl->setText(QString("CH1 %1 V / %2 mA (%3) | CH2 %4 V")
                               .arg(out.psuVout, 0, 'f', 2)
                               .arg(out.psuIout * 1000.0, 0, 'f', 1)
                               .arg(out.psuCC ? "CC" : "CV")
                               .arg(out.psuCh2Vout, 0, 'f', 2));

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
        if (!state.tecLabId.empty()) {
            auto ev = lab::electronics::evaluateTecLab(state.tecLabId, state, out);
            rubricLbl->setText(QString("Rúbrica: %2 (%3/%4)   ·   %1")
                               .arg("DC: punto de operación   |   RMS: transitorio")
                               .arg(ev.passed ? "CUMPLE" : "REVISAR")
                               .arg(ev.passedCount).arg(ev.totalCount));
        } else {
            rubricLbl->setText(QString("Nodo (%1): %2 V")
                               .arg(QString::fromStdString(out.nodeMidLabel))
                               .arg(out.nodeMidVoltage, 0, 'f', 4));
        }
    }

    void saveJson() {
        QString p = QFileDialog::getSaveFileName(this, "Guardar banco JSON", "banco.json", "JSON (*.json)");
        if (p.isEmpty()) return;
        QFile f(p);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            std::string s = lab::benchStateToJson(state);
            if (!preservedExtras.isEmpty()) {
                QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(s));
                if (doc.isObject()) {
                    QJsonObject obj = doc.object();
                    for (auto it = preservedExtras.begin(); it != preservedExtras.end(); ++it) {
                        obj[it.key()] = it.value();
                    }
                    const QByteArray merged = QJsonDocument(obj).toJson(QJsonDocument::Indented);
                    f.write(merged);
                    return;
                }
            }
            f.write(s.data(), static_cast<qint64>(s.size()));
        }
    }
    void loadJson() {
        QString p = QFileDialog::getOpenFileName(this, "Cargar banco JSON", "", "JSON (*.json)");
        if (p.isEmpty()) return;
        QFile f(p);
        if (!f.open(QIODevice::ReadOnly)) return;
        openBenchJson(f.readAll().toStdString());
    }
    bool openBenchJson(const std::string& json) {
        auto parsed = lab::parseBenchStateJson(json);
        if (!parsed) return false;
        preservedExtras = QJsonObject{};
        const QJsonDocument rawDoc = QJsonDocument::fromJson(QByteArray::fromStdString(json));
        if (rawDoc.isObject()) {
            const QJsonObject rawObj = rawDoc.object();
            if (rawObj.contains("schematicEditor")) preservedExtras["schematicEditor"] = rawObj.value("schematicEditor");
            if (rawObj.contains("instanceFootprints")) preservedExtras["instanceFootprints"] = rawObj.value("instanceFootprints");
        }
        loadTopology(std::move(*parsed));
        return true;
    }
    void exportReport() {
        QString p = QFileDialog::getSaveFileName(this, "Exportar informe de laboratorio", "informe_lab.html", "HTML imprimible (*.html);;Markdown (*.md)");
        if (p.isEmpty()) return;
        QFile f(p);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) return;
        const bool isHtml = p.endsWith(".html", Qt::CaseInsensitive) || p.endsWith(".htm", Qt::CaseInsensitive);
        const BoardNets nets(state);
        if (isHtml) {
            const std::string svg = lab::schematics::exportBenchSchematicSvg(state, &out, "Esquemático 2D");
            QString html = QStringLiteral("<!DOCTYPE html><html lang=\"es\"><head><meta charset=\"utf-8\">"
                "<title>Informe de Laboratorio — EL-2110</title>"
                "<style>body{font-family:'Segoe UI',system-ui,sans-serif;max-width:960px;margin:24px auto;padding:0 16px;color:#112233}"
                "h1,h2{color:#0b4f6c}table{border-collapse:collapse;width:100%;margin:12px 0;font-size:13px}"
                "th,td{border:1px solid #cbd5e1;padding:6px 8px;text-align:left}th{background:#f1f5f9}"
                ".svgwrap{border:1px solid #cbd5e1;border-radius:8px;overflow:hidden;margin:12px 0}</style></head><body>"
                "<h1>Informe de Laboratorio — EL-2110</h1>");
            html += QString("<p><b>Práctica / Preset:</b> %1 (Preset %2) · <b>Motor:</b> %3</p>")
                        .arg(state.tecLabId.empty() ? QStringLiteral("Personalizado") : QString::fromStdString(state.tecLabId))
                        .arg(state.presetId).arg(QString::fromStdString(out.solverCheck.active));
            html += QString("<p><b>Fuente GPE-2323:</b> CH1=%1 V (%2 mA, %3) · <b>GDM-8341:</b> %4 · <b>GDS-1202B:</b> CH1 Vpp=%5 V</p>")
                        .arg(out.psuVout, 0, 'f', 3).arg(out.psuIout * 1000.0, 0, 'f', 2).arg(out.psuCC ? "CC" : "CV")
                        .arg(dmmVfd ? dmmVfd->mainText : QStringLiteral("—")).arg(out.ch1Acq.stats.vpp, 0, 'f', 4);
            html += "<div class=\"svgwrap\">" + QString::fromStdString(svg) + "</div>";
            html += "<h2>Componentes (DC vs RMS)</h2><table><tr><th>ID</th><th>Tipo</th><th>Nominal</th><th>V DC</th><th>V RMS</th><th>P (mW)</th></tr>";
            for (size_t i = 0; i < state.comps.size(); ++i) {
                const auto& c = state.comps[i];
                const auto* d = (i < out.compDiags.size()) ? &out.compDiags[i] : nullptr;
                const double rms = nets.rms(c, out);
                html += QString("<tr><td>%1</td><td>%2</td><td>%3</td><td>%4 V</td><td>%5</td><td>%6</td></tr>")
                            .arg(QString::fromStdString(c.id), QString::fromStdString(c.kind))
                            .arg(c.nominal).arg(d ? d->voltageV : 0.0, 0, 'f', 4)
                            .arg(std::isfinite(rms) ? QString::number(rms, 'f', 4) + " V" : QStringLiteral("—"))
                            .arg(d ? d->thermal.powerW * 1000.0 : 0.0, 0, 'f', 2);
            }
            html += "</table></body></html>";
            f.write(html.toUtf8());
        } else {
            QString md = "# Informe de Laboratorio — EL-2110\n\n";
            md += QString("- **Práctica / Preset:** `%1` (Preset %2)\n- **Motor:** `%3`\n")
                      .arg(state.tecLabId.empty() ? QStringLiteral("personalizado") : QString::fromStdString(state.tecLabId))
                      .arg(state.presetId).arg(QString::fromStdString(out.solverCheck.active));
            md += QString("- **GPE-2323:** CH1=%1 V (%2 mA, %3) | **GDM-8341:** %4 | **GDS-1202B:** CH1 Vpp=%5 V\n")
                      .arg(out.psuVout, 0, 'f', 3).arg(out.psuIout * 1000.0, 0, 'f', 2).arg(out.psuCC ? "CC" : "CV")
                      .arg(dmmVfd ? dmmVfd->mainText : QStringLiteral("—")).arg(out.ch1Acq.stats.vpp, 0, 'f', 4);
            f.write(md.toUtf8());
        }
    }
    void exportKiCad() {
        QString p = QFileDialog::getSaveFileName(this, "Exportar KiCad 10", "circuito.kicad_sch", "KiCad (*.kicad_sch)");
        if (p.isEmpty()) return;
        QFile f(p);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            std::string s = lab::schematics::exportBenchKiCadSchematic(state, "EL-2110 Lab GUI");
            f.write(s.data(), static_cast<qint64>(s.size()));
        }
    }
    void exportSvg() {
        QString p = QFileDialog::getSaveFileName(this, "Exportar Esquemático 2D SVG", "circuito.svg", "SVG (*.svg)");
        if (p.isEmpty()) return;
        QFile f(p);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            std::string s = lab::schematics::exportBenchSchematicSvg(state, &out, "EL-2110 Lab GUI");
            f.write(s.data(), static_cast<qint64>(s.size()));
        }
    }
    void exportSpice() {
        QString p = QFileDialog::getSaveFileName(this, "Exportar Netlist SPICE", "circuito.cir", "SPICE (*.cir)");
        if (p.isEmpty()) return;
        QFile f(p);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            std::string s = lab::exportBenchSpiceNetlist(state);
            f.write(s.data(), static_cast<qint64>(s.size()));
        }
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
