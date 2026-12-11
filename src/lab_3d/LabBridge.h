#pragma once
#include "lab_circuit.h"
#include "ScreenRenderer.h"
#include <QObject>
#include <QQuick3DTextureData>
#include <QQuickImageProvider>
#include <QVariantList>
#include <QVariantMap>
#include <QString>

namespace lab3d {

class LabScreenTextureData : public QQuick3DTextureData {
    Q_OBJECT
public:
    explicit LabScreenTextureData(QQuick3DObject* parent = nullptr) : QQuick3DTextureData(parent) {}
    void updateFromImage(const QImage& img);
};

class LabBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(int presetId READ presetId NOTIFY stateChanged)
    Q_PROPERTY(int opMode READ opMode NOTIFY stateChanged)
    Q_PROPERTY(int screenTick READ screenTick NOTIFY stateChanged)
    Q_PROPERTY(QString probe1 READ probe1 NOTIFY stateChanged)
    Q_PROPERTY(int screenAttn1 READ screenAttn1 NOTIFY stateChanged)
    Q_PROPERTY(double vdiv1 READ vdiv1 NOTIFY stateChanged)
    Q_PROPERTY(double sdiv READ sdiv NOTIFY stateChanged)
    Q_PROPERTY(int coupling1 READ coupling1 NOTIFY stateChanged)
    Q_PROPERTY(bool bwLimit READ bwLimit NOTIFY stateChanged)
    Q_PROPERTY(bool measureMenu READ measureMenu NOTIFY stateChanged)
    Q_PROPERTY(bool fftOn READ fftOn NOTIFY stateChanged)
    Q_PROPERTY(bool scopeRun READ scopeRun NOTIFY stateChanged)
    Q_PROPERTY(QString dmmMode READ dmmMode NOTIFY stateChanged)
    Q_PROPERTY(bool dmmProbes READ dmmProbes NOTIFY stateChanged)
    Q_PROPERTY(bool dmmHold READ dmmHold NOTIFY stateChanged)
    Q_PROPERTY(bool dmmRel READ dmmRel NOTIFY stateChanged)
    Q_PROPERTY(QString genWave READ genWave NOTIFY stateChanged)
    Q_PROPERTY(bool genOn READ genOn NOTIFY stateChanged)
    Q_PROPERTY(double genFreq READ genFreq NOTIFY stateChanged)
    Q_PROPERTY(double genVpp READ genVpp NOTIFY stateChanged)
    Q_PROPERTY(double genOffset READ genOffset NOTIFY stateChanged)
    Q_PROPERTY(bool genLoad50 READ genLoad50 NOTIFY stateChanged)
    Q_PROPERTY(bool psuOn READ psuOn NOTIFY stateChanged)
    Q_PROPERTY(double psuVoltage READ psuVoltage NOTIFY stateChanged)
    Q_PROPERTY(double psuIlimit READ psuIlimit NOTIFY stateChanged)
    Q_PROPERTY(bool psuCC READ psuCC NOTIFY stateChanged)
    Q_PROPERTY(double ch1Dc READ ch1Dc NOTIFY stateChanged)
    Q_PROPERTY(double ch1Mean READ ch1Mean NOTIFY stateChanged)
    Q_PROPERTY(double ch1Vpp READ ch1Vpp NOTIFY stateChanged)
    Q_PROPERTY(QString dmmText READ dmmText NOTIFY stateChanged)
    Q_PROPERTY(QString statusNotice READ statusNotice NOTIFY stateChanged)
    Q_PROPERTY(double probeAngleDeg READ probeAngleDeg NOTIFY stateChanged)
    Q_PROPERTY(double ch1KnobDeg READ ch1KnobDeg NOTIFY stateChanged)
    Q_PROPERTY(QVariantList compsList READ compsList NOTIFY stateChanged)
    Q_PROPERTY(QVariantList diagsList READ diagsList NOTIFY stateChanged)
    Q_PROPERTY(QStringList warningsList READ warningsList NOTIFY stateChanged)

public:
    explicit LabBridge(QObject* parent = nullptr);

    const lab::LabBenchState& state() const { return m_state; }
    const lab::LabBenchOutput& output() const { return m_output; }

    int presetId() const { return m_state.presetId; }
    int opMode() const { return m_state.opMode; }
    int screenTick() const { return m_tick; }
    QString probe1() const { return QString::fromStdString(m_state.scope.probe1); }
    int screenAttn1() const { return m_state.scope.screenAttn1; }
    double vdiv1() const { return m_state.scope.vdiv1; }
    double sdiv() const { return m_state.scope.sdiv; }
    int coupling1() const { return m_state.scope.coupling1; }
    bool bwLimit() const { return m_state.scope.bwLimit; }
    bool measureMenu() const { return m_state.scope.measureMenu; }
    bool fftOn() const { return m_state.scope.fftOn; }
    bool scopeRun() const { return m_state.scope.run; }
    QString dmmMode() const { return QString::fromStdString(m_state.dmm.mode); }
    bool dmmProbes() const { return !m_state.dmm.probeR.empty() && !m_state.dmm.probeB.empty(); }
    bool dmmHold() const { return m_state.dmm.hold; }
    bool dmmRel() const { return m_state.dmm.rel; }
    QString genWave() const { return QString::fromStdString(m_state.gen.wave); }
    bool genOn() const { return m_state.gen.on; }
    double genFreq() const { return m_state.gen.freq; }
    double genVpp() const { return m_state.gen.vpp; }
    double genOffset() const { return m_state.gen.offset; }
    bool genLoad50() const { return m_state.gen.load50; }
    bool psuOn() const { return m_state.psu.on; }
    double psuVoltage() const { return m_state.psu.voltage; }
    double psuIlimit() const { return m_state.psu.ilimit; }
    bool psuCC() const { return m_output.psuCC; }
    double ch1Dc() const { return m_output.ch1Dc; }
    double ch1Mean() const { return m_output.ch1Acq.stats.mean; }
    double ch1Vpp() const { return m_output.ch1Acq.stats.vpp; }
    QString dmmText() const;
    QString statusNotice() const { return m_notice; }
    double probeAngleDeg() const { return m_state.scope.probe1 == "off" ? -38.0 : 12.0; }
    double ch1KnobDeg() const;
    QVariantList compsList() const;
    QVariantList diagsList() const;
    QStringList warningsList() const;

    Q_INVOKABLE void setPreset(int id);
    Q_INVOKABLE void setOpMode(int mode);
    Q_INVOKABLE void setProbe(const QString& mode);
    Q_INVOKABLE void setScreenAttn(int attn);
    Q_INVOKABLE void setScopeVdiv(double v);
    Q_INVOKABLE void setScopeSdiv(double s);
    Q_INVOKABLE void cycleScopeCoupling();
    Q_INVOKABLE void toggleScopeFlag(const QString& flag);
    Q_INVOKABLE void setDmmMode(const QString& mode);
    Q_INVOKABLE void setDmmProbes(bool on);
    Q_INVOKABLE void toggleDmmFlag(const QString& flag);
    Q_INVOKABLE void setGenWave(const QString& wave);
    Q_INVOKABLE void setGenParams(bool on, double freq, double vpp, double offset, bool load50);
    Q_INVOKABLE void setPsuParams(bool on, double voltage, double ilimit);
    Q_INVOKABLE void addComponent(const QString& kind, const QString& a, const QString& b, double nominal);
    Q_INVOKABLE void removeComponent(const QString& id);
    Q_INVOKABLE bool saveJson(const QString& fileUrl);
    Q_INVOKABLE bool loadJson(const QString& fileUrl);
    Q_INVOKABLE QString handlePick(const QString& objectName);
    Q_INVOKABLE void saveWindowShot(QObject* windowObj, const QString& path);
    Q_INVOKABLE QVariantMap discoverGlbNodes(QObject* root);

    LabScreenTextureData* scopeTexData() const { return m_scopeTex; }
    LabScreenTextureData* dmmTexData() const { return m_dmmTex; }
    LabScreenTextureData* hantekTexData() const { return m_hantekTex; }
    LabScreenTextureData* psuTexData() const { return m_psuTex; }

signals:
    void stateChanged();

private:
    void recompute(const QString& msg = {});

    lab::LabBenchState m_state;
    lab::LabBenchOutput m_output;
    int m_tick = 1;
    QString m_notice = "Listo: motor MNA+BE conectado";
    std::string m_savedProbeR = "H:4:6", m_savedProbeB = "H:4:11";
    LabScreenTextureData* m_scopeTex = nullptr;
    LabScreenTextureData* m_dmmTex = nullptr;
    LabScreenTextureData* m_hantekTex = nullptr;
    LabScreenTextureData* m_psuTex = nullptr;
};

class LabScreenProvider : public QQuickImageProvider {
public:
    explicit LabScreenProvider(const LabBridge* bridge)
        : QQuickImageProvider(QQuickImageProvider::Image), m_bridge(bridge) {}

    QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override;

private:
    const LabBridge* m_bridge;
};

} // namespace lab3d
