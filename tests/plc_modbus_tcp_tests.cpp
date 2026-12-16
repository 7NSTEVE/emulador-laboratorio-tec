#include "control/modbus_tcp.h"

#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

namespace {

int gPass = 0;
int gFail = 0;

void check(bool cond, const char* msg) {
    if (cond) {
        ++gPass;
    } else {
        ++gFail;
        std::cerr << "[FAIL] " << msg << "\n";
    }
}

} // namespace

int main() {
    using namespace lab::control;

    // 1. Start live Modbus TCP server on ephemeral loopback port
    ModbusTcpServer srv(32, 32);
    std::string err;
    check(srv.start("127.0.0.1", 0, &err), "ModbusTcpServer::start on 127.0.0.1:0");
    check(srv.isRunning() && srv.port() > 0, "ModbusTcpServer bound to valid ephemeral TCP port");

    // Seed discrete inputs and input registers on server
    srv.setDiscreteInput(0, true);
    srv.setDiscreteInput(1, false);
    srv.setDiscreteInput(2, true);
    srv.setInputRegister(0, 4200);
    srv.setInputRegister(1, 0x1234);

    // 2. Connect real TCP client
    ModbusTcpClient cli;
    check(cli.connectTo("127.0.0.1", srv.port(), 2000, &err), "ModbusTcpClient::connectTo loopback");

    // 3. FC05 Write Single Coil + FC01 Read Coils
    auto r = cli.writeSingleCoil(0, true);
    check(r.ok && r.exceptionCode == 0, "FC05 writeSingleCoil(0, true)");
    r = cli.writeSingleCoil(3, true);
    check(r.ok && r.exceptionCode == 0, "FC05 writeSingleCoil(3, true)");
    r = cli.readCoils(0, 5);
    check(r.ok && r.bits.size() == 5 && r.bits[0] && !r.bits[1] && !r.bits[2] && r.bits[3] && !r.bits[4],
          "FC01 readCoils(0, 5) reflects written bits");

    // 4. FC02 Read Discrete Inputs
    r = cli.readDiscreteInputs(0, 3);
    check(r.ok && r.bits.size() == 3 && r.bits[0] && !r.bits[1] && r.bits[2],
          "FC02 readDiscreteInputs(0, 3) matches server table");

    // 5. FC06 Write Single Register + FC03 Read Holding Registers
    r = cli.writeSingleRegister(0, 1234);
    check(r.ok && r.exceptionCode == 0, "FC06 writeSingleRegister(0, 1234)");
    r = cli.writeSingleRegister(2, 5678);
    check(r.ok && r.exceptionCode == 0, "FC06 writeSingleRegister(2, 5678)");
    r = cli.readHoldingRegisters(0, 3);
    check(r.ok && r.regs.size() == 3 && r.regs[0] == 1234 && r.regs[1] == 0 && r.regs[2] == 5678,
          "FC03 readHoldingRegisters(0, 3) matches written registers");

    // 6. FC04 Read Input Registers
    r = cli.readInputRegisters(0, 2);
    check(r.ok && r.regs.size() == 2 && r.regs[0] == 4200 && r.regs[1] == 0x1234,
          "FC04 readInputRegisters(0, 2) matches sensor table");

    // 7. FC15 Write Multiple Coils + FC16 Write Multiple Registers
    r = cli.writeMultipleCoils(10, {true, false, true, true, false, true, true, false, true});
    check(r.ok && r.exceptionCode == 0, "FC15 writeMultipleCoils across byte boundary (9 coils)");
    r = cli.readCoils(10, 9);
    check(r.ok && r.bits.size() == 9 && r.bits[0] && !r.bits[1] && r.bits[2] && r.bits[3] &&
          !r.bits[4] && r.bits[5] && r.bits[6] && !r.bits[7] && r.bits[8],
          "FC01 verify 9 coils written via FC15");

    r = cli.writeMultipleRegisters(8, {100, 200, 300, 400});
    check(r.ok && r.exceptionCode == 0, "FC16 writeMultipleRegisters(8, 4 regs)");
    r = cli.readHoldingRegisters(8, 4);
    check(r.ok && r.regs.size() == 4 && r.regs[0] == 100 && r.regs[1] == 200 &&
          r.regs[2] == 300 && r.regs[3] == 400,
          "FC03 verify 4 registers written via FC16");

    // 8. Live PLC integration over Modbus TCP
    srv.bindCoilToTag(20, "START_BTN", false);
    srv.bindCoilToTag(21, "ESTOP_BTN", false);
    srv.bindCoilToTag(22, "PUMP_RUN", true);
    srv.bindHoldingRegToTag(20, "SPEED_REF", false, 1.0);
    srv.bindHoldingRegToTag(21, "SPEED_CMD", true, 1.0);

    check(cli.writeSingleCoil(20, true).ok, "Remote SCADA sets START_BTN coil=1");
    check(cli.writeSingleCoil(21, false).ok, "Remote SCADA sets ESTOP_BTN coil=0");
    check(cli.writeSingleRegister(20, 750).ok, "Remote SCADA sets SPEED_REF=750");

    PlcRuntime plc;
    const std::string stProg =
        "PUMP_RUN := START_BTN AND NOT ESTOP_BTN;\n"
        "IF PUMP_RUN THEN\n"
        "    SPEED_CMD := SPEED_REF * 2 + 50;\n"
        "ELSE\n"
        "    SPEED_CMD := 0;\n"
        "END_IF;\n";
    auto plcRes = srv.syncAndRunStructuredText(plc, stProg, 2, 10.0);
    check(plcRes.ok, "PLC ST scan synced with Modbus TCP server");

    auto rPump = cli.readCoils(22, 1);
    auto rSpd = cli.readHoldingRegisters(21, 1);
    check(rPump.ok && rPump.bits.size() == 1 && rPump.bits[0], "SCADA reads PUMP_RUN=true over TCP");
    check(rSpd.ok && rSpd.regs.size() == 1 && rSpd.regs[0] == 1550, "SCADA reads SPEED_CMD=1550 over TCP");

    // Assert E-STOP via SCADA -> PLC turns off pump and zeros command
    check(cli.writeSingleCoil(21, true).ok, "Remote SCADA triggers ESTOP_BTN=1");
    plcRes = srv.syncAndRunStructuredText(plc, stProg, 1, 10.0);
    check(plcRes.ok, "PLC ST scan after E-STOP");
    rPump = cli.readCoils(22, 1);
    rSpd = cli.readHoldingRegisters(21, 1);
    check(rPump.ok && rPump.bits.size() == 1 && !rPump.bits[0], "SCADA reads PUMP_RUN=false after E-STOP");
    check(rSpd.ok && rSpd.regs.size() == 1 && rSpd.regs[0] == 0, "SCADA reads SPEED_CMD=0 after E-STOP");

    // 9. Negative / failure-path Modbus exception tests
    auto exAddr = cli.readHoldingRegisters(999, 2);
    check(!exAddr.ok && exAddr.exceptionCode == 0x02, "FC03 out-of-range address returns exception 0x02");

    auto exQty = cli.readCoils(0, 0);
    check(!exQty.ok && exQty.exceptionCode == 0x03, "FC01 quantity=0 returns exception 0x03");

    auto exFn = cli.sendRawPdu(1, {0x42, 0x00, 0x00});
    check(!exFn.ok && exFn.exceptionCode == 0x01, "Unsupported function code 0x42 returns exception 0x01");

    cli.close();
    srv.stop();
    check(!srv.isRunning(), "ModbusTcpServer stops cleanly");

    std::printf("PASS plc_modbus_tcp_tests: %d/%d checks\n", gPass, gPass + gFail);
    return gFail == 0 ? 0 : 1;
}
