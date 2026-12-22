# Tells CMake's FindOpenGL, which only knows macOS, where OpenGL ES is on iPad.
# gles_include_dir is the folder that holds GLES3/gl3.h.
if(NOT OPENGL_gles3_LIBRARY)
    set(_spark3d_sdk "${CMAKE_OSX_SYSROOT}")
    if(NOT IS_ABSOLUTE "${_spark3d_sdk}")
        if(NOT _spark3d_sdk)
            set(_spark3d_sdk iphoneos)
        endif()
        execute_process(
            COMMAND xcrun --sdk "${_spark3d_sdk}" --show-sdk-path
            OUTPUT_VARIABLE _spark3d_sdk
            OUTPUT_STRIP_TRAILING_WHITESPACE
            COMMAND_ERROR_IS_FATAL ANY
        )
    endif()
    set(_spark3d_gles "${_spark3d_sdk}/System/Library/Frameworks/OpenGLES.framework")
    set(OPENGL_gles3_LIBRARY "${_spark3d_gles}/OpenGLES.tbd" CACHE FILEPATH "OpenGL ES")
    set(OPENGL_gl_LIBRARY "${_spark3d_gles}/OpenGLES.tbd" CACHE FILEPATH "OpenGL ES")
    set(OPENGL_INCLUDE_DIR "${_spark3d_gles}/Headers" CACHE PATH "OpenGL ES headers")
    set(OPENGL_GLES3_INCLUDE_DIR "${gles_include_dir}" CACHE PATH "Folder of GLES3/gl3.h")
endif()
