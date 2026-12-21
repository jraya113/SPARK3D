find_package(Qt6 COMPONENTS Core Network REQUIRED)
find_package(Qt6Keychain CONFIG QUIET)

add_library(spark3d_cloud STATIC
    src/storage_provider.cpp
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
)

if(Qt6Keychain_FOUND)
    target_compile_definitions(spark3d_cloud PRIVATE SPARK3D_HAS_QTKEYCHAIN=1)
    target_link_libraries(spark3d_cloud PRIVATE Qt6Keychain::Qt6Keychain)
endif()

target_compile_features(spark3d_cloud PUBLIC cxx_std_20)
