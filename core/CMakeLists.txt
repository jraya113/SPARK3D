# Headless C++20 CAD/CAE engine — strictly ZERO Qt dependencies.
add_subdirectory(kernel)
add_subdirectory(document)

# Optional sketch solver target when libslvs is available.
if(TARGET spark3d_libslvs_imported)
    add_subdirectory(sketch)
endif()
