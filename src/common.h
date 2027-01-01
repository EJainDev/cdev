#pragma once
#include <unistd.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>
namespace fs = std::filesystem;
using Args = std::vector<std::string>;
[[noreturn]] inline void fail(std::string message) { throw std::runtime_error(message); }
// Resolve an existing legacy file in place. Never follow a dangling
// symlink or silently choose between two generations of project state.
inline fs::path project_file(fs::path current, const fs::path& old) {
  auto present = [](const fs::path& p) {
    auto status = fs::symlink_status(p);
    if (!fs::exists(status)) return false;
    if (!fs::is_regular_file(status)) fail("unsafe path " + p.string());
    return true;
  };
  bool exists = present(current);
  if (!present(old)) return current;
  if (exists) fail("conflicting files " + current.string() + " and " + old.string());
  return old;
}
inline fs::path manifest_path(const fs::path& root = {}) {
  return project_file(root / "cdev.toml", root / "cpp-init.toml");
}
inline fs::path lock_path(const fs::path& root = {}) {
  auto file = project_file(root / "cdev.lock", root / "cpp-init.lock");
  if (!fs::exists(file) && manifest_path(root).filename() == "cpp-init.toml")
    return root / "cpp-init.lock";
  return file;
}
inline fs::path sdk_path(const fs::path& prefix, const std::string& name) {
  return project_file(prefix / "lib/cdev" / (name + ".json"),
                      prefix / "lib/cpp-init" / (name + ".json"));
}
inline bool flag(Args& args, std::string name) {
  auto it = std::find(args.begin(), args.end(), name);
  if (it == args.end()) return false;
  args.erase(it);
  return true;
}
inline std::string option(Args& args, std::string name, std::string fallback = {}) {
  for (auto it = args.begin(); it != args.end(); ++it) {
    if (it->starts_with(name + "=")) {
      auto value = it->substr(name.size() + 1);
      if (value.empty()) fail("missing value for " + name);
      args.erase(it);
      return value;
    }
    if (*it == name) {
      if (it + 1 == args.end() || it[1].empty() || it[1].starts_with("-"))
        fail("missing value for " + name);
      auto value = it[1];
      args.erase(it, it + 2);
      return value;
    }
  }
  return fallback;
}
inline std::string read_file(fs::path path) {
  std::ifstream file(path);
  if (!file) fail("cannot read " + path.string());
  std::string data;
  char block[16384];
  while (file.read(block, sizeof block)) data.append(block, sizeof block);
  if (file.bad() || !file.eof()) fail("cannot read " + path.string());
  data.append(block, file.gcount());
  return data;
}
inline void done(const Args& a) {
  if (!a.empty()) fail("unexpected argument " + a.front());
}
inline bool available(std::string tool) {
  auto env = std::getenv("PATH");
  std::istringstream paths(env ? env : "");
  for (std::string p; std::getline(paths, p, ':');)
    if (fs::is_regular_file(fs::path(p) / tool) && !access((fs::path(p) / tool).c_str(), X_OK)) return true;
  return false;
}
void migrate(Args);
void init(Args, fs::path);
void version(Args);
int edits(Args);
int execute(Args, std::string* = nullptr);
std::string capture(Args);
int native_command(fs::path, std::string, Args, Args);
