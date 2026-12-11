#include "ScreenRenderer.h"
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

QImage paintScopeScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out) {
    const int W = 1600, H = 960;
    QImage img(W, H, QImage::Format_RGBA8888);
    img.fill(QColor(3, 5, 11));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    QFont fLogo("Segoe UI", 19, QFont::Bold);
    QFont fMd("Segoe UI", 17, QFont::Bold);
    QFont fSm("Segoe UI", 15, QFont::Bold);
    QFont fXs("Segoe UI", 13);

    const bool showMenu = st.scope.measureMenu;
    p.setBrush(QColor(10, 18, 42));
    p.setPen(QPen(QColor(42, 74, 150), 2));
    p.drawRect(10, 8, W - 20, H - 104);

    const int gx0 = 68, gy0 = 62, gx1 = showMenu ? 1280 : 1576, gy1 = 774;
    const int gw = gx1 - gx0, gh = gy1 - gy0;
    const qreal cx = (gx0 + gx1) * 0.5, cy = (gy0 + gy1) * 0.5;
    p.setBrush(QColor(2, 4, 9));
    p.setPen(QPen(QColor(92, 134, 215), 2));
    p.drawRect(gx0, gy0, gw, gh);

    // Retícula punteada 10x8
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(95, 125, 175));
    for (int i = 1; i < 10; ++i) {
        qreal x = gx0 + gw * i / 10.0;
        for (int y = gy0 + 8; y < gy1; y += 18) p.drawEllipse(QPointF(x, y), 1.3, 1.3);
    }
    for (int i = 1; i < 8; ++i) {
        qreal y = gy0 + gh * i / 8.0;
        for (int x = gx0 + 8; x < gx1; x += 18) p.drawEllipse(QPointF(x, y), 1.3, 1.3);
    }
    p.setPen(QPen(QColor(125, 155, 205), 1));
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

    auto drawVpo = [&](const std::vector<double>& samples, double vd,
                       const QColor& core, const QColor& mid, const QColor& glow) {
        if (samples.size() < 2) return;
        QPainterPath path;
        for (size_t i = 0; i < samples.size(); ++i) {
            qreal x = gx0 + gw * qreal(i) / qreal(samples.size() - 1);
            qreal y = yOf(samples[i], vd);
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

    if (st.scope.ch2On && !out.ch2Acq.samples.empty()) {
        drawVpo(out.ch2Acq.samples, st.scope.vdiv2,
                QColor(218, 232, 85), QColor(125, 145, 38), QColor(58, 72, 16, 150));
    }
    if (st.scope.ch1On && !out.ch1Acq.samples.empty()) {
        drawVpo(out.ch1Acq.samples, st.scope.vdiv1,
                QColor(115, 238, 255), QColor(44, 156, 224), QColor(18, 86, 138, 160));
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

    // Barra superior GW INSTEK
    p.setFont(fLogo);
    p.setPen(QColor(224, 236, 255));
    p.drawText(26, 44, "GW INSTEK");
    p.setFont(fXs);
    p.setPen(QColor(175, 200, 235));
    p.drawText(240, 42, "10k pts    1GSa/s");
    p.drawText(810, 42, st.scope.run ? "Trig'd" : "STOP");
    p.setPen(st.scope.probe1 == "off" ? QColor(255, 175, 95) : QColor(115, 238, 255));
    p.drawText(1040, 42, QString("Probe %1 | Screen %2x").arg(QString::fromStdString(st.scope.probe1)).arg(st.scope.screenAttn1));

    // Insignias de estado inferiores
    p.setFont(fSm);
    p.setPen(QColor(102, 228, 255));
    p.drawText(76, 808, QString("1 Mean %1V   1 Vpp %2V   1 RMS %3V   f %4Hz")
                          .arg(out.ch1Acq.stats.mean, 0, 'f', 3)
                          .arg(out.ch1Acq.stats.vpp, 0, 'f', 3)
                          .arg(out.ch1Acq.stats.rms, 0, 'f', 3)
                          .arg(out.ch1Acq.stats.freq, 0, 'f', 1));
    p.drawText(76, 845, QString("1 = %1/div   2 = %2/div   Time %3/div")
                          .arg(fmtSi(st.scope.vdiv1, "V"))
                          .arg(fmtSi(st.scope.vdiv2, "V"))
                          .arg(fmtSi(st.scope.sdiv, "s")));

    if (showMenu) {
        p.setBrush(QColor(14, 28, 62));
        p.setPen(QPen(QColor(82, 134, 225), 2));
        p.drawRoundedRect(1296, 62, 280, 712, 8, 8);
        const char* items[] = {"Add Measurement", "Gating: Screen", "Statistics: On", "High-Res Mode", "FFT: On/Off"};
        for (int i = 0; i < 5; ++i) {
            int y0 = 76 + i * 138;
            p.setBrush(i == 0 ? QColor(34, 92, 188) : QColor(20, 44, 92));
            p.setPen(QPen(QColor(96, 152, 238), 2));
            p.drawRoundedRect(1310, y0, 252, 118, 6, 6);
            p.setPen(Qt::white);
            p.setFont(fSm);
            p.drawText(1324, y0 + 66, items[i]);
        }
    }

    // 7 Softkeys inferiores
    const char* cplNames[] = {"DC", "AC", "GND"};
    QString sks[7] = {
        QString("Coupling\n%1").arg(cplNames[std::max(0, std::min(2, st.scope.coupling1))]),
        "Impedance\n1MOhm",
        "Invert\nOff",
        QString("Bandwidth\n%1").arg(st.scope.bwLimit ? "20MHz" : "Full"),
        "Expand\nBy Ground",
        "Position\n0.00V",
        QString("Probe\nVoltage %1x").arg(st.scope.screenAttn1),
    };
    const qreal sw = (W - 24.0) / 7.0;
    for (int i = 0; i < 7; ++i) {
        qreal sx0 = 12 + i * sw + 4;
        p.setBrush(QColor(22, 48, 96));
        p.setPen(QPen(QColor(84, 136, 225), 2));
        p.drawRoundedRect(QRectF(sx0, 868, sw - 8, 82), 8, 8);
        p.setPen(QColor(232, 240, 255));
        p.setFont(fXs);
        p.drawText(QRectF(sx0 + 6, 874, sw - 20, 72), Qt::AlignCenter, sks[i]);
    }
    return img;
}

QImage paintDmmScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out) {
    const int W = 1200, H = 280;
    QImage img(W, H, QImage::Format_RGBA8888);
    img.fill(QColor(22, 14, 26));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    p.setBrush(QColor(34, 24, 42));
    p.setPen(QPen(QColor(18, 12, 22), 4));
    p.drawRoundedRect(8, 8, W - 16, H - 16, 12, 12);

    QString numTxt = out.dmmConnected ? QString::fromStdString(out.dmmMain.formatted) : QString("-----");
    QString unitTxt = out.dmmConnected ? QString::fromStdString(out.dmmMain.unit) : QString::fromStdString(st.dmm.mode);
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
    if (cleanNum.size() > 6) cleanNum = cleanNum.right(6);

    const QColor onC(218, 248, 255), offC(54, 42, 64);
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
    if (st.dmm.hold) p.drawText(610, 46, "HOLD");
    if (st.dmm.rel) p.drawText(720, 46, "REL");

    // Secundaria derecha
    p.setFont(QFont("Segoe UI", 28, QFont::Bold));
    p.setPen(onC);
    QString sec = out.dmmConnected ? (QString::fromStdString(out.dmmSub.formatted) + QString::fromStdString(out.dmmSub.unit)) : "OPEN";
    p.drawText(795, 160, sec);
    return img;
}

QImage paintHantekScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out) {
    const int W = 1200, H = 720;
    QImage img(W, H, QImage::Format_RGBA8888);
    img.fill(QColor(22, 26, 36));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(224, 232, 134));
    p.drawRoundedRect(18, 16, 286, 80, 8, 8);
    p.setBrush(QColor(84, 152, 214));
    p.drawRoundedRect(310, 16, 290, 80, 8, 8);

    p.setFont(QFont("Segoe UI", 34, QFont::Bold));
    p.setPen(QColor(24, 26, 22));
    p.drawText(36, 72, "CH1");
    p.setPen(QColor(42, 62, 86));
    p.drawText(328, 72, "CH2");

    p.setPen(QPen(QColor(224, 232, 134), 4));
    p.drawLine(18, 98, W - 18, 98);

    QFont fRow("Segoe UI", 28, QFont::Bold);
    p.setFont(fRow);
    struct Row { QString k, v; };
    const Row rows[4] = {
        {"Frequency", QString::number(st.gen.freq, 'f', 2) + " Hz"},
        {"Amplitude", QString::number(st.gen.vpp, 'f', 3) + " Vpp"},
        {"Offset",    QString::number(st.gen.offset, 'f', 3) + " V"},
        {"Phase",     QString::number(st.gen.phaseDeg, 'f', 1) + " deg"},
    };
    for (int i = 0; i < 4; ++i) {
        int y = 118 + i * 68;
        if (i == 1) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(42, 128, 224));
            p.drawRect(18, y, 598, 56);
        }
        p.setPen(QColor(242, 246, 255));
        p.drawText(26, y + 42, rows[i].k);
        p.drawText(270, y + 42, rows[i].v);
    }

    // Recuadro onda derecha
    const int wx0 = 636, wy0 = 114, wx1 = 1178, wy1 = 440;
    p.setBrush(QColor(14, 18, 28));
    p.setPen(QPen(QColor(180, 190, 210), 2));
    p.drawRect(wx0, wy0, wx1 - wx0, wy1 - wy0);
    p.setPen(QPen(QColor(80, 92, 118), 1));
    p.drawLine(wx0 + 6, (wy0 + wy1) / 2, wx1 - 6, (wy0 + wy1) / 2);

    if (out.genPreview.size() >= 2) {
        double mx = 1e-6;
        for (double v : out.genPreview) mx = std::max(mx, std::fabs(v));
        QPainterPath path;
        for (size_t i = 0; i < out.genPreview.size(); ++i) {
            qreal x = wx0 + 18 + (wx1 - wx0 - 36) * qreal(i) / qreal(out.genPreview.size() - 1);
            qreal y = (wy0 + wy1) * 0.5 - (out.genPreview[i] / mx) * ((wy1 - wy0) * 0.36);
            if (i == 0) path.moveTo(x, y); else path.lineTo(x, y);
        }
        p.setPen(QPen(st.gen.on ? QColor(242, 232, 118) : QColor(90, 96, 110), 5));
        p.drawPath(path);
    }

    p.setBrush(QColor(186, 198, 214));
    p.setPen(Qt::NoPen);
    p.drawRect(18, 492, W - 36, 46);
    p.setPen(QColor(24, 28, 34));
    p.setFont(QFont("Segoe UI", 22));
    p.drawText(28, 524, QString("Wave: %1 | %2 | %3")
                          .arg(QString::fromStdString(st.gen.wave))
                          .arg(st.gen.on ? "ON" : "OFF")
                          .arg(st.gen.load50 ? "50Ohm" : "HighZ"));

    const char* sk[6] = {"Return", "Frequency", "Amplitude", "Offset", "Phase", "Wave"};
    for (int i = 0; i < 6; ++i) {
        int sx0 = 18 + i * 196;
        p.setBrush(QColor(156, 194, 232));
        p.setPen(QPen(QColor(102, 138, 180), 2));
        p.drawRect(sx0, 560, 184, 136);
        p.setPen(QColor(22, 32, 48));
        p.setFont(QFont("Segoe UI", 20, QFont::Bold));
        p.drawText(QRect(sx0, 560, 184, 136), Qt::AlignCenter, sk[i]);
    }
    return img;
}

QImage paintPsuScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out) {
    const int W = 1200, H = 760;
    QImage img(W, H, QImage::Format_RGBA8888);
    img.fill(QColor(8, 10, 14));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    p.setBrush(QColor(10, 12, 16));
    p.setPen(QPen(QColor(54, 62, 76), 3));
    p.drawRoundedRect(12, 12, W - 24, H - 24, 14, 14);
    p.setPen(QPen(QColor(120, 132, 150), 3));
    p.drawLine(28, 340, W - 28, 340);

    const double v1 = st.psu.on ? out.psuVout : st.psu.voltage;
    const double i1 = st.psu.on ? out.psuIout : st.psu.ilimit;
    struct Row { QString ch; double v; double i; QString tag; };
    const Row rows[2] = {
        {"1", v1, i1, out.psuCC ? "CC" : "CV"},
        {"2", 0.0, 0.0, "CV"},
    };
    for (int r = 0; r < 2; ++r) {
        int y0 = (r == 0) ? 42 : 366;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(228, 232, 240));
        p.drawEllipse(36, y0 + 52, 56, 56);
        p.setPen(QColor(12, 14, 18));
        p.setFont(QFont("Segoe UI", 24, QFont::Bold));
        p.drawText(QRect(36, y0 + 52, 56, 56), Qt::AlignCenter, rows[r].ch);

        p.setPen(QColor(200, 212, 230));
        p.setFont(QFont("Segoe UI", 24, QFont::Bold));
        p.drawText(135, y0 + 38, st.psu.on ? ("Out " + rows[r].tag) : "Set");

        p.setPen(QColor(242, 248, 255));
        p.setFont(QFont("Consolas", 86, QFont::Bold));
        p.drawText(122, y0 + 210, QString::asprintf("%05.2f", rows[r].v));
        p.drawText(610, y0 + 210, QString::asprintf("%05.3f", rows[r].i));
        p.setFont(QFont("Segoe UI", 42, QFont::Bold));
        p.setPen(QColor(225, 234, 248));
        p.drawText(505, y0 + 206, "V");
        p.drawText(1020, y0 + 206, "A");
    }

    p.setFont(QFont("Segoe UI", 24, QFont::Bold));
    p.setPen(QColor(170, 182, 200));
    p.drawText(420, 705, "Independent");
    p.setFont(QFont("Segoe UI", 36, QFont::Bold));
    p.setPen(st.psu.on ? QColor(84, 236, 132) : QColor(238, 242, 248));
    p.drawText(970, 705, st.psu.on ? "ON" : "OFF");
    return img;
}

} // namespace lab3d
