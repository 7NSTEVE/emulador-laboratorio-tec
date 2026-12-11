#pragma once
#include "lab_circuit.h"
#include <QImage>

namespace lab3d {

QImage paintScopeScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out);
QImage paintDmmScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out);
QImage paintHantekScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out);
QImage paintPsuScreen(const lab::LabBenchState& st, const lab::LabBenchOutput& out);

} // namespace lab3d
