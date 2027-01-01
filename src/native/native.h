#pragma once
#include <json-c/json.h>
#include <unistd.h>

#include <map>
#include <memory>
#include <set>

#include "../common.h"

namespace native {
using namespace std;
using Path = fs::path;
inline void check(bool ok, string msg) {
  if (!ok) fail(msg);
}
inline void append(Args& a, const Args& b) { a.insert(a.end(), b.begin(), b.end()); }
inline string state_dir() {
  return lock_path() == "cpp-init.lock" ? ".cpp-init" : ".cdev-cpp";
}
inline bool has(const Args& a, const string& v) { return ranges::find(a, v) != a.end(); }
inline string trim(string s) {
  auto i = s.find_first_not_of(" \r\n\t");
  return i == string::npos ? "" : s.substr(i, s.find_last_not_of(" \r\n\t") - i + 1);
}
inline string env(string key, string fallback = "") {
  auto v = getenv(key.c_str());
  return v ? v : fallback;
}
inline string join(const Args& args, string sep = " ") {
  string r;
  for (auto& a : args) {
    if (!r.empty()) r += sep;
    r += a;
  }
  return r;
}
inline string replace_all(string s, string from, string to) {
  for (size_t pos = 0; (pos = s.find(from, pos)) != string::npos; pos += to.size())
    s.replace(pos, from.size(), to);
  return s;
}
struct Value {
  string text;
  char kind = 't';
  map<string, Value> fields;
  vector<Value> items;
  bool contains(string k) const { return fields.contains(k); }
  const Value& operator[](const string& k) const {
    static const Value empty;
    return contains(k) ? fields.at(k) : empty;
  }
  string get(string key, string fallback = "") const {
    if (!contains(key)) return fallback;
    auto& v = fields.at(key);
    check(v.kind == 's' || v.kind == 'i' || v.kind == 'b', "expected scalar " + key);
    return v.text;
  }
  Args list(string k) const {
    Args r;
    if (contains(k)) {
      auto& v = fields.at(k);
      check(v.kind == 'a', "expected array " + k);
      for (auto& x : v.items) {
        check(x.kind == 's', "expected string in " + k);
        r.push_back(x.text);
      }
    }
    return r;
  }
  void keys(Args allowed) const {
    check(kind == 't', "expected table");
    for (auto& [k, v] : fields) check(has(allowed, k), "unknown field " + k);
  }
};
Value parse_json(string);
Value manifest(Path);
string quote(string);
string array_json(const Args&);
string id(string);
Path local(Path, string);
void write_file(Path, string);
string compiler_path(string);
inline const Args props = {"includes",     "definitions",    "options",
                           "link_options", "link_libraries", "links"};
inline const Args scopes = {"", "public_", "interface_"};
using Settings = map<string, Args>;
struct Target {
  string kind, standard;
  Path base;
  Args files, depends, headers, modules, include_files;
  string cmake_name, c_standard;
  bool uses_c = false, uses_cpp = false;
  Args c_options, cpp_options;
  bool explicit_headers = false;
  Settings settings;
  bool install = true, excluded = false;
};
struct Step {
  Args command, inputs;
};
struct Workspace {
  string config, name, version;
  bool uses_c = false, uses_cpp = false;
  bool windows = false;
#ifdef __MINGW32__
  bool coff = true;
#else
  bool coff = false;
#endif
#ifdef __APPLE__
  bool darwin = true;
#else
  bool darwin = false;
#endif
  Value root;
  map<string, Target> targets;
  map<string, Value> tests, deps;
  map<string, Step> steps;
  map<string, Settings> external;
  set<string> projects;
  Args order;
  explicit Workspace(string, const Value* replacement = nullptr);
  void read(Path, const Value* replacement = nullptr);
  Settings usage(const string&, bool exported = false) const;
  string artifact(const string&) const;
};
string shell(Args);
struct Executor {
  Path out;
  bool make;
  Args lines, artifacts;
  size_t serial = 0;
  Executor(Path, string, bool);
  void operator()(Args, Args, string = "", string = "", Args = {}, Args = {});
  void save();
};
string managed(string name, string release, bool install);
string selected_c_driver();
int tools_command(string op, Args args);
struct Build {
  Workspace& w;
  Path out;
  string cxx, cc;  // cxx holds the primary driver (cc for pure C).
  string executor = "ninja", cache, archiver = "ar", profile, identity;
  Args flags, link_flags;
  bool msvc = false, cross = false;
  void select(Args&, const Value&, bool acquire);
  void mark();
  int invoke(Args, string, bool clean = false);
  void generate(bool build_deps = true);
  map<string, string> revisions, adapters, dependency_keys;
  bool resolved = false;
  void resolve(bool build_deps);
  string abi() const { return abi(w.uses_c, w.uses_cpp); }
  string abi(bool use_c, bool use_cpp) const;
  string driver_abi(string driver, bool c) const;
  void distribute(string, Path);
  int test(Args, Args);
  int quality(string, Args, Args);
};
}  // namespace native
