// Small file and path helpers. Origin: the owner's renderer project (common/devdir.*, GPLv3).
#pragma once
#include <string>

namespace phys {

// An absolute Linux path as Wine shows it ("/a/b" -> "Z:\a\b"); Windows paths pass unchanged.
std::string WinePath(const char* path);

// The environment variable as it is, or empty when unset.
std::string EnvValue(const char* name);

// The environment variable as a Windows path, or empty when unset.
std::string EnvPath(const char* name);

// Creates every missing directory of a Windows path.
void MakeDirs(const std::string& dir);

// Writes a small text file atomically (temp file + rename).
bool WriteFileAtomic(const std::string& path, const std::string& text);

// Reads a whole file; false if it cannot be opened.
bool ReadFile(const std::string& path, std::string& out);

}  // namespace phys
