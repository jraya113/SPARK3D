cmake_minimum_required(VERSION 3.24)
project(flow5 LANGUAGES CXX)

find_package(OpenCASCADE CONFIG REQUIRED)
find_package(gmsh CONFIG REQUIRED)
find_package(OpenBLAS CONFIG REQUIRED)

file(GLOB_RECURSE _xfoil CONFIGURE_DEPENDS XFoil-lib/*.cpp)
file(GLOB_RECURSE _flow5 CONFIGURE_DEPENDS flow5-lib/*.cpp)
list(FILTER _flow5 EXCLUDE REGEX "/xml/") # Needs Qt

add_library(flow5 STATIC ${_xfoil} ${_flow5})
target_compile_features(flow5 PUBLIC cxx_std_20)
set_target_properties(flow5 PROPERTIES CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)

# With the *_LIBRARY names, the headers don't expect the functions in a DLL.
target_compile_definitions(flow5
    PUBLIC
        OPENBLAS
        FL5LIB_LIBRARY
        XFOIL_LIBRARY
        $<IF:$<BOOL:${WIN32}>,WIN_OS,LINUX_OS>
        $<$<BOOL:${WIN32}>:_USE_MATH_DEFINES>
        $<$<BOOL:${WIN32}>:NOMINMAX>
)
if(MSVC)
    target_compile_options(flow5
        PUBLIC /utf-8 /permissive- /Zc:__cplusplus /EHsc
        PRIVATE /w /bigobj)
else()
    target_compile_options(flow5 PRIVATE -w)
endif()

target_include_directories(flow5
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/flow5-lib/api>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/XFoil-lib>
        $<INSTALL_INTERFACE:include/flow5>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/flow5-lib
        ${CMAKE_CURRENT_SOURCE_DIR}/lapack
        ${OpenCASCADE_INCLUDE_DIR}
)
target_link_libraries(flow5
    PUBLIC
        TKBO TKBRep TKBool TKCDF TKDESTEP TKFillet TKG2d TKG3d TKGeomAlgo TKGeomBase TKLCAF TKMath TKMesh
        TKOffset TKPrim TKShHealing TKTopAlgo TKXSBase TKernel
        $<IF:$<TARGET_EXISTS:gmsh::shared>,gmsh::shared,gmsh::lib>
        OpenBLAS::OpenBLAS
)

install(TARGETS flow5 EXPORT flow5Targets ARCHIVE DESTINATION lib)
install(DIRECTORY flow5-lib/api/ XFoil-lib/ DESTINATION include/flow5 FILES_MATCHING PATTERN "*.h")
install(EXPORT flow5Targets NAMESPACE flow5:: DESTINATION share/flow5)
install(FILES flow5Config.cmake DESTINATION share/flow5)
