#pragma once
#include "lab_circuit.h"
#include <QImage>

namespace lab3d {

class LabBridge;
struct BreadboardFrame;
QImage paintBenchShadows();
QImage paintGeneratorLegends();
QImage paintBoardLegend(const BreadboardFrame& board);
QImage paintScopeScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const LabBridge* panel = nullptr);
QImage paintDmmScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const LabBridge* panel = nullptr);
QImage paintHantekScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const QString& selected, const LabBridge* panel = nullptr);
QImage paintPsuScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out, const LabBridge* panel = nullptr);

} // namespace lab3d
