#include "packages.h"
extern std::string self_executable();
int execute_probe(Args, std::string*);
namespace native {
Args split_args(string line) {
  Args result;
  char delimiter = 0;
  string s;
  for (size_t i = 0; i < line.size(); ++i) {
    auto c = line[i];
    if (c == '\\' && delimiter != '\'' && i + 1 < line.size())
      s += line[++i];
    else if (delimiter) {
      if (c == delimiter)
        delimiter = 0;
      else
        s += c;
    } else if (c == '\'' || c == '"')
      delimiter = c;
    else if (isspace((unsigned char)c)) {
      if (!s.empty()) result.push_back(s);
      s.clear();
    } else
      s += c;
  }
  check(!delimiter, "invalid package flags");
  if (!s.empty()) result.push_back(s);
  return result;
}
static Settings installed(Path prefix, string key, string alias, Build& b, string ver) {
  auto meta = parse_json(read_file(sdk_path(prefix, id(key))));
  check(ver.empty() || meta.get("version") == ver, key + " version mismatch");

  string name = alias.substr(alias.rfind(':') + 1);
  check(meta["targets"].contains(name), "missing package target " + name);
  auto& target = meta["targets"][name];
  auto langs = target.list("languages");
  bool c = has(langs, "C"), cpp = has(langs, "CXX");
  check((!c || b.w.uses_c) && (!cpp || b.w.uses_cpp), "dependency needs matching project languages");
  check(langs.empty() ? meta.get("abi") == b.abi() :
        target.list("driver_abi") == Args{b.abi(c, cpp)}, key + " compiler or configuration mismatch");
  Settings s;
  for (auto& [k, v] : meta["targets"][name].fields) {
    auto& a = s[k];
    a = meta["targets"][name].list(k);
    if (k == "includes" || k == "libraries" || k == "modules")
      for (auto& item : a) {
        item = local(prefix, item);
        check(k == "includes" ? fs::is_directory(item) : fs::is_regular_file(item),
              "incomplete installation " + item);
      }
  }
  return s;
}
Settings probe(Build& b, Path folder, const Value& d, string alias, bool git) {
  auto build = folder / "build", api = build / ".cmake/api/v1";
  check(regex_match(alias, regex(R"([\w:+.-]+)")), "invalid CMake target " + alias);
  string setup = "add_subdirectory(source)";
  if (!git) {
    auto ver = d.get("version");
    check(regex_match(ver, regex("[0-9.]*")), "invalid package version");
    setup =
        "find_package(" + id(d.get("cmake")) + " " + (ver.empty() ? "" : ver + " EXACT ") +
        (d.contains("_strict") ? "CONFIG REQUIRED NO_DEFAULT_PATH PATHS \"${CMAKE_PREFIX_PATH}\")"
                               : "CONFIG REQUIRED)");
  }
  string languages = b.w.uses_c ? (b.w.uses_cpp ? "C CXX" : "C") : "CXX";
  string source = b.w.uses_cpp ? "empty.cpp" : "empty.c";
  write_file(folder / "CMakeLists.txt",
             "cmake_minimum_required(VERSION 3.25)\nproject(probe LANGUAGES " + languages + ")\n" + setup +
                 "\nif(NOT TARGET " + alias + ")\nmessage(FATAL_ERROR \"Missing target " + alias +
                 "\")\nendif()\n"
                 "add_executable(cpp_init_probe EXCLUDE_FROM_ALL "
                 + source + ")\ntarget_link_libraries(cpp_init_probe PRIVATE " +
                 alias + ")\n");
  write_file(folder / source, "int main() {}\n");
  write_file(api / "query/codemodel-v2", "");
  Args cmd = {"cmake",
              "-S",
              folder,
              "-B",
              build,
              "-G",
              "Ninja",
              "-DCMAKE_BUILD_TYPE=" + b.w.config};
  if (b.w.uses_c) cmd.push_back("-DCMAKE_C_COMPILER=" + b.cc);
  if (b.w.uses_cpp) cmd.push_back("-DCMAKE_CXX_COMPILER=" + b.cxx);
  if (git) {
    if (b.w.uses_c) cmd.push_back("-DCMAKE_C_FLAGS=" + trim(env("CFLAGS") + " " + join(b.flags)));
    if (b.w.uses_cpp) cmd.push_back("-DCMAKE_CXX_FLAGS=" + trim(env("CXXFLAGS") + " " + join(b.flags)));
    cmd.push_back("-DCMAKE_EXE_LINKER_FLAGS=" + trim(env("LDFLAGS") + " " + join(b.link_flags)));
  }
  if (d.contains("prefix"))
    cmd.push_back("-DCMAKE_PREFIX_PATH=" + fs::absolute(d.get("prefix")).string());
  if (d.get("_provider") == "conan") cmd.push_back("-DCMAKE_MODULE_PATH=" + d.get("prefix"));
  for (auto& opt : d.list("options")) {
    check(regex_match(opt, regex(R"(-D\w+=.*)")), "expected -DKEY=VALUE");
    cmd.push_back(opt);
  }
  if (d.contains("_discovery") || d.contains("_strict")) cmd.push_back("--fresh");
  if (d.contains("_discovery")) {
    string result;
    check(execute_probe(cmd, &result) == 0, "not installed");
  } else
    capture(cmd);
  if (git) capture({"cmake", "--build", build, "-j1", "--target", "cpp_init_probe"});
  Path reply = api / "reply", index;
  for (auto& e : fs::directory_iterator(reply))
    if (e.path().filename().string().starts_with("codemodel-v2-") &&
        (index.empty() || fs::last_write_time(index) < e.last_write_time()))
      index = e.path();
  auto data = parse_json(read_file(index));
  auto& targets = data["configurations"].items.at(0)["targets"].items;
  for (auto& t : targets)
    if (t.get("name") == "cpp_init_probe") {
      auto target = parse_json(read_file(reply / t.get("jsonFile")));
      auto& group = target["compileGroups"].items.at(0);
      Settings u;
      // Follow only dependencies reachable from the linked probe. CMake can
      // report both an original and a synthetic target for the same file set.
      set<string> visited;
      vector<Value> pending{target};
      while (!pending.empty()) {
        auto node = move(pending.back());
        pending.pop_back();
        for (auto& dep : node["dependencies"].items) {
          auto key = dep.get("id");
          if (!visited.insert(key).second || key.starts_with("@cmake_cxx_std")) continue;
          for (auto& entry : targets)
            if (entry.get("id") == key)
              pending.push_back(parse_json(read_file(reply / entry.get("jsonFile"))));
        }
        for (auto& source : node["sources"].items) {
          if (!source.contains("fileSetIndex")) continue;
          auto& files = node["fileSets"].items.at(stoul(source.get("fileSetIndex")));
          if (files.get("type") != "CXX_MODULES" || files.get("visibility") == "PRIVATE") continue;
          string path = fs::canonical(folder / source.get("path"));
          if (!has(u["modules"], path)) u["modules"].push_back(path);
          for (auto& cg : node["compileGroups"].items)
            for (auto& f : cg["compileCommandFragments"].items)
              if (has(split_args(f.get("fragment")), "-freflection") &&
                  !has(u["options"], "-freflection"))
                u["options"].push_back("-freflection");
        }
      }
      for (auto& s : group["includes"].items) u["includes"].push_back(s.get("path"));
      for (auto& s : group["defines"].items) u["definitions"].push_back(s.get("define"));
      for (auto& s : group["compileCommandFragments"].items)
        if (s.contains("backtrace")) append(u["options"], split_args(s.get("fragment")));
      for (auto& item : target["link"]["commandFragments"].items) {
        if (item.get("role") == "flags" && !item.contains("backtrace")) continue;
        for (auto s : split_args(item.get("fragment"))) {
          if (!s.starts_with('-') && !Path(s).is_absolute()) s = build / s;
          u["libraries"].push_back(s);
        }
      }
      return u;
    }
  fail("missing CMake File API probe");
}
static string hash_file(Path p) { return sha(p); }
#include "adapters.inc"
static Settings from_git(Build& b, const Value& d, string alias, bool build_deps) {
  string ref = d.get("ref"), url = d.get("git");
  check(regex_match(ref, regex("[A-Za-z0-9_][A-Za-z0-9_./+-]*")), "invalid Git ref");
  // Resolve local paths consistently even if the remote is now offline.
  if (!url.contains(':')) url = (Path(d.get("_base")) / url).lexically_normal();
  auto cache = local(fs::current_path(), state_dir() + "/cache");
  fs::create_directories(cache);
  string dir = cache / ".stage.XXXXXX";
  check(mkdtemp(dir.data()), "cannot stage dependency");
  struct Temp {
    Path path;
    ~Temp() {
      error_code ec;
      fs::remove_all(path, ec);
    }
  } tmp{dir};
  auto src = tmp.path / "source";
  auto checkout = [&] {
    check(build_deps, "missing immutable Git revision, sync or build first");
    capture({"git", "clone", "-q", "--no-checkout", "--", url, src});
    return trim(capture({"git", "-C", src, "rev-parse", "--verify", ref + "^{commit}"}));
  };
  // A locked immutable commit can be looked up without contacting its remote.
  auto rev = regex_match(ref, regex("([a-f0-9]{40}|[a-f0-9]{64})")) ? ref : checkout();
  b.revisions[alias] = rev;
  Args keys = {"adapters-v1",
               d.get("adapter", "auto"),
               d.get("library"),
               env("CC"),
               env("CFLAGS"),
               url,
               rev,
               alias,
               d.get("_key"),
               b.abi(),
               b.identity,
               b.profile,
               env("CXXFLAGS"),
               env("LDFLAGS"),
               d.get("version")};
  append(keys, d.list("options"));
  write_file(tmp.path / "key", array_json(keys));
  auto hash = hash_file(tmp.path / "key");
  b.dependency_keys[alias] = hash;
  auto folder = local(cache, hash), record = local(folder, "usage.json");
  if (fs::is_regular_file(record)) {
    auto data = parse_json(read_file(record));
    check(data.get("key") == hash && hash_file(record) == read_file(local(folder, "checksum")),
          "cache metadata mismatch");
    for (auto& [file, v] : data["files"].fields) {
      auto f = local(folder, file);
      check(fs::is_regular_file(f) && hash_file(f) == v.text, "cache artifact mismatch " + file);
    }
    b.adapters[alias] = data.get("adapter");
    Settings usage;
    for (auto& [k, v] : data["usage"].fields) usage[k] = data["usage"].list(k);
    return usage;
  }
  check(build_deps, "missing Git dependency, build first");
  if (!fs::exists(src)) check(checkout() == rev, "Git revision mismatch");
  capture({"git", "-C", src, "checkout", "-q", "--detach", rev});
  check(fs::create_directory(folder), "incomplete dependency cache " + folder.string());
  try {
    fs::rename(src, folder / "source");
    src = folder / "source";
    Settings usage;
    auto adapter = detect_adapter(src, d.get("adapter", "auto"));
    b.adapters[alias] = adapter;
    check(adapter == "cmake" || d.list("options").empty(), "options require CMake");
    if (adapter == "native") {
      check(b.flags.empty() && b.link_flags.empty(),
            "native Git dependency cannot inherit profile flags");
      check(d.list("options").empty(), "CMake options on native Git dependency");
      auto exe = self_executable();
      Args child = {"env"};
      if (b.w.uses_c) child.push_back("CC=" + b.cc);
      if (b.w.uses_cpp) child.push_back("CXX=" + b.cxx);
      append(child, {exe, "-d", folder, "-p", "source", "build", "--config", b.w.config});
      capture(child);
      capture({exe, "-d", folder, "-p", "source", "install", "--prefix", folder / "prefix",
               "--config", b.w.config});
      usage = installed(folder / "prefix", d.get("_key"), alias, b, d.get("version"));
    } else if (adapter == "cmake") {
      usage = probe(b, folder, d, alias, true);
    } else
      usage = build_archive(b, folder, d, adapter);
    Args fields, files;
    for (auto& [k, v] : usage) fields.push_back(quote(k) + ":" + array_json(v));
    for (auto& e : fs::recursive_directory_iterator(folder)) {
      auto path = e.path();
      if (e.is_regular_file() && !e.is_symlink() && !path.string().contains("/.git/") &&
          (path.string().starts_with(src.string() + "/") ||
           path.string().starts_with((folder / "prefix").string() + "/") ||
           has({".a", ".so", ".dylib", ".lib", ".dll", ".h", ".hh", ".hpp", ".ipp", ".json",
                ".cppm"},
               path.extension())))
        files.push_back(quote(path.lexically_relative(folder)) + ":" + quote(hash_file(path)));
    }
    write_file(record, "{\"adapter\":" + quote(adapter) + ",\"key\":" + quote(hash) +
                           ",\"usage\":{" + join(fields, ",") + "},\"files\":{" + join(files, ",") +
                           "}}");
    write_file(folder / "checksum", hash_file(record));
    return usage;
  } catch (...) {
    fs::rename(folder, tmp.path / "failed");
    throw;
  }
}
void Build::resolve(bool build_deps) {
  for (auto& [alias, d] : w.deps) {
    if (d.contains("package")) continue;
    auto& u = w.external[alias];
    auto ver = d.get("version");
    Path prefix = d.get("prefix", "/usr/local");
    if (d.contains("native"))
      u = installed(fs::absolute(prefix), d.get("native"), alias, *this, ver);
    else if (d.contains("pkg_config")) {
      auto pkg = id(d.get("pkg_config")) + (ver.empty() ? "" : " = " + ver);
      auto query = [&](string flag) {
        auto args = pkg_config_command(d);
        append(args, {flag, pkg});
        return split_args(capture(args));
      };
      u["options"] = query("--cflags");
      u["libraries"] = query("--libs");
    } else if (d.contains("cmake")) {
      auto key = alias + prefix.string() + ver + cxx + cc + array_json(d.list("options"));
      u = probe(*this, out / "providers" / to_string(hash<string>{}(key)), d, alias, false);
    } else
      u = from_git(*this, d, alias, build_deps);
  }
}
}  // namespace native
