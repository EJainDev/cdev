#pragma once
#include <string_view>
namespace native {
inline bool provider_version(std::string_view name, std::string_view output) {
  if (name == "conan") {
    if (!output.starts_with("Conan version 2.")) return false;
    output.remove_prefix(std::string_view("Conan version 2.").size());
  } else if (name == "vcpkg") {
    constexpr std::string_view prefix = "vcpkg package management program version ";
    if (!output.starts_with(prefix)) return false;
    output.remove_prefix(prefix.size());
  } else {
    return false;
  }
  return !output.empty() && output.front() >= '0' && output.front() <= '9';
}
}  // namespace native
