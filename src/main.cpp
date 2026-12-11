// Emulador de laboratorio de electrónica del TEC — mesa de trabajo virtual.
// Instrumentos identificados en Equipos.zip (fotos del usuario):
//   GW Instek GDS-1202B (osciloscopio), GW Instek GDM-8341 (multímetro de banco),
//   Hantek serie HDG3000B (generador, variante por confirmar).
// La fuente DC es un equipo de referencia PROVISIONAL: el modelo real del TEC
// no aparece identificado en las fotos. Ver INSTRUMENT_INVENTORY.md.
// Sin Q_OBJECT propio: callbacks vía std::function (un solo .cpp, sin moc).
#include <QtWidgets>
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <random>
#include <set>

#include "engine.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

using namespace lab;

// ============================== Estado ==============================
struct Endpoint { QString key; QString label; }; // key: "H:c:r" | "RAIL:idx:row" | terminal
struct Comp {
    QString id; QChar kind; // 'R','C','D'
    Endpoint A, B;
    double nominal = 1000.0; double tolPct = 5.0; double actual = 1000.0;
    double esr = 0.1; QString tag; // tag: "R2" en presets de experimento
};
struct Wire { QString id; Endpoint A, B; int color = 0; };

static const int ROWS = 63;
static QString stripNet(int col, int row) { return QString("S%1%2").arg(row).arg(col < 5 ? 'L' : 'R'); }
static QString netOfKey(const QString& key) {
    if (key.startsWith("H:")) {
        auto p = key.split(':'); return stripNet(p[1].toInt(), p[2].toInt());
    }
    if (key.startsWith("RAIL:")) {
        auto p = key.split(':'); int idx = p[1].toInt(); int row = p[2].toInt();
        return QString("RAIL%1_%2").arg(idx).arg(row / 21);
    }
    return key; // terminal de instrumento: su propio nodo
}
static QString holeLabel(const QString& key) {
    if (key.startsWith("H:")) {
        auto p = key.split(':'); int col = p[1].toInt(), row = p[2].toInt() + 1;
        return QString("%1%2").arg(QChar('a' + col)).arg(row);
    }
    if (key.startsWith("RAIL:")) {
        auto p = key.split(':'); static const char* nm[] = {"+ izq", "- izq", "+ der", "- der"};
        return QString("%1 r%2").arg(nm[p[1].toInt()]).arg(p[2].toInt() + 1);
    }
    return key;
}

struct UnionFind {
    std::map<std::string, std::string> parent;
    std::string find(const std::string& x) {
        auto it = parent.find(x);
        if (it == parent.end()) { parent[x] = x; return x; }
        if (it->second == x) return x;
        return it->second = find(it->second);
    }
    void unite(const std::string& a, const std::string& b) {
        std::string ra = find(a), rb = find(b);
        if (ra != rb) parent[ra] = rb;
    }
};

static QString formatSI(double v, const QString& unit, int sig = 4) {
    if (!std::isfinite(v)) return "----";
    double av = std::fabs(v);
    struct P { double f; const char* p; };
    static const P pre[] = {{1e9,"G"},{1e6,"M"},{1e3,"k"},{1,""},{1e-3,"m"},{1e-6,"u"},{1e-9,"n"},{1e-12,"p"}};
    for (auto& pr : pre) {
        if (av >= pr.f * 0.9999 || pr.f == 1e-12) {
            double scaled = v / pr.f;
            QString s = QString::number(scaled, 'f', 3);
            while (s.contains('.') && (s.endsWith('0') || s.endsWith('.'))) s.chop(1);
            if (s == "-0") s = "0";
            Q_UNUSED(sig);
            return s + " " + pr.p + unit;
        }
    }
    return QString::number(v) + " " + unit;
}
// Rangos tipo multímetro 50000 cuentas (resolución FS/60000 aprox.). Provisional documentado.
static QString formatDMM(double v, const std::vector<double>& ranges, const QString& unit) {
    double av = std::fabs(v);
    for (double fs : ranges) {
        if (av <= fs) {
            int dec = 0; double res = fs / 60000.0;
            if (res < 1) { dec = 0; while (dec < 6 && std::pow(10.0, -dec) > res * 0.51) ++dec; }
            double q = std::round(v / res) * res;
            return QString::number(q, 'f', dec) + " " + unit;
        }
    }
    return "OL";
}

// ============================== Widgets de lectura ==============================
struct LcdWidget : QWidget {
    QString main = "----", sub, mode;
    explicit LcdWidget(QWidget* p = nullptr) : QWidget(p) { setMinimumHeight(64); }
    void paintEvent(QPaintEvent*) override {
        QPainter qp(this);
        qp.fillRect(rect(), QColor(12, 18, 34));
        qp.setPen(QColor(70, 200, 255));
        QFont f("Consolas", 26, QFont::Bold);
        qp.setFont(f);
        qp.drawText(10, 36, main);
        qp.setFont(QFont("Consolas", 13, QFont::Bold));
        qp.setPen(QColor(255, 190, 80));
        qp.drawText(10, 58, sub);
        qp.setPen(QColor(190, 230, 255));
        qp.drawText(width() - 130, 58, mode);
    }
};

struct ScopeDisplay : QWidget {
    std::vector<double> ch1, ch2; double dt = 0;
    double voltsDiv1 = 1, voltsDiv2 = 1, secDiv = 0.001, trigLevel = 0;
    int coupling = 0; //0 DC 1 AC 2 GND
    bool ch2On = true, running = true;
    double meas1Vpp = 0, meas1Freq = 0, meas1Rms = 0, meas2Vpp = 0;
    ScopeDisplay() { setMinimumSize(430, 300); }
    void paintEvent(QPaintEvent*) override {
        QPainter qp(this);
        QRect grid(14, 26, width() - 28, height() - 70);
        qp.fillRect(rect(), QColor(24, 24, 28));
        qp.fillRect(grid, QColor(5, 8, 18));
        qp.setPen(QColor(50, 70, 110));
        for (int i = 1; i < 10; ++i) { double x = grid.left() + grid.width() * i / 10.0; qp.drawLine(QPointF(x, grid.top()), QPointF(x, grid.bottom())); }
        for (int i = 1; i < 8; ++i) { double y = grid.top() + grid.height() * i / 8.0; qp.drawLine(QPointF(grid.left(), y), QPointF(grid.right(), y)); }
        qp.setPen(QColor(90, 130, 190));
        qp.drawRect(grid);
        auto drawTrace = [&](const std::vector<double>& y, double vdiv, QColor c) {
            if (y.size() < 2 || dt <= 0) return;
            double mean = 0; for (double v : y) mean += v; mean /= y.size();
            std::vector<double> yy = y;
            if (coupling == 1) for (auto& v : yy) v -= mean;
            if (coupling == 2) std::fill(yy.begin(), yy.end(), 0.0);
            // trigger: primer cruce ascendente por trigLevel en CH1
            // (se descarta el primer 1%: estabilización numérica de parásitas)
            size_t start = yy.size() / 100;
            if (coupling != 2) {
                for (size_t i = 1; i < yy.size(); ++i)
                    if (yy[i - 1] < trigLevel && yy[i] >= trigLevel) { start = i - 1; break; }
            }
            const double tWin = 10 * secDiv;
            qp.setPen(c);
            QPainterPath path;
            bool first = true;
            const double cy = grid.center().y();
            for (size_t i = start; i < yy.size(); ++i) {
                double tt = (i - start) * dt;
                if (tt > tWin) break;
                double x = grid.left() + grid.width() * tt / tWin;
                double yyv = std::max(-4.4 * vdiv, std::min(4.4 * vdiv, yy[i]));
                double ypx = cy - yyv / vdiv * (grid.height() / 8.0);
                if (first) { path.moveTo(x, ypx); first = false; } else path.lineTo(x, ypx);
            }
            qp.drawPath(path);
        };
        drawTrace(ch1, voltsDiv1, QColor(80, 200, 255));
        if (ch2On) drawTrace(ch2, voltsDiv2, QColor(255, 220, 60));
        qp.setPen(Qt::white); qp.setFont(QFont("Segoe UI", 9, QFont::Bold));
        qp.drawText(14, 16, "GW INSTEK  GDS-1202B  ·  200 MHz · 1 GS/s");
        qp.setFont(QFont("Consolas", 10));
        qp.setPen(QColor(80, 200, 255));
        qp.drawText(14, height() - 28, QString("CH1 %1/div  Vpp %2  %3").arg(formatSI(voltsDiv1, "V")).arg(formatSI(meas1Vpp, "V")).arg(meas1Freq > 0 ? formatSI(meas1Freq, "Hz") : "?"));
        if (ch2On) { qp.setPen(QColor(255, 220, 60)); qp.drawText(14, height() - 8, QString("CH2 %1/div  Vpp %2").arg(formatSI(voltsDiv2, "V")).arg(formatSI(meas2Vpp, "V"))); }
        qp.setPen(QColor(160, 200, 255));
        qp.drawText(width() - 220, height() - 28, QString("%1/div  Trig %2").arg(formatSI(secDiv, "s/div")).arg(formatSI(trigLevel, "V")));
        if (!running) { qp.setPen(Qt::red); qp.drawText(width() - 90, 16, "STOP"); }
    }
};

struct LedWidget : QWidget {
    QString text; QColor color = Qt::gray;
    explicit LedWidget(QWidget* p = nullptr) : QWidget(p) { setMinimumSize(70, 18); }
    void paintEvent(QPaintEvent*) override {
        QPainter qp(this);
        qp.setBrush(color); qp.setPen(QColor(40, 40, 40));
        qp.drawEllipse(2, 3, 12, 12);
        qp.setPen(Qt::black); qp.setFont(QFont("Segoe UI", 9, QFont::Bold));
        qp.drawText(20, 14, text);
    }
};

// ============================== Protoboard ==============================
struct BoardWidget : QWidget {
    std::vector<Comp>* comps = nullptr;
    std::vector<Wire>* wires = nullptr;
    std::function<void(const QString&)> onHole;
    std::function<void(const QString&)> onComp;
    std::function<void(const QString&)> onWire;
    // overlay de diagnóstico/aprendizaje
    std::map<std::string, double> netVolts;      // net canónica -> V (DC)
    std::set<std::string> badComps, hotComps;
    int mode = 1; // 0 real, 1 aprendizaje, 2 diagnóstico
    Endpoint* pending = nullptr; // para línea de previsualización
    QPoint mousePos;

    static constexpr double x0 = 118, pitchX = 17, gapX = 42, y0 = 44, pitchY = 15;
    static double holeX(int col) { return x0 + (col < 5 ? col : col + gapX / pitchX) * pitchX; }
    static double holeY(int row) { return y0 + row * pitchY; }
    static QPointF ptOf(const Endpoint& e) {
        if (e.key.startsWith("H:")) { auto p = e.key.split(':'); return {holeX(p[1].toInt()), holeY(p[2].toInt())}; }
        if (e.key.startsWith("RAIL:")) {
            auto p = e.key.split(':'); int idx = p[1].toInt(), row = p[2].toInt();
            double x = idx == 0 ? 26 : idx == 1 ? 52 : idx == 2 ? holeX(9) + 34 : holeX(9) + 60;
            return {x, holeY(row)};
        }
        // Terminal de instrumento: el cable "entra" por el borde izquierdo de la mesa
        if (e.key.contains("POS") || e.key.contains("OUT") || e.key.contains("HI")) return {12, holeY(1)};
        return {12, holeY(11)};
    }
    BoardWidget() { setMinimumSize(760, y0 + ROWS * pitchY + 30); setMouseTracking(true); }

    void mousePressEvent(QMouseEvent* ev) override {
        const QPointF m = ev->pos();
        // terminales de instrumento se pinchan en sus paneles; aquí solo hoyos
        // 1) componentes / cables primero (para selección/borrado)
        if (comps) for (auto& c : *comps) {
            QPointF a = ptOf(c.A), b = ptOf(c.B);
            if (distSeg(m, a, b) < 9) { if (onComp) onComp(c.id); return; }
        }
        if (wires) for (auto& w : *wires) {
            QPointF a = ptOf(w.A), b = ptOf(w.B);
            if (distSeg(m, sagMid(a, b), a) < 9 || distSeg(m, a, b) < 6) { if (onWire) onWire(w.id); return; }
        }
        // 2) hoyo más cercano
        double best = 1e9; QString key;
        for (int r = 0; r < ROWS; ++r) {
            for (int c = 0; c < 10; ++c) {
                double d = QLineF(m, {holeX(c), holeY(r)}).length();
                if (d < best) { best = d; key = QString("H:%1:%2").arg(c).arg(r); }
            }
            for (int ri = 0; ri < 4; ++ri) {
                Endpoint e{QString("RAIL:%1:%2").arg(ri).arg(r), ""};
                double d = QLineF(m, ptOf(e)).length();
                if (d < best) { best = d; key = e.key; }
            }
        }
        if (best < 12 && onHole) onHole(key);
    }
    void mouseMoveEvent(QMouseEvent* ev) override { mousePos = ev->pos(); update(); }
    static double distSeg(QPointF p, QPointF a, QPointF b) {
        QPointF d = b - a;
        double len2 = d.x() * d.x() + d.y() * d.y();
        if (len2 < 1e-12) return QLineF(p, a).length();
        double t = std::max(0.0, std::min(1.0, ((p.x() - a.x()) * d.x() + (p.y() - a.y()) * d.y()) / len2));
        return QLineF(p, a + d * t).length();
    }
    static QPointF sagMid(QPointF a, QPointF b) { return (a + b) / 2 + QPointF(0, 14); }

    void paintEvent(QPaintEvent*) override {
        QPainter qp(this);
        qp.setRenderHint(QPainter::Antialiasing);
        qp.fillRect(rect(), QColor(28, 52, 84)); // superficie azul de la mesa (fotos)
        // placa verde + cuerpo blanco
        QRectF plate(8, 8, width() - 16, y0 + ROWS * pitchY + 14);
        qp.setPen(Qt::NoPen); qp.setBrush(QColor(22, 110, 60)); qp.drawRoundedRect(plate, 10, 10);
        QRectF body(66, 26, holeX(9) + 30 - 66, ROWS * pitchY + 24);
        qp.setBrush(QColor(238, 238, 232)); qp.drawRoundedRect(body, 8, 8);
        // rieles
        auto railX = [&](int idx) { return idx == 0 ? 26.0 : idx == 1 ? 52.0 : idx == 2 ? holeX(9) + 34 : holeX(9) + 60; };
        const char* railsym[] = {"+", "-", "+", "-"};
        QColor railcol[] = {QColor(200, 40, 40), QColor(30, 80, 200), QColor(200, 40, 40), QColor(30, 80, 200)};
        for (int ri = 0; ri < 4; ++ri) {
            qp.setPen(railcol[ri]); qp.setFont(QFont("Segoe UI", 11, QFont::Bold));
            qp.drawText(QRectF(railX(ri) - 8, 8, 16, 16), Qt::AlignCenter, railsym[ri]);
            for (int seg = 0; seg < 3; ++seg) {
                double y1 = holeY(seg * 21), y2 = holeY(std::min(ROWS - 1, seg * 21 + 20));
                qp.setPen(QColor(120, 120, 120));
                qp.drawLine(QPointF(railX(ri), y1 - 6), QPointF(railX(ri), y2 + 6));
            }
        }
        // etiquetas de columnas
        qp.setPen(QColor(60, 60, 60)); qp.setFont(QFont("Segoe UI", 9, QFont::Bold));
        for (int c = 0; c < 10; ++c)
            qp.drawText(QRectF(holeX(c) - 8, 28, 16, 14), Qt::AlignCenter, QString(QChar('a' + c)));
        for (int r = 0; r < ROWS; r += 5)
            qp.drawText(QRectF(holeX(0) - 34, holeY(r) - 6, 26, 12), Qt::AlignRight, QString::number(r + 1));
        // hoyos
        for (int r = 0; r < ROWS; ++r) {
            for (int c = 0; c < 10; ++c) {
                qp.setBrush(QColor(245, 245, 240)); qp.setPen(QColor(70, 70, 70));
                qp.drawEllipse(QPointF(holeX(c), holeY(r)), 4.2, 4.2);
                qp.setBrush(Qt::black); qp.drawEllipse(QPointF(holeX(c), holeY(r)), 1.8, 1.8);
            }
            for (int ri = 0; ri < 4; ++ri) {
                qp.setBrush(QColor(245, 245, 240)); qp.setPen(railcol[ri]);
                qp.drawEllipse(QPointF(railX(ri), holeY(r)), 4.2, 4.2);
                qp.setBrush(Qt::black); qp.drawEllipse(QPointF(railX(ri), holeY(r)), 1.8, 1.8);
            }
            if (r % 21 == 20) { // corte visual de rieles
                qp.setPen(QPen(QColor(22, 110, 60), 3));
                qp.drawLine(QPointF(14, holeY(r) + 7), QPointF(66, holeY(r) + 7));
                qp.drawLine(QPointF(holeX(9) + 22, holeY(r) + 7), QPointF(width() - 14, holeY(r) + 7));
                qp.setPen(QPen(QColor(0, 0, 0), 1));
            }
        }
        // voltajes por nodo (solo aprendizaje/diagnóstico)
        if (mode != 0) {
            qp.setFont(QFont("Consolas", 8));
            for (int r = 0; r < ROWS; ++r) {
                for (int side = 0; side < 2; ++side) {
                    QString net = QString("S%1%2").arg(r).arg(side ? 'R' : 'L');
                    auto it = netVolts.find(net.toStdString());
                    if (it != netVolts.end() && std::fabs(it->second) > 0.005) {
                        double x = side ? holeX(9) + 10 : holeX(0) - 52;
                        qp.setPen(it->second > 0 ? QColor(180, 30, 30) : QColor(30, 80, 200));
                        qp.drawText(QPointF(x, holeY(r) + 3), QString::number(it->second, 'f', 2) + "V");
                    }
                }
            }
        }
        // cables
        static const QColor wireCol[] = {QColor(210, 40, 40), QColor(35, 35, 35), QColor(240, 200, 30), QColor(40, 170, 60), QColor(40, 90, 220)};
        if (wires) for (auto& w : *wires) {
            QPointF a = ptOf(w.A), b = ptOf(w.B), mid = sagMid(a, b);
            QPainterPath path; path.moveTo(a); path.quadTo(mid, b);
            qp.setPen(QPen(wireCol[w.color % 5], 3.2)); qp.drawPath(path);
            qp.setPen(QPen(QColor(255, 255, 255, 120), 1.0));
            QPainterPath hi; hi.moveTo(a + QPointF(0, -1)); hi.quadTo(mid + QPointF(0, -1), b + QPointF(0, -1)); qp.drawPath(hi);
        }
        // componentes
        if (comps) for (auto& c : *comps) {
            QPointF a = ptOf(c.A), b = ptOf(c.B);
            bool bad = badComps.count(c.id.toStdString()), hot = hotComps.count(c.id.toStdString());
            if (bad) { qp.setBrush(QColor(255, 60, 40, 90)); qp.setPen(Qt::NoPen); qp.drawEllipse((a + b) / 2, 26, 18); }
            else if (hot) { qp.setBrush(QColor(255, 160, 40, 80)); qp.setPen(Qt::NoPen); qp.drawEllipse((a + b) / 2, 22, 15); }
            drawComp(qp, c, a, b);
        }
        // previsualización del extremo pendiente
        if (pending && !pending->key.isEmpty()) {
            QPointF a = ptOf(*pending);
            qp.setPen(QPen(QColor(255, 255, 255), 2, Qt::DashLine));
            qp.drawLine(a, mousePos);
            qp.setBrush(Qt::yellow); qp.drawEllipse(a, 5, 5);
        }
    }
    static void drawComp(QPainter& qp, const Comp& c, QPointF a, QPointF b) {
        QLineF lead(a, b);
        const double ang = lead.angle();
        qp.setPen(QPen(QColor(120, 120, 120), 1.6));
        qp.drawLine(a, b);
        qp.save();
        qp.translate((a + b) / 2); qp.rotate(-ang);
        if (c.kind == 'R') {
            double len = std::max(26.0, std::min(64.0, lead.length() * 0.55));
            qp.setBrush(QColor(206, 170, 105)); qp.setPen(QColor(90, 70, 40));
            qp.drawRoundedRect(-len / 2, -5, len, 10, 4, 4);
            auto bands = colorBands(c.nominal);
            double xs[] = {-len * 0.32, -len * 0.12, len * 0.08, len * 0.34};
            for (int i = 0; i < 4; ++i) { qp.setBrush(bands[i]); qp.setPen(Qt::NoPen); qp.drawRect(QRectF(xs[i] - 2.5, -5, 5, 10)); }
        } else if (c.kind == 'C') {
            qp.setBrush(QColor(30, 40, 90)); qp.setPen(QColor(10, 15, 40));
            qp.drawEllipse(QPointF(0, 0), 11, 15);
            qp.setBrush(QColor(220, 220, 220)); qp.setPen(Qt::NoPen);
            qp.fillRect(QRectF(-11, -4, 5, 8), QColor(220, 220, 220)); // franja del +
            qp.setPen(Qt::white); qp.setFont(QFont("Segoe UI", 7, QFont::Bold));
            qp.drawText(QRectF(-13, 3, 26, 10), Qt::AlignCenter, "+");
        } else { // diodo
            qp.setBrush(QColor(230, 120, 30)); qp.setPen(QColor(120, 60, 10));
            qp.drawRoundedRect(-11, -4.5, 22, 9, 3, 3);
            qp.setBrush(Qt::black); qp.fillRect(QRectF(7, -4.5, 3.5, 9), Qt::black);
        }
        qp.restore();
        qp.setFont(QFont("Segoe UI", 8, QFont::Bold)); qp.setPen(QColor(20, 20, 20));
        QString lab = formatSI(c.kind == 'C' ? c.nominal : c.nominal, c.kind == 'C' ? "F" : c.kind == 'R' ? "Ω" : "V");
        if (c.kind == 'D') lab = "1N4148";
        qp.drawText(QPointF((a.x() + b.x()) / 2 - 20, (a.y() + b.y()) / 2 - 12), lab);
    }
    static QColor bandColor(int d) {
        static const QColor cs[] = {QColor(20,20,20), QColor(110,60,20), QColor(200,30,30), QColor(230,120,20),
                                   QColor(240,200,30), QColor(40,170,60), QColor(40,90,220), QColor(140,60,180),
                                   QColor(128,128,128), QColor(255,255,255)};
        return cs[std::max(0, std::min(9, d))];
    }
    static std::array<QColor, 4> colorBands(double v) {
        double x = v; int exp10 = 0;
        while (x >= 100 && exp10 < 9) { x /= 10; ++exp10; }
        while (x < 10 && exp10 > -2) { x *= 10; --exp10; }
        int d1 = int(x) / 10, d2 = int(x) % 10, mult = exp10;
        return {bandColor(d1), bandColor(d2), bandColor(mult + 10 > 9 ? 9 : mult <= 0 ? 1 : mult), QColor(215, 180, 40)};
    }
};

// ============================== Ventana principal ==============================
struct MainWindow : QMainWindow {
    // estado del circuito
    std::vector<Comp> comps; std::vector<Wire> wires;
    int compSeq = 0, wireSeq = 0;
    Endpoint probeScope1Tip, probeScope1Gnd, probeScope2Tip, probeScope2Gnd, probeDmmR, probeDmmB;
    // instrumentos
    bool psuOn = true; double psuV = 10, psuIlim = 0.5;
    QString dmmMode = "DCV"; bool dmmHold = false; QString dmmHeldMain, dmmHeldSub;
    int genWave = 0; //0 sine 1 square 2 triangle 3 ramp 4 noise
    bool genOn = true, genLoad50 = false;
    double genFreq = 1000, genVpp = 5, genOff = 0, genDuty = 0.5, genPhase = 0;
    bool scopeCh2 = true, scopeRun = true;
    double scopeVdiv1 = 1, scopeVdiv2 = 1, scopeSecDiv = 0.001, scopeTrig = 0;
    int scopeAttn1 = 1, scopeAttn2 = 1, scopeCoupling = 0; // attn: 1 o 10 (física y ajuste coinciden salvo edición)
    int scopeAttn1Set = 1, scopeAttn2Set = 1;
    // UI / herramientas
    enum Tool { TSelect, TRes, TCap, TDio, TWire, TSc1T, TSc1G, TSc2T, TSc2G, TDmmR, TDmmB, TErase } tool = TSelect;
    int mode = 1; //1 aprendizaje por defecto
    std::optional<Endpoint> pendingEnd;
    QString selectedComp;
    double placeR = 1e6, placeC = 100e-6;
    int placeWireColor = 0;
    // resultados
    Solution dcSol; TransientResult trSol;
    std::map<std::string, std::string> canonOf; // net cruda -> canónica
    std::map<std::string, double> compPower, compVolts;
    std::vector<QString> warnings;
    bool psuCC = false; double psuVout = 0, psuIout = 0;
    std::string refCanon_; // red canónica usada como "0" del motor en el último buildElements
    bool psuConnected_ = false;
    std::string normRef(const std::string& n) const { return n == refCanon_ ? std::string("0") : n; }

    BoardWidget* board = nullptr;
    ScopeDisplay* scope = nullptr;
    LcdWidget* dmmLcd = nullptr; LcdWidget* psuLcd = nullptr;
    LedWidget* ledCV = nullptr; LedWidget* ledCC = nullptr;
    QLabel* statusLabel = nullptr; QLabel* expLabel = nullptr; QLabel* toolHint = nullptr;
    QTimer* refreshTimer = nullptr;
    QTabWidget* inspectorTabs = nullptr;
    QLabel* inspectorInfo = nullptr;
    QDoubleSpinBox* inspNominal = nullptr; QDoubleSpinBox* inspTol = nullptr;

    static std::string canon(const std::string& raw, const std::map<std::string, std::string>& m) {
        auto it = m.find(raw); return it == m.end() ? raw : it->second;
    }
    std::string canonNetOf(const Endpoint& e) const { return canon(netOfKey(e.key).toStdString(), canonOf); }

    MainWindow() {
        setWindowTitle("Emulador de laboratorio de electrónica — TEC (mesa virtual)");
        resize(1440, 980);
        refreshTimer = new QTimer(this); refreshTimer->setSingleShot(true);
        connect(refreshTimer, &QTimer::timeout, this, [this] { refresh(); });

        auto* central = new QWidget(this);
        auto* root = new QVBoxLayout(central);

        // ---- barra de herramientas ----
        auto* tb = new QHBoxLayout;
        auto mkTool = [&](const char* txt, Tool t, const char* tip) {
            auto* b = new QPushButton(txt, this); b->setToolTip(tip); b->setCheckable(true);
            b->setProperty("tool", int(t));
            connect(b, &QPushButton::clicked, this, [this, t] { setTool(t); });
            tb->addWidget(b); return b;
        };
        mkTool("Seleccionar", TSelect, "Inspeccionar componentes");
        mkTool("Resistencia", TRes, "Clic en dos hoyos");
        mkTool("Capacitor", TCap, "Clic en dos hoyos (+ en el primero)");
        mkTool("Diodo", TDio, "Clic: ánodo, luego cátodo (1N4148)");
        mkTool("Cable", TWire, "Clic en dos puntos (hoyos o terminales de instrumentos)");
        mkTool("Borrar", TErase, "Clic en un componente o cable");
        tb->addSpacing(10);
        auto* rCombo = new QComboBox(this); rCombo->setToolTip("Valor de resistencia a colocar");
        for (auto v : {10.0,100.0,220.0,330.0,470.0,1000.0,4700.0,10000.0,47000.0,100000.0,470000.0,1e6})
            rCombo->addItem(formatSI(v, "Ω"), v);
        rCombo->setCurrentText("1 MΩ");
        connect(rCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, rCombo] { placeR = rCombo->currentData().toDouble(); });
        tb->addWidget(new QLabel("R:", this)); tb->addWidget(rCombo);
        auto* cCombo = new QComboBox(this); cCombo->setToolTip("Valor de capacitor a colocar");
        for (auto v : {1e-9,10e-9,100e-9,1e-6,10e-6,47e-6,100e-6,470e-6,1000e-6})
            cCombo->addItem(formatSI(v, "F"), v);
        cCombo->setCurrentIndex(cCombo->findData(100e-6)); placeC = 100e-6;
        connect(cCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, cCombo] { placeC = cCombo->currentData().toDouble(); });
        tb->addWidget(new QLabel("C:", this)); tb->addWidget(cCombo);
        auto* wCombo = new QComboBox(this);
        for (auto s : {"Rojo","Negro","Amarillo","Verde","Azul"}) wCombo->addItem(s);
        wCombo->setToolTip("Color del cable (AWG 22, resistencia según longitud aprox.)");
        connect(wCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, wCombo] { placeWireColor = wCombo->currentIndex(); });
        tb->addWidget(new QLabel("Cable:", this)); tb->addWidget(wCombo);
        tb->addStretch(1);
        root->addLayout(tb);

        // ---- presets, modos, persistencia ----
        auto* row2 = new QHBoxLayout;
        row2->addWidget(new QLabel("Experimento:", this));
        auto presetBox = new QComboBox(this);
        presetBox->addItem("1 · Divisor de voltaje (hito obligatorio)");
        presetBox->addItem("2 · RC transitorio");
        presetBox->addItem("3 · Puente de Wheatstone");
        presetBox->addItem("4 · Rectificador de media onda");
        presetBox->addItem("5 · Fuente en CC / cortocircuito");
        connect(presetBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, presetBox] { loadPreset(presetBox->currentIndex()); });
        row2->addWidget(presetBox);
        for (auto s : {"Sin carga", "Sonda 1 MΩ (1×)", "Sonda 10 MΩ (10×)"}) {
            auto* b = new QPushButton(s, this); b->setToolTip("Carga del divisor con la sonda del osciloscopio (CH1) sobre R2");
            int idx = row2->count() - (s[0] == 'S' ? 0 : 0);
            Q_UNUSED(idx);
            connect(b, &QPushButton::clicked, this, [this, s] {
                QString t(s);
                applyDivisorLoad(t.startsWith("Sin") ? 0 : (t.contains("10") ? 10 : 1));
            });
            row2->addWidget(b);
        }
        row2->addSpacing(12);
        auto* modeBox = new QComboBox(this);
        modeBox->addItems({"Laboratorio real", "Aprendizaje", "Diagnóstico"});
        modeBox->setCurrentIndex(1);
        connect(modeBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, modeBox] { mode = modeBox->currentIndex(); board->mode = mode; refresh(); });
        row2->addWidget(modeBox);
        auto* saveB = new QPushButton("Guardar", this);
        auto* loadB = new QPushButton("Cargar", this);
        connect(saveB, &QPushButton::clicked, this, [this] { saveProject(); });
        connect(loadB, &QPushButton::clicked, this, [this] { loadProject(); });
        row2->addWidget(saveB); row2->addWidget(loadB);
        root->addLayout(row2);

        expLabel = new QLabel(this);
        expLabel->setStyleSheet("font-size:15px; font-weight:bold; color:#123;");
        root->addWidget(expLabel);
        toolHint = new QLabel("Seleccione una herramienta. Para medir: coloque las puntas con las terminales de cada instrumento.", this);
        root->addWidget(toolHint);

        // ---- paneles de instrumentos ----
        auto* panels = new QGridLayout;
        panels->addWidget(buildScopePanel(), 0, 0);
        panels->addWidget(buildGenPanel(), 0, 1);
        panels->addWidget(buildPsuPanel(), 1, 0);
        panels->addWidget(buildDmmPanel(), 1, 1);
        root->addLayout(panels);

        // ---- protoboard ----
        board = new BoardWidget;
        board->comps = &comps; board->wires = &wires; board->mode = mode;
        board->pending = pendingEnd.has_value() ? &*pendingEnd : nullptr;
        board->onHole = [this](const QString& key) { handleEndpoint({key, holeLabel(key)}); };
        board->onComp = [this](const QString& id) { compClicked(id); };
        board->onWire = [this](const QString& id) { wireClicked(id); };
        auto* scroll = new QScrollArea(this);
        scroll->setWidget(board); scroll->setWidgetResizable(false);
        scroll->setMinimumHeight(300);
        root->addWidget(scroll, 1);

        // ---- inspector ----
        auto* insp = new QWidget(this);
        auto* il = new QHBoxLayout(insp);
        inspectorInfo = new QLabel("Sin selección", insp);
        il->addWidget(inspectorInfo);
        il->addWidget(new QLabel("Valor:", insp));
        inspNominal = new QDoubleSpinBox(insp); inspNominal->setDecimals(0); inspNominal->setRange(0.001, 1e9);
        connect(inspNominal, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) { editSelectedNominal(v); });
        il->addWidget(inspNominal);
        il->addWidget(new QLabel("Tolerancia %:", insp));
        inspTol = new QDoubleSpinBox(insp); inspTol->setRange(0, 50); inspTol->setValue(5);
        connect(inspTol, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) { editSelectedTol(v); });
        il->addWidget(inspTol);
        auto* delB = new QPushButton("Eliminar selección", insp);
        connect(delB, &QPushButton::clicked, this, [this] { deleteSelected(); });
        il->addWidget(delB);
        root->addWidget(insp);

        statusLabel = new QLabel(this);
        statusLabel->setStyleSheet("background:#e8e8e8; padding:4px;");
        root->addWidget(statusLabel);

        setCentralWidget(central);
        loadPreset(0);
        setTool(TSelect);
    }

    // Carga el divisor (preset 1) con la sonda CH1: 0 = sin instrumento, 1 = 1 MΩ, 10 = 10 MΩ
    void applyDivisorLoad(int attn) {
        if (attn == 0) { probeScope1Tip.key.clear(); probeScope1Gnd.key.clear(); }
        else {
            for (auto& c : comps) if (c.tag == "R2") {
                probeScope1Tip = c.A; probeScope1Gnd = c.B;
                scopeAttn1 = scopeAttn1Set = attn;
            }
        }
        scheduleRefresh();
    }
    void setTool(Tool t) {
        tool = t; pendingEnd.reset();
        board->pending = nullptr;
        const char* hints[] = {
            "Seleccionar: clic en un componente para inspeccionarlo.",
            "Resistencia: clic en el hoyo de un extremo, luego en el otro.",
            "Capacitor: clic primero en el hoyo del terminal + (franja), luego en el otro.",
            "Diodo 1N4148: clic en ánodo, luego en cátodo.",
            "Cable: clic en dos hoyos, o entre un hoyo y una terminal de instrumento.",
            "", "", "", "",
            "Punta roja del multímetro: clic en el hoyo a medir.",
            "Punta negra (COM) del multímetro: clic en el hoyo de referencia.",
            "Borrar: clic en el componente o cable a eliminar."};
        int ti = t == TSelect ? 0 : t == TRes ? 1 : t == TCap ? 2 : t == TDio ? 3 : t == TWire ? 4 : t == TDmmR ? 9 : t == TDmmB ? 10 : t == TErase ? 11 : 0;
        toolHint->setText(hints[ti]);
        if (centralWidget()) centralWidget()->update();
        board->update();
    }
    void scheduleRefresh() { refreshTimer->start(40); }

    // creación de terminales de instrumento clicables como extremos
    QPushButton* makeTerminal(const QString& key, const QString& text, const QColor& col) {
        auto* b = new QPushButton(text, this);
        b->setStyleSheet(QString("background:%1; color:white; font-weight:bold; border-radius:8px; padding:6px;").arg(col.name()));
        connect(b, &QPushButton::clicked, this, [this, key, text] {
            if (tool == TWire || tool == TRes || tool == TCap || tool == TDio) {
                handleEndpoint({key, text});
            } else if (tool == TSc1T) { probeScope1Tip = {key, text}; setTool(TSelect); scheduleRefresh(); }
            else if (tool == TSc1G) { probeScope1Gnd = {key, text}; setTool(TSelect); scheduleRefresh(); }
            else if (tool == TSc2T) { probeScope2Tip = {key, text}; setTool(TSelect); scheduleRefresh(); }
            else if (tool == TSc2G) { probeScope2Gnd = {key, text}; setTool(TSelect); scheduleRefresh(); }
            else if (tool == TDmmR) { probeDmmR = {key, text}; setTool(TSelect); scheduleRefresh(); }
            else if (tool == TDmmB) { probeDmmB = {key, text}; setTool(TSelect); scheduleRefresh(); }
        });
        return b;
    }
    QPushButton* makeProbeButton(Tool t, const char* txt) {
        auto* b = new QPushButton(txt, this);
        connect(b, &QPushButton::clicked, this, [this, t] { setTool(t); });
        return b;
    }

    QWidget* panelBox(const QString& title, QWidget* body, const QString& style) {
        auto* w = new QWidget(this);
        w->setStyleSheet(style);
        auto* l = new QVBoxLayout(w);
        auto* h = new QLabel(title, w); h->setStyleSheet("font-weight:bold; font-size:13px;");
        l->addWidget(h); l->addWidget(body);
        return w;
    }

    QWidget* buildScopePanel() {
        auto* body = new QWidget(this);
        auto* l = new QVBoxLayout(body);
        scope = new ScopeDisplay; l->addWidget(scope);
        auto* row = new QHBoxLayout;
        auto* vdiv = new QComboBox(body);
        for (double v : {0.005,0.01,0.02,0.05,0.1,0.2,0.5,1.0,2.0,5.0,10.0}) vdiv->addItem(formatSI(v, "V"), v);
        vdiv->setCurrentText("1 V");
        connect(vdiv, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, vdiv] { scopeVdiv1 = vdiv->currentData().toDouble(); scope->voltsDiv1 = scopeVdiv1; scope->update(); });
        auto* vdiv2 = new QComboBox(body);
        for (double v : {0.005,0.01,0.02,0.05,0.1,0.2,0.5,1.0,2.0,5.0,10.0}) vdiv2->addItem(formatSI(v, "V"), v);
        vdiv2->setCurrentText("1 V");
        connect(vdiv2, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, vdiv2] { scopeVdiv2 = vdiv2->currentData().toDouble(); scope->voltsDiv2 = scopeVdiv2; scope->update(); });
        auto* sdiv = new QComboBox(body);
        for (double v : {1e-6,2e-6,5e-6,1e-5,2e-5,5e-5,1e-4,2e-4,5e-4,1e-3,2e-3,5e-3,1e-2,5e-2,0.1,0.2,0.5}) sdiv->addItem(formatSI(v, "s"), v);
        sdiv->setCurrentText("1 ms");
        connect(sdiv, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, sdiv] { scopeSecDiv = sdiv->currentData().toDouble(); scope->secDiv = scopeSecDiv; scope->update(); });
        auto* trig = new QSpinBox(body); trig->setRange(-100, 100); trig->setSuffix(" div×0.25 V");
        connect(trig, QOverload<int>::of(&QSpinBox::valueChanged), this, [this, trig] { scopeTrig = trig->value() * 0.25; scope->trigLevel = scopeTrig; scope->update(); });
        auto* coup = new QComboBox(body); coup->addItems({"DC", "AC", "GND"});
        connect(coup, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, coup] { scopeCoupling = coup->currentIndex(); scope->coupling = scopeCoupling; scope->update(); });
        auto* attn = new QComboBox(body); attn->addItems({"Sonda 1×", "Sonda 10×"});
        connect(attn, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, attn] {
            scopeAttn1 = scopeAttn1Set = attn->currentIndex() ? 10 : 1; scheduleRefresh();
        });
        auto* autoB = new QPushButton("Autoajustar", body);
        connect(autoB, &QPushButton::clicked, this, [this] { autosetScope(); });
        auto* runB = new QPushButton("Run/Stop", body);
        connect(runB, &QPushButton::clicked, this, [this] { scopeRun = !scopeRun; scope->running = scopeRun; scope->update(); });
        auto* ch2B = new QPushButton("CH2", body); ch2B->setCheckable(true); ch2B->setChecked(true);
        connect(ch2B, &QPushButton::clicked, this, [this, ch2B] { scopeCh2 = ch2B->isChecked(); scope->ch2On = scopeCh2; scope->update(); });
        row->addWidget(new QLabel("V/div CH1")); row->addWidget(vdiv);
        row->addWidget(new QLabel("CH2")); row->addWidget(vdiv2);
        row->addWidget(new QLabel("s/div")); row->addWidget(sdiv);
        row->addWidget(new QLabel("Nivel trig")); row->addWidget(trig);
        row->addWidget(coup); row->addWidget(attn);
        row->addWidget(autoB); row->addWidget(runB); row->addWidget(ch2B);
        l->addLayout(row);
        auto* probes = new QHBoxLayout;
        probes->addWidget(makeProbeButton(TSc1T, "Punta CH1"));
        probes->addWidget(makeProbeButton(TSc1G, "Pinza GND CH1"));
        probes->addWidget(makeProbeButton(TSc2T, "Punta CH2"));
        probes->addWidget(makeProbeButton(TSc2G, "Pinza GND CH2"));
        auto* clearB = new QPushButton("Quitar puntas", body);
        connect(clearB, &QPushButton::clicked, this, [this] {
            probeScope1Tip.key.clear(); probeScope1Gnd.key.clear(); probeScope2Tip.key.clear(); probeScope2Gnd.key.clear(); scheduleRefresh();
        });
        probes->addWidget(clearB);
        probes->addStretch(1);
        l->addLayout(probes);
        return panelBox("GW INSTEK GDS-1202B — Osciloscopio digital 200 MHz · 1 GS/s  (modelo confirmado en Equipos.zip)", body,
                        "background:#2b2b30; color:#eee; border-radius:10px;");
    }

    QWidget* buildGenPanel() {
        auto* body = new QWidget(this);
        auto* l = new QVBoxLayout(body);
        auto* row = new QHBoxLayout;
        auto* wave = new QComboBox(body); wave->addItems({"Senoidal", "Cuadrada", "Triangular", "Rampa", "Ruido"});
        connect(wave, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, wave] { genWave = wave->currentIndex(); scheduleRefresh(); });
        auto* onB = new QPushButton("Salida ON/OFF", body); onB->setCheckable(true); onB->setChecked(true);
        connect(onB, &QPushButton::clicked, this, [this, onB] { genOn = onB->isChecked(); scheduleRefresh(); });
        auto* loadB = new QComboBox(body); loadB->addItems({"Carga: Alta Z", "Carga: 50 Ω"});
        loadB->setToolTip("El generador tiene 50 Ω de impedancia de salida siempre. Este ajuste cambia la calibración de amplitud del equipo (ver KNOWN_LIMITATIONS).");
        connect(loadB, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, loadB] { genLoad50 = loadB->currentIndex() == 1; scheduleRefresh(); });
        row->addWidget(wave); row->addWidget(onB); row->addWidget(loadB);
        auto* f = new QDoubleSpinBox(body); f->setRange(0.01, 1e7); f->setValue(1000); f->setSuffix(" Hz"); f->setDecimals(2);
        connect(f, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, f](double v) { genFreq = v; scheduleRefresh(); });
        auto* vpp = new QDoubleSpinBox(body); vpp->setRange(0.02, 20); vpp->setValue(5); vpp->setSuffix(" Vpp"); vpp->setDecimals(2);
        connect(vpp, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, vpp](double v) { genVpp = v; scheduleRefresh(); });
        auto* off = new QDoubleSpinBox(body); off->setRange(-10, 10); off->setValue(0); off->setSuffix(" V"); off->setDecimals(2);
        connect(off, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, off](double v) { genOff = v; scheduleRefresh(); });
        auto* duty = new QSpinBox(body); duty->setRange(1, 99); duty->setValue(50); duty->setSuffix(" % duty");
        connect(duty, QOverload<int>::of(&QSpinBox::valueChanged), this, [this, duty](int v) { genDuty = v / 100.0; scheduleRefresh(); });
        row->addWidget(new QLabel("Frec")); row->addWidget(f);
        row->addWidget(new QLabel("Ampl")); row->addWidget(vpp);
        row->addWidget(new QLabel("Offset")); row->addWidget(off);
        row->addWidget(duty);
        l->addLayout(row);
        auto* term = new QHBoxLayout;
        term->addWidget(new QLabel("Terminales (clic para cablear):"));
        term->addWidget(makeTerminal("GEN_OUT", "OUT >", QColor(200, 40, 40)));
        term->addWidget(makeTerminal("GEN_GND", "GND >", QColor(40, 90, 220)));
        term->addStretch(1);
        l->addLayout(term);
        return panelBox("Hantek HDG3000B (serie) — Generador de funciones 2 canales  ·  variante exacta por confirmar", body,
                        "background:#1d1d20; color:#eee; border-radius:10px;");
    }

    QWidget* buildPsuPanel() {
        auto* body = new QWidget(this);
        auto* l = new QVBoxLayout(body);
        psuLcd = new LcdWidget(body); l->addWidget(psuLcd);
        auto* row = new QHBoxLayout;
        auto* onB = new QPushButton("ENCENDIDO", body); onB->setCheckable(true); onB->setChecked(true);
        connect(onB, &QPushButton::clicked, this, [this, onB] { psuOn = onB->isChecked(); scheduleRefresh(); });
        auto* vSpin = new QDoubleSpinBox(body); vSpin->setRange(0, 30); vSpin->setValue(10); vSpin->setSuffix(" V"); vSpin->setDecimals(2);
        connect(vSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, vSpin](double v) { psuV = v; scheduleRefresh(); });
        auto* iSpin = new QDoubleSpinBox(body); iSpin->setRange(0.005, 3); iSpin->setValue(0.5); iSpin->setSuffix(" A"); iSpin->setDecimals(3); iSpin->setSingleStep(0.05);
        connect(iSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, iSpin](double v) { psuIlim = v; scheduleRefresh(); });
        ledCV = new LedWidget(body); ledCC = new LedWidget(body);
        row->addWidget(onB);
        row->addWidget(new QLabel("V ajuste")); row->addWidget(vSpin);
        row->addWidget(new QLabel("I límite")); row->addWidget(iSpin);
        row->addWidget(ledCV); row->addWidget(ledCC);
        l->addLayout(row);
        auto* term = new QHBoxLayout;
        term->addWidget(new QLabel("Terminales (clic para cablear):"));
        term->addWidget(makeTerminal("PSU_POS", "+ >", QColor(200, 40, 40)));
        term->addWidget(makeTerminal("PSU_NEG", "- >", QColor(40, 40, 200)));
        term->addStretch(1);
        l->addLayout(term);
        return panelBox("Fuente DC de banco — REFERENCIA PROVISIONAL (modelo del TEC no identificado en las fotos)", body,
                        "background:#d9d9d4; color:#111; border-radius:10px;");
    }

    QWidget* buildDmmPanel() {
        auto* body = new QWidget(this);
        auto* l = new QVBoxLayout(body);
        dmmLcd = new LcdWidget(body); l->addWidget(dmmLcd);
        auto* row = new QHBoxLayout;
        const char* modes[] = {"DCV", "ACV", "Ω", "Continuidad", "Diodo", "Capacitancia", "Frecuencia", "DCA", "ACA"};
        for (auto* m : modes) {
            auto* b = new QPushButton(m, body); b->setCheckable(true);
            QString mm(m);
            connect(b, &QPushButton::clicked, this, [this, mm] { dmmMode = mm; dmmHold = false; scheduleRefresh(); });
            row->addWidget(b);
        }
        auto* holdB = new QPushButton("HOLD", body); holdB->setCheckable(true);
        connect(holdB, &QPushButton::clicked, this, [this, holdB] { dmmHold = holdB->isChecked(); if (!dmmHold) scheduleRefresh(); });
        row->addWidget(holdB);
        l->addLayout(row);
        auto* p = new QHBoxLayout;
        p->addWidget(makeProbeButton(TDmmR, "Punta roja (V Ω)"));
        p->addWidget(makeProbeButton(TDmmB, "Punta negra (COM)"));
        auto* clearB = new QPushButton("Quitar puntas", body);
        connect(clearB, &QPushButton::clicked, this, [this] { probeDmmR.key.clear(); probeDmmB.key.clear(); scheduleRefresh(); });
        p->addWidget(clearB);
        p->addWidget(makeTerminal("DMM_HI", "HI >", QColor(200, 40, 40)));
        p->addWidget(makeTerminal("DMM_LO", "LO >", QColor(40, 40, 40)));
        p->addStretch(1);
        l->addLayout(p);
        return panelBox("GW INSTEK GDM-8341 — Multímetro de banco 50 000 cuentas, doble medición  (modelo confirmado)", body,
                        "background:#d9d9d4; color:#111; border-radius:10px;");
    }

    // ---- interacción ----
    void handleEndpoint(const Endpoint& e) {
        if (tool == TSelect || tool == TErase) return;
        if (tool == TSc1T || tool == TSc1G || tool == TSc2T || tool == TSc2G || tool == TDmmR || tool == TDmmB) {
            Endpoint* dest = tool == TSc1T ? &probeScope1Tip : tool == TSc1G ? &probeScope1Gnd :
                             tool == TSc2T ? &probeScope2Tip : tool == TSc2G ? &probeScope2Gnd :
                             tool == TDmmR ? &probeDmmR : &probeDmmB;
            *dest = e; setTool(TSelect); scheduleRefresh(); return;
        }
        if (!pendingEnd) {
            pendingEnd = e; board->pending = nullptr; // se repinta con pendingEnd propio abajo
            board->pending = &*pendingEnd;
            toolHint->setText("Origen: " + e.label + " — ahora el destino.");
            board->update(); return;
        }
        Endpoint a = *pendingEnd, b = e;
        pendingEnd.reset(); board->pending = nullptr;
        if (netOfKey(a.key) == netOfKey(b.key)) { toolHint->setText("Mismo nodo: elija otro punto."); board->update(); return; }
        if (tool == TWire) {
            Wire w; w.id = QString("W%1").arg(++wireSeq); w.A = a; w.B = b; w.color = placeWireColor;
            wires.push_back(w);
        } else if (tool == TRes || tool == TCap || tool == TDio) {
            Comp c; c.id = QString("%1%2").arg(tool == TRes ? 'R' : tool == TCap ? 'C' : 'D').arg(++compSeq);
            c.kind = tool == TRes ? 'R' : tool == TCap ? 'C' : 'D';
            c.A = a; c.B = b;
            std::mt19937 rng(static_cast<unsigned>(compSeq * 7919 + 13));
            std::uniform_real_distribution<double> u(-1, 1);
            if (c.kind == 'R') { c.nominal = placeR; c.tolPct = 5; }
            else if (c.kind == 'C') { c.nominal = placeC; c.tolPct = 20; c.esr = placeC >= 100e-6 ? 0.3 : placeC >= 1e-6 ? 0.8 : 2.0; }
            else { c.nominal = 0; c.tolPct = 0; }
            c.actual = c.nominal * (1 + u(rng) * c.tolPct / 100.0);
            comps.push_back(c);
            selectedComp = c.id;
        }
        scheduleRefresh(); board->update();
    }
    void compClicked(const QString& id) {
        if (tool == TErase) {
            comps.erase(std::remove_if(comps.begin(), comps.end(), [&](const Comp& c) { return c.id == id; }), comps.end());
            if (selectedComp == id) selectedComp.clear();
            scheduleRefresh(); board->update(); updateInspector(); return;
        }
        selectedComp = id; updateInspector(); board->update();
    }
    void wireClicked(const QString& id) {
        if (tool == TErase) {
            wires.erase(std::remove_if(wires.begin(), wires.end(), [&](const Wire& w) { return w.id == id; }), wires.end());
            scheduleRefresh(); board->update();
        }
    }
    void deleteSelected() {
        if (selectedComp.isEmpty()) return;
        comps.erase(std::remove_if(comps.begin(), comps.end(), [&](const Comp& c) { return c.id == selectedComp; }), comps.end());
        selectedComp.clear(); scheduleRefresh(); board->update(); updateInspector();
    }
    Comp* findComp(const QString& id) { for (auto& c : comps) if (c.id == id) return &c; return nullptr; }
    void editSelectedNominal(double v) {
        Comp* c = findComp(selectedComp); if (!c || c->kind == 'D') return;
        std::mt19937 rng(static_cast<unsigned>(compSeq * 7919 + 13));
        std::uniform_real_distribution<double> u(-1, 1);
        c->nominal = v; c->actual = v * (1 + u(rng) * c->tolPct / 100.0);
        scheduleRefresh();
    }
    void editSelectedTol(double v) {
        Comp* c = findComp(selectedComp); if (!c) return;
        c->tolPct = v; scheduleRefresh(); updateInspector();
    }
    void updateInspector() {
        Comp* c = findComp(selectedComp);
        if (!c) { inspectorInfo->setText("Sin selección"); return; }
        QString txt = QString("%1 en %2 — %3 · nominal %4 · real %5 · ΔV %6 V · I %7 · P %8")
            .arg(c->id, c->A.label + "↔" + c->B.label)
            .arg(c->kind == 'R' ? "Resistencia" : c->kind == 'C' ? "Capacitor" : "Diodo 1N4148")
            .arg(c->kind == 'D' ? QString("-") : formatSI(c->nominal, c->kind == 'C' ? "F" : "Ω"))
            .arg(c->kind == 'D' ? QString("-") : formatSI(c->actual, c->kind == 'C' ? "F" : "Ω"))
            .arg(compVolts.count(c->id.toStdString()) ? QString::number(compVolts[c->id.toStdString()], 'f', 4) : "?")
            .arg(formatSI(dcSol.currents.count(c->id.toStdString()) ? dcSol.currents.at(c->id.toStdString()) : 0, "A"))
            .arg(formatSI(compPower.count(c->id.toStdString()) ? compPower.at(c->id.toStdString()) : 0, "W"));
        inspectorInfo->setText(txt);
        if (c->kind != 'D') { inspNominal->setValue(c->nominal); inspTol->setValue(c->tolPct); }
    }

    // ---- presets ----
    Endpoint H(int col, int row1) { int r = row1 - 1; return {QString("H:%1:%2").arg(col).arg(r), holeLabel(QString("H:%1:%2").arg(col).arg(r))}; }
    Endpoint rail(int idx, int row1) { int r = row1 - 1; QString k = QString("RAIL:%1:%2").arg(idx).arg(r); return {k, holeLabel(k)}; }
    void addWire(const Endpoint& a, const Endpoint& b, int col = 0) {
        Wire w; w.id = QString("W%1").arg(++wireSeq); w.A = a; w.B = b; w.color = col; wires.push_back(w);
    }
    void addComp(QChar kind, const Endpoint& a, const Endpoint& b, double nom, double tol, const QString& tag = "") {
        Comp c; c.id = QString("%1%2").arg(kind).arg(++compSeq); c.kind = kind; c.A = a; c.B = b;
        c.nominal = nom; c.tolPct = tol; c.tag = tag;
        std::mt19937 rng(static_cast<unsigned>(compSeq * 7919 + 13));
        std::uniform_real_distribution<double> u(-1, 1);
        c.actual = nom * (1 + u(rng) * tol / 100.0);
        if (kind == 'C') c.esr = nom >= 100e-6 ? 0.3 : nom >= 1e-6 ? 0.8 : 2.0;
        comps.push_back(c);
    }
    void clearState() {
        comps.clear(); wires.clear();
        probeScope1Tip.key.clear(); probeScope1Gnd.key.clear(); probeScope2Tip.key.clear(); probeScope2Gnd.key.clear();
        probeDmmR.key.clear(); probeDmmB.key.clear();
        selectedComp.clear();
    }
    void loadPreset(int idx) {
        clearState();
        compSeq = 0; wireSeq = 0;
        if (idx == 0) {
            // Hito obligatorio: 10 V, R1 = R2 = 1 MΩ entre e2-e7 y e7-e12
            psuOn = true; psuV = 10; psuIlim = 0.5;
            addComp('R', H(4, 2), H(4, 7), 1e6, 1, "R1");
            addComp('R', H(4, 7), H(4, 12), 1e6, 1, "R2");
            addWire({"PSU_POS", "PSU+"}, H(0, 2), 0);
            addWire({"PSU_NEG", "PSU-"}, H(0, 12), 1);
        } else if (idx == 1) {
            // RC: generador cuadrado 0..5 V a 0.2 Hz, R 10 kΩ, C 100 µF (tau = 1 s)
            psuOn = false;
            genOn = true; genWave = 1; genFreq = 0.2; genVpp = 5; genOff = 2.5; genDuty = 0.5;
            addComp('R', H(4, 2), H(4, 7), 10000, 1, "R");
            addComp('C', H(4, 7), H(4, 12), 100e-6, 20, "C");
            addWire({"GEN_OUT", "GEN OUT"}, H(0, 2), 0);
            addWire({"GEN_GND", "GEN GND"}, H(0, 12), 3);
            probeScope1Tip = H(4, 7); probeScope1Gnd = H(4, 12);
            scopeAttn1 = scopeAttn1Set = 1; scopeVdiv1 = 1; scopeSecDiv = 0.2;
        } else if (idx == 2) {
            // Wheatstone equilibrado: 1k/2k y 500/1k a 10 V
            psuOn = true; psuV = 10; psuIlim = 0.5;
            addComp('R', H(4, 2), H(4, 12), 1000, 1, "R1");
            addComp('R', H(4, 12), H(4, 22), 2000, 1, "R2");
            addComp('R', H(9, 2), H(9, 12), 500, 1, "R3");
            addComp('R', H(9, 12), H(9, 22), 1000, 1, "R4");
            addComp('R', H(4, 12), H(9, 12), 10000, 1, "RG");
            addWire({"PSU_POS", "PSU+"}, H(0, 2), 0);
            addWire({"PSU_POS", "PSU+"}, H(5, 2), 0);
            addWire({"PSU_NEG", "PSU-"}, H(0, 22), 1);
            addWire({"PSU_NEG", "PSU-"}, H(5, 22), 1);
            probeDmmR = H(4, 12); probeDmmB = H(9, 12); dmmMode = "DCV";
        } else if (idx == 3) {
            psuOn = false;
            genOn = true; genWave = 0; genFreq = 1000; genVpp = 10; genOff = 0; genLoad50 = false;
            addComp('D', H(4, 2), H(4, 7), 0, 0, "D");
            addComp('R', H(4, 7), H(4, 12), 1000, 1, "RL");
            addWire({"GEN_OUT", "GEN OUT"}, H(0, 2), 0);
            addWire({"GEN_GND", "GEN GND"}, H(0, 12), 1);
            probeScope1Tip = H(0, 2); probeScope1Gnd = H(0, 12);
            probeScope2Tip = H(4, 7); probeScope2Gnd = H(4, 12);
            scopeAttn1 = scopeAttn1Set = 1; scopeAttn2 = scopeAttn2Set = 1; scopeVdiv1 = 2; scopeVdiv2 = 1; scopeSecDiv = 0.0005;
        } else {
            // Cortocircuito didáctico: 10 V, límite 100 mA, carga 10 Ω
            psuOn = true; psuV = 10; psuIlim = 0.1;
            addComp('R', H(4, 2), H(4, 12), 10, 1, "RL");
            addWire({"PSU_POS", "PSU+"}, H(0, 2), 0);
            addWire({"PSU_NEG", "PSU-"}, H(0, 12), 1);
        }
        refresh();
        board->update();
    }

    void autosetScope() {
        if (scope->meas1Vpp > 0) {
            static const double ladder[] = {0.005,0.01,0.02,0.05,0.1,0.2,0.5,1,2,5,10};
            double want = scope->meas1Vpp / 4.0;
            scopeVdiv1 = ladder[9];
            for (double v : ladder) if (v >= want) { scopeVdiv1 = v; break; }
            scope->voltsDiv1 = scopeVdiv1;
        }
        if (scope->meas1Freq > 0) {
            static const double ladder[] = {1e-6,2e-6,5e-6,1e-5,2e-5,5e-5,1e-4,2e-4,5e-4,1e-3,2e-3,5e-3,1e-2,5e-2,0.1,0.2,0.5};
            double period = 1.0 / scope->meas1Freq;
            double want = period / 2.5;
            scopeSecDiv = ladder[16];
            for (double v : ladder) if (v >= want) { scopeSecDiv = v; break; }
            scope->secDiv = scopeSecDiv;
        }
        scope->update();
    }

    // ---- construcción del circuito y solve ----
    std::vector<Element> buildElements() {
        // union-find sobre nets crudas unidas por cables
        UnionFind uf;
        auto netA = [&](const Endpoint& e) { return netOfKey(e.key).toStdString(); };
        for (auto& w : wires) uf.unite(netA(w.A), netA(w.B));
        canonOf.clear();
        auto canonize = [&](const std::string& raw) {
            std::string c = uf.find(raw);
            canonOf[raw] = c; return c;
        };
        // registrar todas las nets presentes
        std::set<std::string> allNets;
        for (auto& w : wires) { allNets.insert(netA(w.A)); allNets.insert(netA(w.B)); }
        for (auto& c : comps) { allNets.insert(netA(c.A)); allNets.insert(netA(c.B)); }
        for (auto* e : {&probeScope1Tip, &probeScope1Gnd, &probeScope2Tip, &probeScope2Gnd, &probeDmmR, &probeDmmB})
            if (!e->key.isEmpty()) allNets.insert(netA(*e));
        for (auto* t : {"PSU_POS", "PSU_NEG", "GEN_OUT", "GEN_GND"}) allNets.insert(t);
        for (auto& n : allNets) canonize(n);
        // nodo de referencia: la canónica de PSU_NEG solo si el usuario la conectó a tierra de la mesa...
        // El circuito flota: la referencia numérica la fija el motor (nodo "0" con Gmin).
        // Para que el solver use un solo 0, mapeamos la canónica de PSU_NEG/GEN_GND a "0"
        // SOLO cuando forman parte del mismo circuito conectado (todos comparten, vía cables,
        // la red de cables; si no están cableados a la protoboard quedan flotantes con Gmin).
        // Estrategia: si PSU_NEG está cableada, su red es la referencia de ese circuito.
        // Simplificación documentada: PSU_NEG y GEN_GND cableadas = "0" del motor.
        auto refCanon = std::string("0");
        bool psuNegWired = false, genGndWired = false;
        psuConnected_ = false;
        for (auto& w : wires) {
            if (w.A.key == "PSU_NEG" || w.B.key == "PSU_NEG") { psuNegWired = true; psuConnected_ = true; }
            if (w.A.key == "PSU_POS" || w.B.key == "PSU_POS") psuConnected_ = true;
            if (w.A.key == "GEN_GND" || w.B.key == "GEN_GND") genGndWired = true;
        }
        if (psuNegWired) refCanon = canonOf["PSU_NEG"];
        else if (genGndWired) refCanon = canonOf["GEN_GND"];
        refCanon_ = refCanon;
        auto CN = [&](const std::string& raw) {
            std::string c = canon(raw, canonOf);
            return c == refCanon ? std::string("0") : c;
        };
        auto CNe = [&](const Endpoint& e) { return CN(netA(e)); };

        std::vector<Element> els;
        // Fuente DC provisional (CV/CC con resistencia de salida 0.05 Ω)
        if (psuOn) {
            Element vs; vs.id = "PSU_V"; vs.kind = Element::Kind::VSource;
            vs.a = "PSU_INT"; vs.b = CN("PSU_NEG"); vs.source.type = SourceDesc::Type::Dc; vs.source.value = psuV; vs.ilimit = psuIlim;
            els.push_back(vs);
            Element rs; rs.id = "PSU_RS"; rs.kind = Element::Kind::Resistor; rs.a = "PSU_INT"; rs.b = CN("PSU_POS"); rs.R = 0.05;
            els.push_back(rs);
        }
        // Generador Hantek (Thévenin 50 Ω; calibración HiZ/50 Ω documentada)
        if (genOn) {
            Element g; g.id = "GEN_V"; g.kind = Element::Kind::VSource;
            g.a = "GEN_INT"; g.b = CN("GEN_GND");
            SourceDesc& s = g.source;
            s.vpp = genVpp * (genLoad50 ? 2.0 : 1.0); s.offset = genOff * (genLoad50 ? 2.0 : 1.0);
            s.freq = genFreq; s.duty = genDuty; s.phaseDeg = genPhase;
            s.type = genWave == 0 ? SourceDesc::Type::Sine : genWave == 1 ? SourceDesc::Type::Square :
                     genWave == 2 ? SourceDesc::Type::Triangle : genWave == 3 ? SourceDesc::Type::Ramp : SourceDesc::Type::Noise;
            els.push_back(g);
            Element rg; rg.id = "GEN_RS"; rg.kind = Element::Kind::Resistor; rg.a = "GEN_INT"; rg.b = CN("GEN_OUT"); rg.R = 50;
            els.push_back(rg);
        }
        // Componentes
        for (auto& c : comps) {
            std::string na = CNe(c.A), nb = CNe(c.B);
            if (c.kind == 'R') {
                Element e; e.id = c.id.toStdString(); e.kind = Element::Kind::Resistor; e.a = na; e.b = nb; e.R = c.actual;
                els.push_back(e);
            } else if (c.kind == 'C') {
                std::string mid = c.id.toStdString() + "_ESR";
                Element es; es.id = mid + "_r"; es.kind = Element::Kind::Resistor; es.a = na; es.b = mid; es.R = c.esr;
                Element e; e.id = c.id.toStdString(); e.kind = Element::Kind::Capacitor; e.a = mid; e.b = nb; e.C = c.actual;
                els.push_back(es); els.push_back(e);
            } else {
                Element e; e.id = c.id.toStdString(); e.kind = Element::Kind::Diode; e.a = na; e.b = nb;
                els.push_back(e);
            }
        }
        // Cables: AWG 22 ≈ 0.053 Ω/m; longitud aprox. según distancia + 15 cm de holgura
        for (auto& w : wires) {
            if (w.A.key.startsWith("PSU") || w.B.key.startsWith("PSU") || w.A.key.startsWith("GEN") || w.B.key.startsWith("GEN")
                || w.A.key.startsWith("DMM") || w.B.key.startsWith("DMM")) {
                // cable instrumento->protoboard: 20 cm fijos
                Element e; e.id = w.id.toStdString(); e.kind = Element::Kind::Resistor;
                e.a = CNe(w.A); e.b = CNe(w.B); e.R = 0.2 * 0.053 + 0.005;
                els.push_back(e); continue;
            }
            QPointF pa = BoardWidget::ptOf(w.A), pb = BoardWidget::ptOf(w.B);
            double metres = std::max(0.15, QLineF(pa, pb).length() * 0.00254);
            Element e; e.id = w.id.toStdString(); e.kind = Element::Kind::Resistor;
            e.a = CNe(w.A); e.b = CNe(w.B); e.R = metres * 0.053 + 0.005;
            els.push_back(e);
        }
        auto addProbe = [&](const QString& id, const Endpoint& tip, const Endpoint& gnd, int attn, double capPF) {
            if (tip.key.isEmpty() || gnd.key.isEmpty()) return;
            std::string nt = CNe(tip), ng = CNe(gnd);
            if (nt == ng) return;
            Element r; r.id = id.toStdString() + "_R"; r.kind = Element::Kind::Resistor; r.a = nt; r.b = ng;
            r.R = attn == 10 ? 10e6 : 1e6;
            Element c; c.id = id.toStdString() + "_C"; c.kind = Element::Kind::Capacitor; c.a = nt; c.b = ng;
            c.C = capPF * 1e-12;
            els.push_back(r); els.push_back(c);
        };
        addProbe("SC1", probeScope1Tip, probeScope1Gnd, scopeAttn1, scopeAttn1 == 10 ? 10 : 16); // 1 MOhm/16 pF oficial
        addProbe("SC2", probeScope2Tip, probeScope2Gnd, scopeAttn2, scopeAttn2 == 10 ? 10 : 16);
        // Multímetro según modo
        if (!probeDmmR.key.isEmpty() && !probeDmmB.key.isEmpty()) {
            std::string nr = CNe(probeDmmR), nb = CNe(probeDmmB);
            if (nr != nb) {
                if (dmmMode == "DCV" || dmmMode == "ACV" || dmmMode == "Frecuencia") {
                    Element e; e.id = "DMM_RIN"; e.kind = Element::Kind::Resistor; e.a = nr; e.b = nb; e.R = 10e6; els.push_back(e);
                } else if (dmmMode == "Ω" || dmmMode == "Continuidad" || dmmMode == "Diodo") {
                    Element e; e.id = "DMM_ITEST"; e.kind = Element::Kind::ISource; e.a = nb; e.b = nr; e.I = 0.001; els.push_back(e);
                } else if (dmmMode == "DCA" || dmmMode == "ACA") {
                    Element e; e.id = "DMM_BURDEN"; e.kind = Element::Kind::Resistor; e.a = nr; e.b = nb; e.R = 1.0; els.push_back(e);
                }
            }
        }
        return els;
    }

    const std::vector<double>* traceDiff(const std::string& a, const std::string& b) {
        static thread_local std::vector<double> buf;
        auto ia = trSol.traces.find(a), ib = trSol.traces.find(b);
        if (ia == trSol.traces.end() || ib == trSol.traces.end()) return nullptr;
        buf.assign(ia->second.size(), 0.0);
        for (size_t i = 0; i < buf.size(); ++i) buf[i] = ia->second[i] - (b == "0" ? 0.0 : ib->second[i]);
        return &buf;
    }

    void refresh() {
        auto els = buildElements();
        dcSol = solveDC(els);
        // ventana transitoria
        double tEnd = 2.0; int steps = 800;
        if (genOn && genFreq > 0) tEnd = std::max(1e-4, std::min(10.0, 4.0 / genFreq));
        bool anyDiode = false; for (auto& c : comps) if (c.kind == 'D') anyDiode = true;
        if (anyDiode) steps = 500;
        std::set<std::string> watch;
        auto addWatch = [&](const Endpoint& e) { if (!e.key.isEmpty()) watch.insert(canonNetOf(e)); };
        addWatch(probeScope1Tip); addWatch(probeScope1Gnd); addWatch(probeScope2Tip); addWatch(probeScope2Gnd);
        addWatch(probeDmmR); addWatch(probeDmmB);
        watch.insert("0");
        for (auto& c : comps) { watch.insert(canonNetOf(c.A)); watch.insert(canonNetOf(c.B)); }
        // el motor usa "0" como tierra; las canónicas de usuario que sean la ref ya vienen mapeadas en buildElements,
        // pero canonNetOf usa canonOf crudo: normalizar la ref cableada a "0" igual que en buildElements.
        {
            std::set<std::string> fixed;
            for (auto& n : watch) fixed.insert(normRef(n));
            watch = fixed;
        }
        trSol = solveTransient(els, tEnd, steps, std::vector<std::string>(watch.begin(), watch.end()));
        // potencias y voltajes de componentes (DC)
        compPower.clear(); compVolts.clear();
        for (auto& c : comps) {
            double va = dcSol.V(canonNetOf(c.A)), vb = dcSol.V(canonNetOf(c.B));
            // ojo: canonNetOf puede diferir en la ref; usar diff directo de nodos del motor:
            compVolts[c.id.toStdString()] = va - vb;
            double i = dcSol.currents.count(c.id.toStdString()) ? dcSol.currents.at(c.id.toStdString()) : 0;
            compPower[c.id.toStdString()] = std::fabs((va - vb) * i);
        }
        // PSU: Vout e Iout reales en terminales
        psuCC = std::find(dcSol.limited.begin(), dcSol.limited.end(), "PSU_V") != dcSol.limited.end();
        if (psuOn) {
            psuVout = std::fabs(dcSol.V(canonOf.count("PSU_POS") ? canonOf["PSU_POS"] : std::string("PSU_POS")) - dcSol.V("0"));
            psuIout = std::fabs(dcSol.currents.count("PSU_V") ? dcSol.currents.at("PSU_V") : 0);
        } else { psuVout = 0; psuIout = 0; }
        if (psuLcd) {
            psuLcd->main = !psuOn ? "OFF" : (!psuConnected_ ? "----" : formatDMM(psuVout, {1,5,10,30}, "V"));
            psuLcd->sub = psuOn ? formatDMM(psuIout, {0.05,0.5,2,5}, "A") : "";
            psuLcd->mode = psuCC ? "CC" : "CV";
            psuLcd->update();
        }
        if (ledCV) { ledCV->text = "CV"; ledCV->color = (psuOn && !psuCC) ? QColor(60, 220, 60) : QColor(150, 150, 150); ledCV->update(); }
        if (ledCC) { ledCC->text = "CC"; ledCC->color = (psuOn && psuCC) ? QColor(240, 60, 40) : QColor(150, 150, 150); ledCC->update(); }

        updateDmm();
        updateScope();
        // overlay protoboard: voltajes del final del transitorio (o DC si no hay)
        board->netVolts.clear();
        const Solution& refSol = trSol.ok ? trSol.final : dcSol;
        for (int r = 0; r < ROWS; ++r) for (int side = 0; side < 2; ++side) {
            QString raw = QString("S%1%2").arg(r).arg(side ? 'R' : 'L');
            std::string cn = normRef(canon(raw.toStdString(), canonOf));
            board->netVolts[raw.toStdString()] = refSol.V(cn);
        }
        board->hotComps.clear(); board->badComps.clear();
        warnings.clear();
        for (auto& c : comps) {
            double p = compPower.count(c.id.toStdString()) ? compPower[c.id.toStdString()] : 0;
            double rated = c.kind == 'R' ? 0.25 : c.kind == 'C' ? 1e9 : 0.2;
            if (p > rated) { board->badComps.insert(c.id.toStdString()); warnings.push_back(c.id + ": P=" + formatSI(p, "W") + " supera su potencia nominal"); }
            else if (p > rated * 0.6) board->hotComps.insert(c.id.toStdString());
            if (c.kind == 'C') {
                double v = compVolts[c.id.toStdString()];
                if (v < -0.1) warnings.push_back(c.id + ": polaridad inversa (" + QString::number(v, 'f', 2) + " V) — capacitor electrolítico dañado");
            }
        }
        if (psuOn && psuCC) warnings.push_back(psuVout < 0.5 ? "Cortocircuito: la fuente está en CC con Vout≈0" : "La fuente limita la corriente (modo CC)");
        if (mode == 2 && !warnings.empty())
            statusLabel->setText("Diagnóstico: " + QStringList(warnings.begin(), warnings.end()).join("  ·  "));
        else if (psuCC)
            statusLabel->setText("⚠ Fuente en modo CC (límite de corriente activo) — Vout " + formatSI(psuVout, "V") + " · I " + formatSI(psuIout, "A"));
        else
            statusLabel->setText(QString("Motor: DC %1 · transitorio %2 pasos · %3 nodos en vigilancia")
                                     .arg(dcSol.ok ? "ok" : "FALLO").arg(trSol.ok ? steps : -1).arg(watch.size()));
        // etiqueta del experimento divisor
        updateExperimentLabel();
        updateInspector();
        board->update();
    }

    void updateExperimentLabel() {
        Comp* r2 = nullptr; for (auto& c : comps) if (c.tag == "R2") r2 = &c;
        if (!r2) { expLabel->setText(""); return; }
        double v = compVolts.count(r2->id.toStdString()) ? std::fabs(compVolts[r2->id.toStdString()]) : 0;
        Comp* r2c = r2; Comp* r1c = nullptr;
        for (auto& c : comps) if (c.tag == "R1") r1c = &c;
        // valor sin instrumento con los valores REALES (con tolerancia) de R1 y R2
        double noLoad = (r1c && r2c) ? psuV * r2c->actual / (r1c->actual + r2c->actual) : psuV / 2.0;
        double err = noLoad > 0 ? (noLoad - v) / noLoad * 100 : 0;
        expLabel->setText(QString("Divisor R1=R2=1 MΩ (reales %1 / %2) con Vs=%3 V:  V(R2) = %4 V   ·   sin instrumento = %5 V   ·   error por carga = %6 %")
                              .arg(r1c ? formatSI(r1c->actual, "Ω") : "?").arg(formatSI(r2c->actual, "Ω"))
                              .arg(psuV, 0, 'f', 2).arg(v, 0, 'f', 6).arg(noLoad, 0, 'f', 6).arg(err, 0, 'f', 2));
    }

    void updateDmm() {
        if (!dmmLcd) return;
        if (probeDmmR.key.isEmpty() || probeDmmB.key.isEmpty()) {
            if (!dmmHold) { dmmLcd->main = "----"; dmmLcd->sub = "sin puntas"; dmmLcd->mode = dmmMode; dmmLcd->update(); }
            return;
        }
        std::string nr = normRef(canonNetOf(probeDmmR)), nb = normRef(canonNetOf(probeDmmB));
        double vdc = dcSol.V(nr) - dcSol.V(nb);
        QString main, sub;
        const std::vector<double>* diff = traceDiff(nr, nb);
        TraceStats st;
        if (diff && diff->size() >= 4) {
            std::vector<double> t(diff->begin() + diff->size() / 100, diff->end());
            st = analyzeTrace(t, trSol.dt);
        }
        if (dmmMode == "DCV") {
            main = formatDMM(vdc, {0.6, 6, 60, 600, 1000}, "V");
            sub = "AC~ " + formatDMM(st.rmsAc, {0.6, 6, 60, 600, 1000}, "V");
        } else if (dmmMode == "ACV") {
            main = formatDMM(st.rmsAc, {0.6, 6, 60, 600, 1000}, "V");
            sub = "DC " + formatDMM(st.mean, {0.6, 6, 60, 600, 1000}, "V");
        } else if (dmmMode == "Frecuencia") {
            main = st.freq > 0 ? formatDMM(st.freq, {100, 1000, 10000, 100000, 1e6}, "Hz") : "----";
            sub = "Vpp " + formatSI(st.vpp, "V");
        } else if (dmmMode == "Ω" || dmmMode == "Continuidad") {
            double R = vdc / 0.001;
            main = formatDMM(R, {600, 6000, 60000, 600000, 6e6, 60e6}, "Ω");
            sub = (dmmMode == "Continuidad" && R > 0 && R < 50) ? "•)) PITIDO" : "";
            if (R <= 0) main = "OL";
        } else if (dmmMode == "Diodo") {
            main = formatDMM(vdc, {0.6, 6}, "V"); sub = "1 mA prueba";
        } else if (dmmMode == "Capacitancia") {
            QString found = "----";
            std::string cr = canonNetOf(probeDmmR), cb = canonNetOf(probeDmmB);
            for (auto& c : comps) if (c.kind == 'C') {
                if ((canonNetOf(c.A) == cr && canonNetOf(c.B) == cb) || (canonNetOf(c.A) == cb && canonNetOf(c.B) == cr))
                    found = formatDMM(c.actual, {6e-9, 60e-9, 600e-9, 6e-6, 60e-6, 600e-6, 6e-3}, "F");
            }
            main = found; sub = "solo C directa entre puntas";
        } else if (dmmMode == "DCA" || dmmMode == "ACA") {
            double i = dcSol.currents.count("DMM_BURDEN") ? dcSol.currents.at("DMM_BURDEN") : 0;
            double shown = dmmMode == "ACA" ? st.rmsAc / 1.0 : i;
            // ACA: RMS de la corriente = RMS de Vburden/1Ω
            main = formatDMM(shown, {0.05, 0.5, 5, 10}, "A");
            sub = "burden 1 Ω";
        }
        if (dmmHold && !dmmHeldMain.isEmpty()) { dmmLcd->main = dmmHeldMain; dmmLcd->sub = dmmHeldSub; }
        else { dmmLcd->main = main; dmmLcd->sub = sub; dmmHeldMain = main; dmmHeldSub = sub; }
        dmmLcd->mode = dmmMode; dmmLcd->update();
    }

    void updateScope() {
        if (!scope || !scopeRun) return;
        scope->secDiv = scopeSecDiv; scope->voltsDiv1 = scopeVdiv1; scope->voltsDiv2 = scopeVdiv2;
        scope->trigLevel = scopeTrig; scope->coupling = scopeCoupling;
        auto getDiff = [&](const Endpoint& tip, const Endpoint& gnd, int attnPhys, int attnSet) {
            std::vector<double> out;
            if (tip.key.isEmpty() || gnd.key.isEmpty()) return out;
            std::string nt = normRef(canonNetOf(tip)), ng = normRef(canonNetOf(gnd));
            auto ia = trSol.traces.find(nt), ib = trSol.traces.find(ng);
            if (ia == trSol.traces.end()) return out;
            const double scale = double(attnSet) / double(attnPhys);
            out.resize(ia->second.size());
            for (size_t i = 0; i < out.size(); ++i) {
                double vb = (ib == trSol.traces.end() || ng == "0") ? 0 : ib->second[i];
                out[i] = (ia->second[i] - vb) * scale;
            }
            return out;
        };
        scope->dt = trSol.dt;
        scope->ch1 = getDiff(probeScope1Tip, probeScope1Gnd, scopeAttn1, scopeAttn1Set);
        scope->ch2 = getDiff(probeScope2Tip, probeScope2Gnd, scopeAttn2, scopeAttn2Set);
        auto statsTrimmed = [&](const std::vector<double>& y) {
            if (y.size() < 4) return TraceStats{};
            std::vector<double> t(y.begin() + y.size() / 100, y.end());
            return analyzeTrace(t, trSol.dt);
        };
        if (!scope->ch1.empty()) { auto st = statsTrimmed(scope->ch1); scope->meas1Vpp = st.vpp; scope->meas1Freq = st.freq; scope->meas1Rms = st.rms; }
        else { scope->meas1Vpp = 0; scope->meas1Freq = 0; }
        if (!scope->ch2.empty()) { auto st = statsTrimmed(scope->ch2); scope->meas2Vpp = st.vpp; }
        else scope->meas2Vpp = 0;
        scope->update();
    }

    // ---- persistencia JSON ----
    QJsonObject endpointJson(const Endpoint& e) const { QJsonObject o; o["key"] = e.key; o["label"] = e.label; return o; }
    Endpoint endpointFrom(const QJsonObject& o) const { return {o["key"].toString(), o["label"].toString()}; }
    void saveProject() {
        QString path = QFileDialog::getSaveFileName(this, "Guardar experimento", "experimento.json", "JSON (*.json)");
        if (path.isEmpty()) return;
        QJsonObject root; root["version"] = 1;
        QJsonArray cs;
        for (auto& c : comps) {
            QJsonObject o; o["id"] = c.id; o["kind"] = QString(c.kind); o["A"] = endpointJson(c.A); o["B"] = endpointJson(c.B);
            o["nominal"] = c.nominal; o["tolPct"] = c.tolPct; o["actual"] = c.actual; o["esr"] = c.esr; o["tag"] = c.tag;
            cs.append(o);
        }
        root["comps"] = cs;
        QJsonArray ws;
        for (auto& w : wires) { QJsonObject o; o["id"] = w.id; o["A"] = endpointJson(w.A); o["B"] = endpointJson(w.B); o["color"] = w.color; ws.append(o); }
        root["wires"] = ws;
        root["probeScope1Tip"] = endpointJson(probeScope1Tip); root["probeScope1Gnd"] = endpointJson(probeScope1Gnd);
        root["probeScope2Tip"] = endpointJson(probeScope2Tip); root["probeScope2Gnd"] = endpointJson(probeScope2Gnd);
        root["probeDmmR"] = endpointJson(probeDmmR); root["probeDmmB"] = endpointJson(probeDmmB);
        QJsonObject psu; psu["on"] = psuOn; psu["V"] = psuV; psu["Ilim"] = psuIlim; root["psu"] = psu;
        QFile f(path); if (f.open(QIODevice::WriteOnly)) f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    }
    void loadProject() {
        QString path = QFileDialog::getOpenFileName(this, "Cargar experimento", "", "JSON (*.json)");
        if (path.isEmpty()) return;
        QFile f(path); if (!f.open(QIODevice::ReadOnly)) return;
        auto doc = QJsonDocument::fromJson(f.readAll());
        if (!doc.isObject()) return;
        auto root = doc.object();
        clearState(); comps.clear(); wires.clear();
        for (auto v : root["comps"].toArray()) {
            auto o = v.toObject(); Comp c;
            c.id = o["id"].toString(); c.kind = o["kind"].toString().at(0); c.A = endpointFrom(o["A"].toObject()); c.B = endpointFrom(o["B"].toObject());
            c.nominal = o["nominal"].toDouble(); c.tolPct = o["tolPct"].toDouble(); c.actual = o["actual"].toDouble(); c.esr = o["esr"].toDouble(); c.tag = o["tag"].toString();
            comps.push_back(c);
        }
        for (auto v : root["wires"].toArray()) {
            auto o = v.toObject(); Wire w; w.id = o["id"].toString(); w.A = endpointFrom(o["A"].toObject()); w.B = endpointFrom(o["B"].toObject()); w.color = o["color"].toInt();
            wires.push_back(w);
        }
        probeScope1Tip = endpointFrom(root["probeScope1Tip"].toObject()); probeScope1Gnd = endpointFrom(root["probeScope1Gnd"].toObject());
        probeScope2Tip = endpointFrom(root["probeScope2Tip"].toObject()); probeScope2Gnd = endpointFrom(root["probeScope2Gnd"].toObject());
        probeDmmR = endpointFrom(root["probeDmmR"].toObject()); probeDmmB = endpointFrom(root["probeDmmB"].toObject());
        auto psu = root["psu"].toObject(); psuOn = psu["on"].toBool(true); psuV = psu["V"].toDouble(10); psuIlim = psu["Ilim"].toDouble(0.5);
        refresh(); board->update();
    }
};

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    MainWindow w;
    w.show();
    // Captura para auditoría visual automatizada: lab_gui.exe --shot salida.png
    QStringList args = app.arguments();
    int pi = args.indexOf("--preset");
    if (pi >= 0 && pi + 1 < args.size()) w.loadPreset(args[pi + 1].toInt());
    int di = args.indexOf("--demo-load");
    if (di >= 0 && di + 1 < args.size()) w.applyDivisorLoad(args[di + 1].toInt());
    int si = args.indexOf("--shot");
    if (si >= 0 && si + 1 < args.size()) {
        QString out = args[si + 1];
        QTimer::singleShot(1200, &w, [&w, out] {
            w.grab().save(out);
            QApplication::quit();
        });
    }
    return app.exec();
}
