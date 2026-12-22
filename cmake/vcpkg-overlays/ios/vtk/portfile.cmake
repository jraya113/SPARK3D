# The stock port cannot be used on iPad: it always needs glew and gl2ps, which do not support iOS,
# and it refuses a Qt that uses OpenGL ES. This port builds unaltered VTK sources.
# Only the iPad presets add this folder to the overlay ports.
vcpkg_check_linkage(ONLY_STATIC_LIBRARY)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO Kitware/VTK
    REF "v${VERSION}"
    SHA512 484db4fbc82f5484d38bbd425d64756911236284cf9d77a904ce133f4cc6909ee303ca7ca22407a648becea03a10ec2d5692e6357c1d6cd4053c9c9104b5bd8c
    HEAD_REF master
)

set(modules
    CommonCore
    CommonDataModel
    FiltersCore
    FiltersFlowPaths
    FiltersGeneral
    FiltersGeometry
    FiltersSources
    IOGeometry
    IOXML
    InteractionStyle
    InteractionWidgets
    RenderingAnnotation
    RenderingCore
    RenderingFreeType
    RenderingOpenGL2
)

set(options "")
if("qt" IN_LIST FEATURES)
    if(NOT EXISTS "$ENV{QT_IOS_DIR}/lib/cmake/Qt6/Qt6Config.cmake")
        message(FATAL_ERROR "Set QT_IOS_DIR to the ios folder of Qt for iOS.")
    endif()
    list(APPEND modules GUISupportQt GUISupportQtQuick)
    list(APPEND options
        # The triplet says where Qt is.
        -DVTK_QT_VERSION=6
        -DCMAKE_INSTALL_QMLDIR:PATH=qml
        # Only Qt 5 runs this tool, but VTK stops when it is missing.
        -DQMLPLUGINDUMP_EXECUTABLE=/usr/bin/true
    )
endif()
list(TRANSFORM modules REPLACE "(.+)" "-DVTK_MODULE_ENABLE_VTK_\\1=YES")

# VTK's zlib and libpng take iOS for the classic Mac OS, which had no fdopen and kept its math
# functions in <fp.h>. They leave fdopen alone when a macro has its name, and <fp.h> out when
# <math.h> comes first.
string(APPEND VCPKG_C_FLAGS " -Dfdopen=fdopen -include math.h")
string(APPEND VCPKG_CXX_FLAGS " -include ${CMAKE_CURRENT_LIST_DIR}/ios_compat.h")

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        ${modules}
        ${options}
        -DAPPLE_IOS=ON # VTK's own name for this platform
        "-DCMAKE_PROJECT_VTK_INCLUDE=${CMAKE_CURRENT_LIST_DIR}/project_include.cmake"
        -DVTK_GROUP_ENABLE_StandAlone=DONT_WANT
        -DVTK_GROUP_ENABLE_Rendering=DONT_WANT
        -DVTK_OPENGL_USE_GLES=ON
        -DVTK_BUILD_TESTING=OFF
        -DVTK_BUILD_EXAMPLES=OFF
        -DVTK_ENABLE_WRAPPING=OFF
        -DVTK_ENABLE_LOGGING=OFF
        -DVTK_VERSIONED_INSTALL=ON
)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(CONFIG_PATH lib/cmake/vtk-9.3)

file(INSTALL "${CMAKE_CURRENT_LIST_DIR}/GLES3" DESTINATION "${CURRENT_PACKAGES_DIR}/include")
file(INSTALL
    "${CMAKE_CURRENT_LIST_DIR}/find_opengles.cmake"
    "${CMAKE_CURRENT_LIST_DIR}/vcpkg-cmake-wrapper.cmake"
    DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}"
)
file(REMOVE_RECURSE
    "${CURRENT_PACKAGES_DIR}/debug/include"
    "${CURRENT_PACKAGES_DIR}/debug/share"
)
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/Copyright.txt")
