#include "src/log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

#include "src/paths.h"

namespace phys {

volatile uint32_t g_frame = 0;

namespace {
FILE* g_file = nullptr;
CRITICAL_SECTION g_lock;
std::string g_dir;
LARGE_INTEGER g_frequency, g_start;
}  // namespace

void LogInit(void* moduleHandle) {
  if (g_file) return;
  InitializeCriticalSection(&g_lock);
  QueryPerformanceFrequency(&g_frequency);
  QueryPerformanceCounter(&g_start);

  g_dir = EnvPath("FNV_PHYSICS_OUT");
  if (!g_dir.empty()) {
    MakeDirs(g_dir);
  } else {
    char path[MAX_PATH] = {};
    GetModuleFileNameA(static_cast<HMODULE>(moduleHandle), path, sizeof(path));
    g_dir = path;
    const size_t slash = g_dir.find_last_of('\\');
    g_dir = slash == std::string::npos ? "." : g_dir.substr(0, slash);
  }
  g_file = std::fopen((g_dir + "\\fnv_physics.log").c_str(), "w");
}

const char* LogDir() { return g_dir.c_str(); }

void Log(const char* fmt, ...) {
  if (!g_file) return;
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  const double seconds = double(now.QuadPart - g_start.QuadPart) / double(g_frequency.QuadPart);

  EnterCriticalSection(&g_lock);
  std::fprintf(g_file, "[%9.3f f%07u] ", seconds, static_cast<unsigned>(g_frame));
  va_list args;
  va_start(args, fmt);
  std::vfprintf(g_file, fmt, args);
  va_end(args);
  std::fputc('\n', g_file);
  std::fflush(g_file);
  LeaveCriticalSection(&g_lock);
}

}  // namespace phys
