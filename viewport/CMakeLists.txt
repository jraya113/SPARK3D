find_package(Qt6 COMPONENTS Core Gui Widgets OpenGLWidgets REQUIRED)
find_package(VTK COMPONENTS
    CommonCore
    CommonDataModel
    FiltersCore
    FiltersFlowPaths
    FiltersGeneral
    GUISupportQt
    IOGeometry
    IOXML
    InteractionStyle
    InteractionWidgets
    RenderingAnnotation
    RenderingCore
    RenderingOpenGL2
    REQUIRED
)

add_library(spark3d_viewport STATIC
    include/spark3d/viewport/viewport_types.hpp
    include/spark3d/viewport/viewport_widget.hpp
    include/spark3d/viewport/vtk_von_mises_filter.hpp
    include/spark3d/viewport/post_processing.hpp
    src/viewport_widget.cpp
    src/vtk_von_mises_filter.cpp
    src/post_processing.cpp
)
add_library(spark3d::viewport ALIAS spark3d_viewport)

set_target_properties(spark3d_viewport PROPERTIES AUTOMOC ON)

target_include_directories(spark3d_viewport
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(spark3d_viewport SYSTEM
    PRIVATE
        ${OpenCASCADE_INCLUDE_DIR}
)

target_link_directories(spark3d_viewport
    PRIVATE
        ${OpenCASCADE_LIBRARY_DIR}
)

target_link_libraries(spark3d_viewport
    PUBLIC
        spark3d_compile_options
        spark3d::document
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::OpenGLWidgets
        ${VTK_LIBRARIES}
    PRIVATE
        TKernel
        TKMath
        TKBRep
        TKTopAlgo
        TKIVtk
)

vtk_module_autoinit(
    TARGETS spark3d_viewport
    MODULES ${VTK_LIBRARIES}
)

target_compile_features(spark3d_viewport PUBLIC cxx_std_20)
