#pragma once
// spice_netlist — traductor determinista del modelo canónico (Element / LabBenchState)
// a netlist SPICE estándar (.cir) compatible con ngspice-47, ngspice-46 (KiCad) y LTspice.
#include "engine.h"
#include "lab_circuit.h"
#include <iosfwd>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace lab {

// Codificación inyectiva compartida por el deck, las sondas y ngspice.
// Solo el nodo de referencia (y los bornes internos opcionales vacíos) es "0".
std::string spiceSanitizeNode(const std::string& node);

// Mapa de transporte reversible, no una orden de conexión. Los comentarios
// no afectan al simulador. En el IR se conserva la grafía si no hay colisión.
inline constexpr std::string_view spiceNodeCard = "* TEC-NODE-1 ";
std::map<std::string, std::string> spiceNodeNames(const std::vector<Element>& elements,
                                                   std::ostream& deck, bool preserveCase);

// Normaliza identificadores de elemento SPICE (prefijo + alfanumérico en minúsculas).
std::string spiceSanitizeId(const std::string& id);

// Genera una netlist SPICE completa para un vector de elementos canónicos.
// Si forDcOp es true incluye .op; si tEnd > 0 && steps > 0 incluye .tran con uic.
std::string buildSpiceNetlist(const std::vector<Element>& elements,
                              double tEnd,
                              int steps,
                              bool forDcOp,
                              const std::string& title = "Emulador Laboratorio de Electronica");

// Genera una netlist SPICE completa para barrido en frecuencia AC (.ac dec ...).
std::string buildSpiceAcNetlist(const std::vector<Element>& elements,
                                const std::string& inputSourceId,
                                double fStartHz,
                                double fStopHz,
                                int pointsPerDecade,
                                const std::string& title = "Emulador Laboratorio AC Bode");

// Exporta una netlist SPICE legible y portable del estado completo de la mesa
// (protoboard, cables, instrumentos como cargas reales y análisis .op/.tran).
std::string exportBenchSpiceNetlist(const LabBenchState& st);

} // namespace lab
