#pragma once

#include <cstddef>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "insight/init.h"

namespace supercharm::test_support {

inline std::string executable_directory() {
#ifdef _WIN32
  char buffer[MAX_PATH] = {};
  const DWORD length = GetModuleFileNameA(nullptr, buffer, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return {};
  }
  const std::string path(buffer, length);
#else
  char buffer[4096] = {};
  const ssize_t length = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
  if (length <= 0) {
    return {};
  }
  const std::string path(buffer, static_cast<size_t>(length));
#endif
  const std::size_t separator = path.find_last_of("\\/");
  if (separator == std::string::npos) {
    return {};
  }
  return path.substr(0, separator);
}

inline void ensure_insight_initialized() {
  static const bool initialized = [] {
    const std::string directory = executable_directory();
    if (!directory.empty()) {
      ins::add_backend_search_path(directory);
    }
    ins::init();
    return true;
  }();
  (void)initialized;
}

}  // namespace supercharm::test_support
