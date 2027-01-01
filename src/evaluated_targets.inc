void load() {
  for (auto e : api("cache")["entries"].list()) cache[e["name"].str()] = e["value"].str();
  ns = cache["CMAKE_PROJECT_NAME"];
  trace();
  auto configs = api("codemodel")["configurations"].list();
  need(configs.size() == 1, "expected one configuration");
  need(configs.front()["name"].str() == cfg,
       "Requested configuration " + cfg + " differs from evaluated configuration " +
           configs.front()["name"].str());
  for (auto e : configs.front()["targets"].list()) {
    string k = e["name"].str();
    need(!targets.contains(k), "Duplicate target " + k);
    auto t = targets[k] = read(reply / e["jsonFile"].str());
    for (auto a : t["artifacts"].list()) artifacts[b / a["path"].str()] = k;
    auto type = t["type"].str();
    if (type == "SHARED_LIBRARY")
      for (auto a : t["artifacts"].list())
        shared_dirs.insert((b / a["path"].str()).parent_path());
    if (has({"STATIC_LIBRARY", "SHARED_LIBRARY", "EXECUTABLE"}, type)) {
      real[k] = t;
      if (t["install"].j && !t["paths"]["build"].str().starts_with("_deps/")) installed.insert(k);
    } else
      need((type == "INTERFACE_LIBRARY" && k.contains("@synth_")) ||
               (type == "UTILITY" && (k.starts_with("Continuous") || k.starts_with("Nightly") ||
                                      k.starts_with("Experimental"))),
           "Unsupported target " + k);
  }
  for (auto e : configs.front()["directories"].list())
    dirs.push_back(read(reply / e["jsonFile"].str()));
  for (auto& e : fs::directory_iterator(b / "CMakeFiles")) {
    for (string lang : {"C", "CXX"}) {
      auto p = e.path() / ("CMake" + lang + "Compiler.cmake");
      if (!fs::is_regular_file(p)) continue;
      auto s = read_file(p);
      auto field = [&](string k) {
        smatch m;
        return regex_search(s, m, regex("set\\(CMAKE_" + lang + "_" + k + " \"([^\"]*)\"")) ? m[1].str() : "";
      };
      need(has({"GNU", "Clang", "AppleClang"}, field("COMPILER_ID")),
           "Evaluated import needs GNU or Clang style compiler flags");
      standards[lang] = field("STANDARD_COMPUTED_DEFAULT");
      extensions[lang] = field("EXTENSIONS_COMPUTED_DEFAULT");
    }
  }
  need(!real.empty(), "No buildable targets");
  for (auto [k, t] : real) {
    auto disk = t["nameOnDisk"].str();
    if (!has({k, "lib" + k + ".a", "lib" + k + ".so", "lib" + k + ".dylib", k + ".exe"}, disk)) {
      need(snapshot && !installed.contains(k), k + ": unsupported output name " + disk);
      cout << "Local target " << k << " uses native artifact naming instead of " << disk << '\n';
    }
  }
  installers();
  for (auto k : set<string>(installed)) closure(k);
}
Args links(string k) {
  Args out;
  for (auto e : targets.at(k)["dependencies"].list()) {
    string n = e["id"].str();
    n.resize(min(n.size(), n.find("::")));
    if (real.contains(n) && !has(out, n)) out.push_back(n);
  }
  return out;
}
void closure(string k) {
  for (auto d : links(k))
    if (installed.insert(d).second) closure(d);
}
string path(P p) {
  p = fs::weakly_canonical(root / p);
  if (generators.contains(p)) return "@gen/" + generators.at(p).values.at("output");
  if (under(p, b)) {
    need(snapshot, "Generated input needs --snapshot or a generator adapter: " + p.string());
    P rel = P("generated") / p.lexically_relative(b), dest = stage / rel;
    if (fs::is_directory(p)) {
      // Copying a generated source may already have created the header directory.
      if (scanned_includes.insert(p).second) {
        fs::create_directories(dest);
        for (fs::recursive_directory_iterator i(p), end; i != end; ++i) {
          if (has({"CMakeFiles", "_deps", ".cmake"}, i->path().filename())) {
            i.disable_recursion_pending();
            continue;
          }
          if (i->is_regular_file() &&
              has({".h", ".hh", ".hpp", ".hxx", ".inc"}, i->path().extension()))
            path(i->path());
        }
      }
    } else if (!fs::exists(dest)) {
      fs::create_directories(dest.parent_path());
      fs::copy_file(p, dest);
    }
    return assets / rel;
  }
  for (auto& [n, base] : sources)
    if (under(p, base)) {
      need(snapshot, "Local dependency needs --snapshot: " + n);
      P rel = P("deps") / n;
      if (!fs::exists(stage / rel)) {
        fs::create_directories(stage / rel);
        for (fs::recursive_directory_iterator i(base), end; i != end; ++i) {
          P file = i->path(), to = stage / rel / file.lexically_relative(base);
          if (has({".git", "build", "__pycache__", "cdev.toml", "cdev-migration", "cpp-init.toml", "cpp-init-migration",
                   ".cdev-cpp", ".cpp-init"},
                  file.filename())) {
            i.disable_recursion_pending();
            continue;
          }
          if (i->is_symlink())
            fs::copy_symlink(file, to);
          else if (i->is_directory())
            fs::create_directory(to);
          else
            fs::copy_file(file, to);
        }
      }
      return assets / rel / p.lexically_relative(base);
    }
  if (under(p, root)) return p.lexically_relative(root);
  need(snapshot, "External path needs --snapshot: " + p.string());
  return p;
}
// Native graphs supply their own relative DSO searches. Keep external paths
// in the same fragment and let the final temporary-path check reject unknowns.
string runtime_search(string arg) {
  for (string prefix : {"-Wl,-rpath,", "-Wl,-rpath-link,"}) {
    if (!arg.starts_with(prefix) || arg.find(',', prefix.size()) != string::npos) continue;
    string paths;
    for (auto& dir : split(arg.substr(prefix.size()), ':')) {
      if (shared_dirs.contains(dir) && under(dir, b)) continue;
      if (!paths.empty()) paths += ':';
      paths += dir;
    }
    return paths.empty() ? "" : prefix + paths;
  }
  return arg;
}
Fields target(string n, Json t) {
  auto groups = t["compileGroups"].list();
  need(!groups.empty(), n + ": missing compile groups");
  Fields f;
  auto& l = f.lists;
  auto type = t["type"].str();
  bool pub = installed.contains(n) && type != "EXECUTABLE";
  set<string> seen;
  for (auto g : groups) {
    auto lang = g["language"].str();
    bool c = lang == "C";
    need((c || lang == "CXX") && seen.insert(lang).second && standards.contains(lang),
         n + ": expected one compile group per language");
    auto& opts = l[groups.size() == 1 ? "options" : c ? "c_options" : "cpp_options"];
    for (auto e : g["compileCommandFragments"].list())
      for (auto v : shell(e["fragment"].str())) opts.push_back(v);
    auto stdver = g["languageStandard"]["standard"].str();
    if (stdver.empty()) stdver = standards.at(lang);
    if (!ranges::any_of(opts, [](auto& s) { return s.starts_with("-std="); })) {
      need(stdver == standards.at(lang), n + ": unable to infer implicit compiler dialect");
      opts.push_back(string(extensions.at(lang) == "ON" ? "-std=gnu" : "-std=c") +
                     (c ? "" : "++") + stdver);
    }
    need(c ? has({"11","17","23"}, stdver) : has({"17","20","23","26"}, stdver),
         n + ": unsupported standard " + stdver);
    f.values[c ? "c_standard" : "standard"] = stdver;
    for (auto e : g["includes"].list()) {
      P p = path(e["path"].str());
      bool sys = e["isSystem"].str() == "true";
      if (p.is_absolute() || sys || (groups.size() > 1 && !pub)) {
        opts.push_back(sys ? "-isystem" : "-I");
        opts.push_back(root / p);
      } else {
        auto& dirs = l[pub ? "public_includes" : "includes"];
        if (!has(dirs, p)) dirs.push_back(p);
      }
    }
    for (auto d : g["defines"].list()) {
      auto value = d["define"].str();
      if (groups.size() > 1) opts.push_back("-D" + value);
      else l["definitions"].push_back(value);
    }
  }
  f.values["type"] = type == "EXECUTABLE"       ? "executable"
                     : type == "STATIC_LIBRARY" ? "static"
                                                : "shared";
  if (excluded.contains(n)) f.values["excluded"] = "true";
  l["sources"];
  l["public_modules"];
  l["headers"];
  for (auto s : t["sources"].list()) {
    if (!s["compileGroupIndex"].j) continue;
    auto group = groups.at(stoul(s["compileGroupIndex"].str()));
    need((group["language"].str() == "C") == s["path"].str().ends_with(".c"),
         n + ": source language override unsupported");
    Json fileSet;
    if (s["fileSetIndex"].j) fileSet = t["fileSets"].list().at(stoul(s["fileSetIndex"].str()));
    bool pub = fileSet["type"].str() == "CXX_MODULES" && fileSet["visibility"].str() == "PUBLIC";
    l[pub ? "public_modules" : "sources"].push_back(path(s["path"].str()));
  }
  l["links"] = links(n);
  for (auto e : t["link"]["commandFragments"].list())
    for (auto a : shell(e["fragment"].str())) {
      if (artifacts.contains(b / a)) continue;
      if (e["role"].str() == "libraries" && !e["backtrace"].j && a.contains(b.string())) {
        a = runtime_search(a);
        if (a.empty()) continue;
      }
      if (a.starts_with("-l"))
        l["link_libraries"].push_back(a.substr(2));
      else if (P(a).is_absolute()) {
        need(snapshot && fs::is_regular_file(a), n + ": external library needs --snapshot " + a);
        l["link_libraries"].push_back(a);
      } else if (a.starts_with("-"))
        l["link_options"].push_back(a);
      else
        fail(n + ": unsupported linker input " + a);
    }
  if (pub) exports(n, t, f);
  return f;
}
string emit() {
  string body;
  int i = 0;
  for (auto& [p, g] : generators) body += g.table("generate.step" + to_string(i++));
  Fields project;
  auto& v = project.values;
  for (auto& [n, t] : real) {
    auto f = target(n, t);
    for (string key : {"standard", "c_standard"})
      if (f.values.contains(key)) v[key] = max(v[key], f.values[key]);
    body += f.table("targets." + enc(n));
  }
  v["name"] = cache["CMAKE_PROJECT_NAME"];
  string version = cache["CMAKE_PROJECT_VERSION"];
  if (version.empty()) version = "0.1.0";
  while (count(version.begin(), version.end(), '.') < 2) version += ".0";
  v["version"] = version;
  v["snapshot_config"] = cfg;
  if (v.contains("standard")) v["snapshot_compiler"] = cache["CMAKE_CXX_COMPILER"];
  if (v.contains("c_standard")) v["snapshot_cc"] = cache["CMAKE_C_COMPILER"];
  install.lists["targets"] = Args(installed.begin(), installed.end());
  install.values["cmake_namespace"] = ns;
  for (auto k : {"cmake_files", "cmake_includes", "files"}) install.lists[k];
  return project.table("project") + install.table("install") + body + tests();
}
