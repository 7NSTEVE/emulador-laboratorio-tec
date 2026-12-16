#include "control/opcua_tcp.h"

#include <cmath>
#include <cstdio>

namespace {
int gPass = 0, gFail = 0;
void chk(bool cond, const char* name) {
    if (cond) { ++gPass; }
    else { ++gFail; std::fprintf(stderr, "[FAIL] plc_opcua_tcp_tests: %s\n", name); }
}
} // namespace

int main() {
    using namespace lab::control;

    OpcUaTcpServer srv;
    srv.registerNode("ns=2;s=PLC.START", "START", OpcUaVariant::fromBool(false), true, "START", false);
    srv.registerNode("ns=2;s=PLC.STOP", "STOP", OpcUaVariant::fromBool(false), true, "STOP", false);
    srv.registerNode("ns=2;s=PLC.SETPOINT", "SETPOINT", OpcUaVariant::fromDouble(0.0), true, "SETPOINT", false);
    srv.registerNode("ns=2;s=PLC.MOTOR", "MOTOR", OpcUaVariant::fromBool(false), false, "MOTOR", true);
    srv.registerNode("ns=2;s=PLC.OUT_SCALED", "OUT_SCALED", OpcUaVariant::fromDouble(0.0), false, "OUT_SCALED", true);

    std::string err;
    chk(srv.start("127.0.0.1", 0, &err), "OPC-UA TCP server starts on loopback ephemeral port");
    chk(srv.port() > 0 && srv.isRunning(), "Server bound to valid port");

    OpcUaTcpClient cli;
    chk(cli.connectTo("127.0.0.1", srv.port(), 2000, &err), "OPC-UA client completes HEL/ACK + OPN SecureChannel");
    chk(cli.isConnected() && cli.channelId() >= 1, "SecureChannel ID allocated");

    // 1. Browse PLC namespace
    const auto br = cli.browse("ns=2;s=PLC.");
    chk(br.ok && br.statusCode == kOpcUaGood, "Browse ns=2;s=PLC. returns Good");
    chk(br.nodes.size() == 5, "Browse lists all 5 registered PLC nodes");

    // 2. Write inputs via OPC-UA TCP, run IEC 61131-3 ST scan, read back outputs
    chk(cli.writeNode("ns=2;s=PLC.START", OpcUaVariant::fromBool(true)).ok, "Write PLC.START=true");
    chk(cli.writeNode("ns=2;s=PLC.SETPOINT", OpcUaVariant::fromDouble(42.5)).ok, "Write PLC.SETPOINT=42.5");

    PlcRuntime plc;
    const std::string stProg =
        "MOTOR := (START OR MOTOR) AND NOT STOP;\n"
        "IF MOTOR THEN\n"
        "    OUT_SCALED := SETPOINT * 2.0;\n"
        "ELSE\n"
        "    OUT_SCALED := 0.0;\n"
        "END_IF;\n";
    const auto run1 = srv.syncAndRunStructuredText(plc, stProg, 2, 10.0);
    chk(run1.ok, "PLC ST scan 1 succeeds");

    const auto rMotor = cli.readNode("ns=2;s=PLC.MOTOR");
    const auto rScaled = cli.readNode("ns=2;s=PLC.OUT_SCALED");
    chk(rMotor.ok && rMotor.value.type == OpcUaValueType::Boolean && rMotor.value.boolVal == true,
        "Read PLC.MOTOR == true after OPC-UA START");
    chk(rScaled.ok && rScaled.value.type == OpcUaValueType::Double && std::fabs(rScaled.value.doubleVal - 85.0) < 1e-6,
        "Read PLC.OUT_SCALED == 85.0 after SETPOINT=42.5");

    // 3. Latch & Stop cycle over live socket
    chk(cli.writeNode("ns=2;s=PLC.START", OpcUaVariant::fromBool(false)).ok, "Release START");
    chk(srv.syncAndRunStructuredText(plc, stProg, 1, 10.0).ok, "PLC ST scan 2 latch");
    chk(cli.readNode("ns=2;s=PLC.MOTOR").value.boolVal == true, "MOTOR remains latched with START=false");

    chk(cli.writeNode("ns=2;s=PLC.STOP", OpcUaVariant::fromBool(true)).ok, "Assert STOP=true");
    chk(srv.syncAndRunStructuredText(plc, stProg, 1, 10.0).ok, "PLC ST scan 3 stop");
    chk(cli.readNode("ns=2;s=PLC.MOTOR").value.boolVal == false, "MOTOR stops on STOP=true");
    chk(std::fabs(cli.readNode("ns=2;s=PLC.OUT_SCALED").value.doubleVal) < 1e-6, "OUT_SCALED returns to 0.0");

    // 4. Negative tests: unknown NodeId, read-only node write, truncated frame
    const auto rUnknown = cli.readNode("ns=2;s=PLC.DOES_NOT_EXIST");
    chk(!rUnknown.ok && rUnknown.statusCode == kOpcUaBadNodeIdUnknown,
        "Read unknown NodeId returns BadNodeIdUnknown (0x80340000)");
    const auto wReadOnly = cli.writeNode("ns=2;s=PLC.MOTOR", OpcUaVariant::fromBool(true));
    chk(!wReadOnly.ok && wReadOnly.statusCode == kOpcUaBadNotWritable,
        "Write read-only PLC output returns BadNotWritable (0x803B0000)");

    std::uint32_t c0 = 0, t0 = 0;
    const auto badRep = srv.handleMessage({0x42, 0x41, 0x44}, c0, t0);
    chk(badRep.size() >= 12 && badRep[0] == 'E' && badRep[1] == 'R' && badRep[2] == 'R',
        "Truncated frame returns OPC-UA ERR chunk");

    cli.close();
    srv.stop();
    chk(!srv.isRunning(), "Server stopped cleanly");

    std::printf("PASS plc_opcua_tcp_tests: %d/%d checks\n", gPass, gPass + gFail);
    return gFail == 0 ? 0 : 1;
}
