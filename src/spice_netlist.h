#pragma once
// spice_netlist — traductor determinista del modelo canónico (Element / LabBenchState)
// a netlist SPICE estándar (.cir) compatible con ngspice-47, ngspice-46 (KiCad) y LTspice.
#include "engine.h"
#include "lab_circuit.h"
#include <string>
#include <vector>

namespace lab {

// Normaliza nombres de nodos al convenio SPICE (minúsculas, sin ':', "0" -> "0").
std::string spiceSanitizeNode(const std::string& node);

// Normaliza identificadores de elemento SPICE (prefijo + alfanumérico en minúsculas).
std::string spiceSanitizeId(const std::string& id);

// Genera una netlist SPICE completa para un vector de elementos canónicos.
// Si forDcOp es true incluye .op; si tEnd > 0 && steps > 0 incluye .tran con uic.
std::string buildSpiceNetlist(const std::vector<Element>& elements,
                              double tEnd,
                              int steps,
                              bool forDcOp,
                              const std::string& title = "Emulador Laboratorio TEC EL-2110");

// Exporta una netlist SPICE legible y portable del estado completo de la mesa
// (protoboard, cables, instrumentos como cargas reales y análisis .op/.tran).
std::string exportBenchSpiceNetlist(const LabBenchState& st);

} // namespace lab
