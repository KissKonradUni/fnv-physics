// Line logger with a per-frame counter; every line is flushed so a crash loses nothing.
// Writes <dir>/fnv_physics.log, where <dir> is $FNV_PHYSICS_OUT (self-test runs) or the
// directory of the DLL. Origin: the owner's renderer project (common/log.*, GPLv3), adapted.
#pragma once
#include <cstdint>

namespace phys {

extern volatile uint32_t g_frame;  // presented frames, counted at OnFramePresent

void LogInit(void* moduleHandle);
void Log(const char* fmt, ...);
#define PHYS_LOG(...) ::phys::Log(__VA_ARGS__)

// Windows path of the log directory (set by LogInit).
const char* LogDir();

}  // namespace phys
