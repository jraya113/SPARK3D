find_package(Qt6 COMPONENTS Core Network OPTIONAL_COMPONENTS WebSockets REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(Qt6Keychain CONFIG QUIET)

add_library(spark3d_cloud STATIC
    src/storage_provider.cpp
    src/remote_solver_client.cpp
)
add_library(spark3d::cloud ALIAS spark3d_cloud)

target_include_directories(spark3d_cloud
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_cloud
    PUBLIC
        spark3d_compile_options
        Qt6::Core
        Qt6::Network
    PRIVATE
        nlohmann_json::nlohmann_json
)

if(TARGET Qt6::WebSockets)
    target_compile_definitions(spark3d_cloud PRIVATE SPARK3D_HAS_QT_WEBSOCKETS=1)
    target_link_libraries(spark3d_cloud PRIVATE Qt6::WebSockets)
endif()

if(Qt6Keychain_FOUND)
    target_compile_definitions(spark3d_cloud PRIVATE SPARK3D_HAS_QTKEYCHAIN=1)
    target_link_libraries(spark3d_cloud PRIVATE Qt6Keychain::Qt6Keychain)
endif()

target_compile_features(spark3d_cloud PUBLIC cxx_std_20)
