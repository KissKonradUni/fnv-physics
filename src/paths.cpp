#include "src/paths.h"

#include <windows.h>

#include <cstdio>

namespace phys {

std::string WinePath(const char* path) {
  if (!path || !*path) return {};
  if (path[0] != '/') return path;
  std::string out = "Z:";
  for (const char* c = path; *c; ++c) out += (*c == '/') ? '\\' : *c;
  return out;
}

std::string EnvValue(const char* name) {
  char buffer[MAX_PATH];
  const DWORD length = GetEnvironmentVariableA(name, buffer, sizeof(buffer));
  return (length > 0 && length < sizeof(buffer)) ? std::string(buffer, length) : std::string();
}

std::string EnvPath(const char* name) { return WinePath(EnvValue(name).c_str()); }

void MakeDirs(const std::string& dir) {
  // skip the drive ("Z:\") and create each prefix that ends at a separator
  for (size_t i = 3; i <= dir.size(); ++i)
    if (i == dir.size() || dir[i] == '\\') CreateDirectoryA(dir.substr(0, i).c_str(), nullptr);
}

bool WriteFileAtomic(const std::string& path, const std::string& text) {
  const std::string temp = path + ".tmp";
  FILE* file = std::fopen(temp.c_str(), "wb");
  if (!file) return false;
  const bool written = std::fwrite(text.data(), 1, text.size(), file) == text.size();
  std::fclose(file);
  return written && MoveFileExA(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

bool ReadFile(const std::string& path, std::string& out) {
  FILE* file = std::fopen(path.c_str(), "rb");
  if (!file) return false;
  out.clear();
  char buffer[4096];
  size_t count;
  while ((count = std::fread(buffer, 1, sizeof(buffer), file)) > 0) out.append(buffer, count);
  std::fclose(file);
  return true;
}

}  // namespace phys
