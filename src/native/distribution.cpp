#include <ranges>
#include "export_path.h"
#include "native.h"
namespace native {
static void stage_file(Path f, Path dst) {
  check(fs::is_regular_file(f) && !fs::is_symlink(f),
        "missing or unsafe artifact " + f.string() + ", build first");
  if (fs::exists(dst))
    check(read_file(dst) == read_file(f), "conflicting file " + dst.string());
  else {
    fs::create_directories(dst.parent_path());
    fs::copy_file(f, dst);
  }
}
void Build::distribute(string op, Path prefix) {
  check(fs::is_regular_file(project_file(out / ".cdev.json", out / ".cpp-init.json")), "build first");
  auto& install = w.root["install"];
  w.root["package"].keys({"name"});
  auto label = id(w.root["package"].get("name", w.name)) + "-" + w.version +
               (w.coff     ? "-Windows"
                : w.darwin ? "-Darwin"
                           : "-Linux");
  string folder = out / ".stage.XXXXXX";
  check(mkdtemp(folder.data()), "cannot stage package");
  struct Temp {
    Path path;
    ~Temp() {
      error_code ec;
      fs::remove_all(path, ec);
    }
  } temp{folder};
  Path dest = temp.path / label;
  auto inc=install.get("includedir","include"),lib=install.get("libdir","lib");
  check(export_path(inc)&&export_path(lib),"unsafe SDK layout");
  string up="../..";
  for(char c:lib) if(c=='/')up+="/..";
  auto artifact=[&](const string& k){
    auto path=w.artifact(k);
    return path.starts_with("lib/")?lib+path.substr(3):path;
  };
  fs::create_directories(dest);
  map<Path, string> installed_paths;
  for (auto& spec : install.list("files")) {
    auto eq = spec.find('=');
    check(eq != string::npos && export_path(spec.substr(eq + 1)), "unsafe install file");
    auto source = local(fs::current_path(), spec.substr(0, eq));
    installed_paths[source] = spec.substr(eq + 1);
    auto staged = dest / installed_paths[source];
    stage_file(source, staged);
    // The evaluated importer only accepts CMake's default file permissions.
    // They do not inherit a checkout's group-writable or executable bits.
    if (w.root["project"].contains("snapshot_config"))
      fs::permissions(staged, fs::perms::owner_read | fs::perms::owner_write |
                               fs::perms::group_read | fs::perms::others_read);
  }
  auto names = w.root["install"].contains("targets") ? w.root["install"].list("targets") : w.order;
  // Traverse actual link edges, including private shared-to-shared requirements.
  // Never silently override an explicit install subset.
  set<string> visited;
  auto require_runtime = [&](this auto&& self, const string& name) -> void {
    if (!visited.insert(name).second) return;
    for (auto& dep : w.usage(name)["links"]) {
      if (!w.targets.contains(dep) || w.targets.at(dep).kind != "shared") continue;
      check(has(names, dep) && w.targets.at(dep).install,
            name + " requires installed shared dependency " + dep);
      self(dep);
    }
  };
  for (auto& name : names)
    if (w.targets.at(name).install && has({"executable", "shared"}, w.targets.at(name).kind))
      require_runtime(name);
  Args metadata;
  Path cfg = dest / lib / "cmake" / w.name;
  auto ns = id(install.get("cmake_namespace", w.name));
  auto qualify = [&](const string& n) { return ns + "::" + w.targets.at(n).cmake_name; };
  set<string> exported;
  auto relative = [&](Target& t, Path f) {
    if (installed_paths.contains(f)) return installed_paths.at(f);
    auto rel = f.lexically_relative(t.base);
    for (auto& dir : t.settings["public_includes"]) {
      auto candidate = f.lexically_relative(dir);
      if (export_path(candidate.string())) {
        rel = candidate;
        break;
      }
    }
    check(export_path(rel.string()), "unsafe export path " + rel.string());
    return inc+"/" + rel.string();
  };
  string cmake = "get_filename_component(_root \"${CMAKE_CURRENT_LIST_DIR}/"+up+"/..\" ABSOLUTE)\n";
  for (auto& n : names) {
    check(w.targets.contains(n), "unknown install target " + n);
    auto& t = w.targets.at(n);
    if (!t.install) continue;
    if (t.kind != "header-only") stage_file(out / w.artifact(n), dest / artifact(n));
    if (t.kind == "executable") continue;
    auto fq = qualify(n);
    check(exported.insert(fq).second, "duplicate CMake target " + fq);
    Args modules;
    for (auto& file : t.modules) {
      auto path = relative(t, file);
      check(path.starts_with(inc+"/"), "module outside exported include directory");
      stage_file(file, dest / path);
      modules.push_back("${_root}/" + path);
    }
    for (auto& file : t.include_files) stage_file(file, dest / relative(t, file));
    auto dirs = t.headers;
    if (!t.explicit_headers) {
      dirs = t.settings["public_includes"];
      append(dirs, t.settings["interface_includes"]);
    }
    for (auto& dir : dirs)
      for (auto it = fs::recursive_directory_iterator(dir);
           it != fs::recursive_directory_iterator(); ++it) {
        auto& e = *it;
        if (e.is_directory() &&
            (e.path() == out || has({".git", ".cpp-init", ".cdev-cpp", "build"}, e.path().filename()) ||
             fs::exists(e.path() / ".cdev.json") || fs::exists(e.path() / ".cpp-init.json"))) {
          it.disable_recursion_pending();
          continue;
        }
        check(!e.is_symlink(), "unsafe header " + e.path().string());
        if (e.is_regular_file() &&
            has({".h", ".hpp", ".hh", ".hxx", ".ipp", ".inl", ".inc", ".tpp", ""},
                e.path().extension()))
          stage_file(e.path(), dest / inc / e.path().lexically_relative(dir));
      }
    auto u = w.usage(n, true);
    Args libs, pc, cm, links = {n};
    append(links, u["links"]);
    for (auto& k : links) {
      check(w.targets.contains(k) && has(names, k) && w.targets.at(k).install,
            "export requires installed dependency " + k);
      auto& dep = w.targets.at(k);
      // CMake resolves transitive targets itself. Emit direct references only.
      if (k != n && !has(cm, qualify(k)) &&
          (has(t.settings["public_links"], k) || has(t.settings["interface_links"], k)))
        cm.push_back(qualify(k));
      for (auto& file : dep.modules) {
        auto path = relative(dep, file);
        if (!has(u["modules"], path)) u["modules"].push_back(path);
      }
      if (dep.kind != "header-only") {
        libs.push_back(artifact(k));
        pc.push_back("-l" + k);
      }
    }
    bool use_c = false, use_cpp = false;
    for (auto& k : links) {
      use_c |= w.targets.at(k).uses_c;
      use_cpp |= w.targets.at(k).uses_cpp;
    }
    if (use_c) u["languages"].push_back("C");
    if (use_cpp) u["languages"].push_back("CXX");
    u["driver_abi"] = {abi(use_c, use_cpp)};
    Args fields;
    u["libraries"] = libs;
    u["includes"] = {inc};
    u["links"].clear();
    for (auto& [k, v] : u) fields.push_back(quote(k) + ":" + array_json(v));
    metadata.push_back(quote(n) + ":{" + join(fields, ",") + "}");
    auto kind = t.kind == "static" ? "STATIC" : t.kind == "shared" ? "SHARED" : "INTERFACE";
    cmake += "if(TARGET " + fq + ")\nget_target_property(_origin " + fq +
             " CPP_INIT_ORIGIN)\n"
             "if(NOT _origin STREQUAL CMAKE_CURRENT_LIST_FILE)\nmessage(FATAL_ERROR \"Conflicting "
             "target " +
             fq +
             "\")\nendif()\nelse()\n"
             "add_library(" +
             fq + " " + kind + " IMPORTED)\nset_property(TARGET " + fq +
             " PROPERTY CPP_INIT_ORIGIN \"${CMAKE_CURRENT_LIST_FILE}\")\n";
    if (t.kind != "header-only")
      cmake += "set_property(TARGET " + fq + " PROPERTY IMPORTED_LOCATION \"${_root}/" +
               artifact(n) + "\")\n";
    if (t.kind == "static")
      cmake += "set_property(TARGET " + fq + " PROPERTY IMPORTED_LINK_INTERFACE_LANGUAGES " +
               join(u["languages"], " ") + ")\n";
    if (t.kind == "static")
      for (auto& k : t.settings["links"])
        if (!has(cm, qualify(k))) cm.push_back("$<LINK_ONLY:" + qualify(k) + ">");
    for (auto scope : {"public_link_libraries", "interface_link_libraries"})
      append(cm, t.settings[scope]);
    if (t.kind == "static") append(cm, t.settings["link_libraries"]);
    Settings properties = {{"INCLUDE_DIRECTORIES", {"${_root}/"+inc+""}},
                           {"COMPILE_DEFINITIONS", u["definitions"]},
                           {"COMPILE_OPTIONS", u["options"]},
                           {"LINK_OPTIONS", u["link_options"]},
                           {"LINK_LIBRARIES", cm}};
    if (!modules.empty()) properties["COMPILE_FEATURES"] = {"cxx_std_" + t.standard};
    for (auto& [key, values] : properties) {
      if (values.empty()) continue;
      auto property = [&](string scope) {
        cmake += "set_property(TARGET " + fq + " PROPERTY " + scope + key + " " +
                 quote(join(values, ";")) + ")\n";
      };
      property("INTERFACE_");
      if (!modules.empty() && key != "LINK_OPTIONS") property("IMPORTED_CXX_MODULES_");
    }
    if (!modules.empty()) {
      cmake += "target_sources(" + fq +
               " INTERFACE FILE_SET modules TYPE CXX_MODULES BASE_DIRS \"${_root}/"+inc+"\" FILES";
      for (auto& file : modules) cmake += " " + quote(file);
      cmake += ")\n";
    }
    cmake += "endif()\n";
    Args flags;
    for (auto& d : u["definitions"]) flags.push_back("-D" + d);
    append(flags, u["options"]);
    append(pc, u["link_options"]);
    for (auto& lib : u["link_libraries"]) pc.push_back(Path(lib).is_absolute() ? lib : "-l" + lib);
    write_file(dest / lib / "pkgconfig" / (n + ".pc"),
               "prefix=${pcfiledir}/"+up+"\nName: " + n + "\nDescription: " + w.name + " " + n +
                   "\nVersion: " + w.version + "\nCflags: -I${prefix}/"+inc+" " + join(flags) +
                   "\nLibs: -L${prefix}/"+lib+" " + join(pc) + "\n");
  }
  if (!metadata.empty()) {
    fs::create_directories(dest / inc);
    write_file(dest / "lib/cdev" / (w.name + ".json"),
               "{\"version\":" + quote(w.version) + ",\"abi\":" + quote(abi()) + ",\"targets\":{" +
                   join(metadata, ",") + "}}");
    set<string> helpers;
    for (auto& path : install.list("cmake_files")) {
      auto file = local(fs::current_path(), path);
      string name = file.filename();
      check(export_path(path) && file.extension() == ".cmake" && name != w.name + "Config.cmake" &&
                name != w.name + "ConfigVersion.cmake" && helpers.insert(name).second,
            "invalid CMake helper " + path);
      stage_file(file, cfg / name);
    }
    for (auto& name : install.list("cmake_includes")) {
      check(helpers.erase(name) == 1, "unknown or duplicate CMake helper " + name);
      cmake += "include(\"${CMAKE_CURRENT_LIST_DIR}/" + name + "\")\n";
    }
    write_file(cfg / (w.name + "Config.cmake"), cmake);
    write_file(cfg / (w.name + "ConfigVersion.cmake"),
               "set(PACKAGE_VERSION " + quote(w.version) +
                   ")\n"
                   "if(PACKAGE_FIND_VERSION VERSION_EQUAL "
                   "PACKAGE_VERSION)\nset(PACKAGE_VERSION_EXACT TRUE)\n"
                   "set(PACKAGE_VERSION_COMPATIBLE TRUE)\nendif()\n");
  }
  if (op == "package") {
    auto file = out / (label + ".tar.gz");
    capture({"tar", "-czf", temp.path / "archive", "-C", temp.path, label});
    fs::rename(temp.path / "archive", file);
    cout << file.string() << '\n';
    return;
  }
  prefix = fs::absolute(prefix);
  check(fs::weakly_canonical(prefix) == prefix, "unsafe prefix");
  map<Path, Path> files;
  for (auto& e : fs::recursive_directory_iterator(dest)) {
    auto f = e.path(), dst = prefix / f.lexically_relative(dest);
    check(!fs::is_symlink(dst) && fs::weakly_canonical(dst) == dst,
          "unsafe install path " + dst.string());
    if (fs::exists(dst))
      check(e.is_directory() ? fs::is_directory(dst)
                             : fs::is_regular_file(dst) && read_file(f) == read_file(dst),
            "conflicting file " + dst.string());
    if (e.is_regular_file()) files[f] = dst;
  }
  // Preflight alone cannot detect a full disk or a read-only subtree.
  // Keep existing entries intact and undo new entries in reverse order.
  vector<Path> created;
  auto ensure_directory = [&](Path path) {
    vector<Path> missing;
    for (; !fs::exists(path); path = path.parent_path()) missing.push_back(path);
    for (const auto& dir : missing | views::reverse)
      if (fs::create_directory(dir)) created.push_back(dir);
  };
  try {
    ensure_directory(prefix);
    if (!metadata.empty()) ensure_directory(prefix / inc);
    for (auto& [f, dst] : files) {
      if (fs::exists(dst)) {
        check(read_file(f) == read_file(dst), "conflicting file " + dst.string());
        continue;
      }
      ensure_directory(dst.parent_path());
      error_code ec;
      if (!fs::copy_file(f, dst, ec)) {
        if (ec != errc::file_exists) {
          error_code ignored;
          fs::remove(dst, ignored);
        }
        throw fs::filesystem_error("install", f, dst, ec);
      }
      created.push_back(dst);
    }
  } catch (...) {
    for (const auto& path : created | views::reverse) {
      error_code ec;
      fs::remove(path, ec);
      if (ec) cerr << "Could not roll back " << path << ": " << ec.message() << '\n';
    }
    throw;
  }
  cout << prefix.string() << '\n';
}
}  // namespace native
