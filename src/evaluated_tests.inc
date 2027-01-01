string translate(string s) {
  for (auto& [p, k] : artifacts) {
    if (s == p) return "{build}/bin/" + k;
    if (s == P(p).parent_path().string()) return "{build}/bin";
  }
  return sub(sub(s, b.string(), "{build}"), root.string(), "{source}");
}
string tests() {
  map<string, Fields> registrations, env;
  for (auto& [n, mode] : discover)
    registrations[n].values = {{"target", n}, {"discover", mode}, {"prefix", ""}};
  if (!fs::exists(b / "CTestTestfile.cmake")) {
    need(discover.empty(), "Test discovery without enable_testing");
    return "";
  }
  regex include(R"re(^include\("([^"]+)"\)$)re");
  for (auto& x : fs::recursive_directory_iterator(b))
    if (x.path().filename() == "CTestTestfile.cmake") {
      string out;
      for (auto line : split(read_file(x.path()), '\n')) {
        smatch m;
        if (!regex_match(line, m, include)) {
          out += line + "\n";
          continue;
        }
        string base = P(m[1].str()).filename();
        need(ranges::any_of(discover,
                            [&](auto& pair) {
                              return base.starts_with(pair.first + "_") &&
                                     (base.ends_with("_include.cmake") ||
                                      base.ends_with("_discovery_guard.cmake"));
                            }),
             "Unsupported CTest include " + base);
      }
      writeText(x.path(), out);
    }
  for (auto& [p, k] : artifacts)
    if (targets.at(k)["type"].str() == "EXECUTABLE") {
      need(under(fs::weakly_canonical(p), b) && !fs::exists(fs::symlink_status(p)),
           "Out-of-tree or existing executable " + p);
      fs::create_directories(P(p).parent_path());
      writeText(p, "");
      fs::permissions(p, fs::perms::owner_all);
    }
  auto data = parse(capture({"ctest", "--test-dir", b, "--show-only=json-v1"}));
  for (auto item : Json{data.get()}["tests"].list()) {
    auto n = item["name"].str();
    need(!registrations.contains(n), "Duplicate CTest name " + n);
    auto args = item["command"].strings();
    need(!args.empty(), "Unresolved test command " + n);
    auto& f = registrations[n];
    string cmd = args.front();
    args.erase(args.begin());
    if (artifacts.contains(cmd))
      f.values["target"] = artifacts.at(cmd);
    else
      f.values["command"] = cmd;
    if (has(args, "-DBUILD_DIR=" + b.string())) {
      need(adapter, n + " needs --test-adapter to run CMake diagnostic scripts against Ninja");
      need(args.size() >= 2 && args[args.size() - 2] == "-P",
           n + ": unsupported nested build test");
      P original = args.back(), dest = stage / original.filename();
      auto script = read_file(original);
      string needle = R"("${CMAKE_COMMAND}" --build "${BUILD_DIR}" --target)";
      need(script.contains(needle) && script.find(needle) == script.rfind(needle),
           n + ": unknown diagnostic script");
      script = sub(script, needle, R"(ninja -C "${BUILD_DIR}")");
      need(!fs::exists(dest) || read_file(dest) == script,
           n + ": conflicting test adapter filename");
      writeText(dest, script);
      args.back() = root / assets / original.filename();
    }
    for (auto& v : args) v = translate(v);
    f.lists["args"] = args;
    for (auto prop : item["properties"].list()) {
      string k = prop["name"].str();
      Json v = prop["value"];
      if (k == "WORKING_DIRECTORY") {
        P dir = v.str();
        if (under(dir, b)) {
          P subdir = P("work") / dir.lexically_relative(b);
          fs::create_directories(stage / subdir);
          f.values["cwd"] = (assets / subdir).lexically_normal().string();
          if (f.values["cwd"].ends_with("/")) f.values["cwd"].pop_back();
        } else
          f.values["cwd"] = path(dir);
      } else if (k == "TIMEOUT") {
        double x = json_object_get_double(v.j);
        need(x > 0 && x <= 2147483647 && int(x) == x,
             n + ": TIMEOUT requires positive whole seconds");
        f.values["timeout"] = to_string(int(x));
      } else if (k == "LABELS")
        f.lists["labels"] = v.strings();
      else if (k == "RUN_SERIAL")
        f.values["serial"] = v.str();
      else if (k == "WILL_FAIL") {
        need(f.values.contains("target"), n + ": WILL_FAIL needs a native executable");
        f.values["will_fail"] = v.str();
      } else if (k == "PASS_REGULAR_EXPRESSION") {
        auto expressions = v.strings();
        need(f.values.contains("target") && expressions.size() == 1 &&
                 !expressions[0].empty() && !expressions[0].contains(';'),
             n + ": requires a single PASS_REGULAR_EXPRESSION on a native executable");
        f.values["pass_regex"] = expressions[0];
      } else if (k == "ENVIRONMENT") {
        for (auto a : v.strings()) {
          a = translate(a);
          auto pos = a.find('=');
          need(pos != string::npos, "Invalid CTest environment");
          env[n].values[a.substr(0, pos)] = a.substr(pos + 1);
        }
      } else
        fail(n + ": unsupported test property " + k);
    }
  }
  string out;
  for (auto& [n, f] : registrations) {
    auto key = "tests." + enc(n);
    out += f.table(key);
    if (env.contains(n)) out += env[n].table(key + ".env");
  }
  cout << registrations.size() << " test registrations including " << discover.size()
       << " dynamic providers\n";
  return out;
}
