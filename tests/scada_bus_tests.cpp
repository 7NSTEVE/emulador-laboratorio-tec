#include "control/scada_bus.h"

#include <cmath>
#include <iostream>
#include <string>

namespace {
int g_pass = 0;
int g_fail = 0;
void check(bool cond, const std::string& label, const std::string& detail = {}) {
    if (cond) {
        ++g_pass;
        std::cout << "[PASS] " << label << (detail.empty() ? "" : " | " + detail) << "\n";
    } else {
        ++g_fail;
        std::cerr << "[FAIL] " << label << (detail.empty() ? "" : " | " + detail) << "\n";
    }
}
} // namespace

int main() {
    using namespace lab::control;

    // 1. Exact Modbus RTU CRC-16 test vector (slave=1, FC03, addr=0, qty=2 -> 0x0BC4)
    {
        const std::vector<std::uint8_t> pdu = {0x03, 0x00, 0x00, 0x00, 0x02};
        const auto frame = encodeModbusRtuFrame(1, pdu);
        check(frame.size() == 8 && frame[6] == 0xC4 && frame[7] == 0x0B,
              "Modbus RTU CRC-16 (poly 0xA001) matches reference vector 0x0BC4",
              frame.size() == 8 ? "crc=" + std::to_string(frame[6]) + "," + std::to_string(frame[7])
                                : "size=" + std::to_string(frame.size()));
    }

    // 2. Full closed-loop PLC + Modbus TCP + Modbus RTU + MQTT 3.1.1 + OPC-UA
    {
        const auto r = runScadaClosedLoopDemo("tank_motor_hmi", 75.0);
        const auto js = scadaClosedLoopResultToJson(r);
        check(r.ok && r.modbusTcpOk && r.modbusRtuOk && r.mqttOk && r.opcUaOk,
              "Closed-loop PLC <-> Modbus TCP/RTU <-> MQTT 3.1.1 <-> OPC-UA passes",
              "level=" + std::to_string(r.tankLevel) + " scans=" + std::to_string(r.plcScans));
        check(r.tankLevel >= 75.0 && !r.alarmActive && r.mqttDelivered.size() == 3 && r.opcUaEvents.size() == 1 &&
              r.opcUaEvents.front().nodeId == "ns=2;s=PLC.LEVEL" &&
              r.opcUaEvents.front().oldValue == 20.0 && r.opcUaEvents.front().newValue == 75.0 &&
              js.find("\"schema\":\"lab.scada-bus/1\"") != std::string::npos,
              "Tank reaches 75.0 setpoint with 3 MQTT tags and OPC-UA change event");
        check(r.modbusRtuBadCrcRejected && r.modbusIllegalAddrRejected,
              "Negative tests: corrupted RTU CRC-16 and illegal Modbus address rejected");
    }

    // An already-satisfied setpoint needs no level-change event.
    {
        const auto steady = runScadaClosedLoopDemo("tank_motor_hmi", 20.0);
        check(steady.ok && steady.opcUaOk && steady.plcScans == 16 &&
              steady.tankLevel == 20.0 && std::abs(steady.motorCurrentA - .2) < 1.e-9 &&
              !steady.alarmActive && steady.opcUaEvents.empty(),
              "Equilibrium setpoint=20 reads normally with no LEVEL snapshot change",
              steady.error);
    }

    // 3. Alarm scenario (setpoint=95 -> level > 90 -> ALARM=1)
    {
        const auto rHi = runScadaClosedLoopDemo("high_level_alarm", 95.0);
        check(rHi.ok && rHi.plcScans == 16 && rHi.tankLevel == 95.0 &&
              std::abs(rHi.motorCurrentA - .2) < 1.e-9 && rHi.alarmActive,
              "High setpoint=95 reaches 95 at 320 ms simulated, motor idle and ALARM=1",
              "level=" + std::to_string(rHi.tankLevel));
        const auto shortRun = runScadaClosedLoopDemo("high_level_alarm", 95.0, 12);
        check(shortRun.ok && shortRun.plcScans == 12 && shortRun.tankLevel == 80.0 &&
              std::abs(shortRun.motorCurrentA - 4.2) < 1.e-9 && !shortRun.alarmActive,
              "Same setpoint at 240 ms simulated: level 80, motor pumping, ALARM=0");
    }

    // 4. Out-of-scope addresses must be rejected before any socket I/O.
    {
        MqttLoopbackClient cli;
        std::string err;
        MqttLoopbackBroker broker;
        check(!broker.start("0.0.0.0", 0, &err) && !broker.isRunning() &&
              err == "MQTT simulado solo permite 127.0.0.1",
              "MQTT broker rejects wildcard bind before I/O");
        err.clear();
        check(!cli.connectTo("192.0.2.1", 1, "bad_cli", 250, &err) &&
              err == "MQTT simulado solo permite 127.0.0.1",
              "MQTT client rejects non-loopback destination before I/O");
    }

    std::cout << "SCADA_BUS_TESTS: pass=" << g_pass << " fail=" << g_fail << "\n";
    return g_fail == 0 ? 0 : 1;
}
