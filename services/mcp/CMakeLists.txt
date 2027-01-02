find_package(nlohmann_json CONFIG REQUIRED)

add_library(spark3d_mcp STATIC
    src/mcp_server.cpp
    src/builtin_tools.cpp
    src/builtin_tools.hpp
    src/json_rpc.cpp
    src/json_rpc.hpp
    src/mcp_http.cpp
    src/stdout_guard.hpp
    src/tool_arguments.cpp
    src/tool_arguments.hpp
)
add_library(spark3d::mcp ALIAS spark3d_mcp)

target_include_directories(spark3d_mcp
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_mcp
    PUBLIC
        spark3d_compile_options
        spark3d::document
        spark3d::automation
    PRIVATE
        nlohmann_json::nlohmann_json
)

if(WIN32)
    target_link_libraries(spark3d_mcp PRIVATE ws2_32)
endif()

target_compile_definitions(spark3d_mcp PRIVATE SPARK3D_VERSION="${PROJECT_VERSION}")
target_compile_features(spark3d_mcp PUBLIC cxx_std_20)

# The program that connects AI programs which start their tools themselves, such as the Claude
# desktop app. It needs nothing but the system, because Claude copies it to a folder of its own.
if(NOT SPARK3D_MOBILE)
    add_library(spark3d_mcp_bridge STATIC src/bridge.cpp)
    add_library(spark3d::mcp_bridge ALIAS spark3d_mcp_bridge)
    target_include_directories(spark3d_mcp_bridge PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(spark3d_mcp_bridge PUBLIC spark3d_compile_options PRIVATE nlohmann_json::nlohmann_json)
    target_compile_definitions(spark3d_mcp_bridge PRIVATE SPARK3D_VERSION="${PROJECT_VERSION}")
    target_compile_features(spark3d_mcp_bridge PUBLIC cxx_std_20)
    if(WIN32)
        target_link_libraries(spark3d_mcp_bridge PRIVATE ws2_32)
    endif()

    add_executable(spark3d_connect program/bridge_program.cpp)
    set_target_properties(spark3d_connect PROPERTIES OUTPUT_NAME "spark3d-connect")
    target_link_libraries(spark3d_connect PRIVATE spark3d_mcp_bridge)

    # An extension for the Claude desktop app is a zip file with a manifest. The app looks for it in
    # its own folder. An installed app gets it from InstallApp.cmake.
    set(SPARK3D_CONNECT_NAME "spark3d-connect${CMAKE_EXECUTABLE_SUFFIX}")
    set(SPARK3D_CONNECT_PLATFORM "linux")
    if(WIN32)
        set(SPARK3D_CONNECT_PLATFORM "win32")
    elseif(APPLE)
        set(SPARK3D_CONNECT_PLATFORM "darwin")
    endif()
    set(_extension "${CMAKE_CURRENT_BINARY_DIR}/extension")
    configure_file(program/manifest.json.in "${_extension}/manifest.json" @ONLY)
    set(SPARK3D_CLAUDE_EXTENSION "${SPARK3D_BINARY_DIR}/ui/shell/Spark-Designer.mcpb")
    set_property(GLOBAL PROPERTY SPARK3D_CLAUDE_EXTENSION "${SPARK3D_CLAUDE_EXTENSION}")
    add_custom_command(OUTPUT "${SPARK3D_CLAUDE_EXTENSION}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${_extension}/server" "${SPARK3D_BINARY_DIR}/ui/shell"
        COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:spark3d_connect>" "${_extension}/server/${SPARK3D_CONNECT_NAME}"
        COMMAND ${CMAKE_COMMAND} -E chdir "${_extension}" ${CMAKE_COMMAND} -E tar cf "${SPARK3D_CLAUDE_EXTENSION}" --format=zip manifest.json server
        DEPENDS spark3d_connect "${_extension}/manifest.json"
        COMMENT "Packing the extension for the Claude desktop app"
        VERBATIM)
    add_custom_target(spark3d_claude_extension ALL DEPENDS "${SPARK3D_CLAUDE_EXTENSION}")
endif()
