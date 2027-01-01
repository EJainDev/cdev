#include "packages.h"
namespace native {
namespace {
// Limit automatic edits to literal sections and one-line assignments.
pair<size_t, size_t> section(const string& s, string name) {
  size_t start = string::npos;
  for (size_t i = 0; i < s.size();) {
    auto end = s.find('\n', i);
    auto line = trim(s.substr(i, end - i));
    if (line.starts_with("[")) {
      if (start != string::npos) return {start, i};
      if (trim(line.substr(0, line.find('#'))) == "[" + name + "]") start = i;
    }
    if (end == string::npos) break;
    i = end + 1;
  }
  return {start, s.size()};
}
string change(string s, string name, string key, string value) {
  auto [i, j] = section(s, name);
  if (i == string::npos) return s + "\n[" + name + "]\n" + key + " = " + quote(value) + "\n";
  auto block = s.substr(i, j - i);
  regex field("^[ \\t]*" + key + R"(\s*=\s*(['"])([A-Za-z0-9_.+-]+)\1[ \t]*(#.*)?$)",
              regex::multiline | regex::ECMAScript);
  smatch m;
  if (regex_search(block, m, field))
    s.replace(i + m.position(2), m.length(2), value);
  else
    s.insert(j, "\n" + key + " = " + quote(value) + "\n");
  return s;
}
}  // namespace
string set_project_version(string s, string version) {
  check(section(s, "project").first != string::npos, "expected literal project section");
  return change(s, "project", "version", version);
}
string set_provider(string s, string provider) {
  return change(s, "packages", "provider", id(provider));
}
string dependency_edit(string op, Args& args, string s) {
  if (op == "sync") return s;
  if (op == "update" && args.empty()) return s;
  check(!args.empty() && !args.front().starts_with("-"), "expected dependency name");
  string key = id(args.front()), name = "dependencies." + key;
  check(!key.contains('.'), "use a simple dependency key");
  args.erase(args.begin());
  auto doc = parse_manifest(s);
  auto [i, j] = section(s, name);
  auto ver = option(args, "--version");
  if (!ver.empty()) check(regex_match(ver, regex("[0-9][0-9a-zA-Z.+_-]*")), "invalid version");
  if (op != "add") {
    check(doc["dependencies"].contains(key) && i != string::npos,
          "missing literal dependency " + key);
    if (op == "remove") {
      check(ver.empty(), "unexpected version");
      auto block = s.substr(i, j - i);
      string comments;
      istringstream lines(block);
      for (string line; getline(lines, line);)
        if (trim(line).starts_with("#") || trim(line).empty()) comments += line + "\n";
      return s.replace(i, j - i, comments);
    }
    auto ref = option(args, "--ref");
    if (!ref.empty()) {
      check(doc["dependencies"][key].contains("git") && regex_match(ref, regex("[A-Za-z0-9_.+-]+")),
            "invalid Git update");
      s = change(s, name, "ref", ref);
    }
    return ver.empty() ? s : change(s, name, "version", ver);
  }
  check(!doc["dependencies"].contains(key), "duplicate dependency " + key);
  s += "\n[" + name + "]\n";
  auto field = [&](string key, string value) {
    if (!value.empty()) s += key + " = " + quote(value) + "\n";
  };
  field("version", ver);
  int count = 0;
  for (auto k : Args{"git", "cmake", "pkg_config", "native", "package"}) {
    auto value = option(args, "--" + replace_all(k, "_", "-"));
    if (!value.empty()) {
      ++count;
      if (k == "package") check(!ver.empty(), "external packages require --version");
      field(k, value);
    }
  }
  check(count == 1, "specify one of --package, --git, --native, --cmake, --pkg-config");
  for (auto k : Args{"ref", "prefix", "conan", "vcpkg", "apt", "dnf", "pacman", "brew", "winget",
                     "adapter", "library"})
    field(k, option(args, "--" + k));
  for (string name : {"conan", "vcpkg"})
    field(name + "_version", option(args, "--" + name + "-version"));
  auto many = [&](string opt, string k) {
    Args values;
    for (;;) {
      auto item = option(args, opt);
      if (item.empty()) break;
      check(!has(values, item), "duplicate " + opt);
      values.push_back(item);
    }
    if (!values.empty()) s += k + " = " + array_json(values) + "\n";
  };
  many("--link", "targets");
  many("--target", "consumers");
  many("--feature", "features");
  many("--conan-option", "conan_options");
  many("--option", "options");
  return s;
}
}  // namespace native
