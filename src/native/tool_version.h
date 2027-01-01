#pragma once
#include <string_view>
namespace native {
inline bool reports_version(std::string_view text, std::string_view version) {
  if (version.empty()) return false;
  auto boundary = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
  for (auto i = text.find(version); i != text.npos; i = text.find(version, i + 1)) {
    auto end = i + version.size();
    if ((!i || boundary(text[i - 1])) && (end == text.size() || boundary(text[end]))) return true;
  }
  return false;
}
}  // namespace native
