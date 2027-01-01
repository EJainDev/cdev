void configure(Args args, bool trust) {
  need(!fs::exists(fs::symlink_status(manifest)) && !fs::exists(fs::symlink_status(assets)),
       "Migration output already exists");
  auto src = read_file("CMakeLists.txt");
  cerr << "CMake executes project and dependency scripts with your permissions. Disconnected "
          "FetchContent is not a sandbox.\n";
  if (!trust) {
    need(isatty(0) && yes(ask("Trust these scripts and configure? [y/N] ")), "Configure declined");
    if (regex_search(src, regex(R"(option\s*\(\s*BUILD_TESTS\b)", regex::icase))) {
      auto s = lower(
          ask("Include tests and adapt recognized CMake diagnostic scripts to Ninja? [Y/n] "));
      need(s.empty() || yes(s) || s == "n" || s == "no", "Expected yes or no");
      if (s == "n" || s == "no")
        args.push_back("-DBUILD_TESTS=OFF");
      else {
        args.push_back("-DBUILD_TESTS=ON");
        args.push_back("--test-adapter");
      }
    }
    regex re(R"(FetchContent_Declare\s*\(\s*(\w+))", regex::icase);
    set<string> seen;
    for (sregex_iterator i(src.begin(), src.end(), re), end; i != end; ++i) {
      string n = (*i)[1];
      if (!seen.insert(n).second) continue;
      auto p = ask("Local " + n + " source directory (blank if unused or installed): ");
      if (p != "") args.push_back("--fetch=" + n + "=" + p);
    }
    if (yes(ask(
            "Copy local dependencies and generated files, retaining installed SDK paths? [y/N] ")))
      args.push_back("--snapshot");
  }
  cfg = option(args, "--config", "Release");
  need(has({"Release", "Debug", "RelWithDebInfo", "MinSizeRel"}, cfg), "invalid configuration");
  snapshot = flag(args, "--snapshot");
  adapter = flag(args, "--test-adapter");
  bool skip = flag(args, "--no-tests");
  map<string, string> flags;
  while (!args.empty()) {
    bool fetch = args.front().starts_with("--fetch");
    string s;
    if (args.front().starts_with("-D") && args.front().size() > 2) {
      s = args.front().substr(2);
      args.erase(args.begin());
    } else {
      s = option(args, fetch ? "--fetch" : args.front() == "-D" ? "-D" : "--option");
      if (s.empty()) done(args);
    }
    auto pos = s.find('=');
    string k = s.substr(0, pos), v = s.substr(pos + 1);
    need(pos != string::npos && regex_match(k, regex("\\w+")), "Expected NAME=VALUE: " + s);
    if (fetch) {
      for (auto& c : k) c = toupper(c);
      P p = fs::weakly_canonical(fs::absolute(v));
      need(!sources.contains(k) && fs::is_regular_file(p / "CMakeLists.txt") && !under(stage, p),
           "Invalid local dependency " + s);
      sources[k] = p;
      flags["FETCHCONTENT_SOURCE_DIR_" + k] = p;
    } else {
      need(!k.starts_with("FETCHCONTENT_") && k != "CMAKE_BUILD_TYPE" &&
               k != "CMAKE_PROJECT_INCLUDE" && !flags.contains(k),
           "Invalid, duplicate or reserved cache option " + k);
      flags[k] = v;
    }
  }
  if (skip) flags["BUILD_TESTING"] = flags["BUILD_TESTS"] = "OFF";
  fs::create_directories(stage);
  auto query = reply.parent_path() / "query";
  fs::create_directories(query);
  for (auto k : {"codemodel-v2", "cache-v2"}) writeText(query / k, "");
  Args cmd = {"cmake",
              "-S",
              ".",
              "-B",
              b,
              "-G",
              "Ninja",
              "--trace-expand",
              "--trace-format=json-v1",
              "--trace-redirect=" + (b / "trace").string(),
              "-DCMAKE_BUILD_TYPE=" + cfg,
              "-DFETCHCONTENT_FULLY_DISCONNECTED=ON",
              "-DFETCHCONTENT_UPDATES_DISCONNECTED=ON",
              "-DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF"};
  for (auto& [k, v] : flags) cmd.push_back("-D" + k + "=" + v);
  if (execute(cmd))
    fail(
        "CMake configure failed; review diagnostics above and provide local sources via --fetch "
        "NAME=DIR");
}
void trace() {
  ifstream in(b / "trace");
  string line;
  vector<pair<string, Args>> commands;
  while (getline(in, line)) {
    auto obj = parse(line);
    Json j{obj.get()};
    P f = j["file"].str();
    bool dep = false;
    for (auto& [k, p] : sources)
      if (under(f, p)) dep = true;
    if (!dep && !under(f, root)) continue;
    string cmd = lower(j["cmd"].str()), where = f.string() + ":" + j["line"].str() + ": " + cmd;
    Args a = j["args"].strings();
    if (a.empty()) continue;
    if (cmd == "annotest_discover_tests" || cmd == "gtest_discover_tests") {
      need(a.size() == 1, where + " needs explicit discovery settings");
      discover[a[0]] = cmd.substr(0, cmd.find('_'));
    }
    if (cmd == "add_library" || cmd == "add_executable") {
      if (has(a, "EXCLUDE_FROM_ALL")) excluded.insert(a[0]);
      if (a.size() > 2 && a[1] == "ALIAS") aliases[a[0]] = a[2];
    }
    if (cmd == "install" && !dep) {
      need(a[0] != "PROGRAMS" && !has(a, "PERMISSIONS") && !has(a, "FILE_PERMISSIONS") &&
               !has(a, "DIRECTORY_PERMISSIONS") && !has(a, "EXCLUDE_FROM_ALL"),
           where + " install permissions or component selection needs a CMake adapter");
    }
    if (cmd == "install" && a[0] == "DIRECTORY") {
      for (auto& x : a)
        need(!has({"PATTERN", "REGEX", "FILES_MATCHING", "EXCLUDE", "USE_SOURCE_PERMISSIONS"}, x),
             "filtered directory needs a CMake adapter " + where);
      for (auto& x : a) {
        if (x == "DESTINATION") break;
        need(!x.ends_with("/"), where + " contents-only directory needs a CMake adapter");
      }
    }
    if (cmd == "add_dependencies") fail(where + " explicit build ordering needs a CMake adapter");
    if (cmd == "configure_package_config_file") {
      if (!dep)
        templates.push_back(f.parent_path() / a[0]);
      else
        cout << "Bundling dependency without its standalone package config: " << a[0] << '\n';
    }
    if (cmd == "add_custom_command" && a[0] == "OUTPUT")
      generator(where, a);
    else if (cmd == "add_custom_command" || cmd == "add_custom_target")
      commands.emplace_back(where, a);
    if (cmd == "install" && a[0] == "EXPORT" && !dep)
      for (size_t i = 1; i < a.size(); i++)
        if (a[i - 1] == "NAMESPACE") {
          ns = a[i];
          if (ns.ends_with("::")) ns.resize(ns.size() - 2);
        }
    if (cmd == "fetchcontent_makeavailable")
      for (auto& x : a) {
        for (auto& c : x) c = toupper(c);
        need(sources.contains(x), where + " requires --fetch " + x + "=DIR");
      }
  }
  for (auto& [where, a] : commands)
    need(a.size() > 1 && a[0] == "TARGET" && discover.contains(a[1]) &&
             enc(a).contains("DiscoverTests.cmake"),
         where + " cannot preserve custom operation " + a[0]);
}
void generator(string where, Args a) {
  string msg = where + " needs one absolute OUTPUT, COMMAND, DEPENDS files, VERBATIM";
  auto it = find(a.begin(), a.end(), "DEPENDS");
  need(a.size() >= 8 && a[2] == "COMMAND" && count(a.begin(), a.end(), "COMMAND") == 1 &&
           a.back() == "VERBATIM" && it > a.begin() + 3 && it < a.end() - 2,
       msg);
  P dest = a[1];
  need(dest.is_absolute() && under(fs::weakly_canonical(dest), b) && !generators.contains(dest) &&
           fs::is_regular_file(a[3]) && count(a.begin() + 3, it, a[1]) == 1,
       msg);
  auto& g = generators[dest];
  g.values["output"] = dest.lexically_relative(b);
  for (auto i = it + 1; i < a.end() - 1; i++) {
    need(P(*i).is_absolute() && fs::is_regular_file(*i), msg);
    g.lists["inputs"].push_back(path(*i));
  }
  for (auto i = a.begin() + 3; i != it; i++) {
    need(!i->contains("$<") && !has({"WORKING_DIRECTORY", "BYPRODUCTS", "COMMENT"}, *i), msg);
    g.lists["command"].push_back(*i == a[1] ? "{output}"
                                            : sub(*i, root.string() + "/", "{source}/"));
  }
}
