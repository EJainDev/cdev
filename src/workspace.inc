// Literal, project-owned directories only. Removing a registration never deletes a file.
void directory_edit(Project& p, const Strings& args) {
  require(args.size() == 2, "Expected a project-relative subdirectory");
  safe_path(args[1]);
  auto dir = fs::path(args[1]).lexically_normal().generic_string();
  auto path = dir + "/" + root;
  safe_path(path);
  require(dir != "." && dir.back() != '/' && fs::is_regular_file(path),
          "Expected a child CMakeLists.txt");
  auto label = "directory " + dir;
  if (args[0] == "add-subdir") {
    require(!p.files.contains(path), "Already registered " + dir);
    append(p.files.at(root), region(label, "add_subdirectory(" + dir + ")\n"));
  } else {
    auto found = blocks(p, label);
    std::erase_if(found, [&](auto& b) { return b.label != label; });
    require(found.size() == 1 && found.front().label == label && found.front().path == root,
            "Expected one managed subdirectory");
    found.front().erase(p);
    Project outside = p;
    std::erase_if(outside.files, [&](auto& entry) { return entry.first.starts_with(dir + "/"); });
    for (auto& [file, text] : p.files) {
      if (!file.starts_with(dir + "/")) continue;
      for (auto& c : parse(text)) {
        if (!c.target() && c.name != "add_custom_target") continue;
        require(literal(c.first()), "Cannot verify dynamic target in " + file);
        no_consumers(outside, c.first());
      }
    }
  }
}

const std::map<string, string> properties{{"include-dir", "target_include_directories"},
                                          {"define", "target_compile_definitions"},
                                          {"compile-option", "target_compile_options"},
                                          {"link-option", "target_link_options"},
                                          {"depends", "add_dependencies"}};

void property_edit(Project& p, const Strings& args) {
  require(args.size() >= 3, "Expected target and value");
  auto name = args[1], op = args[0], value = args[2];
  auto t = p.choose(name);
  string scope = "PRIVATE", config;
  bool explicit_scope = false;
  for (size_t i = 3; i < args.size(); ++i) {
    auto k = args[i];
    if (k == "--when" && ++i < args.size() && config.empty() && literal(args[i]))
      config = args[i];
    else {
      require(!explicit_scope && (k == "--private" || k == "--public" || k == "--interface"),
              "Invalid visibility or configuration");
      explicit_scope = true;
      scope = k == "--interface" ? "INTERFACE" : k == "--public" ? "PUBLIC" : "PRIVATE";
    }
  }
  if (op == "depends") {
    require(!explicit_scope && config.empty() && name != value && p.targets.contains(value),
            "Expected a distinct local dependency");
    scope = "";
  } else {
    if (op == "include-dir") {
      safe_path((fs::path(t.path).parent_path() / value).generic_string());
      require(fs::is_directory(fs::path(t.path).parent_path() / value),
              "Missing include directory");
      value = "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/" + value + ">";
    } else {
      static const std::regex definition("[a-zA-Z_][a-zA-Z_0-9]*(=[a-zA-Z_0-9.+/-]+)?");
      static const std::regex flag("-[a-zA-Z0-9_+./=,:-]+");
      require(std::regex_match(value, op == "define" ? definition : flag),
              "Invalid definition or option");
    }
    if (!config.empty()) value = "$<$<CONFIG:" + config + ">:" + value + ">";
    scope += " ";
  }
  auto body = properties.at(op) + "(" + name + " " + scope + value + ")\n";
  auto block = region("target " + name + " " + op, body);
  auto& text = p.files.at(t.path);
  if (!text.contains(block)) append(text, block);
}

// Keep output and its build rule in the same directory as the consuming target.
void generate(Project& p, const Strings& args) {
  require(args.size() >= 5, "generate TARGET STEP OUTPUT SCRIPT [INPUT ...]");
  auto name = args[1], step = args[2], file = args[3];
  auto t = p.choose(name);
  require(literal(step) && !p.targets.contains(step) && !p.ambiguous.contains(step),
          "Expected a new custom target name");
  safe_path(file);
  require(fs::path(file).filename() == file &&
              (file.ends_with(".c") || file.ends_with(".cpp") || file.ends_with(".cc") || file.ends_with(".cxx")),
          "Specify a generated C or C++ filename");
  auto& text = p.files.at(t.path);
  string output = "\"${CMAKE_CURRENT_BINARY_DIR}/cdev-generated/" + file + "\"";
  require(!text.contains(output), "Output already registered");
  string inputs, parameters;
  for (size_t i = 4; i < args.size(); ++i) {
    safe_path((fs::path(t.path).parent_path() / args[i]).generic_string());
    require(fs::is_regular_file(fs::path(t.path).parent_path() / args[i]),
            "Missing input " + args[i]);
    auto path = "${CMAKE_CURRENT_SOURCE_DIR}/" + args[i];
    inputs += " \"" + path + "\"";
    if (i > 4) parameters += " \"-DINPUT" + to_string(i - 4) + "=" + path + "\"";
  }
  string body = "add_custom_command(OUTPUT " + output +
                "\n"
                "  COMMAND \"${CMAKE_COMMAND}\" -E make_directory "
                "\"${CMAKE_CURRENT_BINARY_DIR}/cdev-generated\"\n"
                "  COMMAND \"${CMAKE_COMMAND}\" \"-DOUTPUT=" +
                output.substr(1) + parameters + " -P \"${CMAKE_CURRENT_SOURCE_DIR}/" + args[4] +
                "\"\n  DEPENDS" + inputs +
                "\n  VERBATIM)\n"
                "add_custom_target(" +
                step + " DEPENDS " + output +
                ")\n"
                "add_dependencies(" +
                name + " " + step +
                ")\n"
                "target_sources(" +
                name + " PRIVATE " + output + ")\n";
  append(text, region("target " + name + " generate", body));
}

// Report declared edges. CMake itself resolves usage requirements at build time.
void graph(const Project& p, const Strings& args) {
  require(args.size() == 1 || (args.size() == 2 && p.targets.contains(args[1])),
          "graph [local-target]");
  std::map<string, Strings> edges;
  for (auto& [path, text] : p.files)
    for (auto& c : parse(text)) {
      if (c.nested || c.args.empty() ||
          (c.name != "target_link_libraries" && c.name != "add_dependencies"))
        continue;
      for (size_t i = 1; i < c.args.size(); ++i) {
        auto& v = c.args[i];
        if (v != "PRIVATE" && v != "INTERFACE" && v != "PUBLIC" && !v.contains('$'))
          edges[c.first()].push_back(v);
      }
    }
  for (auto& [name, t] : p.targets) {
    if (args.size() == 2 && name != args[1]) continue;
    std::set<string> seen;
    auto visit = [&](auto&& self, const string& key, string path) -> void {
      std::cout << path << '\n';
      if (!seen.insert(key).second) return;
      for (auto& next : edges[key]) self(self, next, path + " -> " + next);
    };
    visit(visit, name, name);
  }
}

void module_edit(Project& p, const Strings& args) {
  require(args.size() >= 2, "Expected a module target");
  auto name = args[1];
  auto t = p.choose(name);
  auto& text = p.files.at(t.path);
  string body;
  if (args.front() == "import-std") {
    require(args.size() == 2, "import-std TARGET");
    body = "get_target_property(_cpp_init_std " + name +
           " CXX_STANDARD)\n"
           "if(CMAKE_VERSION VERSION_LESS 4.4 OR NOT _cpp_init_std MATCHES \"^(23|26)$\")\n"
           "  message(FATAL_ERROR \"Unsupported import std. Check the C++ standard, compiler and "
           "CMake experimental opt-in before project().\")\n"
           "endif()\nunset(_cpp_init_std)\n"
           "set_property(TARGET " +
           name + " PROPERTY CXX_MODULE_STD ON)\n";
  } else {
    require(
        args.size() == 3 || (args.size() == 4 && (args[3] == "--public" || args[3] == "--private")),
        "add-module TARGET FILE [--public|--private]");
    safe_path((fs::path(t.path).parent_path() / args[2]).generic_string());
    require(fs::is_regular_file(fs::path(t.path).parent_path() / args[2]),
            "Missing module interface");
    for (auto& c : parse(text))
      if ((c.target() || c.name == "target_sources") && c.first() == name)
        require(std::ranges::find(c.args, args[2]) == c.args.end(), "Source already registered");
    string scope = args.size() == 4 && args[3] == "--public" ? "PUBLIC" : "PRIVATE";
    body =
        "target_sources(" + name + " " + scope + " FILE_SET CXX_MODULES FILES " + args[2] + ")\n";
  }
  auto block = region("target " + name + " " + args.front(), body);
  if (!text.contains(block)) append(text, block);
}
