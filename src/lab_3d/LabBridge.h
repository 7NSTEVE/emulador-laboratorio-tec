#pragma once
#include "lab_circuit.h"
#include "FirmwareBridgeClient.h"
#include "FirmwareBusManager.h"
#include "GdsMeasurements.h"
#include "GdmLevelPanel.h"
#include "GdmPeakPanel.h"
#include "GdmReferencePanel.h"
#include "GdmComparePanel.h"
#include "GdmMathPanel.h"
#include "GdmMenuPanel.h"
#include "GdsiiPanelExport.h"
#include "ManifestLoader.h"
#include "ScreenRenderer.h"
#include "instruments/gds1202b/GdsMenuModel.h"
#include "instruments/hdg3000b/HdgScpi.h"
#include "instruments/gdm8341/GdmScpi.h"
#include "electronics/lm3914.h"
#include "electronics/tec_labs_catalog.h"
#include "curriculum/tec_curriculum_catalog.h"
#include "curriculum/tec_resource_index.h"
#include "mcu/arduino_uno.h"
#include "mcu/riscv_cpu.h"
#include "schematics/kicad_exporter.h"
#include <QByteArray>
#include <QElapsedTimer>
#include <QTimer>
#include <QObject>
#include <QQuick3DTextureData>
#include <QQuickImageProvider>
#include <QString>
#include <QStringList>
#include <QSet>
#include <QVariantList>
#include <QVariantMap>
#include <array>
#include <memory>
#include <optional>

namespace lab::breadboard { class SchematicSession; }

namespace lab3d {

class LabBridge;
class LabScreenTextureData : public QQuick3DTextureData {
    Q_OBJECT
public:
    explicit LabScreenTextureData(QQuick3DObject* parent = nullptr) : QQuick3DTextureData(parent) {}
    void updateFromImage(const QImage& img, bool hasAlpha = false);
    void updateHantek(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const LabBridge& panel);
private:
    QByteArray m_hantekState;
    QByteArray m_hantekPixels; // implicitly shared; no second image allocation
    QSize m_hantekExtent;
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
    Q_PROPERTY(int screenAttn2 READ screenAttn2 NOTIFY stateChanged)
    Q_PROPERTY(int gdsActiveChannel READ gdsActiveChannel NOTIFY stateChanged)
    Q_PROPERTY(double vdiv1 READ vdiv1 NOTIFY stateChanged)
    Q_PROPERTY(double vdiv2 READ vdiv2 NOTIFY stateChanged)
    Q_PROPERTY(double sdiv READ sdiv NOTIFY stateChanged)
    Q_PROPERTY(double trigLevel READ trigLevel NOTIFY stateChanged)
    Q_PROPERTY(int trigSlope READ trigSlope NOTIFY stateChanged)
    Q_PROPERTY(int trigSource READ trigSource NOTIFY stateChanged)
    Q_PROPERTY(int trigCoupling READ trigCoupling NOTIFY stateChanged)
    Q_PROPERTY(int coupling1 READ coupling1 NOTIFY stateChanged)
    Q_PROPERTY(int coupling2 READ coupling2 NOTIFY stateChanged)
    Q_PROPERTY(bool measureDisplayAll READ measureDisplayAll NOTIFY stateChanged)
    Q_PROPERTY(bool measureStatsOn READ measureStatsOn NOTIFY stateChanged)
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
    Q_PROPERTY(bool transistorLevelIcs READ transistorLevelIcs NOTIFY stateChanged)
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
    Q_PROPERTY(QString scopeCursorSource READ scopeCursorSource NOTIFY stateChanged)
    Q_PROPERTY(double scopeCursorY1 READ scopeCursorY1 NOTIFY stateChanged)
    Q_PROPERTY(double scopeCursorY2 READ scopeCursorY2 NOTIFY stateChanged)
    Q_PROPERTY(bool scopeRun READ scopeRun NOTIFY stateChanged)
    Q_PROPERTY(bool scopeTriggered READ scopeTriggered NOTIFY stateChanged)
    Q_PROPERTY(bool ch1Connected READ ch1Connected NOTIFY stateChanged)
    Q_PROPERTY(double ch1Dc READ ch1Dc NOTIFY stateChanged)
    Q_PROPERTY(double ch1DisplayedDc READ ch1DisplayedDc NOTIFY stateChanged)
    Q_PROPERTY(double ch1Mean READ ch1Mean NOTIFY stateChanged)
    Q_PROPERTY(double ch1Vpp READ ch1Vpp NOTIFY stateChanged)
    Q_PROPERTY(double scopeSampleRateHz READ scopeSampleRateHz NOTIFY stateChanged)
    Q_PROPERTY(int scopeRecordLength READ scopeRecordLength NOTIFY stateChanged)
    Q_PROPERTY(bool scopeRef1Active READ scopeRef1Active NOTIFY stateChanged)
    Q_PROPERTY(bool scopeRef2Active READ scopeRef2Active NOTIFY stateChanged)
    Q_PROPERTY(QString scopeRefCompareSummary READ scopeRefCompareSummary NOTIFY stateChanged)
    Q_PROPERTY(QString scopeCh1Color READ scopeCh1Color NOTIFY stateChanged)
    Q_PROPERTY(QString scopeCh2Color READ scopeCh2Color NOTIFY stateChanged)
    Q_PROPERTY(QString scopeMathColor READ scopeMathColor NOTIFY stateChanged)
    Q_PROPERTY(double nodeMidVoltage READ nodeMidVoltage NOTIFY stateChanged)
    Q_PROPERTY(QString nodeMidLabel READ nodeMidLabel NOTIFY stateChanged)
    // DMM GDM-8341
    Q_PROPERTY(bool dmmPower READ dmmPower NOTIFY stateChanged)
    Q_PROPERTY(QString dmmMode READ dmmMode NOTIFY stateChanged)
    Q_PROPERTY(bool lowJack READ lowJack NOTIFY stateChanged)
    Q_PROPERTY(bool highJack READ highJack NOTIFY stateChanged)
    Q_PROPERTY(bool fuseOpen READ fuseOpen NOTIFY stateChanged)
    Q_PROPERTY(bool fuse12AOpen READ fuse12AOpen NOTIFY stateChanged)
    Q_PROPERTY(bool canReplaceFuse READ canReplaceFuse NOTIFY stateChanged)
    Q_PROPERTY(QString dmmRate READ dmmRate NOTIFY stateChanged)
    Q_PROPERTY(bool dmmMathActive READ dmmMathActive NOTIFY stateChanged)
    Q_PROPERTY(bool dmmMenuOpen READ dmmMenuOpen NOTIFY stateChanged)
    Q_PROPERTY(bool dmmTrigExt READ dmmTrigExt NOTIFY stateChanged)
    Q_PROPERTY(bool dmmHighInputZ READ dmmHighInputZ NOTIFY stateChanged)
    Q_PROPERTY(double dmmContThreshold READ dmmContThreshold NOTIFY stateChanged)
    Q_PROPERTY(int dmmVfdLight READ dmmVfdLight NOTIFY stateChanged)
    Q_PROPERTY(QString dmmLevelUnit READ dmmLevelUnit NOTIFY stateChanged)
    Q_PROPERTY(bool dmmCompareActive READ dmmCompareActive NOTIFY stateChanged)
    // A separate meter on the board, not the primary GDM's second display.
    Q_PROPERTY(bool dmm2Installed READ dmm2Installed NOTIFY stateChanged)
    Q_PROPERTY(bool dmm2Connected READ dmm2Connected NOTIFY stateChanged)
    Q_PROPERTY(bool dmm2FuseOpen READ dmm2FuseOpen NOTIFY stateChanged)
    Q_PROPERTY(bool canReplaceDmm2Fuse READ canReplaceDmm2Fuse NOTIFY stateChanged)
    Q_PROPERTY(QString dmm2Text READ dmm2Text NOTIFY stateChanged)
    Q_PROPERTY(QString dmm2ProbeR READ dmm2ProbeR NOTIFY stateChanged)
    Q_PROPERTY(QString dmm2ProbeB READ dmm2ProbeB NOTIFY stateChanged)
    Q_PROPERTY(bool dmmProbesDetached READ dmmProbesDetached NOTIFY stateChanged)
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
    Q_PROPERTY(QString hanModMode READ hanModMode NOTIFY stateChanged)
    Q_PROPERTY(bool hanSweepOn READ hanSweepOn NOTIFY stateChanged)
    Q_PROPERTY(bool hanBurstOn READ hanBurstOn NOTIFY stateChanged)
    Q_PROPERTY(bool hanCounterOn READ hanCounterOn NOTIFY stateChanged)
    Q_PROPERTY(bool hanCounterValid READ hanCounterValid NOTIFY stateChanged)
    Q_PROPERTY(double hanCounterHz READ hanCounterHz NOTIFY stateChanged)
    Q_PROPERTY(double hanCounterDutyPct READ hanCounterDutyPct NOTIFY stateChanged)
    Q_PROPERTY(bool hanSyncOut READ hanSyncOut NOTIFY stateChanged)
    Q_PROPERTY(double hanSymmetry READ hanSymmetry NOTIFY stateChanged)
    Q_PROPERTY(int hanHarmonicOrder READ hanHarmonicOrder NOTIFY stateChanged)
    Q_PROPERTY(QString hanArbPreset READ hanArbPreset NOTIFY stateChanged)
    Q_PROPERTY(QString hanBurstMode READ hanBurstMode NOTIFY stateChanged)
    Q_PROPERTY(QString hanTrigSource READ hanTrigSource NOTIFY stateChanged)
    Q_PROPERTY(double hanMaxFreqHz READ hanMaxFreqHz NOTIFY stateChanged)
    // PSU GW Instek GPE-2323 (H05 Dual Channel)
    Q_PROPERTY(int hanChannel READ hanChannel NOTIFY stateChanged)
    Q_PROPERTY(bool hanPower READ hanPower NOTIFY stateChanged)
    Q_PROPERTY(bool psuCh2PanelCC READ psuCh2PanelCC NOTIFY stateChanged)
    Q_PROPERTY(bool psuPower READ psuPower NOTIFY stateChanged)
    Q_PROPERTY(bool psuSettingUp READ psuSettingUp NOTIFY stateChanged)
    Q_PROPERTY(bool psuSetView READ psuSetView NOTIFY stateChanged)
    Q_PROPERTY(bool psuLocked READ psuLocked NOTIFY stateChanged)
    Q_PROPERTY(bool psuFineStep READ psuFineStep NOTIFY stateChanged)
    Q_PROPERTY(bool psuFourDigits READ psuFourDigits NOTIFY stateChanged)
    Q_PROPERTY(bool psuStartupOn READ psuStartupOn NOTIFY stateChanged)
    Q_PROPERTY(double psuRippleMv READ psuRippleMv NOTIFY stateChanged)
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
    Q_PROPERTY(QVariantMap caliper READ caliper NOTIFY stateChanged)
    Q_PROPERTY(QString pendingHoleA READ pendingHoleA NOTIFY stateChanged)
    Q_PROPERTY(QString tracedHole READ tracedHole NOTIFY stateChanged)
    Q_PROPERTY(QString hoveredHole READ hoveredHole NOTIFY stateChanged)
    Q_PROPERTY(QVariantList compsList READ compsList NOTIFY stateChanged)
    Q_PROPERTY(QVariantList wiresList READ wiresList NOTIFY stateChanged)
    Q_PROPERTY(QVariantList connectionTraces READ connectionTraces NOTIFY stateChanged)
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
    Q_PROPERTY(QVariantList schematicTargets READ schematicTargets NOTIFY schematicChanged)
    Q_PROPERTY(QVariantMap schematicSelection READ schematicSelection NOTIFY schematicChanged)
    Q_PROPERTY(QString schematicBenchRevision READ schematicBenchRevision NOTIFY stateChanged)
    Q_PROPERTY(QString selectedCompId READ selectedCompId WRITE setSelectedCompId NOTIFY schematicChanged)
    Q_PROPERTY(QVariantMap instanceFootprints READ instanceFootprints NOTIFY schematicChanged)
    Q_PROPERTY(bool arduinoCoupled READ arduinoCoupled WRITE setArduinoCoupled NOTIFY arduinoChanged)
    Q_PROPERTY(QVariantMap arduinoStateMap READ arduinoStateMap NOTIFY arduinoChanged)
    // Puente opt-in al firmware oficial GDS-1000B en QEMU nativo Windows (127.0.0.1)
    Q_PROPERTY(bool firmwareConnected READ firmwareConnected NOTIFY firmwareChanged)
    Q_PROPERTY(bool firmwareLive READ firmwareLive NOTIFY firmwareChanged)
    Q_PROPERTY(QString firmwareState READ firmwareState NOTIFY firmwareChanged)
    Q_PROPERTY(QString firmwareBadge READ firmwareBadge NOTIFY firmwareChanged)
    Q_PROPERTY(QString firmwareError READ firmwareError NOTIFY firmwareChanged)
    Q_PROPERTY(int firmwareFrames READ firmwareFrames NOTIFY firmwareChanged)
    Q_PROPERTY(double firmwareFps READ firmwareFps NOTIFY firmwareChanged)
    // Puente opt-in al firmware real NanoVNA-H4 v1.2.46 (STM32F303 Cortex-M4F, 480x320 win32-shm)
    Q_PROPERTY(bool vnaFirmwareConnected READ vnaFirmwareConnected NOTIFY vnaFirmwareChanged)
    Q_PROPERTY(bool vnaFirmwareLive READ vnaFirmwareLive NOTIFY vnaFirmwareChanged)
    Q_PROPERTY(QString vnaFirmwareState READ vnaFirmwareState NOTIFY vnaFirmwareChanged)
    Q_PROPERTY(QString vnaFirmwareBadge READ vnaFirmwareBadge NOTIFY vnaFirmwareChanged)
    Q_PROPERTY(QString vnaFirmwareError READ vnaFirmwareError NOTIFY vnaFirmwareChanged)
    Q_PROPERTY(int vnaFirmwareFrames READ vnaFirmwareFrames NOTIFY vnaFirmwareChanged)
    Q_PROPERTY(double vnaFirmwareFps READ vnaFirmwareFps NOTIFY vnaFirmwareChanged)
    Q_PROPERTY(int vnaFirmwareTick READ vnaFirmwareTick NOTIFY vnaFirmwareChanged)
    Q_PROPERTY(QString vnaFirmwareDut READ vnaFirmwareDut NOTIFY vnaFirmwareChanged)
    // Puente opt-in al firmware real tinySA Ultra (STM32F303 Cortex-M4F, 480x320 win32-shm)
    Q_PROPERTY(bool saFirmwareConnected READ saFirmwareConnected NOTIFY saFirmwareChanged)
    Q_PROPERTY(bool saFirmwareLive READ saFirmwareLive NOTIFY saFirmwareChanged)
    Q_PROPERTY(QString saFirmwareState READ saFirmwareState NOTIFY saFirmwareChanged)
    Q_PROPERTY(QString saFirmwareBadge READ saFirmwareBadge NOTIFY saFirmwareChanged)
    Q_PROPERTY(QString saFirmwareError READ saFirmwareError NOTIFY saFirmwareChanged)
    Q_PROPERTY(int saFirmwareFrames READ saFirmwareFrames NOTIFY saFirmwareChanged)
    Q_PROPERTY(double saFirmwareFps READ saFirmwareFps NOTIFY saFirmwareChanged)
    Q_PROPERTY(int saFirmwareTick READ saFirmwareTick NOTIFY saFirmwareChanged)
    // Núcleo nativo GDS-1202B (atlas 15 raíces + SCPI 142 campos + 36 mediciones + hardware frontal)
    Q_PROPERTY(bool gdsPower READ gdsPower NOTIFY stateChanged)
    Q_PROPERTY(bool gdsAtlasLoaded READ gdsAtlasLoaded CONSTANT)
    Q_PROPERTY(int gdsAtlasNodes READ gdsAtlasNodes CONSTANT)
    Q_PROPERTY(QString gdsActiveRoot READ gdsActiveRoot NOTIFY stateChanged)
    Q_PROPERTY(QString gdsActiveNode READ gdsActiveNode NOTIFY stateChanged)
    Q_PROPERTY(QString gdsLanguage READ gdsLanguage NOTIFY stateChanged)
    Q_PROPERTY(QString gdsPopup READ gdsPopup NOTIFY stateChanged)
    Q_PROPERTY(bool gdsProbeCompConnected READ gdsProbeCompConnected NOTIFY stateChanged)
    // Suite TEC (9 áreas, recursos RO, análisis AC/Control/Señales/EM/FV/ADS1115, RISC-V, HDL/VCD)
    // Señales perezosas: solo se evalúan cuando el panel correspondiente está abierto.
    Q_PROPERTY(QString activeAreaCode READ activeAreaCode NOTIFY curriculumChanged)
    Q_PROPERTY(QString activeCourseCode READ activeCourseCode NOTIFY curriculumChanged)
    Q_PROPERTY(QString activeResourceCourse READ activeResourceCourse NOTIFY curriculumChanged)
    Q_PROPERTY(QVariantList tecAreasModel READ tecAreasModel NOTIFY curriculumChanged)
    Q_PROPERTY(QVariantList tecResourceCourses READ tecResourceCourses NOTIFY curriculumChanged)
    Q_PROPERTY(QVariantList tecCurriculumPracticesModel READ tecCurriculumPracticesModel NOTIFY curriculumChanged)
    Q_PROPERTY(QVariantList tecResourcesModel READ tecResourcesModel NOTIFY curriculumChanged)
    Q_PROPERTY(QVariantMap tecDriveSummary READ tecDriveSummary NOTIFY curriculumChanged)
    Q_PROPERTY(QVariantList softwareCompatModel READ softwareCompatModel CONSTANT)
    Q_PROPERTY(QVariantMap lastImportReport READ lastImportReport NOTIFY curriculumChanged)
    Q_PROPERTY(QVariantMap acBodeMap READ acBodeMap NOTIFY analysisChanged)
    Q_PROPERTY(bool scopeBodeOverlay READ scopeBodeOverlay WRITE setScopeBodeOverlay NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap controlAnalysisMap READ controlAnalysisMap NOTIFY analysisChanged)
    Q_PROPERTY(QVariantList curricularPlantsModel READ curricularPlantsModel CONSTANT)
    Q_PROPERTY(QVariantMap signalsEmMap READ signalsEmMap NOTIFY analysisChanged)
    Q_PROPERTY(QVariantMap riscvStateMap READ riscvStateMap NOTIFY digitalChanged)
    Q_PROPERTY(QVariantMap hdlVcdMap READ hdlVcdMap NOTIFY digitalChanged)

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
    int screenAttn2() const { return m_state.scope.screenAttn2; }
    int gdsActiveChannel() const { return m_gdsActiveChannel; }
    double vdiv1() const { return m_state.scope.vdiv1; }
    double vdiv2() const { return m_state.scope.vdiv2; }
    double sdiv() const { return m_state.scope.sdiv; }
    double trigLevel() const { return m_state.scope.trigLevel; }
    int trigSlope() const { return m_state.scope.trigSlope; }
    int trigSource() const { return m_state.scope.trigSource; }
    int trigCoupling() const { return m_state.scope.trigCoupling; }
    int coupling1() const { return m_state.scope.coupling1; }
    int coupling2() const { return m_state.scope.coupling2; }
    bool measureDisplayAll() const { return m_measures.displayAll; }
    bool measureStatsOn() const { return m_measures.statisticsOn; }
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
    QString scopeCursorSource() const { return QString::fromStdString(m_state.scope.cursorSource); }
    double scopeCursorY1() const { return m_state.scope.cy1Div; }
    double scopeCursorY2() const { return m_state.scope.cy2Div; }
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

    bool dmmPower() const { return m_dmmPower; }
    QString dmmMode() const { return QString::fromStdString(m_state.dmm.mode); }
    bool lowJack() const { return m_state.dmm.lowJack; }
    bool highJack() const { return m_state.dmm.highJack; }
    bool fuseOpen() const { return m_state.dmm.fuseOpen; }
    bool fuse12AOpen() const { return m_state.dmm.fuse12AOpen; }
    bool canReplaceFuse() const { return lab::canReplaceVirtualFuse(m_state); }
    QString dmmRate() const { return QString(QChar(m_state.dmm.detRate)); }
    bool dmmMathActive() const { return m_math.active() || m_math.selecting() || m_math.editing(); }
    bool dmmMenuOpen() const { return m_dmmMenu.open(); }
    bool dmmTrigExt() const { return m_state.dmm.trigExt; }
    bool dmmHighInputZ() const { return m_state.dmm.highInputZ; }
    double dmmContThreshold() const { return m_state.dmm.contThresholdOhms; }
    int dmmVfdLight() const { return m_state.dmm.vfdLight; }
    QString dmmLevelUnit() const { return m_level.active() ? QString::fromStdString(m_level.primary().unit) : QString(); }
    bool dmmCompareActive() const { return m_compare.active() || m_compare.editing(); }
    const lab::GdmMathPanel& dmmMath() const { return m_math; }
    const lab::GdmMenuPanel& dmmMenu() const { return m_dmmMenu; }
    bool dmmTrigFrozen() const { return m_dmmTrigFrozen; }
    bool dmm2Installed() const { return m_state.dmm2.installed; }
    bool dmm2Connected() const { return m_output.dmm2Connected; }
    bool dmm2FuseOpen() const { return m_state.dmm2.fuseOpen; }
    bool canReplaceDmm2Fuse() const { return dmm2Installed() && lab::canReplaceDmm2Fuse(m_state); }
    QString dmm2Text() const;
    QString dmm2ProbeR() const { return QString::fromStdString(m_state.dmm2.probeR); }
    QString dmm2ProbeB() const { return QString::fromStdString(m_state.dmm2.probeB); }
    bool dmmProbesDetached() const { return lab::dmmProbesDetached(m_state); }
    bool jackMismatch() const { return m_output.jackMismatch; }
    bool capOpen() const;
    QString faultSummary() const;
    QString ledColor() const {return m_ledColor;}
    int wireColor() const {return m_wireColor;}
    Q_INVOKABLE void chooseLed(const QString& color);
    Q_INVOKABLE void chooseWire(int color);
    Q_INVOKABLE void setWirePaletteColor(int color);
    Q_INVOKABLE bool repairFuse();
    Q_INVOKABLE void repairCap();
    Q_INVOKABLE void turnCap();
    Q_INVOKABLE void toggleDie(const QString& die);
    bool dmmProbes() const { return !m_state.dmm.probeR.empty() && !m_state.dmm.probeB.empty(); }
    bool dmmHold() const { return m_state.dmm.hold; }
    bool dmmRel() const { return m_state.dmm.rel; }
    bool dmmMinMaxActive() const { return m_state.dmm.minMaxActive; }
    double dmmDbmRef() const { return m_level.active() ? double(m_level.ohms()) : m_state.dmm.dbmRefOhms; }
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
    const GdmLevelPanel& dmmLevel() const { return m_level; }
    const lab::GdmPeakPanel& dmmPeak() const { return m_peak; }
    const lab::GdmReferencePanel& dmmReference() const { return m_reference; }
    const lab::GdmComparePanel& dmmCompare() const { return m_compare; }
    const lab::DmmReading& displayedReading() const {
        if (m_compare.editing() && lab::gdmRecordSample(m_output.dmmMain,m_output.dmmConnected))
            return m_compare.editor().draft();
        if (m_math.editing()) return m_math.draft();
        if (m_reference.editing() || m_reference.showing())
            return m_reference.display(m_output.dmmMain,m_output.dmmConnected);
        if (m_level.active()) return m_level.primary();
        if (m_state.dmm.minMaxActive) return m_peak.display(m_output.dmmMain,m_output.dmmConnected);
        const lab::DmmReading& base = m_dmmTrigFrozen ? m_dmmTrigSnapshot
                                    : (m_dmmHeld ? m_holdValue : m_output.dmmMain);
        if (m_math.selecting() || m_math.active()) {
            m_mathDispCache = m_math.apply(m_state.dmm, base, m_output.dmmConnected);
            return m_mathDispCache;
        }
        return base;
    }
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
    QString hanModMode() const { return QString::fromStdString(generator().modMode); }
    bool hanSweepOn() const { return generator().sweepOn; }
    bool hanBurstOn() const { return generator().burstOn; }
    bool hanCounterOn() const { return m_state.genCounterOn; }
    bool hanCounterValid() const { return m_output.genCounterValid; }
    double hanCounterHz() const { return m_output.genCounterHz; }
    double hanCounterDutyPct() const { return m_output.genCounterDutyPct; }
    bool hanSyncOut() const { return generator().syncOut; }
    double hanSymmetry() const { return generator().rampSymmetry; }
    int hanHarmonicOrder() const { return generator().harmonicOrder; }
    QString hanArbPreset() const { return QString::fromStdString(generator().arbPreset); }
    QString hanBurstMode() const { return QString::fromStdString(generator().burstMode); }
    QString hanTrigSource() const { return QString::fromStdString(generator().trigSource); }
    int hanStoreSlot() const { return m_hanStoreSlot; }
    bool hanTrigFlash() const { return m_hanTrigFlash; }
    double hanMaxFreqHz() const;
    bool psuFineStep() const { return m_psuFineStep; }
    double psuRippleMv() const { return m_state.psu.rippleVrms * 1000.0; }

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
    QVariantMap caliper() const;
    QString pendingHoleA() const { return m_pendingHoleA; }
    QString tracedHole() const { return m_tracedHole; }
    QString hoveredHole() const { return m_hoveredHole; }
    Q_INVOKABLE QString holeLabel(const QString& key) const {
        return QString::fromStdString(lab::endpointLabel(key.toStdString()));
    }

    QVariantList compsList() const;
    QVariantList wiresList() const;
    QVariantList connectionTraces() const;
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
    // Legacy three-argument calls leave empty fields unchanged. An explicit
    // empty replacement opens that contact without disconnecting its BNC.
    Q_INVOKABLE void setScopeEndpoints(int channel, const QString& tip, const QString& gnd,
                                       bool writeTip = false, bool writeGround = false);
    Q_INVOKABLE void releaseScopeContact();
    Q_INVOKABLE void setDmmEndpoints(const QString& probeR, const QString& probeB);
    Q_INVOKABLE void setDmmManualFullScale(double fullScale);
    Q_INVOKABLE void setDmmDbmRef(double ohms);
    Q_INVOKABLE void toggleDmmMinMax();
    Q_INVOKABLE bool setGenFullParams(bool on, const QString& wave, double freq, double vpp,
                                      double offset, double phaseDeg, double duty, bool load50);
    Q_INVOKABLE void setGenVariant(const QString& variant);
    Q_INVOKABLE void setPsuChannelEnable(int channel, bool on);
    Q_INVOKABLE void setSolverBackend(const QString& backend);
    Q_INVOKABLE void setWireColor(int color) { chooseWire(color); }
    Q_INVOKABLE void clearBreadboard();
    Q_INVOKABLE void clearBreadboardKeepLab();
    Q_INVOKABLE bool undo();
    Q_INVOKABLE bool redo();
    Q_INVOKABLE bool upsertComponent(const QString& id, const QString& kind, const QString& a, const QString& b,
                                     double nominal, double tolPct = 0.0, double esr = 0.2, double potPos = 0.5,
                                     const QString& tag = {}, const QString& c = {}, const QString& d = {},
                                     const QString& e = {}, double ratedPowerW = 0.25, double ratingA = 1.0,
                                     double param2 = 0.0, const QString& subtype = {}, double ratingV = -1.0);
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
    QVariantList schematicTargets() const { return m_schematicTargets; }
    QVariantMap schematicSelection() const;
    // Live edits address a single physical instance. Empty result = accepted;
    // otherwise no mutation and the error belongs next to the field.
    Q_INVOKABLE QString editSchematicNominal(const QString& id, const QString& revision, const QString& text);
    Q_INVOKABLE QString editSchematicLedOnCurrent(const QString& id, const QString& revision, const QString& text);
    Q_INVOKABLE QString editSchematicLedRatedPower(const QString& id, const QString& revision, const QString& text);
    Q_INVOKABLE QString toggleSchematicContact(const QString& id, const QString& revision, bool pinB);
    Q_INVOKABLE QString traceSchematicContact(const QString& id, const QString& revision, bool pinB);
    Q_INVOKABLE QVariantMap scopeInterval(int channel, double startS, double endS) const;
    Q_INVOKABLE QVariantMap resistiveOperatingPoint() const;
    Q_INVOKABLE QVariantMap schematicPinAtTracedContact() const;
    Q_INVOKABLE QString selectTracedSchematicPin(const QString& revision, const QString& origin);
    QString schematicBenchRevision() const { return QString::number(m_schematicRevision); }
    Q_INVOKABLE QVariantMap schematicDraftFromBench() const;
    Q_INVOKABLE void supplyProjectDrawing(const QString& drawing, bool detached);
    Q_INVOKABLE QVariantMap previewSchematicBuild(const QVariantMap& doc);
    Q_INVOKABLE QVariantMap applySchematicBuild(const QVariantMap& doc, const QString& previewToken);
    Q_INVOKABLE void setSchematicPanelActive(bool active);
    QString selectedCompId() const { return m_selectedCompId; }
    Q_INVOKABLE void setSelectedCompId(const QString& id);
    QVariantMap instanceFootprints() const { return m_instanceFootprints; }
    Q_INVOKABLE QVariantMap supportedKiCadFootprintsMap() const;
    Q_INVOKABLE QStringList kicadFootprintsForKind(const QString& kind) const;
    Q_INVOKABLE bool setInstanceFootprint(const QString& compId, const QString& footprint);
    Q_INVOKABLE bool exportKiCadSchematic(const QString& fileUrl);
    Q_INVOKABLE bool exportKiCadSchematicWithFootprints(const QString& fileUrl, const QVariantMap& footprints);
    Q_INVOKABLE bool exportKiCadPcb(const QString& fileUrl, const QVariantMap& footprints = {}, int layers = 2);
    Q_INVOKABLE QVariantMap pcbDesignSource() const;
    Q_INVOKABLE QVariantMap inspectPcbDesign(const QVariantMap& design) const;
    Q_INVOKABLE bool savePcbDesign(const QString& fileUrl, const QVariantMap& design);
    Q_INVOKABLE QVariantMap loadPcbDesign(const QString& fileUrl) const;
    Q_INVOKABLE QVariantMap pcbImpedanceSummary(int copperLayers = 6, double traceWidthMm = 0.25, double diffSpacingMm = 0.18) const;
    Q_INVOKABLE QVariantMap pcbDesignFromDrawing(const QVariantMap& drawing) const;
    Q_INVOKABLE bool exportSchematicSvgFile(const QString& fileUrl);
    Q_INVOKABLE QVariantMap schematicSummaryMap() const;
    bool arduinoCoupled() const { return m_arduinoCoupled; }
    Q_INVOKABLE void setArduinoCoupled(bool coupled);
    QVariantMap arduinoStateMap() const;
    Q_INVOKABLE bool arduinoSelectSketch(const QString& sketchId);
    Q_INVOKABLE QVariantMap arduinoLoadSketch(const QString& code);
    Q_INVOKABLE QVariantMap arduinoLoadHex(const QString& hexText);
    Q_INVOKABLE QVariantMap arduinoLoadHexFile(const QString& fileUrl);
    Q_INVOKABLE QVariantMap workshopProgramHex(const QString& intelHex) const;
    Q_INVOKABLE bool workshopVerifyHex(const QString& intelHex, const QString& flash) const;
    Q_INVOKABLE QString workshopSampleHex() const;
    // Generalized 3D arbitrary bench component fault injection & repair (data/catalog/fault_taxonomy_v4.json)
    Q_INVOKABLE QVariantList componentFaultCatalog(const QString& compId = {}) const;
    Q_INVOKABLE QVariantMap injectBenchComponentFault(const QString& compId, const QString& faultMode);
    Q_INVOKABLE QVariantMap diagnoseBenchComponentFault(const QString& compId, const QString& tool) const;
    Q_INVOKABLE QVariantMap repairBenchComponentFault(const QString& compId, const QString& repairAction = {});
    Q_INVOKABLE QVariantList reworkToolsCatalog() const;
    Q_INVOKABLE QVariantMap applyReworkTool(const QString& compId, const QString& toolId);
    Q_INVOKABLE QVariantList benchFaultedComponents() const;
    Q_PROPERTY(bool benchReworkEsdConnected READ benchReworkEsdConnected NOTIFY stateChanged)
    bool benchReworkEsdConnected() const;
    Q_INVOKABLE void setBenchReworkEsdConnected(bool attached);
    Q_INVOKABLE void arduinoStep(double dtSec = 0.1);
    Q_INVOKABLE QVariantMap arduinoStepInstruction();
    Q_INVOKABLE QVariantMap arduinoDebugState() const;
    Q_INVOKABLE QVariantMap arduinoToggleBreakpoint(int pcWord);
    Q_INVOKABLE QVariantMap arduinoClearBreakpoints();
    Q_INVOKABLE void arduinoClearSerial();
    Q_INVOKABLE void arduinoCancelStep();
    Q_INVOKABLE void arduinoReset();
    Q_INVOKABLE void arduinoSetSensors(double distanceCm, double ambientTempC, double lightLux, double potA0Volts = -1.0);
    Q_INVOKABLE void arduinoSendUartRx(const QString& text);
    Q_INVOKABLE void arduinoConfigureHardware(double arefVolts = 5.0, int lcdI2cAddr = 0x27);
    const lab::mcu::ArduinoUno& arduino() const { return m_arduino; }
    lab::mcu::ArduinoUno& arduino() { return m_arduino; }
    Q_INVOKABLE bool moveComponentPin(const QString& id, bool isPinB, const QString& newEndpoint);
    Q_INVOKABLE bool disconnectComponentPin(const QString& id, bool isPinB);
    Q_INVOKABLE bool reconnectComponentPin(const QString& id, bool isPinB);
    Q_INVOKABLE bool upsertWire(const QString& id, const QString& a, const QString& b, int color = 0);
    Q_INVOKABLE bool exportSpiceNetlist(const QString& fileUrl);
    Q_INVOKABLE bool exportScopeCsv(const QString& fileUrl);
    Q_INVOKABLE bool exportScopePng(const QString& fileUrl);
    struct ScopeRefTrace {
        bool valid = false;
        bool visible = false;
        int sourceChannel = 2;
        QString label;
        double dt = 0.0;
        double vdiv = 2.0;
        double offsetDiv = 0.0;
        double sdiv = 0.001;
        double mean = 0.0;
        double rms = 0.0;
        double vpp = 0.0;
        double vmin = 0.0;
        double vmax = 0.0;
        std::vector<double> samples;
    };
    const ScopeRefTrace& scopeRef(int slot) const {
        const int idx = std::clamp(slot - 1, 0, 3);
        return m_scopeRefs[static_cast<std::size_t>(idx)];
    }
    bool scopeRef1Active() const { return m_scopeRefs[0].valid && m_scopeRefs[0].visible; }
    bool scopeRef2Active() const { return m_scopeRefs[1].valid && m_scopeRefs[1].visible; }
    bool scopeRef3Active() const { return m_scopeRefs[2].valid && m_scopeRefs[2].visible; }
    bool scopeRef4Active() const { return m_scopeRefs[3].valid && m_scopeRefs[3].visible; }
    QString scopeRefCompareSummary() const;
    Q_INVOKABLE int scopeRefDefaultChannel() const;
    Q_INVOKABLE QVariantMap saveScopeReference(int slot = 1, int sourceChannel = 2, const QString& label = {});
    Q_INVOKABLE bool setScopeReferenceVisible(int slot, bool visible);
    Q_INVOKABLE void clearScopeReference(int slot = 0);
    Q_INVOKABLE QVariantMap compareScopeReference(int slot = 1, int liveChannel = 2) const;
    Q_INVOKABLE void toggleScopeFlag(const QString& flag);
    Q_INVOKABLE void scopeSetTraceColor(int channel, const QString& hexColor);
    QString scopeCh1Color() const { return QString::fromStdString(m_state.scope.ch1ColorHex); }
    QString scopeCh2Color() const { return QString::fromStdString(m_state.scope.ch2ColorHex); }
    QString scopeMathColor() const { return QString::fromStdString(m_state.scope.mathColorHex); }
    Q_INVOKABLE void setScopeCursorY(const QString& source, double y1, double y2);
    Q_INVOKABLE void setDmmMode(const QString& mode);
    Q_INVOKABLE void setDmmProbes(bool on);
    Q_INVOKABLE void setDmmHold(bool on);
    Q_INVOKABLE void toggleDmmLevel(bool relativeDb);
    Q_INVOKABLE void cycleDmmRate();
    Q_INVOKABLE void selectDmmJack(const QString& jack);
    Q_INVOKABLE void toggleDmmPower();
    Q_INVOKABLE void toggleDmmMenu();
    Q_INVOKABLE void triggerDmmNow();
    Q_INVOKABLE void toggleDmmMath();
    Q_INVOKABLE void toggleDmmComp();
    Q_INVOKABLE void togglePsuPower();
    Q_INVOKABLE void togglePsuSetView();
    Q_INVOKABLE void togglePsuLock();
    Q_INVOKABLE void togglePsuFineStep();
    Q_INVOKABLE void setPsuFourDigits(bool four);
    Q_INVOKABLE void setPsuStartupOn(bool on);
    Q_INVOKABLE void setPsuRippleMv(double mv);
    Q_INVOKABLE QString activateControlFine(const QString& controlId, int deltaSteps, bool fine);
    Q_INVOKABLE void setGdsActiveChannel(int ch);
    Q_INVOKABLE void setHanModMode(const QString& mode);
    Q_INVOKABLE void setHanSweepOn(bool on, bool logSweep = false);
    Q_INVOKABLE void setHanBurstOn(bool on, const QString& burstMode = QStringLiteral("TRIG"));
    Q_INVOKABLE void triggerHanManual();
    Q_INVOKABLE void toggleHanCounter();
    Q_INVOKABLE void copyHanChannel();
    Q_INVOKABLE void setHanSyncOut(bool on);
    Q_INVOKABLE void setHanRampSymmetry(double sym);
    Q_INVOKABLE void setHanPulseEdges(double leadS, double trailS);
    Q_INVOKABLE void setHanArbPreset(const QString& preset);
    Q_INVOKABLE void setHanHarmonic(int order, const QString& type, double ampRatio, double phaseDeg);
    Q_INVOKABLE void storeHanSlot(int slot);
    Q_INVOKABLE void recallHanSlot(int slot);
    Q_INVOKABLE QVariantMap firmwareVmTouch(const QString& profileId, int x, int y);
    Q_INVOKABLE bool setDmm2Installed(bool on);
    Q_INVOKABLE bool detachDmm2Probes();
    Q_INVOKABLE bool replaceDmm2FuseNow();
    Q_INVOKABLE QString aimDmm2(const QVector3D& surface, bool place);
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
    Q_INVOKABLE bool setGenParams(bool on, double freq, double vpp, double offset, bool load50);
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
    Q_INVOKABLE QVariantMap breadboardContact(const QString& endpoint) const;
    Q_INVOKABLE QVariantMap breadboardNetAt(const QString& endpoint) const;
    Q_INVOKABLE QVariantMap mountedInventory() const;
    Q_INVOKABLE bool exportMountedInventoryCsv(const QString& fileUrl, const QString& token);
    Q_INVOKABLE QVariantList liftedBreadboardContacts() const;
    Q_INVOKABLE QVariantMap compareBreadboardDrawing(const QVariantMap& doc) const;
    Q_INVOKABLE QVariantMap endpointWorldPos(const QString& ep) const;
    Q_INVOKABLE QVariantMap componentWorldPos(const QString& compId) const;
    Q_INVOKABLE QString benchStateJson() const;
    Q_INVOKABLE bool restoreBenchStateJson(const QString& json, const QString& notice = {});
    Q_INVOKABLE void clearBoardHover() {
        if (!m_hoveredHole.isEmpty()) { m_hoveredHole.clear(); emit stateChanged(); }
    }
    Q_INVOKABLE void hoverBreadboardPoint(double wx, double wy, double wz);
    Q_INVOKABLE QString clickBreadboardPoint(double wx, double wy, double wz);
    Q_INVOKABLE QString aimScope(const QVector3D& eye, const QVector3D& surface, bool place);
    Q_INVOKABLE QString aimDmm(const QVector3D& eye, const QVector3D& surface, bool place);
    Q_INVOKABLE bool addComponent(const QString& kind, const QString& a, const QString& b, double nominal);
    Q_INVOKABLE bool moveComponent(const QString& id, const QString& newA, const QString& newB);
    Q_INVOKABLE bool addWire(const QString& a, const QString& b, int color = 0);
    Q_INVOKABLE void removeComponent(const QString& id);
    Q_INVOKABLE void removeWire(const QString& id);

    Q_INVOKABLE bool saveJson(const QString& fileUrl);
    Q_INVOKABLE bool loadJson(const QString& fileUrl);
    Q_INVOKABLE void saveWindowShot(QObject* windowObj, const QString& path);
    Q_INVOKABLE int markSubtreePickable(QObject* root, const QString& ctrlId);
    Q_INVOKABLE QObject* bindHanLamp(QObject* loader, int channel, QObject* lamp);
    Q_INVOKABLE int markChassisPickable(QObject* sceneRoot);

    LabScreenTextureData* scopeTexData() const { return m_scopeTex; }
    LabScreenTextureData* dmmTexData() const { return m_dmmTex; }
    LabScreenTextureData* hantekTexData() const { return m_hantekTex; }
    LabScreenTextureData* psuTexData() const { return m_psuTex; }
    LabScreenTextureData* vnaTexData() const { return m_vnaTex; }
    LabScreenTextureData* saTexData() const { return m_saTex; }
    FirmwareBusManager* firmwareBus() const { return m_fwBus; }

    // Puente opt-in a firmware real GDS-1000B (QEMU externo sobre loopback 127.0.0.1)
    FirmwareBridgeClient* firmwareClient() const { return m_firmware; }
    bool firmwareConnected() const { return m_firmware && m_firmware->isConnected(); }
    bool firmwareLive() const { return m_firmware && m_firmware->hasLiveFrame(); }
    QString firmwareState() const { return m_firmware ? m_firmware->stateText() : QStringLiteral("off"); }
    QString firmwareBadge() const { return m_firmware ? m_firmware->badgeText() : QString(); }
    QString firmwareError() const { return m_firmware ? m_firmware->lastError() : QString(); }
    int firmwareFrames() const { return m_firmware ? m_firmware->framesReceived() : 0; }
    double firmwareFps() const { return m_firmware ? m_firmware->fps() : 0.0; }
    QImage currentScopeImage() const;

    Q_INVOKABLE bool startFirmwareVm(int preferredPort = 18430);
    Q_INVOKABLE bool connectFirmwareBridge(const QString& host, int port);
    Q_INVOKABLE void stopFirmwareVm(bool stopRemoteDaemon = true);
    Q_INVOKABLE bool sendFirmwareButton(const QString& controlName);
    Q_INVOKABLE bool sendFirmwareKnob(const QString& controlName, int deltaSteps);
    Q_INVOKABLE bool sendFirmwareKnobPush(const QString& controlName);
    Q_INVOKABLE QVariantMap executeNativeScpi(const QString& command);
    Q_INVOKABLE QVariantMap executeFirmwareScpi(const QString& command);
    Q_INVOKABLE QVariantMap gdsMenuStateMap() const;
    Q_INVOKABLE QVariantMap verifyGdsAtlasEdges() const;
    Q_INVOKABLE void setGdsLanguage(const QString& lang);

    // Puente opt-in a firmware real NanoVNA-H4 v1.2.46 (QEMU Cortex-M4F sobre loopback 127.0.0.1)
    InstrumentFirmwareClient* vnaFirmwareClient() const { return m_vnaFirmware; }
    bool vnaFirmwareConnected() const { return m_vnaFirmware && m_vnaFirmware->isConnected(); }
    bool vnaFirmwareLive() const { return m_vnaFirmware && m_vnaFirmware->hasLiveFrame(); }
    QString vnaFirmwareState() const { return m_vnaFirmware ? m_vnaFirmware->stateText() : QStringLiteral("off"); }
    QString vnaFirmwareBadge() const { return m_vnaFirmware ? m_vnaFirmware->badgeText() : QString(); }
    QString vnaFirmwareError() const { return m_vnaFirmware ? m_vnaFirmware->lastError() : QString(); }
    int vnaFirmwareFrames() const { return m_vnaFirmware ? m_vnaFirmware->framesReceived() : 0; }
    double vnaFirmwareFps() const { return m_vnaFirmware ? m_vnaFirmware->fps() : 0.0; }
    int vnaFirmwareTick() const { return m_vnaTick; }
    QString vnaFirmwareDut() const { return m_vnaDut; }
    QImage currentVnaImage() const;

    Q_INVOKABLE bool startVnaFirmwareVm(int preferredPort = 18431);
    Q_INVOKABLE bool connectVnaFirmwareBridge(const QString& host, int port);
    Q_INVOKABLE void stopVnaFirmwareVm(bool stopRemoteDaemon = true);
    Q_INVOKABLE bool sendVnaDut(const QString& spec);
    Q_INVOKABLE bool sendVnaPress(const QString& controlName);
    Q_INVOKABLE QVariantMap executeVnaShell(const QString& command, int timeoutMs = 8000);
    Q_INVOKABLE QVariantMap vnaFirmwareStatusMap() const;
    Q_INVOKABLE QString bindVnaDutFromBench();
    Q_INVOKABLE QVariantMap calculateVnaPassive50(const QString& port1, const QString& port2,
                                               const QString& common, double startHz, double stopHz) const;
    Q_INVOKABLE QVariantMap pushBenchVnaTableToFirmware(const QString& port1, const QString& port2,
                                                        const QString& common, double startHz, double stopHz);

    // Puente opt-in a firmware real tinySA Ultra (STM32F303, 480x320 win32-shm) y Bus Unificado Multi-Instrumento
    bool saFirmwareConnected() const;
    bool saFirmwareLive() const;
    QString saFirmwareState() const;
    QString saFirmwareBadge() const;
    QString saFirmwareError() const;
    int saFirmwareFrames() const;
    double saFirmwareFps() const;
    int saFirmwareTick() const { return m_saTick; }
    QImage currentSaImage() const;
    Q_INVOKABLE bool startSaFirmwareVm(int preferredPort = 18435);
    Q_INVOKABLE void stopSaFirmwareVm(bool stopRemoteDaemon = true);
    Q_INVOKABLE QVariantMap sendSaSpectrumFromBench();
    Q_INVOKABLE QVariantMap executeSaShell(const QString& command, int timeoutMs = 8000);

    Q_INVOKABLE QVariantList firmwareProfilesList() const;
    Q_INVOKABLE QVariantMap firmwareVmStart(const QString& profileId, int port = 0);
    Q_INVOKABLE QVariantMap firmwareVmStop(const QString& profileId, bool stopRemoteDaemon = true);
    Q_INVOKABLE QVariantMap firmwareVmStatus(const QString& profileId = {}) const;
    Q_INVOKABLE QVariantMap firmwareVmControl(const QString& profileId, const QString& controlName, int deltaSteps = 0, bool push = false);
    Q_INVOKABLE QVariantMap firmwareVmCommand(const QString& profileId, const QString& command, int timeoutMs = 12000);
    Q_INVOKABLE QVariantMap firmwareVmStimulus(const QString& profileId, const QVariantMap& stimulus);

    // Intérpretes SCPI nativos completos Hantek HDG3000B y GW Instek GDM-8341
    Q_INVOKABLE QVariantMap executeHdgScpi(const QString& command);
    Q_INVOKABLE QVariantMap executeGdmScpi(const QString& command);

    const gds1202b::GdsMenuModel& gdsMenuModel() const { return m_gdsModel; }
    bool gdsPower() const { return m_gdsPower; }
    bool gdsAtlasLoaded() const { return m_gdsModel.isAtlasLoaded(); }
    int gdsAtlasNodes() const { return static_cast<int>(m_gdsModel.nodeCount()); }
    bool gdsAtlasOverlayActive() const { return m_gdsAtlasOverlay; }
    QString gdsActiveRoot() const { return QString::fromStdString(m_gdsModel.currentRoot()); }
    QString gdsActiveNode() const { return QString::fromStdString(m_gdsModel.currentNodeId()); }
    QString gdsLanguage() const { return QString::fromStdString(m_gdsModel.language()); }
    QString gdsPopup() const { return m_gdsPopup; }
    bool gdsProbeCompConnected() const { return m_gdsProbeCompConnected; }
    bool gdsExtTrigConnected() const { return m_gdsExtTrigConnected; }
    bool gdsUsbHostConnected() const { return m_gdsUsbHostConnected; }

    // Suite TEC 9 áreas + Importadores + Análisis + Digital/MCU (Fase 6)
    QString activeAreaCode() const { return m_activeAreaCode; }
    QString activeCourseCode() const { return m_activeCourseCode; }
    QString activeResourceCourse() const { return m_activeResourceCourse; }
    QVariantList tecAreasModel() const;
    QVariantList tecResourceCourses() const;
    QVariantList tecCurriculumPracticesModel() const;
    QVariantList tecResourcesModel() const;
    QVariantMap tecDriveSummary() const;
    QVariantList softwareCompatModel() const;
    QVariantMap lastImportReport() const { return m_lastImportReport; }
    QVariantMap acBodeMap() const { return m_acBodeMap; }
    const lab::AcSweepResult& lastAcSweep() const { return m_lastAcSweep; }
    bool scopeBodeOverlay() const { return m_scopeBodeOverlay; }
    Q_INVOKABLE void setScopeBodeOverlay(bool on);
    QVariantMap controlAnalysisMap() const { return m_controlAnalysisMap; }
    QVariantList curricularPlantsModel() const;
    QVariantMap signalsEmMap() const { return m_signalsEmMap; }
    QVariantMap riscvStateMap() const { return m_riscvStateMap; }
    QVariantMap hdlVcdMap() const { return m_hdlVcdMap; }

    Q_INVOKABLE void ensureCurriculumIndexLoaded();
    Q_INVOKABLE void selectTecArea(const QString& areaCode);
    Q_INVOKABLE void selectTecCourse(const QString& courseCode);
    Q_INVOKABLE void selectTecResourceCourse(const QString& course);
    Q_INVOKABLE void rescanTecDrive();
    Q_INVOKABLE void setResourceSearchQuery(const QString& query, const QString& extFilter = {});
    Q_INVOKABLE QVariantMap queryTecResourcesMap(const QString& areaCode, const QString& ext, const QString& query,
                                                int maxResults = 150, const QString& courseCode = {});
    Q_INVOKABLE QVariantMap importTecFile(const QString& filePathOrUrl);
    Q_INVOKABLE bool openLocalDocument(const QString& filePath);

    Q_INVOKABLE QVariantMap runBenchAcSweep(double fStartHz = 10.0, double fStopHz = 1e6,
                                            int pointsPerDecade = 20, bool useNgspice = false);
    Q_INVOKABLE QVariantMap runBenchAcSweepAt(double fStartHz, double fStopHz, int pointsPerDecade,
                                              bool useNgspice, const QString& target);
    Q_INVOKABLE QVariantMap runControlAnalysis(const QString& plantOrNum, const QString& denStr = {},
                                               const QString& mode = "step",
                                               double kp = 0.0, double ki = 0.0, double kd = 0.0,
                                               double tEnd = 10.0, double ts = 0.0);
    Q_INVOKABLE QVariantMap runSlxSimulation(const QString& filePathOrUrl, const QVariantMap& workspaceOverride = {});
    Q_INVOKABLE QVariantMap runMatlabScript(const QString& codeOrPath, bool enableSympy = false);
    Q_INVOKABLE QVariantMap runSignalsAnalysis(const QString& mode, double p1 = 0.0, double p2 = 0.0, double p3 = 0.0);
    Q_INVOKABLE QVariantMap runEmSmithAnalysis(double z0 = 50.0, double rLoad = 100.0, double xLoad = 50.0,
                                               double lengthM = 0.25, double freqHz = 300e6,
                                               double vf = 1.0, double alphaNpM = 0.0, bool solveStub = true);
    Q_INVOKABLE QVariantMap runEmSmithSweep(double z0, double rLoad, double xLoad, double lengthM,
                                            double firstHz, double lastHz, int pointCount);
    Q_INVOKABLE QVariantMap runPlaneWaveAnalysis(double freqHz = 1e9, double er1 = 1.0, double er2 = 4.0,
                                                 double sigma2 = 0.0, double incidenceDeg = 30.0);
    Q_INVOKABLE QVariantMap runPvSweep(double irradianceWm2 = 1000.0, double tempC = 25.0);
    Q_INVOKABLE QVariantMap runAds1115Ppg(double targetBpm = 72.0, double hum60HzV = 0.06, double sps = 250.0);
    Q_INVOKABLE QVariantMap inspectGgbFile(const QString& filePathOrUrl);
    Q_INVOKABLE QVariantMap inspectStlFile(const QString& filePathOrUrl);

    Q_INVOKABLE QVariantMap riscvLoadProgram(const QString& asmCodeOrPreset);
    Q_INVOKABLE QVariantMap riscvStep();
    Q_INVOKABLE QVariantMap riscvRun(int maxSteps = 50000);
    Q_INVOKABLE QVariantMap riscvReset();
    Q_INVOKABLE QVariantMap riscvAddBreakpoint(const QString& pcOrLabel);
    Q_INVOKABLE QVariantMap riscvRemoveBreakpoint(quint32 pc);
    Q_INVOKABLE QVariantMap riscvClearBreakpoints();
    Q_INVOKABLE QVariantMap verilogSimulate(const QString& sourceOrPresetOrPath);
    Q_INVOKABLE QVariantMap vcdInspectFile(const QString& filePathOrUrl);

    // Plan v3: Representación Intermedia Universal sin pérdida + Matriz L1–L9 + GGB dinámico + Touchstone
    Q_INVOKABLE QVariantMap inspectUniversalProject(const QString& filePathOrUrl);
    Q_INVOKABLE QVariantMap roundTripUniversalProject(const QString& filePathOrUrl,
                                                      const QString& editElementId = {},
                                                      double editValue = 0.0);
    Q_INVOKABLE QVariantMap interoperabilityMatrixMap() const;
    Q_INVOKABLE QVariantMap evaluateGeoGebraDynamic(const QString& filePathOrUrl,
                                                    const QVariantMap& sliderOverrides = {});
    Q_INVOKABLE QVariantMap analyzeTouchstoneFile(const QString& filePathOrUrl);

    // Plan v4: Catálogo Maestro Versionado (Plan 809), Sintetizador E3-E192, EM 2D, Electromecánico, Potencia, Fallas
    Q_INVOKABLE QVariantMap v4CatalogSummary() const;
    Q_INVOKABLE QStringList v4PackageOptions(const QString& familyId) const;
    Q_INVOKABLE QVariantMap v4PackagePreview(const QString& familyId, int index);
    Q_INVOKABLE QVariantMap v4CatalogSearch(const QString& query = {}, const QString& labId = {},
                                            const QString& courseCode = {}, const QString& status = {}) const;
    Q_INVOKABLE QVariantMap v4Plan809Traceability() const;
    Q_INVOKABLE QVariantMap v4SynthesizePassive(const QString& kind, double requestedValue,
                                                const QString& eSeries = "E24", double tolPct = 1.0,
                                                double ratedPowerW = 0.25, double appliedVoltageV = 0.0) const;
    Q_INVOKABLE QVariantMap v4SolveEm2d(const QString& mode, double p1 = 10.0, double p2 = 4.4,
                                        double rhoCm3 = 0.0) const;
    Q_INVOKABLE QVariantMap v4SolveThreePhase(const QString& connection, double vLineRmsV,
                                              double raOhm, double xaOhm, double rbOhm, double xbOhm,
                                              double rcOhm, double xcOhm) const;
    Q_INVOKABLE QVariantMap v4SimulateMotor(double vaV = 12.0, double loadTorqueNm = 0.05, bool lockedRotor = false) const;
    Q_INVOKABLE QVariantMap v4SimulatePowerConverter(const QString& topology = "buck", double vinV = 24.0,
                                                     double duty = 0.5, double rLoadOhms = 10.0) const;
    Q_INVOKABLE QVariantMap v4SimulateFaultRepair(const QString& faultId, const QVariant& actions = {}) const;
    Q_INVOKABLE QVariantMap v4ExpandIcTransistors(const QString& icId) const;
    Q_INVOKABLE QVariantMap v4SolveEm3d(const QString& mode = "fdtd", double er = 1.0) const;
    Q_INVOKABLE QVariantMap v4RunPlc(const QString& scenarioOrStCode = "motor_starter",
                                     int numScans = 0, double cycleTimeMs = 0.0) const;
    Q_INVOKABLE QVariantMap v4SimulateVlsiTcad(bool wetOx = true, double oxTempC = 1000.0,
                                               double oxTimeMin = 60.0, double wavelengthNm = 193.0,
                                               double na = 1.35) const;
    Q_INVOKABLE QVariantMap v4GenerateGdsii(const QString& cellName = "CMOS_INV_X1") const;
    Q_INVOKABLE QVariantMap v4AnalyzePanelGdsii(const QString& cellName);
    Q_INVOKABLE QVariantMap v4SavePanelGdsii(const QString& revision, const QString& format, const QUrl& selectedFile) const;
    Q_INVOKABLE QVariantMap v4SimulateRfIc(const QString& kind = "pll", const QVariant& p1 = {}, const QVariant& p2 = {}) const;
    Q_INVOKABLE QVariantMap v4GenerateParametricCad(const QString& mode = "enclosure",
                                                    const QString& material = "ABS",
                                                    double widthMm = 100.0, double depthMm = 70.0,
                                                    double heightMm = 35.0, int finCount = 10,
                                                    double powerW = 15.0) const;
    Q_INVOKABLE QVariantMap armCortexMRunDemo(int nMax = 10) const;
    Q_INVOKABLE QVariantMap simulateMemoryHierarchyPreset(const QString& pattern = "sequential") const;
    Q_INVOKABLE QVariantMap v4SimulateSensor(const QString& kind = "hx711", double p1 = 100.0,
                                             double p2 = 25.0, const QString& payload = {}) const;
    Q_INVOKABLE QVariantMap v4SolveRobot6Dof(bool solveIk = true, double txMm = 260.0,
                                             double tyMm = 90.0, double tzMm = 240.0) const;
    Q_INVOKABLE QVariantMap v4SimulateDisplay(const QString& kind = "ws2812b", double p1 = 0.0, double p2 = 0.0) const;
    Q_INVOKABLE QVariantMap v4SimulateVirtualInstrument(const QString& kind = "nanovna",
                                                        double p1 = 1.0, double p2 = 50.0, double p3 = 0.0) const;
    Q_INVOKABLE QVariantMap v4SimulateAdvancedDevice(const QString& kind = "sic_mosfet",
                                                     double p1 = 15.0, double p2 = 10.0) const;
    Q_INVOKABLE QVariantMap v4RunMonteCarloTolerance(const QString& topology = "divider",
                                                     double nom1 = 10000.0, double tolPct1 = 5.0,
                                                     double nom2 = 10000.0, double tolPct2 = 5.0,
                                                     int trials = 2000) const;
    Q_INVOKABLE QVariantMap v4AnalyzePassiveScale(const QString& kind = "capacitor",
                                                  double valueSI = 1e-6, double freqHz = 10000.0,
                                                  double currentA = 0.5, double tempC = 25.0) const;
    // Preserve the four arities exposed to QML. Omitted parameters use model defaults.
    Q_INVOKABLE QVariantMap v4SimulateSubsystem(const QString& domain, const QString& model) const;
    Q_INVOKABLE QVariantMap v4SimulateSubsystem(const QString& domain, const QString& model,
                                                double p1) const;
    Q_INVOKABLE QVariantMap v4SimulateSubsystem(const QString& domain, const QString& model,
                                                double p1, double p2) const;
    Q_INVOKABLE QVariantMap v4SimulateSubsystem(const QString& domain, const QString& model,
                                                double p1, double p2, double p3) const;
    Q_INVOKABLE QVariantMap v4RunMcuMultiArch(const QString& arch, int param = 10) const;
    Q_INVOKABLE QVariantMap v4RunVhdlFpga(const QString& mode, double p1 = 0.0, double p2 = 0.0,
                                          const QString& payload = {}) const;
    Q_INVOKABLE QVariantMap v4FpgaSynthPnr(const QString& verilogOrPreset = "counter",
                                           const QString& family = "ice40",
                                           const QString& topModule = "top") const;
    Q_INVOKABLE QVariantMap v4ScadaBusRun(const QString& scenario = "tank_motor_hmi",
                                          double setpoint = 75.0, int scans = 16) const;
    Q_INVOKABLE QVariantMap v4EmFemAdaptive(const QString& geometry = "curved_coax",
                                            int polyOrder = 2, int maxLevels = 3,
                                            double er = 2.25, const QString& stepPath = {}) const;
    Q_INVOKABLE QVariantMap v4QuantumTcadRun(const QString& node = "3nm",
                                             const QString& architecture = "gaafet",
                                             double gateLengthNm = 12.0, double vddV = 0.70) const;
    Q_INVOKABLE QVariantMap v3ExportMs14(const QString& filePathOrUrl) const;
    Q_INVOKABLE QVariantMap v3ExportPdsprj(const QString& filePathOrUrl) const;
    Q_INVOKABLE QVariantMap v3RepairStl(const QString& inPathOrUrl, const QString& outPathOrUrl) const;
    Q_INVOKABLE QVariantMap runKiCadPcbDrc(const QString& pcbPathOrUrl) const;
    Q_INVOKABLE QVariantMap v3InspectHdf5Datasets(const QString& filePathOrUrl) const;
    Q_INVOKABLE QVariantMap exportPcbGerberDrill(const QString& dirUrl, const QVariantMap& design);
    Q_INVOKABLE QVariantMap importKicadSchProject(const QString& filePathOrUrl) const;
    Q_INVOKABLE QVariantMap verifyExportedKicadSch(const QString& filePathOrUrl) const;
    Q_INVOKABLE QVariantMap exportF3dToStep(const QString& f3dPathOrUrl, const QString& outStepPathOrUrl) const;
    Q_INVOKABLE QVariantMap exportF3dToMesh(const QString& f3dPathOrUrl, const QString& outMeshPathOrUrl) const;
    // Herramientas interactivas Flujo 147 (N01/N03, L12, L13/N08, R02/R08, R09)
    Q_INVOKABLE QVariantMap runRawNgspiceDeck(const QString& netlistText) const;
    Q_INVOKABLE QVariantMap runParametricSweep(const QString& compId, double startVal, double stopVal, int steps = 7) const;
    Q_INVOKABLE QVariantMap evalWaveformExpr(const QString& expr) const;
    Q_INVOKABLE QVariantMap inspectTwoPortTouchstone(const QString& filePathOrUrl) const;
    Q_INVOKABLE QVariantMap calcMicrostripInteractive(double widthMm, double heightMm, double er = 4.4,
                                                      double thicknessMm = 0.035, double freqGhz = 1.0) const;
    Q_INVOKABLE bool setTransistorLevelIcs(bool enabled);
    Q_INVOKABLE bool transistorLevelIcs() const { return m_state.transistorLevelIcs; }
    // Pending 3D Lab Setups & UX utilities (Panel Pot, LM3914 Bar/Dot, Proyecto 1 Battery, Gray Counter, Profiling, Lab Report)
    Q_INVOKABLE bool setPotPosition(const QString& compId, double pos);
    Q_INVOKABLE bool setLm3914BarMode(const QString& compId, bool barMode);
    Q_INVOKABLE bool toggleProyecto1Battery(bool useBattery, double volts = 5.0);
    Q_INVOKABLE QVariantMap grayCounterStep();
    Q_INVOKABLE QVariantMap grayCounterReset();
    Q_INVOKABLE QVariantMap grayCounterState() const;
    Q_INVOKABLE QVariantMap recomputeTimings() const;
    Q_INVOKABLE bool exportLabReport(const QString& filePathOrUrl);

signals:
    void stateChanged();
    void meshesChanged();
    void schematicChanged();
    void projectDrawingRequested();
    void projectDrawingRestored(const QString& drawing, bool detached, bool replace);
    void tecLabChanged();
    void arduinoChanged();
    void firmwareChanged();
    void vnaFirmwareChanged();
    void saFirmwareChanged();
    void curriculumChanged();
    void analysisChanged();
    void digitalChanged();

private:
    GdsiiPanelExport m_panelGdsii;
    void recompute(const QString& msg = {});
    void syncScopeToFirmware(bool force = false);
    struct Drawing {
        QString json;
        bool detached = false;
    };
    // A direct touch has an identity and a surface, not a second board hole.
    // The electrical solver and the existing project format keep the node endpoint.
    struct DmmTouch {
        enum class Leg { A, B, C, D };
        std::string part, a, b;
        Leg leg = Leg::A;
        QVector3D point, normal;
        // An in-place package replacement may reuse both the ID and the holes.
        std::string kind, subtype;
        std::string c, d;
        bool kelvin() const { return leg==Leg::C || leg==Leg::D; }
        const std::string& endpoint() const {
            return leg==Leg::D ? d : leg==Leg::C ? c : leg==Leg::B ? b : a;
        }
        QString label() const {
            return QString::fromStdString(part)+(leg==Leg::D ? ".D" : leg==Leg::C ? ".C" : leg==Leg::B ? ".B" : ".A");
        }
    };
    struct ScopeContacts {
        DmmTouch tip, ground;
        QVector3D farJaw;
    };
    struct KelvinSurface {
        QVector3D base, up, across, around;
    };
    struct KelvinContacts {
        DmmTouch red, black;
        std::array<DmmTouch,2> scopeTips;
    };
    std::optional<KelvinSurface> kelvinSurface(const lab::BenchComp& part,DmmTouch::Leg leg) const;
    QString encodeKelvinContacts(std::string& json) const;
    QString decodeKelvinContacts(const QByteArray& bytes,lab::LabBenchState& bench,
                                  KelvinContacts& contacts,QStringList& detached) const;
    struct UndoEntry {
        lab::LabBenchState bench;
        QVariantMap footprints;
        std::optional<Drawing> drawing; // only project loads switch the local editor
        DmmTouch redTouch;
        DmmTouch blackTouch;
        std::array<ScopeContacts, 2> scopeContacts{};
    };
    Drawing m_projectDrawing;
    bool m_requestingDrawing = false;
    bool collectProjectDrawing();
    QString encodeProjectDrawing(std::string& json) const;
    QString decodeProjectDrawing(const QByteArray& bytes, const lab::LabBenchState& bench,
                                 Drawing& drawing, QVariantMap& footprints) const;
    void pushUndoSnapshot(bool includeDrawing = false);
    bool applyHistory(std::vector<UndoEntry>& from, std::vector<UndoEntry>& to, const QString& label);
    bool hasBoardFaults() const;
    void rebuildDynamicMeshes();
    QVector3D resolveEndpoint3D(const std::string& ep, QVector3D& outTangent) const;

    ValidatedAssets m_assets;
    bool m_hasAssets = false;
    lab::LabBenchState m_state;
    lab::LabBenchOutput m_output;
    lab::LabBenchOutput m_frozenScopeOut;
    bool m_hasFrozenScope = false;
    std::array<ScopeRefTrace, 4> m_scopeRefs{};
    bool m_skipNextFwScaleSync = false;

    int m_tick = 1;
    GdmLevelPanel m_level;
    lab::GdmPeakPanel m_peak;
    lab::GdmReferencePanel m_reference;
    lab::GdmComparePanel m_compare;
    lab::GdmMathPanel m_math;
    lab::GdmMenuPanel m_dmmMenu;
    bool m_dmmPower = true;
    bool m_dmmTrigFrozen = false;
    lab::DmmReading m_dmmTrigSnapshot;
    mutable lab::DmmReading m_mathDispCache;
    bool m_dmmShift = false, m_dmmSecond = false, m_dmmHeld = false;
    lab::DmmReading m_holdValue;
    GdsMeasurements m_measures;
    int m_gdsActiveChannel = 1;
    bool m_psuFineStep = false;
    int m_hanStoreSlot = 1;
    bool m_hanTrigFlash = false;
    std::array<lab::GenState, 10> m_hanSavedCh1{};
    std::array<lab::GenState, 10> m_hanSavedCh2{};
    std::array<bool, 10> m_hanSavedValid{};
    QTimer m_zoomPlayTimer;
    int m_hardcopySeq = 0;
    void refreshScopePanel(const QString& message);
    void refreshScopeCursors(const QString& message);
    void refreshDmmPanel(const QString& message);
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
    void pruneInstanceFootprints();
    QString m_hanParam = "freq";
    QString m_activeTool = "inspect"; // inspect | wire | R_1M | R_10k | C_100u | D_1N4148 | probe_tip | probe_gnd | dmm_r | dmm_b
    QString m_caliperA, m_caliperB; // Transient sighting marks, never circuit terminals.
    QString editBreadboardWireBend(const QString& endpoint);
    QString m_bendWireId;
    QString m_pendingHoleA;
    QString m_tracedHole;
    QString m_movingCompId;
    QString m_hoveredHole;
    QString m_ledColor="#F13E36";
    QString m_liftId;
    int m_wireColor=-1;
    QString m_customCompKind = "R";
    double m_customCompValue = 1000.0;
    std::vector<UndoEntry> m_undoStack;
    std::vector<UndoEntry> m_redoStack;
    bool m_suppressUndo = false;
    bool m_hasPresetInit = false;
    QString m_lastPressedBtn;
    QString m_heldButton, m_lastPanelHold;
    QTimer m_holdTimer;
    QElapsedTimer m_heldSince;
    QString m_notice = "Listo: motor MNA+BE conectado";
    std::string m_savedProbeR = "H:4:6", m_savedProbeB = "H:4:11";
    struct DmmTarget {
        enum class Surface { Usual, KelvinShank, KelvinCover };
        DmmTouch touch; // empty part: insulating body
        QVector3D start, end;
        float radius;
        qsizetype mesh = -1; // current indexed mesh; a negative value denotes a cylinder
        Surface surface = Surface::Usual; // Kelvin: DMM and passive scope tip, never the ground clip
    };
    std::vector<DmmTarget> m_dmmTargets;
    DmmTouch m_redTouch, m_blackTouch;
    std::array<ScopeContacts,2> m_scopeContacts{};
    bool scopeToolSelected() const;
    QString aimInstrument(const QVector3D& eye, const QVector3D& surface, bool place, bool scope);
    void placeScopeContact(const QString& ep, const QString& destination, const DmmTouch& hit,
                           const QVector3D& farJaw);
    QVariantList m_dynamicMeshes;
    QSet<QString> m_generatedLeads;
    QString m_genVariant = "Serie HDG3000B (sin confirmar)";
    QString m_selectedCompId;
    QVariantMap m_instanceFootprints;
    QString m_schematicSvgDataUri;
    QVariantList m_schematicTargets;
    void refreshSchematicDiagram();
    bool occupiedBreadboardSocket(const std::string& endpoint) const;
    bool dmm2ToolSelected() const;
    bool dmm2SeatBlocked(const std::string& ep) const;
    lab::BenchComp* editableSchematicPart(const QString& id, const QString& revision);
    quint64 m_schematicRevision = 0;
    QString m_reworkEsdRevision; // session-only; invalidated by any new bench revision
    std::shared_ptr<lab::breadboard::SchematicSession> m_schematicSession;
    QVariantMap processSchematicBuild(const QVariantMap& doc, const QString& token, bool apply);
    bool m_schematicActive = false;
    QVariantMap m_lastTecEval;
    lab::mcu::ArduinoUno m_arduino;
    bool m_arduinoCoupled = false;
    QTimer m_avrSliceTimer;
    std::uint64_t m_avrStepTarget = 0;
    void clearAvrStep();
    void advanceAvrSlice(bool first);

    LabScreenTextureData* m_scopeTex = nullptr;
    LabScreenTextureData* m_dmmTex = nullptr;
    LabScreenTextureData* m_hantekTex = nullptr;
    LabScreenTextureData* m_psuTex = nullptr;
    LabScreenTextureData* m_vnaTex = nullptr;
    LabScreenTextureData* m_saTex = nullptr;

    FirmwareBusManager* m_fwBus = nullptr;
    FirmwareBridgeClient* m_firmware = nullptr;
    InstrumentFirmwareClient* m_vnaFirmware = nullptr;
    int m_vnaTick = 0;
    int m_saTick = 0;
    QString m_vnaDut = QStringLiteral("load50");
    gds1202b::GdsMenuModel m_gdsModel;
    std::unique_ptr<lab::hdg3000b::HdgScpi> m_hdgScpi;
    std::unique_ptr<lab::gdm8341::GdmScpi> m_gdmScpi;
    bool m_gdsPower = true;
    bool m_gdsAtlasOverlay = false;
    bool m_gdsProbeCompConnected = false;
    bool m_gdsExtTrigConnected = false;
    bool m_gdsUsbHostConnected = true;
    QString m_gdsPopup;
    bool m_syncingFromScpi = false;
    mutable std::vector<double> m_probeCompBuf;
    QByteArray m_lastFwScreenCh1;
    QByteArray m_lastFwScreenCh2;
    double m_lastFwFreqCh1 = -1.0;
    double m_lastFwFreqCh2 = -1.0;
    double m_lastFwVdiv1 = -1.0;
    double m_lastFwVdiv2 = -1.0;
    double m_lastFwSdiv = -1.0;
    bool m_lastFwCh2On = false;

    // Estado perezoso de Suite TEC (9 áreas + análisis + digital/MCU)
    lab::curriculum::TecResourceIndex m_resourceIndex;
    bool m_resourceIndexLoaded = false;
    QString m_activeAreaCode = "01";
    QString m_activeCourseCode = "EL-2110";
    QString m_activeResourceCourse = "ALL";
    QString m_resourceSearchQuery;
    QString m_resourceExtFilter;
    QVariantMap m_lastImportReport;
    lab::AcSweepResult m_lastAcSweep;
    QVariantMap m_acBodeMap;
    bool m_scopeBodeOverlay = false;
    QVariantMap m_controlAnalysisMap;
    QVariantMap m_signalsEmMap;
    lab::mcu::RiscvCpu m_riscv;
    QString m_lastRiscvSource;
    QVariantMap m_riscvStateMap;
    QVariantMap m_hdlVcdMap;
    bool m_grayCounterActive = false;
    int m_grayStep = 0;
    double m_lastSolveMs = 0.0;
    double m_lastScreensMs = 0.0;
    double m_lastMeshesMs = 0.0;
    double m_lastRecomputeMs = 0.0;
    void refreshHantekScreen();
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
