# Headless C++20 CAD/CAE engine — strictly ZERO Qt dependencies.
add_subdirectory(kernel)
add_subdirectory(document)
add_subdirectory(solvers)

# Optional sketch solver target when libslvs is available.
if(TARGET spark3d_libslvs_imported)
    add_subdirectory(sketch)
endif()

# Optional Gmsh meshing bridge when gmsh is available.
if(gmsh_FOUND)
    add_subdirectory(meshing)
endif()

# Optional I/O pipeline when lib3mf, unofficial-libharu, and nlohmann_json are available.
if(lib3mf_FOUND AND unofficial-libharu_FOUND AND nlohmann_json_FOUND)
    add_subdirectory(io)
    add_subdirectory(presentation)
endif()
