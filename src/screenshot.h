// Back-buffer readback to a 32-bit BMP. Call at OnFramePresent, when the frame is complete.
#pragma once
#include <string>

namespace phys {

// Writes the current back buffer to `path`; `detail` gets the size or the failure.
bool SaveBackBuffer(const std::string& path, std::string& detail);

}  // namespace phys
