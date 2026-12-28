# Files that the system's file window returned. Android gives addresses for them, not paths.
add_library(spark3d_ui_files STATIC
    include/spark3d/ui/files/picked_address.hpp
    src/picked_address.cpp
)
add_library(spark3d::ui_files ALIAS spark3d_ui_files)

target_include_directories(spark3d_ui_files
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_ui_files
    PUBLIC
        spark3d_compile_options
        Qt6::Core
)

target_compile_features(spark3d_ui_files PUBLIC cxx_std_20)
