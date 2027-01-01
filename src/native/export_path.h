#pragma once
#include <string_view>

namespace native {
// Paths embedded in generated CMake must remain one literal list element.
inline bool export_path(std::string_view path) {
  if (path.empty() || path.front() == '/' || path.find_first_of("\r\n;$\"\\") != path.npos)
    return false;
  for (;;) {
    auto slash = path.find('/');
    auto part = path.substr(0, slash);
    if (part.empty() || part == "." || part == "..") return false;
    if (slash == path.npos) return true;
    path.remove_prefix(slash + 1);
  }
}
}  // namespace native
