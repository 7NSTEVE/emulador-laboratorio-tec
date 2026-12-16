cmake_minimum_required(VERSION 3.20)
project(EmuladorLaboratorioTEC CXX)

# No standard decay or GNU extensions. Qt is an imported binary dependency.
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
option(LAB_REQUIRE_QT "Require both desktop applications (Widgets and Quick 3D)" OFF)
option(EL2110_ENABLE_SANITIZERS "Enable MSVC AddressSanitizer on native test targets" OFF)

# CMake 4.3 maps 23 to c++latest on MSVC. On 19.44 this selects 202400L,
# not 202302L. Replace that mapping in this directory only; never stack /std.
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" AND MSVC_VERSION EQUAL 1944
   AND CMAKE_CXX23_STANDARD_COMPILE_OPTION MATCHES "latest")
    set(CMAKE_CXX23_STANDARD_COMPILE_OPTION "-std:c++23preview")
endif()

# MSVC Spanish emits `/showIncludes` in the active console code page (CP850 0xA2 vs UTF-8 0xC3 0xB3).
# Normalize the Ninja prefix to UTF-8 so `build.bat` (`chcp 65001`) always tracks header edits.
if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" AND CMAKE_GENERATOR MATCHES "Ninja")
    if(DEFINED CMAKE_CL_SHOWINCLUDES_PREFIX AND CMAKE_CL_SHOWINCLUDES_PREFIX MATCHES "^Nota: inclusi")
        string(HEX "${CMAKE_CL_SHOWINCLUDES_PREFIX}" _lab_inc_hex)
        if(NOT _lab_inc_hex MATCHES "696e636c757369c3b36e")
            message(STATUS "Normalizing MSVC /showIncludes prefix to UTF-8 for Ninja dependency tracking")
            set(CMAKE_CL_SHOWINCLUDES_PREFIX "Nota: inclusión del archivo: " CACHE STRING "UTF-8 MSVC showIncludes prefix" FORCE)
            set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "Nota: inclusión del archivo: " CACHE STRING "UTF-8 MSVC CXX showIncludes prefix" FORCE)
        endif()
    endif()
endif()

add_library(labengine
    src/engine.cpp
    src/lab_circuit.cpp
    src/spice_netlist.cpp
    src/ngspice_backend.cpp
    src/electronics/lm3914.cpp
    src/electronics/tec_labs_catalog.cpp
    src/mcu/arduino_uno.cpp
    src/schematics/kicad_exporter.cpp
    src/ai/secret_vault.cpp
    src/ai/provider_presets.cpp
    src/ai/key_ring.cpp
    src/instruments/gds1202b/GdsScpi.cpp
    src/instruments/gds1202b/GdsMenuModel.cpp
    src/instruments/hdg3000b/HdgScpi.cpp
    src/instruments/gdm8341/GdmScpi.cpp
    src/curriculum/software_compat.cpp
    src/curriculum/tec_resource_index.cpp
    src/curriculum/tec_curriculum_catalog.cpp
)
target_include_directories(labengine PUBLIC src)
target_compile_features(labengine PUBLIC cxx_std_23)
if(WIN32)
    target_link_libraries(labengine PUBLIC advapi32 crypt32 winhttp ws2_32)
endif()

enable_testing()
add_executable(divisor_cli src/divisor_cli.cpp)
target_link_libraries(divisor_cli PRIVATE labengine)

add_executable(lab_cli src/lab_cli.cpp)
target_link_libraries(lab_cli PRIVATE labengine)
if(WIN32 AND EXISTS "D:/DevTools/msys64/ucrt64/bin/libzstd.dll")
    add_custom_command(TARGET lab_cli POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "D:/DevTools/msys64/ucrt64/bin/libzstd.dll"
            "$<TARGET_FILE_DIR:lab_cli>/libzstd.dll"
        COMMENT "Copiando libzstd.dll para descompresion Zstd nativa en proceso")
endif()

add_executable(engine_tests tests/engine_tests.cpp)
target_link_libraries(engine_tests PRIVATE labengine)
add_test(NAME engine_tests COMMAND engine_tests)

add_executable(hdg_out1_fsk_tests tests/hdg_out1_fsk_tests.cpp)
target_link_libraries(hdg_out1_fsk_tests PRIVATE labengine)
add_test(NAME hdg_out1_fsk_tests COMMAND hdg_out1_fsk_tests)

add_executable(hdg_scpi_mod_tests tests/hdg_scpi_mod_tests.cpp)
target_link_libraries(hdg_scpi_mod_tests PRIVATE labengine)
add_test(NAME hdg_scpi_mod_tests COMMAND hdg_scpi_mod_tests)

add_executable(gdm_scpi_tests tests/gdm_scpi_tests.cpp)
target_link_libraries(gdm_scpi_tests PRIVATE labengine)
add_test(NAME gdm_scpi_tests COMMAND gdm_scpi_tests)

# Schematic pilot: routing and independent topology tests need no Qt or solver.
add_executable(breadboard_plan_tests tests/breadboard_plan_tests.cpp)
target_include_directories(breadboard_plan_tests PRIVATE src)
add_test(NAME breadboard_plan_tests COMMAND breadboard_plan_tests)
add_executable(breadboard_verify_tests tests/breadboard_verify_tests.cpp)
target_include_directories(breadboard_verify_tests PRIVATE src)
add_test(NAME breadboard_verify_tests COMMAND breadboard_verify_tests)
add_executable(breadboard_reception_tests tests/breadboard_reception_tests.cpp)
target_link_libraries(breadboard_reception_tests PRIVATE labengine)
add_test(NAME breadboard_reception_tests COMMAND breadboard_reception_tests)

add_executable(ai_key_rotation_tests tests/ai_key_rotation_tests.cpp)
target_link_libraries(ai_key_rotation_tests PRIVATE labengine)
add_test(NAME ai_key_rotation_tests COMMAND ai_key_rotation_tests)

add_executable(lm3914_tests tests/lm3914_tests.cpp)
target_link_libraries(lm3914_tests PRIVATE labengine)
add_test(NAME lm3914_tests COMMAND lm3914_tests)

add_executable(arduino_uno_tests tests/arduino_uno_tests.cpp)
target_link_libraries(arduino_uno_tests PRIVATE labengine)
add_test(NAME arduino_uno_tests COMMAND arduino_uno_tests)

add_executable(fases3_5_physics_tests tests/fases3_5_physics_tests.cpp)
target_link_libraries(fases3_5_physics_tests PRIVATE labengine)
add_test(NAME fases3_5_physics_tests COMMAND fases3_5_physics_tests)

add_executable(kicad_exporter_tests tests/kicad_exporter_tests.cpp)
target_link_libraries(kicad_exporter_tests PRIVATE labengine)
add_test(NAME kicad_exporter_tests COMMAND kicad_exporter_tests)

add_executable(tec_labs_catalog_tests tests/tec_labs_catalog_tests.cpp)
target_link_libraries(tec_labs_catalog_tests PRIVATE labengine)
add_test(NAME tec_labs_catalog_tests COMMAND tec_labs_catalog_tests)

add_executable(gds_menu_model_tests tests/test_gds_menu_model.cpp)
target_link_libraries(gds_menu_model_tests PRIVATE labengine)
add_test(NAME gds_menu_model_tests COMMAND gds_menu_model_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(tec_curriculum_tests tests/tec_curriculum_tests.cpp)
target_link_libraries(tec_curriculum_tests PRIVATE labengine)
add_test(NAME tec_curriculum_tests COMMAND tec_curriculum_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(importers_core_tests tests/importers_core_tests.cpp)
target_link_libraries(importers_core_tests PRIVATE labengine)
add_test(NAME importers_core_tests COMMAND importers_core_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(ac_bode_power_pv_tests tests/ac_bode_power_pv_tests.cpp)
target_link_libraries(ac_bode_power_pv_tests PRIVATE labengine)
add_test(NAME ac_bode_power_pv_tests COMMAND ac_bode_power_pv_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(importers_ms14_pdsprj_tests tests/importers_ms14_pdsprj_tests.cpp)
target_link_libraries(importers_ms14_pdsprj_tests PRIVATE labengine)
add_test(NAME importers_ms14_pdsprj_tests COMMAND importers_ms14_pdsprj_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(digital_verilog_riscv_tests tests/digital_verilog_riscv_tests.cpp)
target_link_libraries(digital_verilog_riscv_tests PRIVATE labengine)
add_test(NAME digital_verilog_riscv_tests COMMAND digital_verilog_riscv_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(control_slx_matlab_tests tests/control_slx_matlab_tests.cpp)
target_link_libraries(control_slx_matlab_tests PRIVATE labengine)
add_test(NAME control_slx_matlab_tests COMMAND control_slx_matlab_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(signals_em_community_tests tests/signals_em_community_tests.cpp)
target_link_libraries(signals_em_community_tests PRIVATE labengine)
add_test(NAME signals_em_community_tests COMMAND signals_em_community_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(universal_interoperability_v3_tests tests/universal_interoperability_v3_tests.cpp)
target_link_libraries(universal_interoperability_v3_tests PRIVATE labengine)
add_test(NAME universal_interoperability_v3_tests COMMAND universal_interoperability_v3_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(master_catalog_multidomain_v4_tests tests/master_catalog_multidomain_v4_tests.cpp)
target_link_libraries(master_catalog_multidomain_v4_tests PRIVATE labengine)
add_test(NAME master_catalog_multidomain_v4_tests COMMAND master_catalog_multidomain_v4_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(advanced_multidomain_solvers_tests tests/advanced_multidomain_solvers_tests.cpp)
target_link_libraries(advanced_multidomain_solvers_tests PRIVATE labengine)
add_test(NAME advanced_multidomain_solvers_tests COMMAND advanced_multidomain_solvers_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(multiarch_bom_v4_tests tests/multiarch_bom_v4_tests.cpp)
target_link_libraries(multiarch_bom_v4_tests PRIVATE labengine)
add_test(NAME multiarch_bom_v4_tests COMMAND multiarch_bom_v4_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(qa_panel_instruments_tests tests/qa_panel_instruments_tests.cpp)
target_link_libraries(qa_panel_instruments_tests PRIVATE labengine)
add_test(NAME qa_panel_instruments_tests COMMAND qa_panel_instruments_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(instrument_full_panel_manual_parity_tests tests/instrument_full_panel_manual_parity_tests.cpp)
target_link_libraries(instrument_full_panel_manual_parity_tests PRIVATE labengine)
add_test(NAME instrument_full_panel_manual_parity_tests COMMAND instrument_full_panel_manual_parity_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(ne555_lm3914_live_transistor_tests tests/ne555_lm3914_live_transistor_tests.cpp)
target_link_libraries(ne555_lm3914_live_transistor_tests PRIVATE labengine)
add_test(NAME ne555_lm3914_live_transistor_tests COMMAND ne555_lm3914_live_transistor_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

find_package(Qt6 COMPONENTS Widgets Quick QuickControls2 Quick3D Quick3DAssetUtils Network QUIET)
if(Qt6Widgets_FOUND AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
    set(CMAKE_AUTOMOC ON)
    add_executable(lab_gui WIN32 src/main.cpp)
    target_link_libraries(lab_gui PRIVATE labengine Qt6::Widgets)
    add_test(NAME labgui_qt_interactions
             COMMAND $<TARGET_FILE:lab_gui> --check-ui "${CMAKE_CURRENT_BINARY_DIR}/test-results/gdm-2d.json")
    set_tests_properties(labgui_qt_interactions PROPERTIES TIMEOUT 60)
endif()

if(Qt6Quick3D_FOUND AND Qt6Quick3DAssetUtils_FOUND AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/lab_3d/main.cpp)
    set(CMAKE_AUTOMOC ON)
    set(CMAKE_AUTORCC ON)
    # Headless buffer/metric checks for the same procedural meshes used by lab_3d.
    add_executable(carrier_geometry_tests tests/test_carrier_geometry.cpp)
    target_include_directories(carrier_geometry_tests PRIVATE src/lab_3d)
    target_link_libraries(carrier_geometry_tests PRIVATE Qt6::Quick3D Qt6::Qml)
    add_test(NAME carrier_geometry_tests COMMAND carrier_geometry_tests)
    if(WIN32)
        set_tests_properties(carrier_geometry_tests PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    endif()
    add_executable(gdsii_panel_export_tests tests/gdsii_panel_export_tests.cpp src/lab_3d/GdsiiPanelExport.cpp)
    target_link_libraries(gdsii_panel_export_tests PRIVATE labengine Qt6::Core)
    add_test(NAME gdsii_panel_export_tests COMMAND gdsii_panel_export_tests)
    set_tests_properties(gdsii_panel_export_tests PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(gdsii_panel_export_tests PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    endif()
    # Keep the ABI shared by every direct and indirect LabBridge consumer
    # even after an earlier MSVC invocation wrote a VALID, zero-entry deps
    # record (different /showIncludes code page). A newer header must still
    # invalidate exactly these objects; Ninja continues tracking all includes.
    set(lab_bridge_consumers
        src/lab_3d/main.cpp
        src/lab_3d/LabBridge.cpp
        src/lab_3d/LabBridgeSchematic.cpp
        src/lab_3d/LabBridgeInventory.cpp
        src/lab_3d/LabBridgeBreadboard.cpp
        src/lab_3d/LabBridgePcb.cpp
        src/lab_3d/LabBridgeSuite.cpp
        src/lab_3d/LabBridgeWorkshop.cpp
        src/lab_3d/LabBridgeRework.cpp
        src/lab_3d/ScreenRenderer.cpp
        src/lab_3d/LiveControlServer.cpp
    )
    if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
        set_property(SOURCE ${lab_bridge_consumers} APPEND PROPERTY OBJECT_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/src/lab_3d/LabBridge.h"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/lab_circuit.h")
    endif()
    add_executable(lab_3d
        ${lab_bridge_consumers}
        src/lab_3d/GdsiiPanelExport.cpp
        src/lab_3d/ManifestLoader.cpp
        src/lab_3d/AiAgentManager.cpp
        src/lab_3d/FirmwareBridgeClient.cpp
        src/lab_3d/FirmwareBusManager.cpp
        src/firmware_host/instrument_profile.cpp
        src/firmware_host/firmware_host_core.cpp
        src/lab_3d/resources.qrc
    )
    target_link_libraries(lab_3d PRIVATE
        labengine
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
        Qt6::QuickControls2
        Qt6::Quick3D
        Qt6::Quick3DAssetUtils
        Qt6::Network
        $<$<BOOL:${WIN32}>:dxgi>
        $<$<BOOL:${WIN32}>:psapi>
    )
    # Changes to shipped assets must refresh the adjacent build bundle even
    # when no C++ or QML source changed.
    file(GLOB_RECURSE lab_scene_inputs CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/blender/assets/*.glb"
        "${CMAKE_CURRENT_SOURCE_DIR}/blender/assets/*.hdr"
        "${CMAKE_CURRENT_SOURCE_DIR}/blender/assets/*.json")
    file(GLOB_RECURSE lab_catalog_inputs CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/data/catalog/*.json"
        "${CMAKE_CURRENT_SOURCE_DIR}/data/catalog/packages/*.glb"
        "${CMAKE_CURRENT_SOURCE_DIR}/data/catalog/packages/*.md")
    set_property(TARGET lab_3d APPEND PROPERTY LINK_DEPENDS
        ${lab_scene_inputs} ${lab_catalog_inputs})
    add_custom_command(TARGET lab_3d POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/blender/assets"
            "$<TARGET_FILE_DIR:lab_3d>/assets"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/data/gds1202b"
            "$<TARGET_FILE_DIR:lab_3d>/data/gds1202b"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/data/firmware"
            "$<TARGET_FILE_DIR:lab_3d>/data/firmware"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/data/tec_curriculum"
            "$<TARGET_FILE_DIR:lab_3d>/data/tec_curriculum"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/data/catalog"
            "$<TARGET_FILE_DIR:lab_3d>/data/catalog"
        COMMENT "Empaquetando assets GLB/HDR, scene_manifest.json, atlas GDS-1202B y catalogo v4 junto a lab_3d"
    )
    add_executable(gds_bridge_daemon
        src/gds_vm/gds_bridge_daemon.cpp
        src/firmware_host/firmware_runner.h
        src/firmware_host/instrument_profile.cpp
        src/firmware_host/firmware_host_core.cpp
        src/firmware_host/nanovna_bridge_runner.cpp
        src/firmware_host/tinysa_bridge_runner.cpp
    )
    target_include_directories(gds_bridge_daemon PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(gds_bridge_daemon PRIVATE Qt6::Core Qt6::Network)

    add_executable(firmware_host_profile_tests
        tests/firmware_host_profile_tests.cpp
        src/firmware_host/instrument_profile.cpp
        src/firmware_host/firmware_host_core.cpp
    )
    target_link_libraries(firmware_host_profile_tests PRIVATE Qt6::Core Qt6::Network)
    add_test(NAME firmware_host_profile_tests
        COMMAND firmware_host_profile_tests "$<TARGET_FILE:gds_bridge_daemon>"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

if(LAB_REQUIRE_QT AND (NOT TARGET lab_gui OR NOT TARGET lab_3d))
    message(FATAL_ERROR "Desktop build requires both lab_gui and lab_3d. Check Qt6 Widgets, Quick, QuickControls2, Quick3D and Quick3DAssetUtils.")
endif()
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    foreach(app IN ITEMS labengine divisor_cli lab_cli engine_tests hdg_out1_fsk_tests hdg_scpi_mod_tests gdm_scpi_tests ai_key_rotation_tests
                         breadboard_plan_tests breadboard_verify_tests breadboard_reception_tests
                         gdsii_panel_export_tests
                         lm3914_tests arduino_uno_tests fases3_5_physics_tests
                         kicad_exporter_tests tec_labs_catalog_tests gds_menu_model_tests
                         tec_curriculum_tests importers_core_tests ac_bode_power_pv_tests importers_ms14_pdsprj_tests
                         digital_verilog_riscv_tests control_slx_matlab_tests signals_em_community_tests universal_interoperability_v3_tests master_catalog_multidomain_v4_tests advanced_multidomain_solvers_tests multiarch_bom_v4_tests qa_panel_instruments_tests instrument_full_panel_manual_parity_tests ne555_lm3914_live_transistor_tests firmware_host_profile_tests lab_gui lab_3d gds_bridge_daemon)
        if(TARGET ${app})
            target_compile_options(${app} PRIVATE /permissive- /Zc:__cplusplus /utf-8)
            if(EL2110_ENABLE_SANITIZERS)
                target_compile_options(${app} PRIVATE /fsanitize=address)
            endif()
        endif()
    endforeach()
endif()

find_program(NODE_EXE NAMES node HINTS "D:/DevTools/node")
if(NODE_EXE)
    add_test(NAME js_oracle_tests COMMAND ${NODE_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/prototipo-web/tests/engine.test.js")
endif()
find_program(PY_EXE NAMES python python3 HINTS "D:/DevTools/Python311")
if(PY_EXE)
    add_test(NAME divisor_cli_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_divisor_cli.py")
    add_test(NAME rc_step_export COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_rc_step.py" "$<TARGET_FILE:engine_tests>")
    add_test(NAME rc_ntc_reference COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_rc_ntc.py" "$<TARGET_FILE:lab_cli>")
    add_test(NAME lab_cli_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab_cli.py")
    add_test(NAME mcp_server_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_mcp_server.py")
    add_test(NAME measurement_report_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_measurement_report.py")
    add_test(NAME lab3d_benchmark_contract COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_benchmark.py")
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_analytical_crosscheck.py")
        add_test(NAME analytical_crosscheck COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_analytical_crosscheck.py")
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ngspice_crosscheck.py")
        add_test(NAME ngspice_crosscheck_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ngspice_crosscheck.py")
        set_tests_properties(ngspice_crosscheck_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ac_ngspice_crosscheck.py")
        add_test(NAME ac_ngspice_crosscheck_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ac_ngspice_crosscheck.py")
        set_tests_properties(ac_ngspice_crosscheck_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_control_scipy_crosscheck.py")
        add_test(NAME control_scipy_crosscheck_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_control_scipy_crosscheck.py" "$<TARGET_FILE:control_slx_matlab_tests>" "$<TARGET_FILE:lab_cli>")
        set_tests_properties(control_scipy_crosscheck_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_dsp_scipy_crosscheck.py")
        add_test(NAME dsp_scipy_crosscheck_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_dsp_scipy_crosscheck.py" "$<TARGET_FILE:signals_em_community_tests>")
        set_tests_properties(dsp_scipy_crosscheck_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_verilog_iverilog_crosscheck.py")
        add_test(NAME verilog_iverilog_crosscheck_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_verilog_iverilog_crosscheck.py" "$<TARGET_FILE:lab_cli>")
        set_tests_properties(verilog_iverilog_crosscheck_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_arduino_real_hex.py")
        add_test(NAME arduino_real_hex_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_arduino_real_hex.py" "$<TARGET_FILE:lab_cli>")
        set_tests_properties(arduino_real_hex_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_v3_roundtrip_and_parity.py")
        add_test(NAME v3_roundtrip_and_parity_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_v3_roundtrip_and_parity.py" "$<TARGET_FILE:lab_cli>")
        set_tests_properties(v3_roundtrip_and_parity_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    add_test(NAME v4_spice_exports_tests
        COMMAND "${PY_EXE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_v4_spice_exports.py"
                --cli "$<TARGET_FILE:lab_cli>")
    set_tests_properties(v4_spice_exports_tests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 90)
    add_test(NAME v4_physical_reference_tests
        COMMAND "${PY_EXE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_v4_physical_reference.py"
                --cli "$<TARGET_FILE:lab_cli>" WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(v4_physical_reference_tests PROPERTIES TIMEOUT 90)
    add_test(NAME v4_cad_occt
        COMMAND "${PY_EXE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_v4_cad_occt.py" "$<TARGET_FILE:lab_cli>")
    set_tests_properties(v4_cad_occt PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 180)
    add_test(NAME catalog_v4_all_cli_filters
        COMMAND "${PY_EXE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_catalog_v4_all_filters.py"
                "$<TARGET_FILE:lab_cli>" --report "${CMAKE_CURRENT_BINARY_DIR}/test-results/catalog-v4-all-cli-filters.json")
    set_tests_properties(catalog_v4_all_cli_filters PROPERTIES TIMEOUT 180)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/validate_catalog_v4.py")
        add_test(NAME catalog_v4_schema_validate COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/validate_catalog_v4.py" --cli "$<TARGET_FILE:lab_cli>")
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_catalog_reference_observations.py")
        add_test(NAME catalog_reference_observations_tests COMMAND "${PY_EXE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_catalog_reference_observations.py")
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_kicad_cli_verify.py")
        add_test(NAME kicad_cli_verify COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_kicad_cli_verify.py" --exe "$<TARGET_FILE:kicad_exporter_tests>")
    endif()
    if(TARGET lab_3d AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_anchors.py")
        add_test(NAME lab3d_support_contact COMMAND "${PY_EXE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_supports.py" "$<TARGET_FILE_DIR:lab_3d>/assets")
        add_test(NAME lab3d_anchors COMMAND "${PY_EXE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_anchors.py" "$<TARGET_FILE_DIR:lab_3d>/assets")
    endif()
    if(TARGET lab_3d)
        add_test(NAME lab3d_asset_inventory COMMAND "${PY_EXE}" -B -S
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_visual_regression.py"
            --binary "$<TARGET_FILE:lab_3d>" --inventory-only)
    endif()
    if(TARGET lab_3d AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_packaging.py")
        add_test(NAME lab3d_packaging_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_packaging.py" "$<TARGET_FILE:lab_3d>")
    endif()
    if(TARGET lab_3d AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_mcp_live_bridge.py")
        add_test(NAME mcp_live_bridge_tests COMMAND "${CMAKE_COMMAND}" -E env
            "LAB_TEST_EVIDENCE_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-results/mcp-live"
            "${PY_EXE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_mcp_live_bridge.py")
    endif()
    if(TARGET lab_3d AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_firmware_bridge.py")
        add_test(NAME firmware_bridge_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_firmware_bridge.py")
    endif()
    if(TARGET lab_3d AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/gds_parity/run_parity.py")
        add_test(NAME gds_parity_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/gds_parity/run_parity.py" --allow-skip
            --report-dir "${CMAKE_CURRENT_BINARY_DIR}/test-results/gds-parity")
        set_tests_properties(gds_parity_tests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
    endif()
    if(TARGET gds_bridge_daemon AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_nanovna_firmware.py")
        add_test(NAME nanovna_firmware_tests
            COMMAND ${PY_EXE} -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_nanovna_firmware.py"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
        set_tests_properties(nanovna_firmware_tests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    endif()
    if(WIN32 AND TARGET gds_bridge_daemon AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_tinysa_firmware.py")
        add_test(NAME tinysa_firmware_tests
            COMMAND "${PY_EXE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_tinysa_firmware.py"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
        set_tests_properties(tinysa_firmware_tests PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE
            ENVIRONMENT "GDS_VM_QEMU_EXE=;TINYSA_FIRMWARE_BIN=")
    endif()
    if(TARGET lab_3d AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_external_os_input.py")
        add_test(NAME lab3d_external_os_input_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_external_os_input.py")
        add_test(NAME lab3d_input_routing_tests
            COMMAND "${PY_EXE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_external_os_input.py" --check-routing)
    endif()
endif()
if(TARGET lab_3d)
    add_test(NAME lab3d_ui_qt_events
             COMMAND $<TARGET_FILE:lab_3d> --ui-test "${CMAKE_CURRENT_BINARY_DIR}/test-results/ui-qt")
    set_tests_properties(lab3d_ui_qt_events PROPERTIES TIMEOUT 420 RUN_SERIAL TRUE)
    add_test(NAME lab3d_curriculum_resources_ui
             COMMAND $<TARGET_FILE:lab_3d> --ui-test "${CMAKE_CURRENT_BINARY_DIR}/test-results/ui-curriculum" --curriculum-only --quality light --size 1280x720)
    set_tests_properties(lab3d_curriculum_resources_ui PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
    add_test(NAME lab3d_workshop
             COMMAND $<TARGET_FILE:lab_3d> --ui-test "${CMAKE_CURRENT_BINARY_DIR}/test-results/ui-workshop" --workshop-only --quality light --size 1280x720)
    set_tests_properties(lab3d_workshop PROPERTIES TIMEOUT 90)
    add_test(NAME lab3d_package
             COMMAND $<TARGET_FILE:lab_3d> --ui-test "${CMAKE_CURRENT_BINARY_DIR}/test-results/ui-package" --package-only --quality light --size 1280x720)
    set_tests_properties(lab3d_package PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
    add_test(NAME lab3d_schematic COMMAND $<TARGET_FILE:lab_3d>
        --ui-test "${CMAKE_CURRENT_BINARY_DIR}/test-results/schematic" --preset 12 --schematic-only)
    set_tests_properties(lab3d_schematic PROPERTIES RUN_SERIAL TRUE TIMEOUT 240)
    add_test(NAME lab3d_schematic_n04 COMMAND $<TARGET_FILE:lab_3d>
        --ui-test "${CMAKE_CURRENT_BINARY_DIR}/test-results/schematic-n04" --preset 12
        --schematic-only --schematic-n04-only --quality light --size 1280x800)
    set_tests_properties(lab3d_schematic_n04 PROPERTIES RUN_SERIAL TRUE TIMEOUT 90)
    add_test(NAME lab3d_live_sync COMMAND $<TARGET_FILE:lab_3d>
        --ui-test "${CMAKE_CURRENT_BINARY_DIR}/test-results/live-sync" --preset 12
        --schematic-only --live-sync-only --quality light --size 1280x800)
    set_tests_properties(lab3d_live_sync PROPERTIES RUN_SERIAL TRUE TIMEOUT 90)
    add_test(NAME lab3d_reference_workflow COMMAND $<TARGET_FILE:lab_3d>
        --ui-test "${CMAKE_CURRENT_BINARY_DIR}/test-results/reference-workflow" --preset 12
        --reference-workflow-only --quality light --size 1280x800)
    set_tests_properties(lab3d_reference_workflow PROPERTIES RUN_SERIAL TRUE TIMEOUT 180)
    add_test(NAME lab3d_asymmetric_workflow COMMAND $<TARGET_FILE:lab_3d>
        --ui-test "${CMAKE_CURRENT_BINARY_DIR}/test-results/asymmetric-workflow" --preset 12
        --asymmetric-workflow-only --quality light --size 1280x800)
    set_tests_properties(lab3d_asymmetric_workflow PROPERTIES RUN_SERIAL TRUE TIMEOUT 180)
    add_test(NAME lab3d_bode_ui COMMAND $<TARGET_FILE:lab_3d>
        --ui-test "${CMAKE_CURRENT_BINARY_DIR}/test-results/bode" --preset 10
        --bode-ui-test --quality light --size 1366x900)
    set_tests_properties(lab3d_bode_ui PROPERTIES RUN_SERIAL TRUE TIMEOUT 180)
    add_test(NAME lab3d_workshop_visual
        COMMAND $<TARGET_FILE:lab_3d> --ui-test "${CMAKE_CURRENT_BINARY_DIR}/test-results/ui-workshop-visual"
                --workshop-only --workshop-media --quality light --size 1280x720)
    set_tests_properties(lab3d_workshop_visual PROPERTIES TIMEOUT 150)
    add_test(NAME lab3d_gdm_virtual_fuse
             COMMAND $<TARGET_FILE:lab_3d> --ui-test "${CMAKE_CURRENT_BINARY_DIR}/test-results/ui-fuse" --fuse-only --quality light --size 1280x720)
    set_tests_properties(lab3d_gdm_virtual_fuse PROPERTIES TIMEOUT 90)
    add_test(NAME lab3d_arduino_p2_ui
             COMMAND $<TARGET_FILE:lab_3d> --ui-test "${CMAKE_CURRENT_BINARY_DIR}/test-results/ui-arduino-p2" --uno-only --quality light --size 1366x900)
    set_tests_properties(lab3d_arduino_p2_ui PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
    add_test(NAME lab3d_fitted_terminals
             COMMAND $<TARGET_FILE:lab_3d> --fit-test "${CMAKE_CURRENT_BINARY_DIR}/test-results/ui-fit" --size 1280x720)
    add_test(NAME lab3d_arbitrary_fault_repair_tests
             COMMAND $<TARGET_FILE:lab_3d> --fault-repair-self-test)
    set_tests_properties(lab3d_arbitrary_fault_repair_tests PROPERTIES TIMEOUT 60)
    add_test(NAME lab3d_live_rework
             COMMAND $<TARGET_FILE:lab_3d> --live-rework-self-test)
    set_tests_properties(lab3d_live_rework PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
    add_test(NAME lab3d_nanovna_live_tests
             COMMAND $<TARGET_FILE:lab_3d> --vna-firmware-self-test)
    set_tests_properties(lab3d_nanovna_live_tests PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
    add_test(NAME lab3d_tinysa_live_tests
             COMMAND $<TARGET_FILE:lab_3d> --sa-firmware-self-test)
    set_tests_properties(lab3d_tinysa_live_tests PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
    add_test(NAME lab3d_passive_vna_tests COMMAND $<TARGET_FILE:lab_3d> --vna-passive-self-test)
    set_tests_properties(lab3d_passive_vna_tests PROPERTIES TIMEOUT 30 RUN_SERIAL TRUE)
    add_test(NAME lab3d_firmware_bus_inventory_tests COMMAND $<TARGET_FILE:lab_3d> --firmware-bus-inventory-self-test)
    set_tests_properties(lab3d_firmware_bus_inventory_tests PROPERTIES TIMEOUT 30 RUN_SERIAL TRUE ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME lab3d_full_panel_manual_parity_tests COMMAND $<TARGET_FILE:lab_3d> --full-panel-manual-parity-self-test)
    set_tests_properties(lab3d_full_panel_manual_parity_tests PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
    find_program(LAB_QML_TEST_RUNNER NAMES qmltestrunner HINTS "${Qt6_DIR}/../../../bin")
    if(LAB_QML_TEST_RUNNER)
        add_test(NAME lab3d_preferences_qml COMMAND "${LAB_QML_TEST_RUNNER}"
            -input "${CMAKE_CURRENT_SOURCE_DIR}/tests/tst_bench_preferences.qml")
        set_tests_properties(lab3d_preferences_qml PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic")
        add_test(NAME lab3d_three_phase_qml COMMAND "${LAB_QML_TEST_RUNNER}"
            -input "${CMAKE_CURRENT_SOURCE_DIR}/tests/tst_three_phase.qml")
        set_tests_properties(lab3d_three_phase_qml PROPERTIES TIMEOUT 20
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic;QT_QUICK_BACKEND=software")
        add_test(NAME lab3d_bode_qml COMMAND "${LAB_QML_TEST_RUNNER}"
            -input "${CMAKE_CURRENT_SOURCE_DIR}/tests/tst_bode.qml")
        set_tests_properties(lab3d_bode_qml PROPERTIES TIMEOUT 30
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic;QT_QUICK_BACKEND=software")
        add_test(NAME lab3d_schematic_drawing_qml COMMAND "${LAB_QML_TEST_RUNNER}"
            -input "${CMAKE_CURRENT_SOURCE_DIR}/tests/tst_schematic_drawing.qml")
        set_tests_properties(lab3d_schematic_drawing_qml PROPERTIES TIMEOUT 30
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic;QT_QUICK_BACKEND=software")
        add_test(NAME lab3d_digital_waveform_qml COMMAND "${LAB_QML_TEST_RUNNER}"
            -input "${CMAKE_CURRENT_SOURCE_DIR}/tests/tst_digital_waveform.qml")
        set_tests_properties(lab3d_digital_waveform_qml PROPERTIES TIMEOUT 30
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic;QT_QUICK_BACKEND=software;QML_DISABLE_DISK_CACHE=1")
        add_test(NAME lab3d_gdsii_qml COMMAND "${LAB_QML_TEST_RUNNER}"
            -input "${CMAKE_CURRENT_SOURCE_DIR}/tests/tst_gdsii_panel.qml")
        set_tests_properties(lab3d_gdsii_qml PROPERTIES TIMEOUT 20
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic;QT_QUICK_BACKEND=software")
        # Isolated transform test: the legacy ray-pick cases require Qt Quick 3D RHI.
        add_test(NAME lab3d_arduino_bench_qml COMMAND "${LAB_QML_TEST_RUNNER}"
            -input "${CMAKE_CURRENT_SOURCE_DIR}/tests/tst_arduino_bench.qml"
            ArduinoBench::test_single_servo_pin_transform
            -o "${CMAKE_CURRENT_BINARY_DIR}/arduino-servo-pin-qt.txt,txt")
        set_tests_properties(lab3d_arduino_bench_qml PROPERTIES TIMEOUT 30 RUN_SERIAL TRUE
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic;QML_DISABLE_DISK_CACHE=1")
        add_test(NAME lab3d_multiarch_bom_qml COMMAND "${LAB_QML_TEST_RUNNER}"
            -input "${CMAKE_CURRENT_SOURCE_DIR}/tests/tst_multiarch_bom_panel.qml")
        set_tests_properties(lab3d_multiarch_bom_qml PROPERTIES TIMEOUT 20
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic;QT_QUICK_BACKEND=software")
        add_test(NAME lab3d_connection_inspector_qml COMMAND "${LAB_QML_TEST_RUNNER}"
            -input "${CMAKE_CURRENT_SOURCE_DIR}/tests/tst_connection_inspector.qml")
        set_tests_properties(lab3d_connection_inspector_qml PROPERTIES TIMEOUT 20
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic;QT_QUICK_BACKEND=software")
    endif()
endif()

# TEC v3 importer pilot: one build graph and the canonical engine; no external checkout.
target_sources(labengine PRIVATE
    src/schematics/pcb_impedance.cpp
    src/schematics/pcb_router.cpp
    src/importers/ms14_importer.cpp
    src/importers/ms14_writer.cpp
    src/importers/pkware_blast.cpp
    src/importers/zip_inflate.cpp
    src/importers/pdsprj_importer.cpp
    src/importers/pdsprj_writer.cpp
    src/digital/digital_engine.cpp
    src/digital/vcd_parser.cpp
    src/digital/verilog_runner.cpp
    src/digital/fpga_toolchain.cpp
    src/digital/vhdl_fpga.cpp
    src/mcu/riscv_cpu.cpp
    src/mcu/arm_cortex_m.cpp
    src/mcu/multi_arch_cpus.cpp
    src/control/control_engine.cpp
    src/control/plc_runtime.cpp
    src/control/modbus_tcp.cpp
    src/control/opcua_tcp.cpp
    src/control/scada_bus.cpp
    src/importers/slx_importer.cpp
    src/importers/matlab_subset.cpp
    src/dsp/signals_engine.cpp
    src/dsp/em_engine.cpp
    src/importers/ggb_importer.cpp
    src/electronics/ads1115_bpm.cpp
    src/importers/stl_inspector.cpp
    src/importers/f3d_importer.cpp
    src/importers/cad_brep_step.cpp
    src/importers/universal_format_importers.cpp
    src/project/universal_project_ir.cpp
    src/project/interoperability_matrix.cpp
    src/catalog/master_catalog_db.cpp
    src/physics/multidomain_engines.cpp
    src/physics/multidomain_advanced.cpp
    src/physics/em_fem_adaptive.cpp
    src/physics/quantum_tcad.cpp
    src/physics/multidomain_expansion.cpp)
add_executable(tec_ms14_native src/importers/tec_ms14_native.cpp)
target_link_libraries(tec_ms14_native PRIVATE labengine)
if(MSVC)
    target_compile_options(tec_ms14_native PRIVATE /Zc:__cplusplus /utf-8 /permissive-)
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/tec_v3/kicad_probe.cpp")
    add_executable(kicad_probe tools/tec_v3/kicad_probe.cpp)
    target_link_libraries(kicad_probe PRIVATE labengine)
    if(MSVC)
        target_compile_options(kicad_probe PRIVATE /Zc:__cplusplus /utf-8 /permissive-)
    endif()
endif()
if(PY_EXE)
    add_test(NAME tec_v3_interoperability
        COMMAND ${CMAKE_COMMAND} -E env
            "PYTHONPATH=${CMAKE_CURRENT_SOURCE_DIR}/tools/tec_v3"
            "TEC_MS14_NATIVE=$<TARGET_FILE:tec_ms14_native>"
            "${PY_EXE}" -B -m unittest discover -s "${CMAKE_CURRENT_SOURCE_DIR}/tests/tec_v3")
    add_test(NAME native_external_adapters_tests
        COMMAND "${PY_EXE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/tec_v3/test_native_adapters.py")
    set_tests_properties(native_external_adapters_tests PROPERTIES TIMEOUT 90)
    add_test(NAME devsim_finfet_quantum_tests
        COMMAND "${PY_EXE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/tec_v3/test_devsim_finfet.py")
    set_tests_properties(devsim_finfet_quantum_tests PROPERTIES TIMEOUT 60)
    add_test(NAME no_tec_branding_tests
        COMMAND "${PY_EXE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_no_tec_branding.py")
endif()

add_executable(ms14_pdsprj_writer_tests tests/ms14_pdsprj_writer_tests.cpp)
target_link_libraries(ms14_pdsprj_writer_tests PRIVATE labengine)
if(MSVC)
    target_compile_options(ms14_pdsprj_writer_tests PRIVATE /permissive- /Zc:__cplusplus /utf-8)
endif()
add_test(NAME ms14_pdsprj_writer_tests COMMAND ms14_pdsprj_writer_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(stl_repair_tests tests/stl_repair_tests.cpp)
target_link_libraries(stl_repair_tests PRIVATE labengine)
if(MSVC)
    target_compile_options(stl_repair_tests PRIVATE /permissive- /Zc:__cplusplus /utf-8)
endif()
add_test(NAME stl_repair_tests COMMAND stl_repair_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(pcb_multilayer_impedance_tests tests/pcb_multilayer_impedance_tests.cpp)
target_link_libraries(pcb_multilayer_impedance_tests PRIVATE labengine)
if(MSVC)
    target_compile_options(pcb_multilayer_impedance_tests PRIVATE /permissive- /Zc:__cplusplus /utf-8)
endif()
add_test(NAME pcb_multilayer_impedance_tests COMMAND pcb_multilayer_impedance_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(plc_modbus_tcp_tests tests/plc_modbus_tcp_tests.cpp)
target_link_libraries(plc_modbus_tcp_tests PRIVATE labengine)
if(MSVC)
    target_compile_options(plc_modbus_tcp_tests PRIVATE /permissive- /Zc:__cplusplus /utf-8)
endif()
add_test(NAME plc_modbus_tcp_tests COMMAND plc_modbus_tcp_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(plc_opcua_tcp_tests tests/plc_opcua_tcp_tests.cpp)
target_link_libraries(plc_opcua_tcp_tests PRIVATE labengine)
if(MSVC)
    target_compile_options(plc_opcua_tcp_tests PRIVATE /permissive- /Zc:__cplusplus /utf-8)
endif()
add_test(NAME plc_opcua_tcp_tests COMMAND plc_opcua_tcp_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(fpga_synthesis_tests tests/fpga_synthesis_tests.cpp)
target_link_libraries(fpga_synthesis_tests PRIVATE labengine)
if(MSVC)
    target_compile_options(fpga_synthesis_tests PRIVATE /permissive- /Zc:__cplusplus /utf-8)
endif()
add_test(NAME fpga_synthesis_tests COMMAND fpga_synthesis_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
set_tests_properties(fpga_synthesis_tests PROPERTIES TIMEOUT 90)
add_test(NAME fpga_ice40_bitstream_roundtrip
    COMMAND fpga_synthesis_tests --ice40-roundtrip-only
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
set_tests_properties(fpga_ice40_bitstream_roundtrip PROPERTIES TIMEOUT 150 RUN_SERIAL TRUE)

add_executable(fem_curved_p2_tests tests/fem_curved_p2_tests.cpp)
target_link_libraries(fem_curved_p2_tests PRIVATE labengine)
if(MSVC)
    target_compile_options(fem_curved_p2_tests PRIVATE /permissive- /Zc:__cplusplus /utf-8)
endif()
add_test(NAME fem_curved_p2_tests COMMAND fem_curved_p2_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

foreach(module scada_bus em_fem_adaptive quantum_tcad fpga_synth_pnr)
    set(module_test "${module}_tests")
    add_executable(${module_test} "tests/${module_test}.cpp")
    target_link_libraries(${module_test} PRIVATE labengine)
    if(MSVC)
        target_compile_options(${module_test} PRIVATE /permissive- /Zc:__cplusplus /utf-8)
    endif()
    add_test(NAME ${module_test} COMMAND ${module_test} WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(${module_test} PROPERTIES TIMEOUT 90)
endforeach()
set_tests_properties(scada_bus_tests PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
set_tests_properties(fpga_synth_pnr_tests PROPERTIES TIMEOUT 540 RUN_SERIAL TRUE)

add_executable(bench_arbitrary_fault_physics_tests tests/bench_arbitrary_fault_physics_tests.cpp)
target_link_libraries(bench_arbitrary_fault_physics_tests PRIVATE labengine)
if(MSVC)
    target_compile_options(bench_arbitrary_fault_physics_tests PRIVATE /permissive- /Zc:__cplusplus /utf-8)
endif()
add_test(NAME bench_arbitrary_fault_physics_tests COMMAND bench_arbitrary_fault_physics_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(el2110_empty_bench_guides_tests tests/el2110_empty_bench_guides_tests.cpp)
target_link_libraries(el2110_empty_bench_guides_tests PRIVATE labengine)
if(MSVC)
    target_compile_options(el2110_empty_bench_guides_tests PRIVATE /permissive- /Zc:__cplusplus /utf-8)
endif()
add_test(NAME el2110_empty_bench_guides_tests COMMAND el2110_empty_bench_guides_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
set_tests_properties(el2110_empty_bench_guides_tests PROPERTIES TIMEOUT 120)

add_executable(plan809_curriculum_traceability_tests tests/plan809_curriculum_traceability_tests.cpp)
target_link_libraries(plan809_curriculum_traceability_tests PRIVATE labengine)
if(MSVC)
    target_compile_options(plan809_curriculum_traceability_tests PRIVATE /permissive- /Zc:__cplusplus /utf-8)
endif()
add_test(NAME plan809_curriculum_traceability_tests COMMAND plan809_curriculum_traceability_tests WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
set_tests_properties(plan809_curriculum_traceability_tests PROPERTIES TIMEOUT 180)

if(PY_EXE AND TARGET lab_3d AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_scope_ref_and_guides.py")
    add_test(NAME lab3d_scope_ref_and_guides_tests
        COMMAND "${PY_EXE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_scope_ref_and_guides.py"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(lab3d_scope_ref_and_guides_tests PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
endif()

# Integration gates for the shared source tree. Keep these after all test declarations.
add_executable(waveform_stats_tests tests/waveform_stats_tests.cpp)
target_link_libraries(waveform_stats_tests PRIVATE labengine)
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    target_compile_options(waveform_stats_tests PRIVATE /permissive- /Zc:__cplusplus /utf-8)
    if(EL2110_ENABLE_SANITIZERS)
        target_compile_options(waveform_stats_tests PRIVATE /fsanitize=address)
    endif()
endif()
add_test(NAME waveform_stats_tests COMMAND waveform_stats_tests)

add_executable(trace_interval_tests tests/trace_interval_tests.cpp)
target_include_directories(trace_interval_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
if(MSVC)
    target_compile_options(trace_interval_tests PRIVATE /permissive- /Zc:__cplusplus /utf-8)
endif()
add_test(NAME trace_interval_tests COMMAND trace_interval_tests)

if(PY_EXE AND CMAKE_EXPORT_COMPILE_COMMANDS AND CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
    set(integration_qt_arg)
    if(TARGET lab_3d)
        set(integration_qt_arg --qt)
    endif()
    set(integration_command "${PY_EXE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/audit_source_integration.py"
        --root "${CMAKE_CURRENT_SOURCE_DIR}" --build "${CMAKE_CURRENT_BINARY_DIR}"
        --ctest "${CMAKE_CTEST_COMMAND}" ${integration_qt_arg})
    add_custom_target(source_integration_check ALL COMMAND ${integration_command} VERBATIM)
    add_test(NAME source_integration_gate COMMAND ${integration_command})
    add_test(NAME reference_traceability COMMAND "${PY_EXE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_reference_traceability.py")
    if(TARGET lab_3d)
        add_test(NAME lab3d_empty_startup COMMAND "${PY_EXE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_reference_traceability.py" --startup-exe $<TARGET_FILE:lab_3d>)
        set_tests_properties(lab3d_empty_startup PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
    endif()
    add_test(NAME source_integration_checks_tests COMMAND "${PY_EXE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_source_integration.py")
    if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja" AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ninja_header_deps.py")
        add_test(NAME ninja_header_deps_tests COMMAND "${PY_EXE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ninja_header_deps.py"
            --root "${CMAKE_CURRENT_SOURCE_DIR}" --build "${CMAKE_CURRENT_BINARY_DIR}")
        set_tests_properties(ninja_header_deps_tests PROPERTIES RUN_SERIAL TRUE)
    endif()
endif()

# CTest selective execution labels (non-invasive: default `ctest` still runs all tests)
foreach(_t IN ITEMS engine_tests hdg_out1_fsk_tests hdg_scpi_mod_tests gdm_scpi_tests
                    breadboard_plan_tests breadboard_verify_tests breadboard_reception_tests
                    ai_key_rotation_tests lm3914_tests arduino_uno_tests fases3_5_physics_tests
                    kicad_exporter_tests tec_labs_catalog_tests gds_menu_model_tests
                    tec_curriculum_tests importers_core_tests ac_bode_power_pv_tests
                    importers_ms14_pdsprj_tests digital_verilog_riscv_tests control_slx_matlab_tests
                    signals_em_community_tests universal_interoperability_v3_tests
                    master_catalog_multidomain_v4_tests advanced_multidomain_solvers_tests
                    multiarch_bom_v4_tests qa_panel_instruments_tests instrument_full_panel_manual_parity_tests ne555_lm3914_live_transistor_tests
                    ms14_pdsprj_writer_tests stl_repair_tests pcb_multilayer_impedance_tests
                    plc_modbus_tcp_tests plc_opcua_tcp_tests fem_curved_p2_tests
                    em_fem_adaptive_tests quantum_tcad_tests bench_arbitrary_fault_physics_tests
                    waveform_stats_tests trace_interval_tests js_oracle_tests no_tec_branding_tests
                    source_integration_gate source_integration_checks_tests reference_traceability)
    if(TEST ${_t})
        set_tests_properties(${_t} PROPERTIES LABELS "fast;engine")
    endif()
endforeach()
foreach(_t IN ITEMS importers_ms14_pdsprj_tests ms14_pdsprj_writer_tests stl_repair_tests
                    universal_interoperability_v3_tests kicad_exporter_tests kicad_cli_verify
                    pcb_multilayer_impedance_tests tec_v3_interoperability native_external_adapters_tests
                    v3_roundtrip_and_parity_tests)
    if(TEST ${_t})
        set_property(TEST ${_t} APPEND PROPERTY LABELS "interop")
    endif()
endforeach()
foreach(_t IN ITEMS firmware_host_profile_tests firmware_bridge_tests gds_parity_tests
                    nanovna_firmware_tests tinysa_firmware_tests lab3d_nanovna_live_tests
                    lab3d_tinysa_live_tests lab3d_passive_vna_tests lab3d_firmware_bus_inventory_tests)
    if(TEST ${_t})
        set_property(TEST ${_t} APPEND PROPERTY LABELS "firmware_vm")
    endif()
endforeach()
foreach(_t IN ITEMS lab3d_ui_qt_events lab3d_curriculum_resources_ui lab3d_workshop
                    lab3d_package lab3d_schematic lab3d_schematic_n04 lab3d_live_sync lab3d_reference_workflow
                    lab3d_asymmetric_workflow lab3d_bode_ui lab3d_workshop_visual
                    lab3d_gdm_virtual_fuse lab3d_arduino_p2_ui lab3d_fitted_terminals
                    lab3d_arbitrary_fault_repair_tests lab3d_live_rework lab3d_scope_ref_and_guides_tests
                    lab3d_empty_startup lab3d_preferences_qml lab3d_three_phase_qml lab3d_bode_qml lab3d_digital_waveform_qml
                    lab3d_schematic_drawing_qml lab3d_gdsii_qml lab3d_arduino_bench_qml lab3d_multiarch_bom_qml
                    lab3d_connection_inspector_qml)
    if(TEST ${_t})
        set_property(TEST ${_t} APPEND PROPERTY LABELS "gui_3d")
    endif()
endforeach()
foreach(_t IN ITEMS lab3d_external_os_input_tests lab3d_input_routing_tests)
    if(TEST ${_t})
        set_property(TEST ${_t} APPEND PROPERTY LABELS "os_input")
    endif()
endforeach()
