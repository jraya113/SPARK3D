add_subdirectory(voice)
add_subdirectory(plugins)

# Commands that draw sketches need the constraint solver, which the first configuration of a build
# folder does not have yet.
if(TARGET spark3d::sketch)
    add_subdirectory(automation)
    add_subdirectory(mcp)
endif()

if(Qt6_FOUND)
    if(TARGET spark3d::sketch)
        add_subdirectory(scripting)
    endif()
    add_subdirectory(ai)
    add_subdirectory(cloud)
    if((OpenSSL_FOUND AND SQLite3_FOUND) OR ANDROID)
        add_subdirectory(pdm)
    endif()
    add_subdirectory(motors)
    if(OpenSSL_FOUND AND NOT ANDROID AND NOT IOS) # Their stores and installers bring new versions.
        add_subdirectory(updates)
    endif()
endif()
