// VTK 9.3 calls ALooper_pollAll, which newer Android NDKs no longer offer. ALooper_pollOnce takes
// the same arguments, and VTK calls it in a loop. The port includes this file ahead of VTK's own
// sources, so that they stay unaltered.
#pragma once

#include <android/looper.h>

#define ALooper_pollAll ALooper_pollOnce
