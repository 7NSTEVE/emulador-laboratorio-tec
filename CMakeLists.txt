cmake_minimum_required(VERSION 3.20)
project(EmuladorLaboratorioTEC CXX)

# No standard decay or GNU extensions. Qt is an imported binary dependency.
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
option(LAB_REQUIRE_QT "Require both desktop applications (Widgets and Quick 3D)" OFF)

# CMake 4.3 maps 23 to c++latest on MSVC. On 19.44 this selects 202400L,
# not 202302L. Replace that mapping in this directory only; never stack /std.
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" AND MSVC_VERSION EQUAL 1944
   AND CMAKE_CXX23_STANDARD_COMPILE_OPTION MATCHES "latest")
    set(CMAKE_CXX23_STANDARD_COMPILE_OPTION "-std:c++23preview")
endif()

add_library(labengine
    src/engine.cpp
    src/lab_circuit.cpp
    src/spice_netlist.cpp
    src/ngspice_backend.cpp
    src/ai/secret_vault.cpp
    src/ai/provider_presets.cpp
    src/ai/key_ring.cpp
)
target_include_directories(labengine PUBLIC src)
target_compile_features(labengine PUBLIC cxx_std_23)
if(WIN32)
    target_link_libraries(labengine PUBLIC advapi32 crypt32 winhttp)
endif()

enable_testing()
add_executable(divisor_cli src/divisor_cli.cpp)
target_link_libraries(divisor_cli PRIVATE labengine)

add_executable(lab_cli src/lab_cli.cpp)
target_link_libraries(lab_cli PRIVATE labengine)

add_executable(engine_tests tests/engine_tests.cpp)
target_link_libraries(engine_tests PRIVATE labengine)
add_test(NAME engine_tests COMMAND engine_tests)

add_executable(ai_key_rotation_tests tests/ai_key_rotation_tests.cpp)
target_link_libraries(ai_key_rotation_tests PRIVATE labengine)
add_test(NAME ai_key_rotation_tests COMMAND ai_key_rotation_tests)

find_package(Qt6 COMPONENTS Widgets Quick QuickControls2 Quick3D Quick3DAssetUtils Network QUIET)
if(Qt6Widgets_FOUND AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
    set(CMAKE_AUTOMOC ON)
    add_executable(lab_gui WIN32 src/main.cpp)
    target_link_libraries(lab_gui PRIVATE labengine Qt6::Widgets)
endif()

if(Qt6Quick3D_FOUND AND Qt6Quick3DAssetUtils_FOUND AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/lab_3d/main.cpp)
    set(CMAKE_AUTOMOC ON)
    set(CMAKE_AUTORCC ON)
    add_executable(lab_3d
        src/lab_3d/main.cpp
        src/lab_3d/LabBridge.cpp
        src/lab_3d/ManifestLoader.cpp
        src/lab_3d/ScreenRenderer.cpp
        src/lab_3d/AiAgentManager.cpp
        src/lab_3d/LiveControlServer.cpp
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
    add_custom_command(TARGET lab_3d POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/blender/assets"
            "$<TARGET_FILE_DIR:lab_3d>/assets"
        COMMENT "Empaquetando assets GLB/HDR y scene_manifest.json junto a lab_3d"
    )
endif()

if(LAB_REQUIRE_QT AND (NOT TARGET lab_gui OR NOT TARGET lab_3d))
    message(FATAL_ERROR "Desktop build requires both lab_gui and lab_3d. Check Qt6 Widgets, Quick, QuickControls2, Quick3D and Quick3DAssetUtils.")
endif()
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    foreach(app IN ITEMS labengine divisor_cli lab_cli engine_tests ai_key_rotation_tests lab_gui lab_3d)
        if(TARGET ${app})
            target_compile_options(${app} PRIVATE /permissive- /Zc:__cplusplus /utf-8)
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
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_analytical_crosscheck.py")
        add_test(NAME analytical_crosscheck COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_analytical_crosscheck.py")
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ngspice_crosscheck.py")
        add_test(NAME ngspice_crosscheck_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ngspice_crosscheck.py")
    endif()
    if(TARGET lab_3d AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_anchors.py")
        add_test(NAME lab3d_support_contact COMMAND "${PY_EXE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_supports.py" "$<TARGET_FILE_DIR:lab_3d>/assets")
        add_test(NAME lab3d_anchors COMMAND "${PY_EXE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_anchors.py" "$<TARGET_FILE_DIR:lab_3d>/assets")
    endif()
    if(TARGET lab_3d AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_packaging.py")
        add_test(NAME lab3d_packaging_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_packaging.py" "$<TARGET_FILE:lab_3d>")
    endif()
    if(TARGET lab_3d AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_mcp_live_bridge.py")
        add_test(NAME mcp_live_bridge_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_mcp_live_bridge.py")
    endif()
    if(TARGET lab_3d AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_external_os_input.py")
        add_test(NAME lab3d_external_os_input_tests COMMAND ${PY_EXE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lab3d_external_os_input.py")
    endif()
endif()
if(TARGET lab_3d)
    add_test(NAME lab3d_ui_qt_events
             COMMAND $<TARGET_FILE:lab_3d> --ui-test "${CMAKE_CURRENT_SOURCE_DIR}/evidencias/interacciones/ui_run")
endif()
