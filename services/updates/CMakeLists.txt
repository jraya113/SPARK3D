find_package(Qt6 COMPONENTS Core Network REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

add_library(spark3d_updates STATIC
    src/release.cpp
    src/signature.cpp
    src/this_copy.cpp
    src/updater.cpp
    src/version.cpp
)
add_library(spark3d::updates ALIAS spark3d_updates)

target_include_directories(spark3d_updates
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_updates
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
        Qt6::Core
        Qt6::Network
    PRIVATE
        nlohmann_json::nlohmann_json
        OpenSSL::Crypto
)

# The second line of the file is the key. Without one, SPARK3D offers no downloads.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS release_key.pub)
file(STRINGS release_key.pub _key_lines)
list(LENGTH _key_lines _key_count)
set(_key "")
if(_key_count GREATER 1)
    list(GET _key_lines 1 _key)
endif()
set_source_files_properties(src/signature.cpp PROPERTIES COMPILE_DEFINITIONS "SPARK3D_RELEASE_KEY=\"${_key}\"")
set_source_files_properties(src/this_copy.cpp PROPERTIES COMPILE_DEFINITIONS "SPARK3D_RELEASE=\"${SPARK3D_RELEASE}\"")

target_compile_features(spark3d_updates PUBLIC cxx_std_20)
