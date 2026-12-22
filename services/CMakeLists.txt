add_subdirectory(automation)
add_subdirectory(mcp)
add_subdirectory(voice)

if(Qt6_FOUND)
    add_subdirectory(scripting)
    add_subdirectory(ai)
    add_subdirectory(cloud)
endif()
