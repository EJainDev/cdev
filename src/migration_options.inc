// A snapshot of a top-level CMake configuration, never a CMake interpreter.
struct MigrationOptions {
  std::map<string, bool> overrides;
  std::set<string> declared;
  bool no_tests = false;
  string cmake_version;

  void arguments(const Strings& args) {
    for (size_t i = 0; i < args.size(); ++i) {
      if (args[i] == "--no-tests") {
        no_tests = true;
      } else if (args[i] == "--cmake-version" && i + 1 < args.size()) {
        cmake_version = args[++i];
        require(cmake_version == "4.3" || cmake_version == "4.4",
                "Expected CMake snapshot 4.3 or 4.4");
      } else {
        require(args[i] == "--option" && i + 1 < args.size(), "Expected --option NAME=ON|OFF");
        auto spec = args[++i];
        require(std::regex_match(spec, std::regex("[A-Za-z_][A-Za-z_0-9]*=(ON|OFF)")),
                "Invalid option " + spec);
        require(overrides.emplace(spec.substr(0, spec.find('=')), spec.ends_with("=ON")).second,
                "Duplicate override " + spec);
      }
    }
    require(!no_tests || !overrides.contains("BUILD_TESTS"), "Conflicting test selections");
  }

  bool define(const Strings& a) {
    require(
        a.size() == 3 && std::regex_match(a[0], std::regex("BUILD_(TESTS|EXAMPLES|BENCHMARKS)")),
        "Expected option(BUILD_TESTS|BUILD_EXAMPLES|BUILD_BENCHMARKS help default)");
    require(declared.insert(a[0]).second, "Repeated option " + a[0]);
    require(a[2] == "ON" || a[2] == "OFF" || a[2] == "${PROJECT_IS_TOP_LEVEL}",
            "Unsupported option default " + a[2]);
    if (a[0] == "BUILD_TESTS" && no_tests) return false;
    if (overrides.contains(a[0])) return overrides.at(a[0]);
    return a[2] != "OFF";
  }
};
