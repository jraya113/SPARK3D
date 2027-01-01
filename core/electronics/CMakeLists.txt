find_package(nlohmann_json CONFIG REQUIRED)

# Runs programs of programmable logic controllers. The app checks programs with it, and the program
# that simulates circuits runs them.
add_library(spark3d_plc STATIC
    plc/plc_blocks.cpp
    plc/plc_compiler.cpp
    plc/plc_lexer.cpp
    plc/plc_declarations.cpp
    plc/plc_tasks.cpp
    plc/plc_statements.cpp
    plc/plc_expressions.cpp
    plc/plc_functions.cpp
    plc/plc_runner.cpp
)
add_library(spark3d::plc ALIAS spark3d_plc)
target_include_directories(spark3d_plc
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/plc
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../io/src # Only for text_parsing.hpp, which needs no library
)
target_link_libraries(spark3d_plc PUBLIC spark3d_compile_options)
target_compile_features(spark3d_plc PUBLIC cxx_std_20)

add_library(spark3d_electronics STATIC
    src/board_update.cpp
    src/circuit.cpp
    src/circuit_run.cpp
    src/component_models.cpp
    src/controllers.cpp
    src/device.cpp
    src/displays.cpp
    src/esp32_chips.cpp
    src/heat.cpp
    src/kicad_board.cpp
    src/kicad_cli.cpp
    src/kicad_libraries.cpp
    src/kicad_library_names.cpp
    src/kicad_library_table.cpp
    src/kicad_project.cpp
    src/kicad_windows.cpp
    src/loads.cpp
    src/pi_computer.cpp
    src/pico_chip.cpp
    src/plc.cpp
    src/plc_device.cpp
    src/plc_examples.cpp
    src/renode_chips.cpp
    src/simulator_programs.cpp
    src/wiring.cpp
)
add_library(spark3d::electronics ALIAS spark3d_electronics)

target_include_directories(spark3d_electronics
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../io/src # Only for text_parsing.hpp, which needs no library
)

target_link_libraries(spark3d_electronics
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        spark3d::package
        spark3d::plc
        spark3d::process
        nlohmann_json::nlohmann_json
)

target_compile_features(spark3d_electronics PUBLIC cxx_std_20)

# Turning a board into a device reads STEP files, which needs the I/O pipeline.
if(TARGET spark3d::io)
    target_sources(spark3d_electronics PRIVATE src/kicad_device.cpp)
    target_link_libraries(spark3d_electronics PRIVATE spark3d::io)
endif()

# The program that simulates circuits. It is separate from the app: see circuit_program.cpp.
find_path(SPARK3D_NGSPICE_INCLUDE_DIR ngspice/sharedspice.h)
find_library(SPARK3D_NGSPICE_LIBRARY ngspice)
if(SPARK3D_NGSPICE_INCLUDE_DIR AND SPARK3D_NGSPICE_LIBRARY)
    add_executable(spark3d_circuit_program program/circuit_program.cpp program/outside_program.cpp program/renode_link.cpp)
    # The app looks for it in its own folder.
    set_target_properties(spark3d_circuit_program PROPERTIES
        OUTPUT_NAME "spark3d-circuit"
        RUNTIME_OUTPUT_DIRECTORY "${SPARK3D_BINARY_DIR}/ui/shell"
    )
    target_include_directories(spark3d_circuit_program SYSTEM PRIVATE "${SPARK3D_NGSPICE_INCLUDE_DIR}")
    target_link_libraries(spark3d_circuit_program
        PRIVATE
            spark3d_compile_options
            spark3d::plc
            nlohmann_json::nlohmann_json
            "${SPARK3D_NGSPICE_LIBRARY}"
    )
    target_compile_features(spark3d_circuit_program PRIVATE cxx_std_20)
    target_include_directories(spark3d_circuit_program PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/avr")
    target_link_libraries(spark3d_circuit_program PRIVATE ${CMAKE_DL_LIBS})
    if(WIN32)
        target_link_libraries(spark3d_circuit_program PRIVATE ws2_32) # Speaks with Renode and Node.js over a connection
    endif()
    include(AvrLibrary.cmake)
    include(PicoFiles.cmake)
    include(PiFiles.cmake)
    include(Esp32Library.cmake)
elseif(SPARK3D_REQUIRE_DEPS AND NOT SPARK3D_MOBILE)
    message(FATAL_ERROR "ngspice was not found (SPARK3D_REQUIRE_DEPS)")
else()
    message(STATUS "ngspice was not found: circuits cannot be simulated")
endif()
