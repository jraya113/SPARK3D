// The port includes this file ahead of VTK's own C++ sources, so that they stay unaltered.
#pragma once

// Only QVTKOpenGLWindow uses these desktop names. The iPad app draws with QQuickVTKItem.
#define GL_BACK_LEFT GL_BACK
#define GL_BACK_RIGHT GL_BACK

// VTK asks its desktop OpenGL loader for this extension. Every iPad with OpenGL ES 3 has it.
#define GLEW_EXT_texture_filter_anisotropic 1
