cmake_minimum_required(VERSION 3.28)

# The version is the year, the month, and the number of the build in that month, without zeros in front:
# 2027.1.1 is the first build of January 2027. Spark Vault has the same number.
project(
    SPARK3D
    VERSION 2027.1.1
    DESCRIPTION "Modular C++20 CAD/CAE platform with headless engine, VTK+OCCT viewport, and switchable Qt 6 UI"
    LANGUAGES C CXX
)

# ------------------------------------------------------------------------------
# Language & compiler baseline (strict C++20, zero compiler warnings)
# ------------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Stops a program at the first memory error or undefined step in SPARK3D's own code. The libraries are not
# built with it, so an error inside them only shows when it crashes. For tests, never for a release.
option(SPARK3D_MEMORY_CHECKS "Build with the address and undefined behavior checks (GCC and Clang only)" OFF)

add_library(spark3d_compile_options INTERFACE)
if(MSVC)
    # Without /utf-8, "\u00b1" becomes one byte of the computer's own code page.
    target_compile_options(spark3d_compile_options INTERFACE /W4 /WX /permissive- /Zc:__cplusplus /utf-8)
    # Stops calls to addresses that are not the start of a function. The other protections are on already.
    target_compile_options(spark3d_compile_options INTERFACE $<$<CONFIG:Release>:/guard:cf>)
    target_link_options(spark3d_compile_options INTERFACE $<$<CONFIG:Release>:/guard:cf>)
else()
    target_compile_options(spark3d_compile_options INTERFACE -Wall -Wextra -Wpedantic -Werror)
endif()
if(SPARK3D_MEMORY_CHECKS)
    if(MSVC)
        message(FATAL_ERROR "SPARK3D_MEMORY_CHECKS needs GCC or Clang")
    endif()
    set(_spark3d_checks -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
    target_compile_options(spark3d_compile_options INTERFACE ${_spark3d_checks})
    target_link_options(spark3d_compile_options INTERFACE ${_spark3d_checks})
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        # Notes which lines ran, so that spark3d_damage_search finds files that reach new ones.
        target_compile_options(spark3d_compile_options INTERFACE -fsanitize=fuzzer-no-link)
        target_compile_options(spark3d_compile_options INTERFACE
            "-fsanitize-ignorelist=${CMAKE_CURRENT_SOURCE_DIR}/cmake/memory_checks_ignore.txt")
    endif()
    # Also finds an index past the end of a vector that has room to spare.
    target_compile_definitions(spark3d_compile_options INTERFACE _GLIBCXX_ASSERTIONS SPARK3D_MEMORY_CHECKS)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Ubuntu's GCC does this by itself, other compilers don't. Some of them set _FORTIFY_SOURCE
    # already, and setting it twice is a warning.
    target_compile_options(spark3d_compile_options INTERFACE
        -fstack-protector-strong
        "$<$<CONFIG:Release,RelWithDebInfo>:SHELL:-U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3>"
    )
    target_link_options(spark3d_compile_options INTERFACE "LINKER:-z,relro,-z,now")
endif()

# ------------------------------------------------------------------------------
# Build options
# ------------------------------------------------------------------------------
set(SPARK3D_RELEASE "" CACHE STRING
    "The tag of the release that this build becomes, such as v2027.1.1. Updates and About need it. Empty for all other builds")
if(NOT SPARK3D_RELEASE STREQUAL "" AND NOT SPARK3D_RELEASE MATCHES "^v${PROJECT_VERSION}(-[0-9A-Za-z.-]+)?$")
    message(FATAL_ERROR "SPARK3D_RELEASE is ${SPARK3D_RELEASE}, but the version in this file is ${PROJECT_VERSION}.")
endif()
option(SPARK3D_BUILD_UI "Build Qt 6 viewport and desktop/tablet/shell targets" ON)
option(SPARK3D_DEFAULT_TABLET_MODE
    "Launch Tablet (Shapr3D QML) mode by default instead of Desktop (Inventor) mode"
    OFF
)
option(SPARK3D_BUILD_TESTS "Build GoogleTest headless regression tests" ON)
option(SPARK3D_BUILD_EXTERNAL_SOLVERS
    "Configure unaltered /external submodule libslvs via ExternalProject"
    ON
)
option(SPARK3D_REQUIRE_DEPS
    "Fail configure if a dependency is missing or a component would be skipped (used by CI)"
    OFF
)

set(SPARK3D_MOBILE OFF)
if(ANDROID OR IOS)
    set(SPARK3D_MOBILE ON)
endif()
if(ANDROID)
    # Qt for Android is built without zstd, so it cannot read resources packed with it.
    list(APPEND CMAKE_AUTORCC_OPTIONS --no-zstd)
    # Keeps the folders of the computer that builds the app out of the app.
    add_compile_options(
        "-ffile-prefix-map=${SPARK3D_SOURCE_DIR}=/spark3d"
        "-ffile-prefix-map=${SPARK3D_BINARY_DIR}=/spark3d/build"
    )
endif()

if(SPARK3D_MOBILE AND SPARK3D_BUILD_TESTS)
    message(STATUS "SPARK3D: The unit tests run on the build machine, so they are off for ${CMAKE_SYSTEM_NAME}")
    set(SPARK3D_BUILD_TESTS OFF CACHE BOOL "" FORCE)
endif()

set(_spark3d_find_mode QUIET)
set(_spark3d_find_program_mode "")
if(SPARK3D_REQUIRE_DEPS)
    set(_spark3d_find_mode REQUIRED)
    set(_spark3d_find_program_mode REQUIRED)
endif()

# ------------------------------------------------------------------------------
# Manifest dependencies (consumed from vcpkg.json via CMAKE_TOOLCHAIN_FILE)
# ------------------------------------------------------------------------------
find_package(OpenCASCADE CONFIG ${_spark3d_find_mode})
find_package(VTK CONFIG ${_spark3d_find_mode})
if(NOT SPARK3D_MOBILE)
    find_package(gmsh CONFIG ${_spark3d_find_mode})
    if(SPARK3D_MEMORY_CHECKS)
        # This option of Gmsh for the linker would hide the memory functions of the checks, and the programs would not start.
        foreach(_spark3d_gmsh gmsh::shared gmsh::lib)
            if(TARGET ${_spark3d_gmsh})
                get_target_property(_spark3d_links ${_spark3d_gmsh} INTERFACE_LINK_LIBRARIES)
                if(_spark3d_links)
                    string(REPLACE "-Wl,--exclude-libs,ALL" "" _spark3d_links "${_spark3d_links}")
                    set_target_properties(${_spark3d_gmsh} PROPERTIES INTERFACE_LINK_LIBRARIES "${_spark3d_links}")
                endif()
            endif()
        endforeach()
    endif()
    # Joins and cuts meshes. Without it, the commands that need it say so.
    find_package(manifold CONFIG ${_spark3d_find_mode})
    # Only headers, for finding shapes in 3D scans. Without them, Find Regions says so. Its own package
    # would also look for GMP and MPFR, which nothing here needs.
    find_path(SPARK3D_CGAL_INCLUDE_DIR CGAL/Shape_detection/Efficient_RANSAC.h)
    find_path(SPARK3D_BOOST_INCLUDE_DIR boost/version.hpp)
    if(SPARK3D_REQUIRE_DEPS AND NOT (SPARK3D_CGAL_INCLUDE_DIR AND SPARK3D_BOOST_INCLUDE_DIR))
        message(FATAL_ERROR "SPARK3D_REQUIRE_DEPS is ON, but the headers of CGAL and Boost were not found")
    endif()
    find_package(JSBSim CONFIG ${_spark3d_find_mode})
    # Moves the parts of assemblies under forces. V-HACD is one header; it divides parts into convex pieces.
    find_package(Chrono CONFIG ${_spark3d_find_mode})
    find_path(SPARK3D_VHACD_INCLUDE_DIR VHACD.h)
    if(SPARK3D_REQUIRE_DEPS AND NOT SPARK3D_VHACD_INCLUDE_DIR)
        message(FATAL_ERROR "SPARK3D_REQUIRE_DEPS is ON, but the header of V-HACD was not found")
    endif()
    find_package(flow5 CONFIG ${_spark3d_find_mode})
    # Reads and writes Excel files. Its package names these libraries but does not look for them.
    find_package(pugixml CONFIG ${_spark3d_find_mode})
    find_package(miniz CONFIG ${_spark3d_find_mode})
    if(WIN32)
        find_package(boost_nowide CONFIG ${_spark3d_find_mode})
    endif()
    find_package(OpenXLSX CONFIG ${_spark3d_find_mode})
    # For the PDM server. Qt uses it too.
    find_package(OpenSSL ${_spark3d_find_mode} COMPONENTS Crypto)
endif()
if(NOT IOS) # For a PDM vault. Qt uses it too.
    find_package(SQLite3 ${_spark3d_find_mode})
endif()
# Makes photorealistic pictures faster. Without it, the renderer uses its own code.
if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(embree 4 CONFIG ${_spark3d_find_mode})
endif()
find_package(lib3mf CONFIG ${_spark3d_find_mode})
find_package(unofficial-libharu CONFIG QUIET)
if(NOT unofficial-libharu_FOUND)
    find_package(hpdf CONFIG QUIET)
endif()
if(NOT unofficial-libharu_FOUND AND NOT hpdf_FOUND)
    find_package(libharu CONFIG ${_spark3d_find_mode})
endif()
find_package(nlohmann_json CONFIG ${_spark3d_find_mode})
# Draws pages of PDF files for the previews of Spark Vault. Its package does not name the folder of its headers.
if(NOT IOS)
    find_package(unofficial-poppler CONFIG ${_spark3d_find_mode})
    find_path(SPARK3D_POPPLER_INCLUDE_DIR poppler/cpp/poppler-document.h)
    if(TARGET unofficial::poppler::poppler-cpp AND SPARK3D_POPPLER_INCLUDE_DIR)
        add_library(spark3d_poppler INTERFACE)
        target_include_directories(spark3d_poppler SYSTEM INTERFACE "${SPARK3D_POPPLER_INCLUDE_DIR}")
        target_link_libraries(spark3d_poppler INTERFACE unofficial::poppler::poppler-cpp)
    elseif(SPARK3D_REQUIRE_DEPS)
        message(FATAL_ERROR "SPARK3D_REQUIRE_DEPS is ON, but poppler-cpp was not found")
    endif()
endif()
if(ANDROID)
    find_package(whisper CONFIG QUIET)
else()
    find_package(whisper CONFIG ${_spark3d_find_mode})
endif()

if(SPARK3D_BUILD_TESTS)
    enable_testing()
    find_package(GTest CONFIG ${_spark3d_find_mode})
endif()

if(SPARK3D_BUILD_UI)
    find_package(
        Qt6
        COMPONENTS Widgets Qml Quick QuickControls2 QuickWidgets OpenGLWidgets Svg
        OPTIONAL_COMPONENTS Multimedia WebSockets PrintSupport
        ${_spark3d_find_mode}
    )
    if(ANDROID AND Qt6_FOUND)
        qt_policy(SET QTP0002 NEW) # Paths for the packaging tool may be generator expressions
    endif()
    find_package(Qt6Keychain CONFIG QUIET)
    if(NOT SPARK3D_MOBILE) # Writes crash reports.
        find_package(sentry CONFIG ${_spark3d_find_mode})
    endif()

    # Without these three, microphone input, live solver logs and secret storage are left out of
    # the build. All are in vcpkg.json, so say when one was not found.
    set(_spark3d_missing_qt "")
    foreach(_target IN ITEMS Qt6::Multimedia Qt6::WebSockets Qt6Keychain::Qt6Keychain)
        if(NOT TARGET ${_target})
            list(APPEND _spark3d_missing_qt ${_target})
        endif()
    endforeach()
    if(_spark3d_missing_qt AND NOT SPARK3D_MOBILE)
        if(SPARK3D_REQUIRE_DEPS)
            message(FATAL_ERROR "SPARK3D_REQUIRE_DEPS is ON, but not found: ${_spark3d_missing_qt}")
        endif()
        message(WARNING "Not found, so the features that need them are off: ${_spark3d_missing_qt}")
    endif()
endif()

# ------------------------------------------------------------------------------
# Out-of-process external tools (pinned in tools-manifest.json)
# ------------------------------------------------------------------------------
set(_spark3d_tools_root "${SPARK3D_SOURCE_DIR}/toolchains")
# Takes the grain out of photorealistic pictures. The only one here that is linked: vcpkg does not
# have it. Without it, the renderer uses its own code.
if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(OpenImageDenoise 2.5 CONFIG ${_spark3d_find_mode}
        PATHS
            "${_spark3d_tools_root}/oidn/2.5.1/oidn-2.5.1.x64.windows"
            "${_spark3d_tools_root}/oidn/2.5.1/oidn-2.5.1.x86_64.linux"
    )
endif()
if(TARGET OpenImageDenoise)
    get_target_property(_spark3d_denoiser OpenImageDenoise IMPORTED_LOCATION_RELEASE)
    get_filename_component(SPARK3D_DENOISER_DIR "${_spark3d_denoiser}" DIRECTORY)
    if(WIN32)
        # Windows looks for DLLs beside the program. The parts for graphics cards are left out.
        foreach(_folder IN ITEMS ui/shell tests)
            file(COPY
                "${SPARK3D_DENOISER_DIR}/OpenImageDenoise.dll"
                "${SPARK3D_DENOISER_DIR}/OpenImageDenoise_core.dll"
                "${SPARK3D_DENOISER_DIR}/OpenImageDenoise_device_cpu.dll"
                "${SPARK3D_DENOISER_DIR}/tbb12.dll"
                DESTINATION "${SPARK3D_BINARY_DIR}/${_folder}")
        endforeach()
    endif()
endif()
find_program(SPARK3D_CCX_EXECUTABLE
    NAMES ccx ccx.exe
    HINTS "${_spark3d_tools_root}/calculix/2.24.0"
    PATH_SUFFIXES bin
)
# Converts DWG to DXF. Installed by the libdxfrw port in vcpkg.json and run as its own process.
if(NOT SPARK3D_MOBILE)
    find_program(SPARK3D_DWG2DXF_EXECUTABLE
        NAMES dwg2dxf
        HINTS "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools/libdxfrw"
        ${_spark3d_find_program_mode}
    )
endif()
find_program(SPARK3D_OPENFOAM_EXECUTABLE
    NAMES simpleFoam simpleFoam.exe
    HINTS "${_spark3d_tools_root}/openfoam/v2512"
    PATH_SUFFIXES bin platforms/linux64GccDPInt32Opt/bin
)

# ------------------------------------------------------------------------------
# Unaltered Git submodules in /external built out-of-process via ExternalProject
# (Prevents upstream CMake overrides from leaking into SPARK3D and isolates GPLv2)
# ------------------------------------------------------------------------------
set(_libslvs_src "${SPARK3D_SOURCE_DIR}/external/libslvs")
set(_spark3d_libslvs_present OFF)
if(EXISTS "${_libslvs_src}/CMakeLists.txt")
    set(_spark3d_libslvs_present ON)
endif()

set(SPARK3D_LIBSLVS_INSTALL_DIR "${SPARK3D_BINARY_DIR}/_external/libslvs-install"
    CACHE PATH "Install prefix of the unaltered SolveSpace libslvs build")

if(EXISTS "${SPARK3D_LIBSLVS_INSTALL_DIR}/include/slvs.h" AND
   (EXISTS "${SPARK3D_LIBSLVS_INSTALL_DIR}/lib/slvs.lib" OR
    EXISTS "${SPARK3D_LIBSLVS_INSTALL_DIR}/lib/libslvs.so" OR
    EXISTS "${SPARK3D_LIBSLVS_INSTALL_DIR}/lib/libslvs.a"))
    set(SPARK3D_LIBSLVS_INCLUDE_DIR "${SPARK3D_LIBSLVS_INSTALL_DIR}/include")
    if(IOS)
        add_library(spark3d_libslvs_imported STATIC IMPORTED GLOBAL)
    else()
        add_library(spark3d_libslvs_imported SHARED IMPORTED GLOBAL)
    endif()
    if(WIN32)
        find_file(SPARK3D_LIBSLVS_DLL
            NAMES slvs.dll
            PATHS
                "${SPARK3D_LIBSLVS_INSTALL_DIR}/bin"
                "${SPARK3D_LIBSLVS_INSTALL_DIR}/../libslvs/bin"
            NO_DEFAULT_PATH
        )
        set_target_properties(spark3d_libslvs_imported PROPERTIES
            IMPORTED_IMPLIB "${SPARK3D_LIBSLVS_INSTALL_DIR}/lib/slvs.lib"
        )
        if(SPARK3D_LIBSLVS_DLL)
            set_target_properties(spark3d_libslvs_imported PROPERTIES
                IMPORTED_LOCATION "${SPARK3D_LIBSLVS_DLL}"
            )
        endif()
    elseif(EXISTS "${SPARK3D_LIBSLVS_INSTALL_DIR}/lib/libslvs.so")
        set_target_properties(spark3d_libslvs_imported PROPERTIES
            IMPORTED_LOCATION "${SPARK3D_LIBSLVS_INSTALL_DIR}/lib/libslvs.so"
        )
    else()
        set_target_properties(spark3d_libslvs_imported PROPERTIES
            IMPORTED_LOCATION "${SPARK3D_LIBSLVS_INSTALL_DIR}/lib/libslvs.a"
        )
        if(EXISTS "${SPARK3D_LIBSLVS_INSTALL_DIR}/lib/libslvs_mimalloc.a")
            set_target_properties(spark3d_libslvs_imported PROPERTIES
                INTERFACE_LINK_LIBRARIES "${SPARK3D_LIBSLVS_INSTALL_DIR}/lib/libslvs_mimalloc.a"
            )
        endif()
    endif()
endif()

# On Windows, libslvs installs its import library but leaves the DLL in its build folder.
# InstallApp.cmake and InstallVaultApp.cmake look for it there.
set(SPARK3D_LIBSLVS_DLL_DIR "${SPARK3D_LIBSLVS_INSTALL_DIR}/bin")
if(SPARK3D_LIBSLVS_DLL)
    get_filename_component(SPARK3D_LIBSLVS_DLL_DIR "${SPARK3D_LIBSLVS_DLL}" DIRECTORY)
endif()

if(SPARK3D_BUILD_EXTERNAL_SOLVERS)
    include(ExternalProject)

    # SolveSpace libslvs (2D/3D constraint solver) — built strictly as library only
    if(_spark3d_libslvs_present)
        set(_libslvs_extra_args "")
        set(_libslvs_generator "")
        if(ANDROID)
            list(APPEND _libslvs_extra_args
                "-DCMAKE_TOOLCHAIN_FILE=${CMAKE_ANDROID_NDK}/build/cmake/android.toolchain.cmake"
                "-DANDROID_ABI=${ANDROID_ABI}"
                "-DANDROID_PLATFORM=${ANDROID_PLATFORM}"
                "-DANDROID_STL=c++_shared"
                # mimalloc otherwise uses ARMv8.1 instructions, which crash many older tablets.
                "-DMI_NO_OPT_ARCH=ON"
            )
        elseif(IOS)
            list(APPEND _libslvs_extra_args
                "-DCMAKE_SYSTEM_NAME=iOS"
                "-DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT}"
                "-DCMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}"
                "-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
                "-DCMAKE_PROJECT_solvespace_INCLUDE=${SPARK3D_SOURCE_DIR}/cmake/libslvs_static.cmake"
                "-DFORCE_VENDORED_Eigen3=ON"
                # Its allocator would use ARMv8.1 instructions, which iPads before the A11 chip don't have.
                "-DMI_NO_OPT_ARCH=ON"
            )
            set(_libslvs_generator CMAKE_GENERATOR Ninja)
        elseif(CMAKE_TOOLCHAIN_FILE)
            list(APPEND _libslvs_extra_args "-DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}")
        endif()
        if(UNIX AND NOT APPLE AND NOT ANDROID)
            list(APPEND _libslvs_extra_args
                "-DCMAKE_SHARED_LINKER_FLAGS=-Wl,--version-script=${SPARK3D_SOURCE_DIR}/cmake/libslvs_exports.map"
            )
        endif()
        ExternalProject_Add(
            spark3d_ext_libslvs
            SOURCE_DIR "${_libslvs_src}"
            BINARY_DIR "${SPARK3D_BINARY_DIR}/_external/libslvs"
            INSTALL_DIR "${SPARK3D_LIBSLVS_INSTALL_DIR}"
            EXCLUDE_FROM_ALL TRUE
            ${_libslvs_generator}
            CMAKE_ARGS
                -DCMAKE_BUILD_TYPE=$<CONFIG>
                -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
                -DENABLE_GUI=OFF
                -DENABLE_CLI=OFF
                -DENABLE_TESTS=OFF
                ${_libslvs_extra_args}
        )
    endif()
endif()

# ------------------------------------------------------------------------------
# Headless /core library
# ------------------------------------------------------------------------------
if(OpenCASCADE_FOUND)
    add_subdirectory(core)
endif()

# ------------------------------------------------------------------------------
# Services layer (MCP, AI, Voice, Cloud)
# ------------------------------------------------------------------------------
if(OpenCASCADE_FOUND AND nlohmann_json_FOUND)
    add_subdirectory(services)
endif()

# ------------------------------------------------------------------------------
# Unified VTK + OCCT TKIVtk viewport & dual-mode Qt 6 UI
# ------------------------------------------------------------------------------
set(_spark3d_has_tkivtk OFF)
if(OpenCASCADE_FOUND AND DEFINED OpenCASCADE_LIBRARY_DIR)
    if(EXISTS "${OpenCASCADE_LIBRARY_DIR}/TKIVtk.lib" OR
       EXISTS "${OpenCASCADE_LIBRARY_DIR}/libTKIVtk.so" OR
       EXISTS "${OpenCASCADE_LIBRARY_DIR}/libTKIVtk.a" OR
       EXISTS "${OpenCASCADE_LIBRARY_DIR}/libTKIVtk.dylib")
        set(_spark3d_has_tkivtk ON)
    endif()
endif()

# Photorealistic pictures. Needs neither VTK nor Qt.
if(OpenCASCADE_FOUND)
    add_subdirectory(viewport/render)
    if(NOT SPARK3D_MOBILE)
        add_subdirectory(scripts/startup_pictures) # Only built by its name
    endif()
endif()

if(VTK_FOUND)
    add_subdirectory(viewport)
endif()

if(SPARK3D_BUILD_UI AND OpenCASCADE_FOUND AND _spark3d_has_tkivtk AND VTK_FOUND AND Qt6_FOUND)
    add_library(spark3d_ui_registry STATIC
        ui/shell/include/spark3d/ui/shell/command_matching.hpp
        ui/shell/include/spark3d/ui/shell/command_registry.hpp
        ui/shell/include/spark3d/ui/shell/program_setup.hpp
        ui/shell/include/spark3d/ui/shell/ribbon_presets.hpp
        ui/shell/include/spark3d/ui/shell/stalled_thread.hpp
        ui/shell/include/spark3d/ui/shell/startup_options.hpp
        ui/shell/include/spark3d/ui/shell/workspace_host.hpp
        ui/shell/src/command_matching.cpp
        ui/shell/src/command_registry.cpp
        ui/shell/src/program_setup.cpp
        ui/shell/src/ribbon_presets.cpp
    )
    add_library(spark3d::ui_registry ALIAS spark3d_ui_registry)
    target_include_directories(spark3d_ui_registry PUBLIC ${SPARK3D_SOURCE_DIR}/ui/shell/include)
    target_link_libraries(spark3d_ui_registry PUBLIC spark3d_compile_options)
    target_compile_features(spark3d_ui_registry PUBLIC cxx_std_20)

    add_subdirectory(ui/files)
    add_subdirectory(ui/touch)
    add_subdirectory(ui/icons)
    add_subdirectory(ui/help)
    add_subdirectory(ui/sheets)
    add_subdirectory(ui/desktop)
    add_subdirectory(ui/tablet)
    if(TARGET spark3d::pdm_client)
        add_subdirectory(ui/vault)
    endif()
    add_subdirectory(ui/phone)
    add_subdirectory(ui/shell)
    if(TARGET spark3d::ui_vault_windows AND NOT IOS)
        add_subdirectory(ui/vault_app)
    endif()
elseif(SPARK3D_BUILD_UI)
    message(STATUS
        "SPARK3D: UI/viewport targets skipped (requires opencascade[vtk] TKIVtk=${_spark3d_has_tkivtk}, VTK=${VTK_FOUND}, Qt6=${Qt6_FOUND}).")
endif()

# ------------------------------------------------------------------------------
# Unit & regression tests (after core and viewport targets exist)
# ------------------------------------------------------------------------------
if(SPARK3D_BUILD_TESTS AND OpenCASCADE_FOUND AND GTest_FOUND)
    add_subdirectory(tests)
endif()

# ------------------------------------------------------------------------------
# With SPARK3D_REQUIRE_DEPS, a component that was left out is an error. Otherwise its tests
# would disappear without a trace and the build would still look green.
# ------------------------------------------------------------------------------
if(SPARK3D_REQUIRE_DEPS AND NOT SPARK3D_MOBILE)
    set(_spark3d_expected
        kernel rocketry document sketch mbd io mbd_step meshing solvers simulation assembly sheetmetal aircraft flight presentation
        aircraft_flight rocket_flight
        postproc automation mcp voice plugins
    )
    if(SPARK3D_BUILD_UI)
        list(APPEND _spark3d_expected scripting ai cloud pdm motors viewport ui_registry ui_desktop ui_tablet)
    endif()
    set(_spark3d_missing "")
    foreach(_component IN LISTS _spark3d_expected)
        if(NOT TARGET spark3d::${_component})
            list(APPEND _spark3d_missing ${_component})
        endif()
    endforeach()
    if(_spark3d_missing)
        list(JOIN _spark3d_missing ", " _spark3d_missing)
        message(FATAL_ERROR
            "SPARK3D_REQUIRE_DEPS is ON, but these components would be skipped: ${_spark3d_missing}.\n"
            "If sketch is missing, build the target spark3d_ext_libslvs and configure again.")
    endif()
endif()

# ------------------------------------------------------------------------------
# Configuration summary
# ------------------------------------------------------------------------------
message(STATUS "=== SPARK3D ${PROJECT_VERSION} Configuration Summary ===")
message(STATUS "  Platform / Arch       : ${CMAKE_SYSTEM_NAME} / ${CMAKE_SYSTEM_PROCESSOR}")
message(STATUS "  Compiler              : ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "  C++ Standard          : C++${CMAKE_CXX_STANDARD} (extensions: ${CMAKE_CXX_EXTENSIONS})")
message(STATUS "  vcpkg Manifest Mode   : ${VCPKG_MANIFEST_MODE}")
message(STATUS "  OpenCASCADE           : ${OpenCASCADE_FOUND}")
message(STATUS "  VTK                   : ${VTK_FOUND}")
message(STATUS "  Gmsh                  : ${gmsh_FOUND}")
if(NOT ANDROID)
    message(STATUS "  lib3mf                : ${lib3mf_FOUND}")
    message(STATUS "  OpenXLSX              : ${OpenXLSX_FOUND}")
    message(STATUS "  OpenSSL / SQLite      : ${OpenSSL_FOUND} / ${SQLite3_FOUND}")
    message(STATUS "  JSBSim                : ${JSBSim_FOUND}")
    message(STATUS "  flow5                 : ${flow5_FOUND}")
    message(STATUS "  Project Chrono        : ${Chrono_FOUND}")
    message(STATUS "  Embree                : ${embree_FOUND}")
    message(STATUS "  Open Image Denoise    : ${OpenImageDenoise_FOUND}")
endif()
message(STATUS "  libharu (hpdf)        : ${unofficial-libharu_FOUND} / ${hpdf_FOUND} / ${libharu_FOUND}")
message(STATUS "  Poppler               : ${unofficial-poppler_FOUND}")
message(STATUS "  nlohmann_json         : ${nlohmann_json_FOUND}")
message(STATUS "  whisper-cpp           : ${whisper_FOUND}")
message(STATUS "  GTest                 : ${GTest_FOUND}")
message(STATUS "  Qt6                   : ${Qt6_FOUND}")
message(STATUS "  Qt6Keychain           : ${Qt6Keychain_FOUND}")
message(STATUS "  CalculiX (ccx)        : ${SPARK3D_CCX_EXECUTABLE}")
message(STATUS "  libdxfrw (dwg2dxf)    : ${SPARK3D_DWG2DXF_EXECUTABLE}")
message(STATUS "  OpenFOAM (simpleFoam) : ${SPARK3D_OPENFOAM_EXECUTABLE}")
message(STATUS "  libslvs submodule     : ${_spark3d_libslvs_present}")
message(STATUS "  ExternalProject rules : ${SPARK3D_BUILD_EXTERNAL_SOLVERS}")
message(STATUS "===============================================")
