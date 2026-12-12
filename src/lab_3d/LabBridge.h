#pragma once
#include "lab_circuit.h"
#include "GdsMeasurements.h"
#include "ManifestLoader.h"
#include "ScreenRenderer.h"
#include "electronics/lm3914.h"
#include "electronics/tec_labs_catalog.h"
#include "mcu/arduino_uno.h"
#include "schematics/kicad_exporter.h"
#include <QElapsedTimer>
#include <QTimer>
#include <QObject>
#include <QQuick3DTextureData>
#include <QQuickImageProvider>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

namespace lab3d {

class LabScreenTextureData : public QQuick3DTextureData {
    Q_OBJECT
public:
    explicit LabScreenTextureData(QQuick3DObject* parent = nullptr) : QQuick3DTextureData(parent) {}
    void updateFromImage(const QImage& img, bool hasAlpha = false);
};

class LabBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(int presetId READ presetId NOTIFY stateChanged)
    Q_PROPERTY(int opMode READ opMode NOTIFY stateChanged)
    Q_PROPERTY(int screenTick READ screenTick NOTIFY stateChanged)
    // Scope GDS-1202B (H01 + H07)
    Q_PROPERTY(QString probe1 READ probe1 NOTIFY stateChanged)
    Q_PROPERTY(QString probe2 READ probe2 NOTIFY stateChanged)
    Q_PROPERTY(int screenAttn1 READ screenAttn1 NOTIFY stateChanged)
    Q_PROPERTY(double vdiv1 READ vdiv1 NOTIFY stateChanged)
    Q_PROPERTY(double vdiv2 READ vdiv2 NOTIFY stateChanged)
    Q_PROPERTY(double sdiv READ sdiv NOTIFY stateChanged)
    Q_PROPERTY(double trigLevel READ trigLevel NOTIFY stateChanged)
    Q_PROPERTY(int trigSlope READ trigSlope NOTIFY stateChanged)
    Q_PROPERTY(int coupling1 READ coupling1 NOTIFY stateChanged)
    Q_PROPERTY(double hPosDiv READ hPosDiv NOTIFY stateChanged)
    Q_PROPERTY(bool highResAcq READ highResAcq NOTIFY stateChanged)
    Q_PROPERTY(int scopeAcqMode READ scopeAcqMode NOTIFY stateChanged)
    Q_PROPERTY(bool scopeXyMode READ scopeXyMode NOTIFY stateChanged)
    Q_PROPERTY(bool bwLimit READ bwLimit NOTIFY stateChanged)
    Q_PROPERTY(bool invert1 READ invert1 NOTIFY stateChanged)
    Q_PROPERTY(bool invert2 READ invert2 NOTIFY stateChanged)
    Q_PROPERTY(int scopeMathMode READ scopeMathMode NOTIFY stateChanged)
    Q_PROPERTY(bool scopeEarthIsolated READ scopeEarthIsolated NOTIFY stateChanged)
    Q_PROPERTY(QString solverBackend READ solverBackend NOTIFY stateChanged)
    Q_PROPERTY(bool ngspiceAvailable READ ngspiceAvailable NOTIFY stateChanged)
    Q_PROPERTY(QString ngspiceVersion READ ngspiceVersion NOTIFY stateChanged)
    Q_PROPERTY(QString activeSolverLabel READ activeSolverLabel NOTIFY stateChanged)
    Q_PROPERTY(QString crosscheckSummary READ crosscheckSummary NOTIFY stateChanged)
    Q_PROPERTY(bool crosscheckWithin1Pct READ crosscheckWithin1Pct NOTIFY stateChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY stateChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY stateChanged)
    Q_PROPERTY(QString customCompKind READ customCompKind WRITE setCustomCompKind NOTIFY stateChanged)
    Q_PROPERTY(double customCompValue READ customCompValue WRITE setCustomCompValue NOTIFY stateChanged)
    Q_PROPERTY(bool measureMenu READ measureMenu NOTIFY stateChanged)
    Q_PROPERTY(bool rcSource READ rcSource NOTIFY stateChanged)
    Q_PROPERTY(QString rcReading READ rcReading NOTIFY stateChanged)
    Q_PROPERTY(double sensorC READ sensorC NOTIFY stateChanged)
    Q_PROPERTY(bool hasSensor READ hasSensor NOTIFY stateChanged)
    Q_PROPERTY(double lightLux READ lightLux NOTIFY stateChanged)
    Q_PROPERTY(bool hasLdr READ hasLdr NOTIFY stateChanged)
    Q_PROPERTY(bool hasAnyFault READ hasAnyFault NOTIFY stateChanged)
    Q_PROPERTY(bool fftOn READ fftOn NOTIFY stateChanged)
    Q_PROPERTY(bool cursorsOn READ cursorsOn NOTIFY stateChanged)
    Q_PROPERTY(bool scopeRun READ scopeRun NOTIFY stateChanged)
    Q_PROPERTY(bool scopeTriggered READ scopeTriggered NOTIFY stateChanged)
    Q_PROPERTY(bool ch1Connected READ ch1Connected NOTIFY stateChanged)
    Q_PROPERTY(double ch1Dc READ ch1Dc NOTIFY stateChanged)
    Q_PROPERTY(double ch1DisplayedDc READ ch1DisplayedDc NOTIFY stateChanged)
    Q_PROPERTY(double ch1Mean READ ch1Mean NOTIFY stateChanged)
    Q_PROPERTY(double ch1Vpp READ ch1Vpp NOTIFY stateChanged)
    Q_PROPERTY(double scopeSampleRateHz READ scopeSampleRateHz NOTIFY stateChanged)
    Q_PROPERTY(int scopeRecordLength READ scopeRecordLength NOTIFY stateChanged)
    Q_PROPERTY(double nodeMidVoltage READ nodeMidVoltage NOTIFY stateChanged)
    Q_PROPERTY(QString nodeMidLabel READ nodeMidLabel NOTIFY stateChanged)
    // DMM GDM-8341
    Q_PROPERTY(QString dmmMode READ dmmMode NOTIFY stateChanged)
    Q_PROPERTY(bool lowJack READ lowJack NOTIFY stateChanged)
    Q_PROPERTY(bool fuseOpen READ fuseOpen NOTIFY stateChanged)
    Q_PROPERTY(bool capOpen READ capOpen NOTIFY stateChanged)
    Q_PROPERTY(bool jackMismatch READ jackMismatch NOTIFY stateChanged)
    Q_PROPERTY(QString faultSummary READ faultSummary NOTIFY stateChanged)
    Q_PROPERTY(QString ledColor READ ledColor NOTIFY stateChanged)
    Q_PROPERTY(int wireColor READ wireColor NOTIFY stateChanged)
    Q_PROPERTY(bool dmmProbes READ dmmProbes NOTIFY stateChanged)
    Q_PROPERTY(bool dmmHold READ dmmHold NOTIFY stateChanged)
    Q_PROPERTY(bool dmmRel READ dmmRel NOTIFY stateChanged)
    Q_PROPERTY(bool dmmMinMaxActive READ dmmMinMaxActive NOTIFY stateChanged)
    Q_PROPERTY(double dmmDbmRef READ dmmDbmRef NOTIFY stateChanged)
    Q_PROPERTY(bool dmmShift READ dmmShift NOTIFY stateChanged)
    Q_PROPERTY(QString dmmText READ dmmText NOTIFY stateChanged)
    // Generator Hantek HDG3000B serie (D4: variante seleccionable sin inventar etiqueta trasera)
    Q_PROPERTY(QString genWave READ genWave NOTIFY stateChanged)
    Q_PROPERTY(bool genOn READ genOn NOTIFY stateChanged)
    Q_PROPERTY(double genFreq READ genFreq NOTIFY stateChanged)
    Q_PROPERTY(double genVpp READ genVpp NOTIFY stateChanged)
    Q_PROPERTY(double genOffset READ genOffset NOTIFY stateChanged)
    Q_PROPERTY(double genPhase READ genPhase NOTIFY stateChanged)
    Q_PROPERTY(double genDuty READ genDuty NOTIFY stateChanged)
    Q_PROPERTY(bool genLoad50 READ genLoad50 NOTIFY stateChanged)
    Q_PROPERTY(QString genVariant READ genVariant NOTIFY stateChanged)
    Q_PROPERTY(QString hanSelectedParam READ hanSelectedParam NOTIFY stateChanged)
    // PSU GW Instek GPE-2323 (H05 Dual Channel)
    Q_PROPERTY(int hanChannel READ hanChannel NOTIFY stateChanged)
    Q_PROPERTY(bool hanPower READ hanPower NOTIFY stateChanged)
    Q_PROPERTY(bool psuCh2PanelCC READ psuCh2PanelCC NOTIFY stateChanged)
    Q_PROPERTY(bool psuPower READ psuPower NOTIFY stateChanged)
    Q_PROPERTY(bool psuSettingUp READ psuSettingUp NOTIFY stateChanged)
    Q_PROPERTY(bool psuSetView READ psuSetView NOTIFY stateChanged)
    Q_PROPERTY(bool psuLocked READ psuLocked NOTIFY stateChanged)
    Q_PROPERTY(bool psuOn READ psuOn NOTIFY stateChanged)
    Q_PROPERTY(bool psuCh1On READ psuCh1On NOTIFY stateChanged)
    Q_PROPERTY(bool psuCh2On READ psuCh2On NOTIFY stateChanged)
    Q_PROPERTY(int psuMode READ psuMode NOTIFY stateChanged)
    Q_PROPERTY(double psuVoltage READ psuVoltage NOTIFY stateChanged)
    Q_PROPERTY(double psuIlimit READ psuIlimit NOTIFY stateChanged)
    Q_PROPERTY(double psuVout READ psuVout NOTIFY stateChanged)
    Q_PROPERTY(double psuIout READ psuIout NOTIFY stateChanged)
    Q_PROPERTY(bool psuCC READ psuCC NOTIFY stateChanged)
    Q_PROPERTY(double psuCh2Voltage READ psuCh2Voltage NOTIFY stateChanged)
    Q_PROPERTY(double psuCh2Ilimit READ psuCh2Ilimit NOTIFY stateChanged)
    Q_PROPERTY(double psuCh2Vout READ psuCh2Vout NOTIFY stateChanged)
    Q_PROPERTY(double psuCh2Iout READ psuCh2Iout NOTIFY stateChanged)
    Q_PROPERTY(bool psuCh2CC READ psuCh2CC NOTIFY stateChanged)
    Q_PROPERTY(double psuSeriesVout READ psuSeriesVout NOTIFY stateChanged)
    // Scene / Breadboard / Controls (H03, H04, H06)
    Q_PROPERTY(QString statusNotice READ statusNotice NOTIFY stateChanged)
    Q_PROPERTY(QString activeTool READ activeTool WRITE setActiveTool NOTIFY stateChanged)
    Q_PROPERTY(QString pendingHoleA READ pendingHoleA NOTIFY stateChanged)
    Q_PROPERTY(QString hoveredHole READ hoveredHole NOTIFY stateChanged)
    Q_PROPERTY(QVariantList compsList READ compsList NOTIFY stateChanged)
    Q_PROPERTY(QVariantList wiresList READ wiresList NOTIFY stateChanged)
    Q_PROPERTY(QVariantList diagsList READ diagsList NOTIFY stateChanged)
    Q_PROPERTY(QStringList warningsList READ warningsList NOTIFY stateChanged)
    Q_PROPERTY(QVariantList dynamicMeshes READ dynamicMeshes NOTIFY meshesChanged)
    Q_PROPERTY(QVariantMap controlAngles READ controlAngles NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap breadboardInfo READ breadboardInfo NOTIFY stateChanged)
    // Fases 6-8: 10 Prácticas TEC EL-2110 + Esquemático 2D/KiCad + Arduino Uno + Selección 2D<->3D
    Q_PROPERTY(QString tecLabId READ tecLabId NOTIFY tecLabChanged)
    Q_PROPERTY(QVariantList tecLabsModel READ tecLabsModel CONSTANT)
    Q_PROPERTY(QVariantMap tecLabEvaluation READ tecLabEvaluation NOTIFY tecLabChanged)
    Q_PROPERTY(QString schematicSvgDataUri READ schematicSvgDataUri NOTIFY schematicChanged)
    Q_PROPERTY(QString selectedCompId READ selectedCompId WRITE setSelectedCompId NOTIFY schematicChanged)
    Q_PROPERTY(bool arduinoCoupled READ arduinoCoupled WRITE setArduinoCoupled NOTIFY arduinoChanged)
    Q_PROPERTY(QVariantMap arduinoStateMap READ arduinoStateMap NOTIFY arduinoChanged)

public:
    explicit LabBridge(QObject* parent = nullptr);

    void setValidatedAssets(const ValidatedAssets& assets);
    const lab::LabBenchState& state() const { return m_state; }
    const lab::LabBenchOutput& output() const { return m_output; }
    const lab::LabBenchOutput& displayScopeOutput() const;

    int presetId() const { return m_state.presetId; }
    int opMode() const { return m_state.opMode; }
    int screenTick() const { return m_tick; }

    QString probe1() const { return QString::fromStdString(m_state.scope.probe1); }
    QString probe2() const { return QString::fromStdString(m_state.scope.probe2); }
    int screenAttn1() const { return m_state.scope.screenAttn1; }
    double vdiv1() const { return m_state.scope.vdiv1; }
    double vdiv2() const { return m_state.scope.vdiv2; }
    double sdiv() const { return m_state.scope.sdiv; }
    double trigLevel() const { return m_state.scope.trigLevel; }
    int trigSlope() const { return m_state.scope.trigSlope; }
    int coupling1() const { return m_state.scope.coupling1; }
    double hPosDiv() const { return m_state.scope.hPosDiv; }
    bool highResAcq() const { return m_state.scope.highResAcq || m_state.scope.acqMode == 3; }
    int scopeAcqMode() const { return m_state.scope.acqMode; }
    bool scopeXyMode() const { return m_state.scope.xyMode; }
    bool bwLimit() const { return m_state.scope.bwLimit; }
    bool invert1() const { return m_state.scope.invert1; }
    bool invert2() const { return m_state.scope.invert2; }
    int scopeMathMode() const { return m_state.scope.mathMode; }
    bool scopeEarthIsolated() const { return m_state.scope.earthIsolated; }
    QString solverBackend() const { return QString::fromStdString(m_state.solverBackend); }
    bool ngspiceAvailable() const;
    QString ngspiceVersion() const;
    QString activeSolverLabel() const { return QString::fromStdString(m_output.solverCheck.active); }
    QString crosscheckSummary() const;
    bool crosscheckWithin1Pct() const { return m_output.solverCheck.within1Pct; }
    bool canUndo() const { return !m_undoStack.empty(); }
    bool canRedo() const { return !m_redoStack.empty(); }
    QString customCompKind() const { return m_customCompKind; }
    void setCustomCompKind(const QString& k);
    double customCompValue() const { return m_customCompValue; }
    void setCustomCompValue(double v);
    bool measureMenu() const { return m_state.scope.measureMenu; }
    bool fftOn() const { return m_state.scope.fftOn; }
    bool cursorsOn() const { return m_state.scope.cursorsOn; }
    bool scopeRun() const { return m_state.scope.run; }
    bool scopeTriggered() const { return displayScopeOutput().ch1Acq.triggered; }
    bool ch1Connected() const { return displayScopeOutput().ch1Connected; }
    double ch1Dc() const { return displayScopeOutput().ch1Dc; }
    double ch1DisplayedDc() const { return displayScopeOutput().ch1DisplayedDc; }
    double ch1Mean() const { return displayScopeOutput().ch1Acq.stats.mean; }
    double ch1Vpp() const { return displayScopeOutput().ch1Acq.stats.vpp; }
    double scopeSampleRateHz() const { return displayScopeOutput().ch1Acq.sampleRateHz; }
    int scopeRecordLength() const { return static_cast<int>(displayScopeOutput().ch1Acq.recordLength); }
    double nodeMidVoltage() const { return m_output.nodeMidVoltage; }
    QString nodeMidLabel() const { return QString::fromStdString(m_output.nodeMidLabel); }

    QString dmmMode() const { return QString::fromStdString(m_state.dmm.mode); }
    bool lowJack() const { return m_state.dmm.lowJack; }
    bool fuseOpen() const { return m_state.dmm.fuseOpen; }
    bool jackMismatch() const { return m_output.jackMismatch; }
    bool capOpen() const;
    QString faultSummary() const;
    QString ledColor() const {return m_ledColor;}
    int wireColor() const {return m_wireColor;}
    Q_INVOKABLE void chooseLed(const QString& color);
    Q_INVOKABLE void chooseWire(int color);
    Q_INVOKABLE void repairFuse();
    Q_INVOKABLE void repairCap();
    Q_INVOKABLE void turnCap();
    Q_INVOKABLE void toggleDie(const QString& die);
    bool dmmProbes() const { return !m_state.dmm.probeR.empty() && !m_state.dmm.probeB.empty(); }
    bool dmmHold() const { return m_state.dmm.hold; }
    bool dmmRel() const { return m_state.dmm.rel; }
    bool dmmMinMaxActive() const { return m_state.dmm.minMaxActive; }
    double dmmDbmRef() const { return m_state.dmm.dbmRefOhms; }
    bool dmmShift() const { return m_dmmShift; }
    QString dmmText() const;

    const lab::GenState& generator() const { return m_hanChannel == 2 ? m_state.gen2 : m_state.gen; }
    lab::GenState& generator() { return m_hanChannel == 2 ? m_state.gen2 : m_state.gen; }
    int hanChannel() const { return m_hanChannel; }
    bool hanPower() const { return m_state.genPower; }
    QString hanMenu() const { return m_hanMenu; }
    bool hanPeriod() const { return m_hanPeriod; }
    QString hanHelp() const { return m_hanHelp; }
    QStringList hanSoftkeys() const;
    int hanDigit() const { return m_hanDigit; }
    QString hanEntry() const { return m_hanEntry; }
    bool psuSetView() const { return m_psuView; }
    bool psuLocked() const { return m_psuLock; }
    bool psuPower() const { return m_psuPower; }
    enum class PsuSetup { None, Resolution, Startup };
    PsuSetup psuSetup() const { return m_psuSetup; }
    bool psuSettingUp() const { return m_psuSetup != PsuSetup::None; }
    bool psuBlinkOn() const { return m_psuBlinkOn; }
    bool psuStartupOn() const { return m_psuSetup==PsuSetup::Startup ? m_psuChoice : m_psuStartup; }
    bool psuFourDigits() const { return m_psuSetup==PsuSetup::Resolution ? m_psuChoice : m_psuFour; }
    bool psuCh2PanelCC() const {
        // Parallel tracking lights CC for the slave (manual p.42), not a solver fault.
        return psuOn() && m_state.psu.ch2On && (psuMode()==2 || psuCh2CC());
    }
    Q_INVOKABLE void startPsuSetup(const QString& heldKey);
    QString rcReading() const;
    bool rcSource() const {return m_state.genPower && m_state.gen.on;}
    Q_INVOKABLE void emptyRcBoard();
    double sensorC() const { return m_state.sensorC; }
    bool hasSensor() const;
    Q_INVOKABLE void setSensorC(double celsius);
    double lightLux() const { return m_state.lightLux; }
    bool hasLdr() const;
    bool hasAnyFault() const;
    Q_INVOKABLE void setLightLux(double lux);
    Q_INVOKABLE bool repairComponentById(const QString& id);
    Q_INVOKABLE int repairAllFaultsNow();
    Q_INVOKABLE void toggleProbe2();
    const GdsMeasurements& measures() const { return m_measures; }
    bool mathMenu() const { return m_mathMenu; }
    int mathAdjust() const { return m_mathAdjust; }
    bool triggerMenu() const { return m_triggerMenu; }
    bool dmmSecond() const { return m_dmmSecond; }
    const lab::DmmReading& displayedReading() const { return m_dmmHeld ? m_holdValue : m_output.dmmMain; }
    QString genWave() const { return QString::fromStdString(generator().wave); }
    bool genOn() const { return generator().on; }
    double genFreq() const { return generator().freq; }
    double genVpp() const { return generator().vpp; }
    double genOffset() const { return generator().offset; }
    double genPhase() const { return generator().phaseDeg; }
    double genDuty() const { return generator().duty; }
    bool genLoad50() const { return generator().load50; }
    QString genVariant() const { return m_genVariant; }
    QString hanSelectedParam() const { return m_hanParam; }

    bool psuOn() const { return m_state.psu.on; }
    bool psuCh1On() const { return m_state.psu.ch1On; }
    bool psuCh2On() const { return m_state.psu.ch2On; }
    int psuMode() const { return m_state.psu.mode; }
    double psuVoltage() const { return m_state.psu.voltage; }
    double psuIlimit() const { return m_state.psu.ilimit; }
    double psuVout() const { return m_output.psuVout; }
    double psuIout() const { return m_output.psuIout; }
    bool psuCC() const { return m_output.psuCC; }
    double psuCh2Voltage() const { return m_state.psu.mode == 0 ? m_state.psu.ch2Voltage : m_state.psu.voltage; }
    double psuCh2Ilimit() const { return m_state.psu.mode != 2 ? m_state.psu.ch2Ilimit : m_state.psu.ilimit; }
    double psuCh2Vout() const { return m_output.psuCh2Vout; }
    double psuCh2Iout() const { return m_output.psuCh2Iout; }
    bool psuCh2CC() const { return m_output.psuCh2CC; }
    double psuSeriesVout() const { return m_output.psuSeriesVout; }

    QString statusNotice() const { return m_notice; }
    QString activeTool() const { return m_activeTool; }
    void setActiveTool(const QString& t);
    QString pendingHoleA() const { return m_pendingHoleA; }
    QString hoveredHole() const { return m_hoveredHole; }
    Q_INVOKABLE QString holeLabel(const QString& key) const {
        return QString::fromStdString(lab::endpointLabel(key.toStdString()));
    }

    QVariantList compsList() const;
    QVariantList wiresList() const;
    QVariantList diagsList() const;
    QStringList warningsList() const;
    QVariantList dynamicMeshes() const { return m_dynamicMeshes; }
    QVariantMap controlAngles() const;
    QVariantMap breadboardInfo() const;

    Q_INVOKABLE void setPreset(int id);
    Q_INVOKABLE void setOpMode(int mode);
    Q_INVOKABLE void setProbe(const QString& mode);
    Q_INVOKABLE void setProbe2(const QString& mode);
    Q_INVOKABLE void setScreenAttn(int attn);
    Q_INVOKABLE void setScreenAttn2(int attn);
    Q_INVOKABLE void setScopeVdiv(double v);
    Q_INVOKABLE void setScopeVdiv2(double v);
    Q_INVOKABLE void setScopeSdiv(double s);
    Q_INVOKABLE void setScopeTrig(double level, int slope);
    Q_INVOKABLE void cycleScopeCoupling();
    Q_INVOKABLE void cycleScopeCoupling2();
    Q_INVOKABLE void toggleScopeInvert2();
    Q_INVOKABLE void setScopeMathMode(int mode);
    Q_INVOKABLE void setScopeXyMode(bool on);
    Q_INVOKABLE void setScopeAcqMode(int mode);
    Q_INVOKABLE void setScopeEarthIsolated(bool isolated);
    Q_INVOKABLE void setScopeEndpoints(int channel, const QString& tip, const QString& gnd);
    Q_INVOKABLE void setDmmEndpoints(const QString& probeR, const QString& probeB);
    Q_INVOKABLE void setDmmManualFullScale(double fullScale);
    Q_INVOKABLE void setDmmDbmRef(double ohms);
    Q_INVOKABLE void toggleDmmMinMax();
    Q_INVOKABLE void setGenFullParams(bool on, const QString& wave, double freq, double vpp,
                                      double offset, double phaseDeg, double duty, bool load50);
    Q_INVOKABLE void setGenVariant(const QString& variant);
    Q_INVOKABLE void setPsuChannelEnable(int channel, bool on);
    Q_INVOKABLE void setSolverBackend(const QString& backend);
    Q_INVOKABLE void setWireColor(int color) { chooseWire(color); }
    Q_INVOKABLE void clearBreadboard();
    Q_INVOKABLE bool undo();
    Q_INVOKABLE bool redo();
    Q_INVOKABLE bool upsertComponent(const QString& id, const QString& kind, const QString& a, const QString& b,
                                     double nominal, double tolPct = 0.0, double esr = 0.2, double potPos = 0.5,
                                     const QString& tag = {}, const QString& c = {}, const QString& d = {},
                                     const QString& e = {}, double ratedPowerW = 0.25, double ratingA = 1.0,
                                     double param2 = 0.0, const QString& subtype = {});
    // Fases 6-8: Prácticas EL-2110, LM3914, Esquemático 2D/KiCad y Arduino Uno virtual
    QString tecLabId() const { return QString::fromStdString(m_state.tecLabId); }
    QVariantList tecLabsModel() const;
    QVariantMap tecLabEvaluation() const { return m_lastTecEval; }
    Q_INVOKABLE bool loadTecLab(const QString& labId);
    Q_INVOKABLE QVariantMap evaluateCurrentTecLab();
    Q_INVOKABLE QVariantMap lm3914Evaluate(double inputV, double supplyV = 12.0,
                                           const QString& displayMode = "bar",
                                           const QString& scaleMode = "project_10v",
                                           double r1 = 1210.0, double r2 = 8200.0) const;
    QString schematicSvgDataUri() const { return m_schematicSvgDataUri; }
    Q_INVOKABLE void setSchematicPanelActive(bool active);
    QString selectedCompId() const { return m_selectedCompId; }
    Q_INVOKABLE void setSelectedCompId(const QString& id);
    Q_INVOKABLE bool exportKiCadSchematic(const QString& fileUrl);
    Q_INVOKABLE bool exportSchematicSvgFile(const QString& fileUrl);
    Q_INVOKABLE QVariantMap schematicSummaryMap() const;
    bool arduinoCoupled() const { return m_arduinoCoupled; }
    Q_INVOKABLE void setArduinoCoupled(bool coupled);
    QVariantMap arduinoStateMap() const;
    Q_INVOKABLE bool arduinoSelectSketch(const QString& sketchId);
    Q_INVOKABLE QVariantMap arduinoLoadSketch(const QString& code);
    Q_INVOKABLE QVariantMap arduinoLoadHex(const QString& hexText);
    Q_INVOKABLE void arduinoStep(double dtSec = 0.1);
    Q_INVOKABLE void arduinoReset();
    Q_INVOKABLE void arduinoSetSensors(double distanceCm, double ambientTempC, double lightLux, double potA0Volts = -1.0);
    const lab::mcu::ArduinoUno& arduino() const { return m_arduino; }
    lab::mcu::ArduinoUno& arduino() { return m_arduino; }
    Q_INVOKABLE bool moveComponentPin(const QString& id, bool isPinB, const QString& newEndpoint);
    Q_INVOKABLE bool disconnectComponentPin(const QString& id, bool isPinB);
    Q_INVOKABLE bool reconnectComponentPin(const QString& id, bool isPinB);
    Q_INVOKABLE bool upsertWire(const QString& id, const QString& a, const QString& b, int color = 0);
    Q_INVOKABLE bool exportSpiceNetlist(const QString& fileUrl);
    Q_INVOKABLE bool exportScopeCsv(const QString& fileUrl);
    Q_INVOKABLE bool exportScopePng(const QString& fileUrl);
    Q_INVOKABLE void toggleScopeFlag(const QString& flag);
    Q_INVOKABLE void setDmmMode(const QString& mode);
    Q_INVOKABLE void setDmmProbes(bool on);
    Q_INVOKABLE void toggleDmmFlag(const QString& flag);
    Q_INVOKABLE void selectHanChannel(int channel);
    Q_INVOKABLE void setGeneratorLoad(bool load50);
    Q_INVOKABLE QVariantList panelAreas() const;
    QString lastPanelHold() const { return m_lastPanelHold; }
    Q_INVOKABLE void beginPanelHold(const QString& control);
    Q_INVOKABLE void endPanelHold(bool cancelled);
    void sustainControl(const QString& control);
    void onPanelHold();
    Q_INVOKABLE void setGenWave(const QString& wave);
    Q_INVOKABLE void setGenParams(bool on, double freq, double vpp, double offset, bool load50);
    Q_INVOKABLE void setPsuParams(bool on, double voltage, double ilimit);
    Q_INVOKABLE void setPsuFull(bool on, int mode, double ch1V, double ch1I, double ch2V, double ch2I);

    // Registro 1-a-1 de controles físicos 3D (H03 / H04)
    QString lastControl() const { return m_lastPressedBtn; }
    Q_INVOKABLE QString activateControl(const QString& controlId, int deltaSteps = 0);
    Q_INVOKABLE QString controlHint(const QString& controlId) const;
    Q_INVOKABLE bool controlDepressed(const QString& controlId) const;
    Q_INVOKABLE double controlAngleDeg(const QString& controlId) const;

    // Interacción 3D con protoboard, inserción y cableado punto-a-punto (H06)
    Q_INVOKABLE QString nearestBreadboardEndpoint(double wx, double wy, double wz) const;
    Q_INVOKABLE QVariantMap endpointWorldPos(const QString& ep) const;
    Q_INVOKABLE void clearBoardHover() {
        if (!m_hoveredHole.isEmpty()) { m_hoveredHole.clear(); emit stateChanged(); }
    }
    Q_INVOKABLE void hoverBreadboardPoint(double wx, double wy, double wz);
    Q_INVOKABLE QString clickBreadboardPoint(double wx, double wy, double wz);
    Q_INVOKABLE bool addComponent(const QString& kind, const QString& a, const QString& b, double nominal);
    Q_INVOKABLE bool moveComponent(const QString& id, const QString& newA, const QString& newB);
    Q_INVOKABLE bool addWire(const QString& a, const QString& b, int color = 0);
    Q_INVOKABLE void removeComponent(const QString& id);
    Q_INVOKABLE void removeWire(const QString& id);

    Q_INVOKABLE bool saveJson(const QString& fileUrl);
    Q_INVOKABLE bool loadJson(const QString& fileUrl);
    Q_INVOKABLE void saveWindowShot(QObject* windowObj, const QString& path);
    Q_INVOKABLE int markSubtreePickable(QObject* root, const QString& ctrlId);
    Q_INVOKABLE int markChassisPickable(QObject* sceneRoot);

    LabScreenTextureData* scopeTexData() const { return m_scopeTex; }
    LabScreenTextureData* dmmTexData() const { return m_dmmTex; }
    LabScreenTextureData* hantekTexData() const { return m_hantekTex; }
    LabScreenTextureData* psuTexData() const { return m_psuTex; }

signals:
    void stateChanged();
    void meshesChanged();
    void schematicChanged();
    void tecLabChanged();
    void arduinoChanged();

private:
    void recompute(const QString& msg = {});
    void pushUndoSnapshot();
    void rebuildDynamicMeshes();
    QVector3D resolveEndpoint3D(const std::string& ep, QVector3D& outTangent) const;

    ValidatedAssets m_assets;
    bool m_hasAssets = false;
    lab::LabBenchState m_state;
    lab::LabBenchOutput m_output;
    lab::LabBenchOutput m_frozenScopeOut;
    bool m_hasFrozenScope = false;

    int m_tick = 1;
    bool m_dmmShift = false, m_dmmSecond = false, m_dmmHeld = false;
    lab::DmmReading m_holdValue;
    GdsMeasurements m_measures;
    void refreshScopePanel(const QString& message);
    bool m_mathMenu=false;
    int m_mathAdjust=0; // 0 no adjustment, 1 position, 2 unit per division
    bool m_triggerMenu = false, m_forceTrigger = false;
    PsuSetup m_psuSetup = PsuSetup::None;
    bool m_psuStartup = false, m_psuFour = true, m_psuChoice = false, m_psuBlinkOn = true;
    QTimer m_psuBlink;
    bool m_psuView = false, m_psuLock = false, m_psuPower = true, m_leftIn = false;
    int m_hanChannel = 1, m_hanDigit = 0;
    // Display unit is global; each channel keeps its own physical frequency.
    bool m_hanPeriod = false;
    double m_hanAngle = 0.;
    QString m_hanEntry, m_hanMenu, m_hanHelp;
    void resetPanelState();
    QString m_hanParam = "freq";
    QString m_activeTool = "inspect"; // inspect | wire | R_1M | R_10k | C_100u | D_1N4148 | probe_tip | probe_gnd | dmm_r | dmm_b
    QString m_pendingHoleA;
    QString m_movingCompId;
    QString m_hoveredHole;
    QString m_ledColor="#F13E36";
    QString m_liftId;
    int m_wireColor=-1;
    QString m_customCompKind = "R";
    double m_customCompValue = 1000.0;
    std::vector<lab::LabBenchState> m_undoStack;
    std::vector<lab::LabBenchState> m_redoStack;
    bool m_suppressUndo = false;
    bool m_hasPresetInit = false;
    QString m_lastPressedBtn;
    QString m_heldButton, m_lastPanelHold;
    QTimer m_holdTimer;
    QElapsedTimer m_heldSince;
    QString m_notice = "Listo: motor MNA+BE conectado";
    std::string m_savedProbeR = "H:4:6", m_savedProbeB = "H:4:11";
    QVariantList m_dynamicMeshes;
    QString m_genVariant = "Serie HDG3000B (sin confirmar)";
    QString m_selectedCompId;
    QString m_schematicSvgDataUri;
    bool m_schematicActive = false;
    QVariantMap m_lastTecEval;
    lab::mcu::ArduinoUno m_arduino;
    bool m_arduinoCoupled = false;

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
