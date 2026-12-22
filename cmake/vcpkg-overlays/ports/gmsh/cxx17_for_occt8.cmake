# Standard CMake project include hook: upgrades Gmsh 4.15.2 targets from C++14 to
# C++17 at end of directory configure so unaltered Gmsh compiles cleanly against
# OpenCASCADE 8.0.1 C++17 headers without touching any upstream Gmsh source files.
# The folder occt8 adds small headers for names that OpenCASCADE 8 dropped.
set(_spark3d_gmsh_occt8 "${CMAKE_CURRENT_LIST_DIR}/occt8")

function(_spark3d_gmsh_upgrade_cxx17)
    get_directory_property(_targets BUILDSYSTEM_TARGETS)
    foreach(_t IN LISTS _targets)
        get_target_property(_type "${_t}" TYPE)
        if(_type AND NOT _type STREQUAL "INTERFACE_LIBRARY" AND NOT _type STREQUAL "UTILITY")
            set_property(TARGET "${_t}" PROPERTY CXX_STANDARD 17)
            target_include_directories("${_t}" PRIVATE "${_spark3d_gmsh_occt8}")
            if(MSVC)
                # OpenCASCADE 8 defines UNICODE for everything that links it, but Gmsh calls
                # the Windows functions with plain characters.
                target_compile_options("${_t}" PRIVATE /bigobj /UUNICODE /U_UNICODE)
            endif()
        endif()
    endforeach()
endfunction()

cmake_language(DEFER CALL _spark3d_gmsh_upgrade_cxx17)
