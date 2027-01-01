#pragma once
#include <array>
#include <sstream>
#include <stdexcept>
#include <string>

inline std::string increment_version(const std::string& old, int index) {
  std::array<unsigned long long, 3> parts{};
  std::istringstream input(old);
  char first, second;
  if (index < 0 || index > 2 || !(input >> parts[0] >> first >> parts[1] >> second >> parts[2]) ||
      first != '.' || second != '.' || !input.eof() || ++parts[index] == 0)
    throw std::invalid_argument("invalid version or overflow");
  for (int i = index + 1; i < 3; ++i) parts[i] = 0;
  return std::to_string(parts[0]) + "." + std::to_string(parts[1]) + "." + std::to_string(parts[2]);
}
