# Headless C++20 CAD/CAE engine — strictly ZERO Qt dependencies.
option(SPARK3D_ENABLE_LOCAL_SOLVERS
    "Build local out-of-process CalculiX/OpenFOAM runners (not available on tablets)"
    ON
)
if(SPARK3D_MOBILE)
    set(SPARK3D_ENABLE_LOCAL_SOLVERS OFF CACHE BOOL "" FORCE)
endif()

add_subdirectory(constants)
add_subdirectory(process)
add_subdirectory(package)
add_subdirectory(materials)
add_subdirectory(rocketry)
add_subdirectory(hobby)
add_subdirectory(kernel)
add_subdirectory(rocketry/shapes)
add_subdirectory(meshedit)
add_subdirectory(machining)
add_subdirectory(freeform)
add_subdirectory(connect)
add_subdirectory(generators)
add_subdirectory(inspection)
add_subdirectory(scan)
add_subdirectory(document)
add_subdirectory(drawing)
if(nlohmann_json_FOUND)
    add_subdirectory(trade)
endif()
add_subdirectory(mbd)
add_subdirectory(calculators)
add_subdirectory(assembly)
add_subdirectory(sheetmetal)
add_subdirectory(aircraft)

if(SPARK3D_ENABLE_LOCAL_SOLVERS)
    add_subdirectory(solvers)
endif()

# Optional sketch solver target when libslvs is available.
if(TARGET spark3d_libslvs_imported)
    add_subdirectory(sketch)
    add_subdirectory(recognition)
endif()

# Optional flight simulation when JSBSim is available.
if(JSBSim_FOUND)
    add_subdirectory(flight)
    add_subdirectory(aircraft/flight)
    add_subdirectory(rocketry/flight)
endif()

# Optional motion studies when Project Chrono and V-HACD are available.
if(Chrono_FOUND AND SPARK3D_VHACD_INCLUDE_DIR AND nlohmann_json_FOUND)
    add_subdirectory(motion)
endif()

# Optional Gmsh meshing bridge when gmsh is available.
if(gmsh_FOUND)
    add_subdirectory(meshing)
endif()

add_subdirectory(simulation)

# Optional I/O pipeline when lib3mf, unofficial-libharu, and nlohmann_json are available.
if(lib3mf_FOUND AND unofficial-libharu_FOUND AND nlohmann_json_FOUND)
    add_subdirectory(io)
    add_subdirectory(mbd/step)
    add_subdirectory(presentation)
endif()

# After io, which it uses when it is there.
if(nlohmann_json_FOUND)
    add_subdirectory(electronics)
endif()

# Buildings. Needs no Open CASCADE.
if(nlohmann_json_FOUND)
    add_subdirectory(bim)
endif()
if(TARGET spark3d::bim AND TARGET spark3d::io AND TARGET spark3d::sketch)
    add_subdirectory(bim_engines)
endif()
