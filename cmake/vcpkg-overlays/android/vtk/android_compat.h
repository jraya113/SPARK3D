// The port includes this file ahead of VTK's own sources, so that they stay unaltered.
#pragma once

// VTK 9.3 calls ALooper_pollAll, which newer Android NDKs no longer offer. ALooper_pollOnce takes
// the same arguments, and VTK calls it in a loop.
#include <android/looper.h>
#define ALooper_pollAll ALooper_pollOnce

// VTK's Qt classes use this OpenGL ES 3 name, but Qt for Android only brings in those of version 2.
// Including <GLES3/gl3.h> here instead breaks VTK's glTF reader, which has constants of its own
// called GL_BYTE, GL_FLOAT and so on.
#define GL_DRAW_FRAMEBUFFER 0x8CA9

// Only QVTKOpenGLWindow uses these desktop names. The Android app draws with QQuickVTKItem.
#define GL_BACK_LEFT 0x0402
#define GL_BACK_RIGHT 0x0403
