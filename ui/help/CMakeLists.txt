find_package(Qt6 COMPONENTS Core Gui Widgets REQUIRED)

set(_vcpkg_share "")
if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
    set(_vcpkg_share "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share")
endif()
include(about_data.cmake)
spark3d_about_data("${SPARK3D_SOURCE_DIR}" "${_vcpkg_share}" "${CMAKE_CURRENT_BINARY_DIR}/about")

add_library(spark3d_ui_help STATIC
    "${CMAKE_CURRENT_BINARY_DIR}/about/about.qrc"
    include/spark3d/ui/help/about_window.hpp
    include/spark3d/ui/help/ask_window.hpp
    include/spark3d/ui/help/help_popup.hpp
    include/spark3d/ui/help/manual.hpp
    include/spark3d/ui/help/manual_question.hpp
    include/spark3d/ui/help/manual_window.hpp
    include/spark3d/ui/help/program.hpp
    src/about_window.cpp
    src/ask_window.cpp
    src/help_colors.hpp
    src/help_popup.cpp
    src/manual.cpp
    src/manual_question.cpp
    src/manual_source.cpp
    src/manual_source.hpp
    src/plain_labels.cpp
    src/manual_window.cpp
    src/program.cpp
    src/recorded_video.cpp
    src/recorded_video.hpp
    src/video_window.cpp
    src/video_window.hpp
    help_resources.qrc
)
add_library(spark3d::ui_help ALIAS spark3d_ui_help)
if(NOT SPARK3D_MOBILE) # Android and iPadOS show a picture of their own while an app starts.
    target_sources(spark3d_ui_help PRIVATE
        include/spark3d/ui/help/startup_screen.hpp
        src/startup_screen.cpp
        startup_pictures.qrc
    )
endif()

set_target_properties(spark3d_ui_help PROPERTIES
    AUTOMOC ON
    AUTORCC ON
)

target_include_directories(spark3d_ui_help
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_ui_help
    PUBLIC
        spark3d_compile_options
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
    PRIVATE
        spark3d::package
        spark3d::ui_icons
        spark3d::ui_registry
        spark3d::ui_touch
)

target_compile_features(spark3d_ui_help PUBLIC cxx_std_20)
