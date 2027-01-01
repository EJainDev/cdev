#include <fnmatch.h>

#include <functional>

#include "export_path.h"
#include "native.h"
namespace native {
Value decode(json_object* j) {
  Value v;
  switch (json_object_get_type(j)) {
    case json_type_object: {
      json_object_object_foreach(j, key, val) { v.fields.emplace(key, decode(val)); }
      break;
    }
    case json_type_array:
      v.kind = 'a';
      for (size_t i = 0; i < json_object_array_length(j); ++i)
        v.items.push_back(decode(json_object_array_get_idx(j, i)));
      break;
    default:
      v.kind = 's';
      if (j) v.text = json_object_get_string(j);
      if (json_object_is_type(j, json_type_string))
        check(v.text.size() == size_t(json_object_get_string_len(j)), "embedded NUL in JSON");
  }
  return v;
}
Value parse_json(string s) {
  check(!s.contains(char(0)), "invalid JSON");
  unique_ptr<json_tokener, decltype(&json_tokener_free)> parser(json_tokener_new(),
                                                                json_tokener_free);
  json_tokener_set_flags(parser.get(), JSON_TOKENER_STRICT);
  unique_ptr<json_object, decltype(&json_object_put)> j(
      json_tokener_parse_ex(parser.get(), s.c_str(), s.size() + 1), json_object_put);
  check(bool(j), "invalid JSON");
  return decode(j.get());
}
string quote(string s) {
  unique_ptr<json_object, decltype(&json_object_put)> j(json_object_new_string(s.c_str()),
                                                        json_object_put);
  return json_object_to_json_string_ext(j.get(),
                                        JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE);
}
string array_json(const Args& a) {
  Args r;
  for (auto& s : a) r.push_back(quote(s));
  return "[" + join(r, ",") + "]";
}
string id(string n) {
  static const regex good("[A-Za-z_][A-Za-z0-9_.+-]*");
  check(regex_match(n, good), "invalid name " + n);
  return n;
}
Path local(Path base, string s) {
  Path rel = s;
  check(!s.empty() && !rel.is_absolute() && s.find_first_of("\r\n|$") == string::npos &&
            s.find('\0') == string::npos,
        "unsafe path " + s);
  for (auto& part : rel) {
    check(part != ".." && part != ".git", "unsafe path " + s);
    if (part != ".") base /= part;
    check(!fs::is_symlink(base), "unsafe symlink " + base.string());
  }
  return base;
}
void write_file(Path p, string data) {
  check(!fs::is_symlink(p), "unsafe output " + p.string());
  check(!fs::exists(p) || (fs::is_regular_file(p) && fs::hard_link_count(p) == 1),
        "unsafe shared or nonregular output " + p.string());
  if (fs::is_regular_file(p) && read_file(p) == data) return;
  if (p.has_parent_path()) fs::create_directories(p.parent_path());
  auto tmp = p.string() + ".tmp.XXXXXX";
  int fd = mkstemp(tmp.data());
  check(fd >= 0, "cannot stage " + p.string());
  size_t offset = 0;
  while (offset < data.size()) {
    auto n = write(fd, data.data() + offset, data.size() - offset);
    if (n <= 0) break;
    offset += n;
  }
  if (fs::exists(p)) {
    error_code ec;
    fs::permissions(
        tmp, fs::status(p).permissions() & fs::perms::mask & static_cast<fs::perms>(0777), ec);
    if (ec) {
      close(fd);
      unlink(tmp.c_str());
      fail("cannot preserve permissions");
    }
  }
  if (close(fd) || offset != data.size() || rename(tmp.c_str(), p.c_str())) {
    unlink(tmp.c_str());
    fail("cannot write " + p.string());
  }
}

#include "toml.inc"
Value parse_manifest(string s) { return Reader{move(s)}.read(); }
void Workspace::read(Path base, const Value* replacement) {
  auto doc = replacement ? *replacement : manifest(local(base, manifest_path(base).filename()));
  doc.keys({"packages", "project", "targets", "generate", "tests", "dependencies", "install",
            "package"});
  for (auto key : {"targets", "dependencies", "generate", "tests", "install", "package"})
    check(doc[key].kind == 't', string("expected table ") + key);
  doc["packages"].keys({"provider", "baseline", "triplet", "conan_profile"});
  check(base == fs::current_path() || !doc.contains("packages"),
        "set provider at workspace root only");
  check(has({"vcpkg", "conan"}, doc["packages"].get("provider", "vcpkg")), "unknown provider");
  doc["install"].keys({"targets", "cmake_namespace", "cmake_files", "cmake_includes", "files", "libdir", "includedir"});
  auto& install = doc["install"];
  check(export_path(install.get("includedir", "include")) &&
            export_path(install.get("libdir", "lib")) &&
            !install.get("libdir").contains(':'),
        "unsafe SDK layout");
  for (auto& file : install.list("files")) {
    auto eq = file.find('=');
    check(eq != string::npos && export_path(file.substr(eq + 1)), "unsafe install file " + file);
    local(base, file.substr(0, eq));
  }
  doc["package"].keys({"name"});
  auto& meta = doc["project"];
  meta.keys({"name", "version", "standard", "language", "c_standard", "snapshot_cc", "members", "requires_gcc", "snapshot_config", "snapshot_compiler"});
  if (meta.contains("requires_gcc"))
    check(base == fs::current_path() && meta.get("requires_gcc") == "16",
          "requires_gcc must be 16 at the workspace root");
  auto lang = meta.get("language", "auto");
  check(has({"auto","c","cpp","mixed"}, lang), "invalid project language");
  auto cver = meta.get("c_standard", lang == "c" ? meta.get("standard","17") : "17");
  check(has({"11","17","23"}, cver), "unsupported C standard " + cver);
  auto project = id(meta.get("name")), stdver = lang == "c" ? "26" : meta.get("standard", "26"),
       ver = meta.get("version", "0.1.0");
  check(projects.insert(project).second, "duplicate project " + project);
  check(has({"17", "20", "23", "26"}, stdver), "unsupported standard " + stdver);
  check(regex_match(ver, regex(R"((0|[1-9]\d*)(\.(0|[1-9]\d*)){2})")), "invalid version");
  if (base == fs::current_path()) {
    name = project;
    version = ver;
  }
  auto boolean = [&](const Value& v, string key, bool fallback) {
    if (!v.contains(key)) return fallback;
    // Older evaluated snapshots serialized these fields as strings.
    bool legacy = meta.contains("snapshot_config") && key != "install" &&
                  has({"true", "false"}, v.get(key));
    check(v[key].kind == 'b' || legacy, "expected boolean " + key);
    return v.get(key) == "true";
  };
  for (auto& member : meta.list("members")) read(local(base, member));
  for (auto [k, d] : doc["dependencies"].fields) {
    id(k);
    d.keys({"cmake",    "pkg_config", "git",     "native",  "ref",           "prefix",
            "version",  "targets",    "options", "package", "conan_version", "vcpkg_version",
            "features", "consumers",  "vcpkg",   "conan",   "conan_options", "apt",
            "dnf",      "pacman",     "brew",    "winget",  "adapter",       "library"});
    check(d.contains("cmake") + d.contains("pkg_config") + d.contains("git") +
                  d.contains("native") + d.contains("package") ==
              1,
          "expected one provider " + k);
    for (string provider : {"conan", "vcpkg"}) {
      auto key = provider + "_version";
      if (d.contains(key))
        check(d.contains("package") && d.contains(provider) &&
                  regex_match(d.get(key), regex("[0-9][A-Za-z0-9+_.-]*")),
              "invalid " + key);
    }
    if (!d.contains("package"))
      for (string name : {"conan", "vcpkg", "features", "conan_options", "apt", "dnf", "pacman",
                          "brew", "winget"})
        check(!d.contains(name), "only package dependencies accept " + name);
    if (d.contains("adapter") || d.contains("library")) {
      check(d.contains("git"), "adapter and library require git");
      check(
          has({"auto", "native", "cmake", "meson", "autotools", "make"}, d.get("adapter", "auto")),
          "unknown dependency adapter");
      id(d.get("library", k));
    }
    auto aliases = d.list("targets");
    if (aliases.empty()) aliases.push_back(k);
    d.fields["_key"] = {k, 's'};
    d.fields["_base"] = {base.string(), 's'};
    for (auto& a : aliases)
      check(!targets.contains(a) && deps.emplace(a, d).second, "duplicate provider " + a);
  }
  for (auto& [k, v] : doc["generate"].fields) {
    id(k);
    v.keys({"command", "inputs", "output"});
    auto dst = local("gen", v.get("output")).string();
    Step step{v.list("command")};
    for (auto& s : v.list("inputs")) {
      auto f = local(base, s);
      check(fs::is_regular_file(f), "missing input " + s);
      step.inputs.push_back(f);
    }
    for (auto& s : step.command) s = replace_all(s, "{source}", base.string());
    check(!step.command.empty() && steps.emplace(dst, step).second,
          "duplicate or empty generator " + k);
  }
  // Keep the stored manifest unchanged when synthesizing an implicit target.
  auto& nodes = doc["targets"].fields;
  map<string, Value> implicit;
  if (nodes.empty() && meta.list("members").empty()) implicit[project] = {};
  for (auto& [n, v] : implicit.empty() ? nodes : implicit) {
    id(n);
    check(!targets.contains(n) && !deps.contains(n) && n != "all" && n != "clean",
          "duplicate or reserved target " + n);
    auto language = v.get("language", lang);
    check(has({"auto","c","cpp","mixed"}, language), "invalid target language " + n);
    Target t{v.get("type", "executable"), language == "c" ? stdver : v.get("standard", stdver), base};
    t.c_standard = v.get("c_standard", language == "c" ? v.get("standard", cver) : cver);
    check(has({"11","17","23"}, t.c_standard), "unsupported target C standard " + t.c_standard);
    t.c_options = v.list("c_options");
    t.cpp_options = v.list("cpp_options");
    check(has({"17", "20", "23", "26"}, t.standard), "unsupported target standard " + t.standard);
    check(has({"static", "shared", "header-only", "executable"}, t.kind), "invalid type for " + n);
    Args allowed;
    for (auto& p : scopes)
      for (auto& k : props) allowed.push_back(p + k);
    check(v["config"].kind == 't', "expected config table");
    for (auto& [cfg, c] : v["config"].fields) {
      id(cfg);
      c.keys(allowed);
      for (auto& [key, val] : c.fields) c.list(key);
    }
    for (auto& k : allowed) {
      auto& values = t.settings[k];
      values = v.list(k);
      append(values, v["config"][config].list(k));
      if (k.ends_with("includes"))
        for (auto& s : values) s = local(base, s);
    }
    append(allowed, {"sources", "language", "c_standard", "c_options", "cpp_options", "standard", "public_modules", "cmake_name", "include_files", "exclude",
                     "headers", "depends", "type", "install", "config", "excluded"});
    v.keys(allowed);
    t.depends = v.list("depends");
    t.install = boolean(v, "install", true);
    t.excluded = boolean(v, "excluded", false);
    t.cmake_name = id(v.get("cmake_name", n));
    t.explicit_headers = v.contains("headers");
    for (auto& s : v.list("include_files")) t.include_files.push_back(local(base, s));
    for (auto& s : v.list("headers")) t.headers.push_back(local(base, s));
    auto patterns = v.list("sources"), exclude = v.list("exclude");
    if (!v.contains("sources") && !v.contains("public_modules") && t.kind != "header-only")
      {
        if (language != "c") patterns = {"src/*.cpp", "src/*.cc", "src/*.cxx", "src/*.cppm", "src/*.ixx"};
        if (language != "cpp") patterns.push_back("src/*.c");
      }
    set<string> seen_sources;
    auto add = [&](Path f) {
      string rel = f.lexically_relative(base);
      for (auto& x : exclude)
        if (!fnmatch(x.c_str(), rel.c_str(), 0) || !fnmatch(x.c_str(), f.filename().c_str(), 0))
          return;
      check(fs::is_regular_file(f) && fs::canonical(f) == f, "missing or unsafe source " + rel);
      check(seen_sources.insert(f.string()).second, "duplicate source " + rel);
      t.files.push_back(f);
    };
    auto interfaces = v.list("public_modules");
    auto ordinary = patterns.size();
    append(patterns, interfaces);
    size_t index = 0;
    for (auto& s : patterns) {
      bool exporting = index++ >= ordinary;
      auto start = t.files.size();
      if (s.starts_with("@gen/")) {
        check(!exporting, "generated public modules unsupported");
        string f = s.substr(1);
        check(steps.contains(f), "unknown generated file " + s);
        t.files.push_back(f);
        continue;
      }
      auto f = local(base, s);
      if (!s.contains('*'))
        add(f);
      else {
        auto first = s.substr(0, s.find('*'));
        auto dir = (base / first).parent_path();
        if (fs::is_directory(dir))
          for (auto& e : fs::recursive_directory_iterator(dir))
            if (e.is_regular_file() && !fnmatch(f.c_str(), e.path().c_str(), 0)) add(e.path());
      }
      if (exporting) {
        check(start < t.files.size() && (t.kind == "static" || t.kind == "shared") &&
                  stoi(t.standard) >= 20,
              "invalid public module set " + s);
        t.modules.insert(t.modules.end(), t.files.begin() + start, t.files.end());
      }
    }
    for (auto& f : t.files) {
      if (f.ends_with(".c")) {
        check(language != "cpp" && !has(t.modules, f), "invalid C source for C++ target or module " + f);
        t.uses_c = true;
      } else {
        check(language != "c", "expected .c source " + f);
        t.uses_cpp = true;
      }
    }
    if (t.kind == "header-only") {
      t.uses_c = language == "c" || language == "mixed";
      t.uses_cpp = language != "c";
    }
    uses_c |= t.uses_c;
    t.uses_cpp |= language == "mixed";
    uses_cpp |= t.uses_cpp;
    ranges::sort(t.modules);
    ranges::sort(t.files);
    check(t.files.empty() == (t.kind == "header-only"), "invalid source count " + n);
    targets.emplace(n, move(t));
  }
  for (auto [k, v] : doc["tests"].fields) {
    check(!k.empty() && k.find_first_of("\r\n") == string::npos, "invalid test name");
    v.keys({"target", "command", "args", "env", "labels", "timeout", "cwd", "discover", "prefix", "serial", "will_fail", "pass_regex"});
    check(v.contains("target") != v.contains("command"), "expected test target or command " + k);
    boolean(v, "serial", false);
    boolean(v, "will_fail", false);
    if (v.contains("pass_regex") || v.get("will_fail") == "true") {
      check(v.contains("target") && v.get("discover").empty(), "CTest properties need a static native test");
      if (v.contains("pass_regex"))
        check(v["pass_regex"].kind == 's' && !v.get("pass_regex").empty() &&
                  !v.get("pass_regex").contains(';'), "expected a single nonempty CTest regex");
    }
    auto key = v.contains("target") ? "target" : "command";
    check(v[key].kind == 's' && !trim(v.get(key)).empty(), "expected nonempty test " + string(key));
    v.list("args");
    v.list("labels");
    check(v["env"].kind == 't', "expected env table");
    for (auto& [key, val] : v["env"].fields) {
      static const regex env_key("[a-zA-Z_][a-zA-Z_0-9]*");
      check(regex_match(key, env_key) && val.kind == 's',
            "invalid test environment");
    }
    check(has({"", "annotest", "gtest"}, v.get("discover")), "invalid discovery mode");
    if (v.contains("prefix"))
      check(!v.get("discover").empty() && v.get("prefix").find_first_of("\r\n") == string::npos,
            "invalid discovery prefix");
    static const regex timeout("[1-9][0-9]*");
    check(regex_match(v.get("timeout", "60"), timeout) &&
              v.get("timeout").size() <= 10 && stoll(v.get("timeout", "60")) <= 2147483647, "invalid timeout");
    v.fields["cwd"] = {local(base, v.get("cwd", ".")).string(), 's'};
    check(tests.emplace(k, move(v)).second, "duplicate test " + k);
  }
  if (base == fs::current_path()) root = move(doc);
}
}  // namespace native
