#pragma once
#include "lab_circuit.h"
#include <QImage>
#include <QQuick3DGeometry>

namespace lab3d {

class LabBridge;
struct BreadboardFrame;

// One lazy batch for a close-up of the board. No allocation of mesh buffers
// on the light path; parented to this object for the lifetime of the engine.
class BoardRecesses final : public QObject {
    Q_OBJECT
public:
    explicit BoardRecesses(const BreadboardFrame& frame) : m_frame(frame) {}
    Q_INVOKABLE QQuick3DGeometry* geometry();
    const QQuick3DGeometry* loadedGeometry() const { return m_mesh; }
private:
    const BreadboardFrame& m_frame;
    QQuick3DGeometry* m_mesh = nullptr;
};
QImage paintBenchShadows();
QImage paintBoardCarrier();
QImage paintBenchFloorContact();
QImage paintWorkshopWall();
QImage paintGeneratorLegends();
QImage paintBoardLegend(const BreadboardFrame& board);
QImage paintScopeScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const LabBridge* panel = nullptr);
QImage paintDmmScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const LabBridge* panel = nullptr);
QImage paintHantekScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const QString& selected, const LabBridge* panel = nullptr);
QImage paintPsuScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const LabBridge* panel = nullptr);

} // namespace lab3d
