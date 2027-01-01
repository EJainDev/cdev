#pragma once
#include <set>
#include <string>
#include <stdexcept>

namespace native {
struct Patch {
  std::size_t offset, length;
  std::string text;
  auto operator<=>(const Patch&) const = default;
};
inline std::string replace_ranges(std::string text, const std::set<Patch>& changes) {
  auto end = text.size(), last = std::string::npos;
  for (auto it = changes.rbegin(); it != changes.rend(); ++it) {
    if (it->offset > end || it->length > end - it->offset || it->offset == last)
      throw std::invalid_argument("conflicting replacements");
    text.replace(it->offset, it->length, it->text);
    last = end = it->offset;
  }
  return text;
}
}
