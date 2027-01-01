// Included by edits.cpp to share its non-evaluating CMake reader.
#include <cstdio>
extern std::string self_executable();

namespace {
using Fields = std::map<string, Strings>;

string toml_string(const string& value) {
  require(
      value.find_first_of("$;\\\"[]") == string::npos &&
          std::none_of(value.begin(), value.end(), [](unsigned char c) { return std::iscntrl(c); }),
      "Expected a literal argument: " + value);
  return "\"" + value + "\"";
}

string toml_fields(const Fields& fields) {
  string result;
  for (auto& [key, values] : fields) {
    result += key + " = [";
    for (size_t i = 0; i < values.size(); ++i) result += (i ? ", " : "") + toml_string(values[i]);
    result += "]\n";
  }
  return result;
}

void migration_name(const string& name) { require(literal(name), "Invalid literal name: " + name); }

struct ConvertedTarget {
  string type;
  Fields fields;
};

void add_sources(ConvertedTarget& target, const fs::path& dir, const Strings& args, size_t start) {
  for (size_t j = start; j < args.size(); ++j) {
    safe_path(args[j]);
    auto source = dir / args[j];
    safe_path(source.string());
    require(fs::is_regular_file(source), "Missing source: " + source.string());
    static const std::set<string> extensions{".c", ".cpp", ".cxx", ".cc", ".cppm", ".ixx"};
    if (source.extension() == ".h" || source.extension() == ".hpp") continue;
    require(extensions.contains(source.extension().string()),
            "Expected a C or C++ source: " + source.string());
    target.fields["sources"].push_back(args[j]);
  }
}

void convert_property(ConvertedTarget& target, const string& key, const Strings& args,
                      const std::set<string>& imported) {
  string prefix;
  bool scoped = false, need_value = false;
  for (size_t i = 1; i < args.size(); ++i) {
    string value = args[i];
    if (value == "PRIVATE" || value == "PUBLIC" || value == "INTERFACE") {
      require(!need_value && (target.type != "header-only" || value == "INTERFACE"),
              "Invalid visibility: " + value);
      prefix = value == "PRIVATE" ? "" : lower(value) + "_";
      scoped = need_value = true;
      continue;
    }
    require(scoped, "Expected PRIVATE, PUBLIC or INTERFACE");
    need_value = false;
    if (key == "includes") {
      if (value == "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>" &&
          i + 1 < args.size() && args[i + 1] == "$<INSTALL_INTERFACE:include>") {
        value = "include";
        ++i;
      }
      safe_path(value);
    }
    if (key == "links") {
      require(value != "debug" && value != "optimized" && value != "general",
              "Unsupported link keyword: " + value);
      if (!imported.contains(value)) migration_name(value);
    }
    toml_string(value);
    target.fields[prefix + key].push_back(value);
  }
  require(scoped && !need_value, "Missing property value");
}

#include "migration_options.inc"
struct Migration : MigrationOptions {
  std::map<string, string> files;
  std::set<string> visited;
  std::map<string, string> types;

  void directory(const fs::path& dir, string standard = {}, bool testing = false,
                 std::map<string, bool> options = {}, bool reflection = false, string cver = {}, string language = {}) {
    const string file = (dir / root).string();
    const string output = manifest_path(dir).string();
    require(!fs::exists(lock_path(dir)), "Refusing to overwrite project lock");
    safe_path(output);
    require(!fs::exists(output), "Refusing to overwrite " + output);
    require(visited.insert(fs::canonical(dir.empty() ? "." : dir).string()).second,
            "Repeated add_subdirectory: " + file);
    auto text = read_file(file);
    auto commands = parse(text);
    string name = dir.filename().string(), version;
    bool project_seen = false;
    Strings members;
    std::map<string, ConvertedTarget> targets;
    std::map<string, string> registrations;
    string dependencies;
    std::set<string> imported;
    static const std::map<string, string> properties{{"target_include_directories", "includes"},
                                                     {"target_compile_definitions", "definitions"},
                                                     {"target_compile_options", "options"},
                                                     {"target_link_options", "link_options"},
                                                     {"target_link_libraries", "links"}};
    bool gcc_guard = false;
    for (size_t i = 0; i < commands.size(); ++i) {
      const auto& c = commands[i];
      const auto& a = c.args;
      const auto first = c.first();
      try {
        // Both branches enable the same compiler feature. Never execute,
        // evaluate or discard arbitrary CMake condition bodies.
        auto matches = [&](size_t offset, string key, Strings args) {
          return i + offset < commands.size() && commands[i + offset].name == key &&
                 commands[i + offset].args == args;
        };
        auto raw = text.substr(c.start, c.end - c.start);
        if (c.name == "option") {
          require(project_seen || !dir.empty(), "Declare options after project()");
          require(dir.empty() || a.size() != 3 || a[2] != "${PROJECT_IS_TOP_LEVEL}",
                  "PROJECT_IS_TOP_LEVEL option defaults require the root project");
          options[first] = define(a);
          std::cerr << "Migration snapshot " << first << "=" << (options[first] ? "ON" : "OFF")
                    << '\n';
          continue;
        }
        if (c.name == "if" && options.contains(first)) {
          require(a.size() == 1 &&
                      std::regex_match(raw, std::regex("if\\s*\\(\\s*" + first + "\\s*\\)")),
                  "Expected a single unquoted option condition");
          // Validate even disabled blocks. No else, nested commands or side effects.
          size_t end = i + 1;
          while (end < commands.size() && commands[end].name != "endif") {
            auto& child = commands[end];
            require((child.name == "add_subdirectory" && child.args.size() == 1) ||
                        (first == "BUILD_TESTS" &&
                         ((child.name == "include" && child.args == Strings{"CTest"}) ||
                          (child.name == "enable_testing" && child.args.empty()))),
                    "Unsupported option body: " + child.name);
            if (child.name == "add_subdirectory") safe_path(child.first());
            ++end;
          }
          require(matches(end - i, "endif", {}), "Expected endif()");
          if (!options.at(first)) {
            i = end;
            continue;
          }
          for (++i; i < end; ++i) {
            auto& child = commands[i];
            if (child.name == "add_subdirectory") {
              directory(dir / child.first(), standard, testing, options, reflection, cver, language);
              members.push_back(child.first());
            } else
              testing = true;
          }
          continue;
        }
        if (c.name == "if" && first == "CMAKE_VERSION" && a.size() > 3) {
          require(
              std::regex_match(
                  raw,
                  std::regex(
                      R"guard(if\s*\(\s*CMAKE_VERSION\s+VERSION_LESS\s+4\.4\s+AND\s+NOT\s+CMAKE_CXX_FLAGS\s+MATCHES\s+"\(\^\| \)-freflection\( \|\$\)"\s*\))guard")) &&
                  matches(1, "string", {"APPEND", "CMAKE_CXX_FLAGS", " -freflection"}) &&
                  matches(2, "endif", {}) && standard == "26" && targets.empty() && members.empty(),
              "Unsupported conditional flags; expected the C++26 reflection guard");
          require(!cmake_version.empty(),
                  "Select --cmake-version 4.3 or 4.4 for conditional flags");
          reflection = cmake_version == "4.3";
          i += 2;
          continue;
        }
        if (matches(0, "if",
                    {"NOT", "CMAKE_CXX_COMPILER_ID", "STREQUAL", "GNU", "OR",
                     "CMAKE_CXX_COMPILER_VERSION", "VERSION_LESS", "16"}) &&
            i + 2 < commands.size() && commands[i + 1].name == "message" &&
            commands[i + 1].args.size() == 2 && commands[i + 1].first() == "FATAL_ERROR" &&
            matches(2, "endif", {}) && dir.empty() &&
            std::regex_match(
                raw,
                std::regex(
                    R"guard(if(\s*\(\s*NOT\s+CMAKE_CXX_COMPILER_ID\s+STREQUAL\s+"GNU"\s+OR\s+CMAKE_CXX_COMPILER_VERSION\s+VERSION_LESS\s+16\s*\)))guard"))) {
          gcc_guard = true;
          i += 2;
          continue;
        }
        if (matches(0, "if", {"CMAKE_VERSION", "VERSION_LESS", "4.4"}) &&
            matches(
                1, "set",
                {"CMAKE_EXPERIMENTAL_CXX_IMPORT_STD", "451f2fe2-a8a2-47c3-bc32-94786d8fc91b"}) &&
            (matches(2, "else", {}) ||
             matches(2, "elseif", {"CMAKE_VERSION", "VERSION_GREATER_EQUAL", "4.4"})) &&
            matches(
                3, "set",
                {"CMAKE_EXPERIMENTAL_CXX_IMPORT_STD", "f35a9ac6-8463-4d38-8eec-5d6008153e7d"}) &&
            matches(4, "endif", {})) {
          i += 4;
          continue;
        }
        if (c.name == "cmake_minimum_required" && a.size() == 2 && first == "VERSION" &&
            std::regex_match(a[1], std::regex("[0-9.]+")))
          continue;
        if (c.name == "project" && !project_seen && targets.empty() && members.empty()) {
          migration_name(first);
          name = first;
          project_seen = true;
          size_t j = 1;
          if (j + 1 < a.size() && a[j] == "VERSION") {
            version = a[j + 1];
            require(std::regex_match(version, std::regex("[0-9]+(\\.[0-9]+){2}")),
                    "Expected a three-part project version");
            j += 2;
          }
          if (j < a.size() && a[j] == "LANGUAGES") ++j;
          bool c = false, cpp = false;
          for (; j < a.size(); ++j) {
            require(a[j] == "C" || a[j] == "CXX", "Expected C or CXX project");
            c |= a[j] == "C";
            cpp |= a[j] == "CXX";
          }
          language = c && !cpp ? "c" : cpp && !c ? "cpp" : "auto";
        } else if (c.name == "set" && targets.empty() && a.size() == 2 && first == "CMAKE_C_STANDARD") {
          require(a[1] == "11" || a[1] == "17" || a[1] == "23", "Unsupported C standard " + a[1]);
          cver = a[1];
        } else if (c.name == "set" && targets.empty() && a.size() == 2 &&
                   first == "CMAKE_CXX_STANDARD") {
          require(a[1] == "17" || a[1] == "20" || a[1] == "23" || a[1] == "26",
                  "Unsupported C++ standard " + a[1]);
          standard = a[1];
        } else if (c.name == "set" && (a == Strings{"CMAKE_EXPERIMENTAL_CXX_IMPORT_STD",
                                                    "f35a9ac6-8463-4d38-8eec-5d6008153e7d"} ||
                                       a == Strings{"CMAKE_CXX_MODULE_STD", "ON"} ||
                                       a == Strings{"CMAKE_CXX_MODULE_STD", "1"} ||
                                       a == Strings{"CMAKE_C_STANDARD_REQUIRED", "ON"} ||
                                       a == Strings{"CMAKE_C_EXTENSIONS", "OFF"} ||
                                       a == Strings{"CMAKE_CXX_STANDARD_REQUIRED", "ON"} ||
                                       a == Strings{"CMAKE_CXX_EXTENSIONS", "OFF"})) {
          continue;
        } else if (c.name == "include" && a == Strings{"cmake/dependencies.cmake"}) {
          require(parse(read_file((dir / first).string())).empty(), "Nonempty dependencies file");
        } else if ((c.name == "include" && a == Strings{"CTest"}) ||
                   (c.name == "enable_testing" && a.empty())) {
          testing = true;
        } else if (c.name == "if" && testing && a == Strings{"BUILD_TESTING"} &&
                   i + 2 < commands.size() && commands[i + 1].name == "add_subdirectory" &&
                   commands[i + 1].args == Strings{"tests"} && commands[i + 2].name == "endif" &&
                   commands[i + 2].args.empty()) {
          if (!no_tests) {
            directory(dir / "tests", standard, true, options, reflection, cver, language);
            members.push_back("tests");
          }
          i += 2;
        } else if (c.name == "add_subdirectory" && a.size() == 1) {
          safe_path(first);
          directory(dir / first, standard, testing, options, reflection, cver, language);
          members.push_back(first);
        } else if (c.name == "find_package" && a == Strings{"GTest", "REQUIRED"}) {
          imported.insert("GTest::gtest_main");
          dependencies +=
              "\n[dependencies.GTest]\ncmake = \"GTest\"\ntargets = [\"GTest::gtest_main\"]\n";
        } else if (c.name == "find_package" &&
                   a == Strings{"AnnoTest", "1.0.0", "EXACT", "CONFIG", "REQUIRED"}) {
          imported.insert("annotest::annotest");
          dependencies +=
              "\n[dependencies.AnnoTest]\ncmake = \"AnnoTest\"\nversion = \"1.0.0\"\ntargets = "
              "[\"annotest::annotest\"]\n";
        } else if (c.target() && a.size() >= 2) {
          migration_name(first);
          string type = c.name == "add_library" ? "static" : "executable";
          size_t j = 1;
          if (c.name == "add_library" &&
              (a[j] == "STATIC" || a[j] == "SHARED" || a[j] == "INTERFACE")) {
            type = a[j] == "INTERFACE" ? "header-only" : lower(a[j]);
            ++j;
          }
          require(type == "header-only" ? j == a.size() : j < a.size() || c.name == "add_library",
                  "Expected explicit source files");
          require(types.emplace(first, type).second, "Duplicate target " + first);
          auto& target = targets[first];
          target.type = type;
          add_sources(target, dir, a, j);
        } else if (c.name == "target_sources" && targets.contains(first) && a.size() >= 3 &&
                   a[1] == "PRIVATE" && targets.at(first).type != "header-only") {
          add_sources(targets.at(first), dir, a, 2);
        } else if (c.name == "target_sources" && targets.contains(first) && a.size() >= 8 &&
                   a[1] == "PUBLIC" && a[2] == "FILE_SET" && a[4] == "TYPE" &&
                   a[5] == "CXX_MODULES") {
          migration_name(a[3]);
          size_t j = 6;
          const string here = "${CMAKE_CURRENT_SOURCE_DIR}/";
          if (a[j] == "BASE_DIRS") {
            auto base = a[++j];
            if (base.starts_with(here)) base.erase(0, here.size());
            safe_path(base);
            ++j;
          }
          require(j + 1 < a.size() && a[j] == "FILES", "Expected literal module files");
          for (++j; j < a.size(); ++j) {
            auto path = a[j];
            if (path.starts_with(here)) path.erase(0, here.size());
            safe_path(path);
            require(fs::is_regular_file(dir / path), "Missing module source " + path);
            targets.at(first).fields["public_modules"].push_back(path);
          }
        } else if (c.name == "annotest_discover_tests" && testing && a.size() == 1 &&
                   imported.contains("annotest::annotest") && targets.contains(first)) {
          require(registrations
                      .emplace(first, "target = " + toml_string(first) +
                                          "\ndiscover = \"annotest\"\nprefix = \"\"\n")
                      .second,
                  "Duplicate test " + first);
        } else if (properties.contains(c.name) && targets.contains(first)) {
          convert_property(targets.at(first), properties.at(c.name), a, imported);
        } else if (c.name == "add_test" && testing && a.size() >= 4 && first == "NAME" &&
                   a[2] == "COMMAND") {
          migration_name(a[1]);
          migration_name(a[3]);
          string body = "target = " + toml_string(a[3]) + "\n";
          if (a.size() > 4) {
            for (size_t j = 4; j < a.size(); ++j)
              require(a[j] != "WORKING_DIRECTORY" && a[j] != "CONFIGURATIONS" &&
                          a[j] != "COMMAND_EXPAND_LISTS",
                      "Unsupported test keyword " + a[j]);
            body += toml_fields({{"args", Strings(a.begin() + 4, a.end())}});
          }
          require(registrations.emplace(a[1], body).second, "Duplicate test " + a[1]);
        } else {
          throw runtime_error("Unsupported CMake command or arguments");
        }
      } catch (const runtime_error& e) {
        auto line = 1 + std::count(text.begin(), text.begin() + c.start, '\n');
        throw runtime_error(file + ":" + to_string(line) + ": " + c.name + "(" + first +
                            "): " + e.what());
      }
    }
    migration_name(name);
    require(!targets.empty() || !members.empty(), "No targets or members in " + file);
    string body = "[project]\nname = " + toml_string(name) + "\n";
    if (gcc_guard) body += "requires_gcc = 16\n";
    if (!version.empty()) body += "version = " + toml_string(version) + "\n";
    if (language == "c" || language == "cpp") body += "language = " + toml_string(language) + "\n";
    if (!cver.empty()) body += "c_standard = " + cver + "\n";
    if (language != "c" && !standard.empty()) body += "standard = " + standard + "\n";
    if (!members.empty()) body += toml_fields({{"members", members}});
    body += dependencies;
    for (auto& [id, target] : targets) {
      require(target.type == "header-only" || target.fields.contains("sources") ||
                  target.fields.contains("public_modules"),
              "Expected explicit source files for " + id);
      if (reflection && target.type != "header-only") {
        require(standard == "26", "Reflection requires C++26");
        auto& flags = target.fields["options"];
        if (std::find(flags.begin(), flags.end(), "-freflection") == flags.end())
          flags.insert(flags.begin(), "-freflection");
        if (target.type != "static")
          target.fields["link_options"].insert(target.fields["link_options"].begin(),
                                               "-freflection");
      }
      body += "\n[targets." + toml_string(id) + "]\ntype = " + toml_string(target.type) + "\n" +
              toml_fields(target.fields);
    }
    for (auto& [id, test] : registrations) body += "\n[tests." + toml_string(id) + "]\n" + test;
    files.emplace(output, body);
  }
};
}  // namespace

void migrate(Strings args) {
  Migration plan;
  plan.arguments(args);
  plan.directory({});
  for (auto& [key, _] : plan.overrides)
    require(plan.declared.contains(key), "Unknown option " + key);
  Strings written;
  try {
    for (auto& [path, body] : plan.files) {
      auto* out = std::fopen(path.c_str(), "wx");
      require(out, "Cannot create " + path);
      written.push_back(path);
      auto count = std::fwrite(body.data(), 1, body.size(), out);
      require(std::fclose(out) == 0 && count == body.size(), "Cannot write " + path);
    }
    capture({self_executable(), "validate"});
  } catch (...) {
    for (auto& path : written) {
      std::error_code error;
      fs::remove(path, error);
      if (error) std::cerr << "Failed to roll back " << path << ": " << error.message() << '\n';
    }
    throw;
  }
  for (auto& path : written) std::cout << "Created " << path << '\n';
}
