void installers() {
  string lib = cache["CMAKE_INSTALL_LIBDIR"], inc = cache["CMAKE_INSTALL_INCLUDEDIR"];
  if (lib.empty()) lib = "lib";
  if (inc.empty()) inc = "include";
  if (lib != "lib") install.values["libdir"] = lib;
  if (inc != "include") install.values["includedir"] = inc;
  auto& files = install.lists["files"];
  for (auto d : dirs) {
    if (d["paths"]["build"].str().starts_with("_deps/")) continue;
    for (auto r : d["installers"].list()) {
      auto kind = r["type"].str(), dest = r["destination"].str();
      if (kind == "cxxModuleBmi" && r["paths"].list().empty()) continue;
      need(has({"file", "directory", "fileSet", "target", "export"}, kind),
           "Unsupported install rule " + kind);
      if (kind == "target")
        need(dest == lib || dest == "bin", "Unsupported target destination " + dest);
      if (!has({"fileSet", "file", "directory"}, kind)) continue;
      for (auto e : r["paths"].list()) {
        if (kind == "fileSet") {
          string from = e["from"].j ? e["from"].str() : e.str(),
                 to = e["to"].j ? e["to"].str() : P(from).filename().string();
          files.push_back(path(from) + "=" + dest + "/" + to);
          continue;
        }
        need(json_object_is_type(e.j, json_type_string), "Unsupported renamed install " + e.str());
        P p = root / e.str();
        if (under(p, b) &&
            (p.string().ends_with("Config.cmake") || p.string().ends_with("ConfigVersion.cmake"))) {
          need(snapshot, "Regenerating package exports requires --snapshot");
          continue;
        }
        if (p.extension() == ".cmake") {
          install.lists["cmake_files"].push_back(path(p));
          continue;
        }
        Args sorted;
        if (fs::is_directory(p)) {
          for (auto& x : fs::recursive_directory_iterator(p))
            if (x.is_regular_file()) sorted.push_back(x.path());
          ranges::sort(sorted);
        } else
          sorted.push_back(p);
        for (auto& x : sorted)
          files.push_back(path(x) + "=" + dest + "/" +
                          P(x).lexically_relative(p.parent_path()).string());
      }
    }
  }
  regex allowed(
      R"((?:include|if|endif|find_dependency|check_required_components)\([^()]*\)|add_library\(\w+ ALIAS [\w:.-]+\))",
      regex::icase);
  for (auto& p : templates) {
    auto s = read_file(p);
    int i = 0;
    for (auto line : split(s, '\n')) {
      i++;
      line.erase(0, line.find_first_not_of(" \t\r"));
      line.erase(line.find_last_not_of(" \t\r") + 1);
      if (line.empty() || line.starts_with("#") || line == "@PACKAGE_INIT@") continue;
      need(regex_match(line, allowed),
           p.string() + ":" + to_string(i) +
               ": custom package configuration requires a CMake adapter");
    }
    cout << "Regenerating " << p.filename()
         << " as a native SDK with namespaced targets and bundled graph dependencies. Review "
            "package aliases and version policy.\n";
    for (auto& h : install.lists["cmake_files"])
      if (s.contains(P(h).filename().string()))
        install.lists["cmake_includes"].push_back(P(h).filename());
  }
}
void exports(string n, Json t, Fields& f) {
  auto& l = f.lists;
  for (auto d : dirs)
    for (auto r : d["installers"].list()) {
      if (r["type"].str() != "export" || !ranges::any_of(r["exportTargets"].list(), [&](Json x) {
            return x["id"].str() == t["id"].str();
          }))
        continue;
      auto s = read_file(b / r["paths"].strings().at(0));
      smatch m;
      string name = "(?:[\\w.-]+::)?" + sub(n, ".", "\\.");
      if (!regex_search(s, m, regex("set_target_properties\\(" + name + " PROPERTIES\\n"))) {
        need(regex_search(s, regex("add_library\\(" + name + " ")),
             n + ": renamed export requires a CMake adapter");
        continue;
      }
      size_t start = m.position() + m.length();
      string block = s.substr(start, s.find("\n)", start) - start);
      regex prop(R"re(^  INTERFACE_(\w+) "(.*)"$)re");
      for (auto line : split(block, '\n')) {
        if (!regex_match(line, m, prop)) continue;
        string key = m[1], val = sub(m[2], "\\$", "$");
        if (key == "COMPILE_FEATURES" || key == "INCLUDE_DIRECTORIES") continue;
        if (key == "LINK_LIBRARIES") {
          for (auto lib : split(val)) {
            if (lib.empty()) continue;
            auto resolved =
                aliases.contains(lib) ? aliases[lib] : lib.substr(lib.find_last_of(':') + 1);
            if (real.contains(resolved)) {
              need(flag(l["links"], resolved), n + ": inconsistent export " + lib);
              l["public_links"].push_back(resolved);
            } else {
              need(regex_match(lib, regex("[\\w+.-]+")), n + ": unresolved export " + lib);
              l["public_link_libraries"].push_back(lib);
            }
          }
          continue;
        }
        need(has({"COMPILE_OPTIONS", "COMPILE_DEFINITIONS", "LINK_OPTIONS"}, key),
             n + ": unsupported export INTERFACE_" + key);
        string field = key == "COMPILE_OPTIONS" ? "options"
                       : key == "LINK_OPTIONS"  ? "link_options"
                                                : "definitions";
        for (auto a : split(val)) {
          if (regex_match(a, m, regex(R"(\$<\$<CONFIG:([\w,]+)>:([^<>]+)>)"))) {
            if (!has(split(lower(m[1]), ','), lower(cfg))) continue;
            a = m[2].str();
          }
          if (regex_match(a, m, regex(R"(\$<\$<CXX_COMPILER_ID:(\w+)>:([^<>]+)>)"))) {
            if (!has(l[field], m[2])) continue;
            a = m[2].str();
          }
          // A configured BOOL literal is stable for this snapshot. Do not guess
          // at nested or otherwise unknown generator expressions.
          if (regex_match(a, m, regex(R"(\$<\$<BOOL:(ON|OFF|TRUE|FALSE|YES|NO|1|0)>:([^<>]+)>)",
                                     regex::icase))) {
            if (has({"off", "false", "no", "0"}, lower(m[1]))) continue;
            a = m[2].str();
          }
          need(!a.contains("$"), n + ": unsupported interface expression " + a);
          auto prefix = flag(l[field], a) ? "public_" : "interface_";
          l[prefix + field].push_back(a);
        }
      }
    }
}
