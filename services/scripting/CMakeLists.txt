add_library(spark3d_scripting STATIC
    src/script_host.hpp
    src/script_runner.cpp
)
add_library(spark3d::scripting ALIAS spark3d_scripting)
set_target_properties(spark3d_scripting PROPERTIES AUTOMOC ON)

qt_add_resources(spark3d_scripting spark3d_scripting
    PREFIX /spark3d/scripting
    BASE src
    FILES src/model.js
)

target_include_directories(spark3d_scripting
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_scripting
    PUBLIC
        spark3d_compile_options
        spark3d::document
        Qt6::Core
    PRIVATE
        spark3d::automation
        Qt6::Qml
)

target_compile_features(spark3d_scripting PUBLIC cxx_std_20)
