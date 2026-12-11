cmake_minimum_required(VERSION 3.20)
project(EmuladorLaboratorioTEC CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(labengine src/engine.cpp src/lab_circuit.cpp)
target_include_directories(labengine PUBLIC src)

enable_testing()
add_executable(divisor_cli src/divisor_cli.cpp)
target_link_libraries(divisor_cli PRIVATE labengine)

add_executable(lab_cli src/lab_cli.cpp)
target_link_libraries(lab_cli PRIVATE labengine)

add_executable(engine_tests tests/engine_tests.cpp)
target_link_libraries(engine_tests PRIVATE labengine)
add_test(NAME engine_tests COMMAND engine_tests)

find_package(Qt6 COMPONENTS Widgets Quick QuickControls2 Quick3D Quick3DAssetUtils QUIET)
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
        src/lab_3d/ScreenRenderer.cpp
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
    )
endif()
