# CMake includes this file right after VTK's project() call.
# VTK's QML plugin is a loadable module, which an iPad app can't use. This makes it static.
set_property(GLOBAL PROPERTY TARGET_SUPPORTS_SHARED_LIBS FALSE)
set(gles_include_dir "${CMAKE_CURRENT_LIST_DIR}")
include("${CMAKE_CURRENT_LIST_DIR}/find_opengles.cmake")
