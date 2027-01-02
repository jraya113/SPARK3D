# Builds the library that runs programs of microcontrollers, beside the circuit program.
# Sets SPARK3D_AVR_LIBRARY, or leaves it empty when there is no GCC for it.
set(_folder "${SPARK3D_BINARY_DIR}/ui/shell")
set(SPARK3D_AVR_LIBRARY "")

if(MSVC)
    # simavr needs GCC. On Windows that is MinGW-w64.
    find_program(SPARK3D_MINGW_GCC
        NAMES x86_64-w64-mingw32-gcc gcc
        HINTS "C:/mingw64/bin" "C:/msys64/mingw64/bin" "C:/msys64/ucrt64/bin")
    if(SPARK3D_MINGW_GCC)
        include(ExternalProject)
        ExternalProject_Add(spark3d_avr_library
            SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/avr"
            BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/avr"
            CMAKE_GENERATOR Ninja
            # The environment of Microsoft's compiler names it as the C compiler.
            CMAKE_ARGS
                "-DCMAKE_C_COMPILER:FILEPATH=${SPARK3D_MINGW_GCC}"
                "-DCMAKE_MAKE_PROGRAM:FILEPATH=${CMAKE_MAKE_PROGRAM}"
                -DCMAKE_BUILD_TYPE:STRING=Release
                "-DSPARK3D_AVR_OUTPUT_DIR:PATH=${_folder}"
            BUILD_ALWAYS ON
            BUILD_BYPRODUCTS "${_folder}/spark3d-avr.dll"
            INSTALL_COMMAND ""
        )
        add_dependencies(spark3d_circuit_program spark3d_avr_library)
        set(SPARK3D_AVR_LIBRARY "${_folder}/spark3d-avr.dll")
    elseif(SPARK3D_REQUIRE_DEPS)
        message(FATAL_ERROR "MinGW-w64 GCC was not found. It builds simavr (SPARK3D_REQUIRE_DEPS)")
    else()
        message(STATUS "MinGW-w64 GCC was not found: programs of microcontrollers cannot be simulated")
    endif()
else()
    enable_language(C)
    set(SPARK3D_AVR_OUTPUT_DIR "${_folder}" CACHE PATH "Where the library with simavr goes" FORCE)
    add_subdirectory(avr)
    add_dependencies(spark3d_circuit_program spark3d_avr_bridge)
    set(SPARK3D_AVR_LIBRARY "$<TARGET_FILE:spark3d_avr_bridge>")
endif()

# For the installation of the app.
set_property(GLOBAL PROPERTY SPARK3D_AVR_LIBRARY "${SPARK3D_AVR_LIBRARY}")
