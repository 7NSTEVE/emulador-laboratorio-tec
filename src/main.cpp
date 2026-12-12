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
#include "ngspice_backend.h"
#include "electronics/tec_labs_catalog.h"
#include "schematics/kicad_exporter.h"

using namespace lab;

namespace {

QString formatSI(double v, const QString& unit) {
    if (!std::isfinite(v)) return "----";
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

    ScopeDisplay2D() { setMinimumSize(480, 310); }

    void paintEvent(QPaintEvent*) override {
        QPainter qp(this);
        qp.setRenderHint(QPainter::Antialiasing);
        QRect grid(16, 28, width() - 32, height() - 74);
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

        // Cabecera
        qp.setPen(Qt::white);
        qp.setFont(QFont("Segoe UI", 9, QFont::Bold));
        static const char* kAcq[4] = {"Sample", "Peak", "Avg", "HiRes"};
        qp.drawText(16, 18, QString("GW INSTEK GDS-1202B · 200 MHz · 1 GS/s · %1 · %2")
                    .arg(sc.xyMode ? "XY" : "YT")
                    .arg(kAcq[std::clamp(sc.acqMode, 0, 3)]));
        qp.setPen(sc.run ? QColor("#30D158") : QColor("#FF453A"));
        qp.drawText(width() - 96, 18, sc.run ? (out.ch1Acq.triggered ? "TRIG'D" : "AUTO") : "STOP");

        // Pie de pantalla
        qp.setFont(QFont("Consolas", 9.5));
        qp.setPen(QColor("#FFE030"));
        qp.drawText(16, height() - 28,
                    QString("CH1 %1/div (%2)  Vpp=%3  f=%4  DC=%5")
                    .arg(formatSI(sc.vdiv1, "V"))
                    .arg(QString::fromStdString(sc.probe1))
                    .arg(formatSI(out.ch1Acq.stats.vpp, "V"))
                    .arg(out.ch1Acq.stats.freq > 0.1 ? formatSI(out.ch1Acq.stats.freq, "Hz") : "DC")
                    .arg(formatSI(out.ch1DisplayedDc, "V")));
        qp.setPen(QColor("#40E0FF"));
        qp.drawText(16, height() - 10,
                    QString("CH2 %1/div (%2)  Vpp=%3   |   %4/div  Trig=%5")
                    .arg(formatSI(sc.vdiv2, "V"))
                    .arg(QString::fromStdString(sc.probe2))
                    .arg(formatSI(out.ch2Acq.stats.vpp, "V"))
                    .arg(formatSI(sc.sdiv, "s"))
                    .arg(formatSI(sc.trigLevel, "V")));
    }
};

struct BreadboardCanvas2D : QWidget {
    const LabBenchState* state = nullptr;
    const LabBenchOutput* out = nullptr;

    static constexpr double x0 = 56.0, pitchX = 11.2, y0 = 28.0, pitchY = 12.0;
    BreadboardCanvas2D() { setMinimumSize(780, 320); }

    QPointF ptOf(const std::string& ep) const {
        if (ep.rfind("H:", 0) == 0) {
            QStringList ps = QString::fromStdString(ep).split(':');
            if (ps.size() >= 3) {
                int c = std::clamp(ps[1].toInt(), 0, 19);
                int r = std::clamp(ps[2].toInt(), 0, 62);
                int gap = (c >= 5 ? 1 : 0) + (c >= 10 ? 2 : 0) + (c >= 15 ? 1 : 0);
                return {x0 + r * pitchX, y0 + (c + gap) * pitchY};
            }
        }
        if (ep.rfind("RAIL:", 0) == 0) {
            QStringList ps = QString::fromStdString(ep).split(':');
            if (ps.size() >= 3) {
                int idx = std::clamp(ps[1].toInt(), 0, 7);
                int r = std::clamp(ps[2].toInt(), 0, 62);
                double y = (idx < 2) ? (10.0 + idx * 8.0) : (y0 + 25.0 * pitchY + (idx - 2) * 8.0);
                return {x0 + r * pitchX, y};
            }
        }
        if (ep.rfind("PSU_", 0) == 0) return {18.0, 56.0};
        if (ep.rfind("GEN", 0) == 0) return {18.0, 120.0};
        if (ep.rfind("BP:", 0) == 0) return {18.0, 180.0};
        return {18.0, 220.0};
    }

    void paintEvent(QPaintEvent*) override {
        QPainter qp(this);
        qp.setRenderHint(QPainter::Antialiasing);
        qp.fillRect(rect(), QColor(24, 42, 66));

        QRectF board(38, 6, width() - 48, height() - 12);
        qp.setPen(Qt::NoPen);
        qp.setBrush(QColor(22, 112, 62));
        qp.drawRoundedRect(board, 8, 8);
        qp.setBrush(QColor(240, 240, 234));
        qp.drawRoundedRect(board.adjusted(10, 16, -10, -16), 6, 6);

        // Grid de puntos de la protoboard (63 filas x 20 cols)
        qp.setPen(Qt::NoPen);
        qp.setBrush(QColor(55, 58, 62));
        for (int r = 0; r < 63; ++r) {
            for (int c = 0; c < 20; ++c) {
                int gap = (c >= 5 ? 1 : 0) + (c >= 10 ? 2 : 0) + (c >= 15 ? 1 : 0);
                qp.drawEllipse(QPointF(x0 + r * pitchX, y0 + (c + gap) * pitchY), 1.6, 1.6);
            }
        }
        if (!state) return;

        // Cables
        static const QColor kWireCol[5] = {
            QColor("#C82424"), QColor("#1A1C20"), QColor("#D8AC16"), QColor("#1F9850"), QColor("#1E58C8")
        };
        for (const auto& w : state->wires) {
            QPointF a = ptOf(w.a), b = ptOf(w.b);
            qp.setPen(QPen(kWireCol[std::clamp(w.color, 0, 4)], 2.2));
            QPainterPath path;
            path.moveTo(a);
            path.quadTo((a + b) * 0.5 + QPointF(0, -14), b);
            qp.drawPath(path);
        }

        // Componentes
        for (size_t i = 0; i < state->comps.size(); ++i) {
            const auto& c = state->comps[i];
            QPointF a = ptOf(c.a), b = ptOf(c.b);
            QPointF mid = (a + b) * 0.5;
            bool bad = !c.failure.empty();
            QColor bodyCol = bad ? QColor("#B82424")
                           : (c.kind == "R" ? QColor("#D4B684")
                           : (c.kind == "C" || c.kind == "CP" ? QColor("#2460A8")
                           : (c.kind == "D" || c.kind == "ZENER" ? QColor("#D86820")
                           : (c.kind == "LED" ? QColor(QString::fromStdString(c.ledHex)) : QColor("#2C3440")))));
            qp.setPen(QPen(QColor("#9AA4B2"), 2.0));
            qp.drawLine(a, b);
            qp.setPen(QPen(Qt::black, 1.0));
            qp.setBrush(bodyCol);
            qp.drawRoundedRect(QRectF(mid.x() - 18, mid.y() - 7, 36, 14), 3, 3);
            qp.setPen(Qt::white);
            qp.setFont(QFont("Consolas", 7.5, QFont::Bold));
            qp.drawText(QRectF(mid.x() - 24, mid.y() - 8, 48, 16), Qt::AlignCenter, QString::fromStdString(c.id));
        }

        // Puntas de osciloscopio y multímetro
        auto drawProbe = [&](const std::string& ep, const QColor& col, const QString& lbl) {
            if (ep.empty()) return;
            QPointF p = ptOf(ep);
            qp.setPen(QPen(col, 2.0));
            qp.setBrush(col);
            qp.drawEllipse(p, 4.5, 4.5);
            qp.setFont(QFont("Consolas", 8, QFont::Bold));
            qp.drawText(p + QPointF(6, -4), lbl);
        };
        if (state->scope.probe1 != "off") {
            drawProbe(state->scope.tip1, QColor("#FFE030"), "CH1");
            drawProbe(state->scope.gnd1, QColor("#888888"), "G1");
        }
        if (state->scope.probe2 != "off") {
            drawProbe(state->scope.tip2, QColor("#40E0FF"), "CH2");
            drawProbe(state->scope.gnd2, QColor("#666666"), "G2");
        }
        if (!state->dmm.probeR.empty()) drawProbe(state->dmm.probeR, QColor("#FF3B30"), "DMM+");
        if (!state->dmm.probeB.empty()) drawProbe(state->dmm.probeB, QColor("#222222"), "COM");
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
    QComboBox* labCombo = nullptr;
    QComboBox* solverCombo = nullptr;
    QComboBox* dmmModeCombo = nullptr;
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

    MainWindow2D() {
        setWindowTitle("Emulador de Laboratorio TEC EL-2110 — Consola 2D Canónica (labengine C++23)");
        resize(1420, 860);

        auto* central = new QWidget(this);
        setCentralWidget(central);
        auto* root = new QVBoxLayout(central);
        root->setContentsMargins(8, 8, 8, 8);
        root->setSpacing(6);

        // Barra superior
        auto* topRow = new QHBoxLayout();
        presetCombo = new QComboBox();
        presetCombo->addItems({
            "0 · Divisor 10V / 1M / 1M", "1 · RC tau=1s", "2 · Puente Wheatstone",
            "3 · Rectificador 1N4148", "4 · Límite corriente CC", "5 · Dos señales / 50Ω",
            "6 · Corriente en serie", "7 · Error de conexión", "8 · LED y polaridad",
            "9 · LED RGB", "10 · Lab 8 / RC", "11 · Sensor NTC",
            "12 · Mesa vacía", "13 · RC Paso 5V", "14 · Lab 8 Completo + Math"
        });
        connect(presetCombo, QOverload<int>::of(&QComboBox::activated), [this](int idx) { loadPreset(idx); });

        labCombo = new QComboBox();
        labCombo->addItem("— Práctica TEC EL-2110 (1..10 + Proyecto 1) —", QString());
        for (const auto& info : lab::electronics::tecLabsCatalog()) {
            labCombo->addItem(QString("L%1 · %2").arg(info.labNumber).arg(QString::fromStdString(info.title)),
                              QString::fromStdString(info.id));
        }
        connect(labCombo, QOverload<int>::of(&QComboBox::activated), [this](int idx) {
            QString lid = labCombo->itemData(idx).toString();
            if (!lid.isEmpty()) loadTecLab(lid);
        });

        solverCombo = new QComboBox();
        solverCombo->addItems({"mna", "ngspice", "crosscheck"});
        connect(solverCombo, QOverload<int>::of(&QComboBox::activated), [this](int) {
            state.solverBackend = solverCombo->currentText().toStdString();
            recompute();
        });

        auto* btnSave = new QPushButton("Guardar JSON");
        connect(btnSave, &QPushButton::clicked, [this] { saveJson(); });
        auto* btnLoad = new QPushButton("Cargar JSON");
        connect(btnLoad, &QPushButton::clicked, [this] { loadJson(); });
        auto* btnKiCad = new QPushButton("Exportar KiCad (.kicad_sch)");
        connect(btnKiCad, &QPushButton::clicked, [this] { exportKiCad(); });
        auto* btnSvg = new QPushButton("Exportar SVG");
        connect(btnSvg, &QPushButton::clicked, [this] { exportSvg(); });
        auto* btnSpice = new QPushButton("Exportar SPICE (.cir)");
        connect(btnSpice, &QPushButton::clicked, [this] { exportSpice(); });
        auto* btnRepair = new QPushButton("Reparar Fallos");
        connect(btnRepair, &QPushButton::clicked, [this] {
            lab::repairAllFaults(state);
            recompute();
        });

        topRow->addWidget(new QLabel("Preset:"));
        topRow->addWidget(presetCombo);
        topRow->addWidget(new QLabel("TEC EL-2110:"));
        topRow->addWidget(labCombo, 1);
        topRow->addWidget(new QLabel("Motor:"));
        topRow->addWidget(solverCombo);
        topRow->addWidget(btnSave);
        topRow->addWidget(btnLoad);
        topRow->addWidget(btnKiCad);
        topRow->addWidget(btnSvg);
        topRow->addWidget(btnSpice);
        topRow->addWidget(btnRepair);
        root->addLayout(topRow);

        // Panel principal: instrumentos arriba + protoboard y diagnósticos abajo
        auto* midSplit = new QSplitter(Qt::Horizontal);

        // Izquierda: GDS-1202B + GDM-8341
        auto* leftPanel = new QWidget();
        auto* leftLay = new QVBoxLayout(leftPanel);
        leftLay->setContentsMargins(0, 0, 0, 0);

        auto* scopeGrp = new QGroupBox("Osciloscopio GW Instek GDS-1202B");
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

        auto* dmmGrp = new QGroupBox("Multímetro GW Instek GDM-8341 (50,000 cuentas VFD Dual)");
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
        dmmRow->addStretch();
        dmmLay->addLayout(dmmRow);
        leftLay->addWidget(dmmGrp, 1);
        midSplit->addWidget(leftPanel);

        // Derecha: GPE-2323 + Hantek HDG3000B serie + Protoboard 2D + Tabla de diagnósticos
        auto* rightPanel = new QWidget();
        auto* rightLay = new QVBoxLayout(rightPanel);
        rightLay->setContentsMargins(0, 0, 0, 0);

        auto* srcRow = new QHBoxLayout();
        auto* psuGrp = new QGroupBox("Fuente GW Instek GPE-2323 (2 × 32 V / 3 A)");
        auto* psuForm = new QFormLayout(psuGrp);
        psuOnBox = new QCheckBox("OUTPUT ON");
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
        psuForm->addRow("Salida:", psuReadoutLbl);
        srcRow->addWidget(psuGrp, 1);

        auto* genGrp = new QGroupBox("Generador Hantek HDG3000B serie (50 Ω)");
        auto* genForm = new QFormLayout(genGrp);
        genOnBox = new QCheckBox("CH1 ON");
        connect(genOnBox, &QCheckBox::toggled, [this](bool v) { if (!updatingUi) { state.gen.on = v; recompute(); } });
        genWaveCombo = new QComboBox();
        genWaveCombo->addItems({"sine", "square", "triangle", "ramp", "pulse", "noise", "dc"});
        connect(genWaveCombo, QOverload<int>::of(&QComboBox::activated), [this](int) {
            state.gen.wave = genWaveCombo->currentText().toStdString();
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

        boardCanvas = new BreadboardCanvas2D();
        rightLay->addWidget(boardCanvas, 2);

        diagTable = new QTableWidget(0, 5);
        diagTable->setHorizontalHeaderLabels({"ID", "Tipo", "Voltaje (V)", "Corriente (mA)", "Temp / Estado"});
        diagTable->horizontalHeader()->setStretchLastSection(true);
        rightLay->addWidget(diagTable, 1);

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

        loadPreset(0);
    }

    void loadPreset(int id) {
        state = lab::makePresetBench(std::clamp(id, 0, 14));
        recompute();
    }

    void loadTecLab(const QString& labId) {
        auto res = lab::electronics::makeTecLabBench(labId.toStdString());
        if (res) {
            state = std::move(*res);
            recompute();
        }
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
        presetCombo->setCurrentIndex(std::clamp(state.presetId, 0, 14));
        solverCombo->setCurrentText(QString::fromStdString(state.solverBackend));
        probeCombo->setCurrentText(QString::fromStdString(state.scope.probe1));
        xyBox->setChecked(state.scope.xyMode);
        dmmModeCombo->setCurrentText(QString::fromStdString(state.dmm.mode));
        psuOnBox->setChecked(state.psu.on);
        psuCh1V->setValue(state.psu.voltage);
        psuCh1I->setValue(state.psu.ilimit);
        psuCh2V->setValue(state.psu.ch2Voltage);
        genOnBox->setChecked(state.gen.on);
        genWaveCombo->setCurrentText(QString::fromStdString(state.gen.wave));
        genFreqSpin->setValue(state.gen.freq);
        genVppSpin->setValue(state.gen.vpp);
        updatingUi = false;

        scopeDisp->state = state;
        scopeDisp->out = out;
        scopeDisp->update();

        dmmVfd->mainText = out.dmmConnected
            ? (QString::fromStdString(out.dmmMain.formatted) + " " + QString::fromStdString(out.dmmMain.unit))
            : "SIN PUNTAS";
        dmmVfd->subText = out.dmmSub.formatted.empty()
            ? ""
            : (QString::fromStdString(out.dmmSub.formatted) + " " + QString::fromStdString(out.dmmSub.unit));
        dmmVfd->modeText = QString::fromStdString(state.dmm.mode);
        dmmVfd->statusText = state.dmm.fuseOpen ? "FUSE OPEN" : (out.jackMismatch ? "CHECK JACK" : "50k COUNTS");
        dmmVfd->update();

        psuReadoutLbl->setText(QString("CH1 %1 V / %2 mA (%3) | CH2 %4 V")
                               .arg(out.psuVout, 0, 'f', 2)
                               .arg(out.psuIout * 1000.0, 0, 'f', 1)
                               .arg(out.psuCC ? "CC" : "CV")
                               .arg(out.psuCh2Vout, 0, 'f', 2));

        boardCanvas->state = &state;
        boardCanvas->out = &out;
        boardCanvas->update();

        diagTable->setRowCount(static_cast<int>(state.comps.size()));
        for (size_t i = 0; i < state.comps.size(); ++i) {
            const auto& c = state.comps[i];
            const auto* d = (i < out.compDiags.size()) ? &out.compDiags[i] : nullptr;
            diagTable->setItem(static_cast<int>(i), 0, new QTableWidgetItem(QString::fromStdString(c.id)));
            diagTable->setItem(static_cast<int>(i), 1, new QTableWidgetItem(QString::fromStdString(c.kind)));
            diagTable->setItem(static_cast<int>(i), 2, new QTableWidgetItem(d ? QString::number(d->voltageV, 'f', 4) : "-"));
            diagTable->setItem(static_cast<int>(i), 3, new QTableWidgetItem(d ? QString::number(d->currentA * 1000.0, 'f', 3) : "-"));
            QString stTxt = !c.failure.empty()
                ? ("FALLO: " + QString::fromStdString(c.failure))
                : (d ? QString("%1 °C").arg(d->thermal.tempC, 0, 'f', 1) : "OK");
            diagTable->setItem(static_cast<int>(i), 4, new QTableWidgetItem(stTxt));
        }

        solverLbl->setText(QString("Motor activo: %1 · ngspice=%2")
                           .arg(QString::fromStdString(out.solverCheck.active))
                           .arg(lab::probeNgspice().available ? QString::fromStdString(lab::probeNgspice().version) : "no"));
        if (!state.tecLabId.empty()) {
            auto ev = lab::electronics::evaluateTecLab(state.tecLabId, state, out);
            rubricLbl->setText(QString("Rúbrica %1: %2 (%3/%4)")
                               .arg(QString::fromStdString(ev.labId))
                               .arg(ev.passed ? "PASS" : "REVISAR")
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
            f.write(s.data(), static_cast<qint64>(s.size()));
        }
    }
    void loadJson() {
        QString p = QFileDialog::getOpenFileName(this, "Cargar banco JSON", "", "JSON (*.json)");
        if (p.isEmpty()) return;
        QFile f(p);
        if (!f.open(QIODevice::ReadOnly)) return;
        auto parsed = lab::parseBenchStateJson(f.readAll().toStdString());
        if (parsed) { state = std::move(*parsed); recompute(); }
    }
    void exportKiCad() {
        QString p = QFileDialog::getSaveFileName(this, "Exportar KiCad 10", "circuito.kicad_sch", "KiCad (*.kicad_sch)");
        if (p.isEmpty()) return;
        QFile f(p);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            std::string s = lab::schematics::exportBenchKiCadSchematic(state, "TEC EL-2110 Lab GUI");
            f.write(s.data(), static_cast<qint64>(s.size()));
        }
    }
    void exportSvg() {
        QString p = QFileDialog::getSaveFileName(this, "Exportar Esquemático 2D SVG", "circuito.svg", "SVG (*.svg)");
        if (p.isEmpty()) return;
        QFile f(p);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            std::string s = lab::schematics::exportBenchSchematicSvg(state, &out, "TEC EL-2110 Lab GUI");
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
    QApplication app(argc, argv);
    MainWindow2D w;
    w.show();
    QStringList args = app.arguments();
    int pi = args.indexOf("--preset");
    if (pi >= 0 && pi + 1 < args.size()) w.loadPreset(args[pi + 1].toInt());
    int li = args.indexOf("--lab");
    if (li >= 0 && li + 1 < args.size()) w.loadTecLab(args[li + 1]);
    int di = args.indexOf("--demo-load");
    if (di >= 0 && di + 1 < args.size()) w.applyDivisorLoad(args[di + 1].toInt());
    int si = args.indexOf("--shot");
    if (si >= 0 && si + 1 < args.size()) {
        QString outPath = args[si + 1];
        QTimer::singleShot(900, &w, [&w, outPath] {
            QDir().mkpath(QFileInfo(outPath).absolutePath());
            w.grab().save(outPath);
            QApplication::quit();
        });
    }
    return app.exec();
}
