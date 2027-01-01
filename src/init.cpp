#include <map>

#include "common.h"
void init(Args a, fs::path root) {
  using namespace std::string_literals;
  auto n = root.filename().string();
  if (!std::regex_match(n, std::regex("[A-Za-z][A-Za-z0-9_.+-]*")))
    fail("invalid project name " + n);
  bool lib = flag(a, "--lib") || flag(a, "-l"), install = !flag(a, "--no-install"),
       c = flag(a, "-c");
  auto cpp = option(a, "--cpp", option(a, "--cpp-version", "23"));
  auto cv = c ? option(a, "--c-version", "17") : "";
  auto min = option(a, "--system-min", cpp == "26" ? "4.4" : "3.24"),
       max = option(a, "--system-max");
  done(a);
  std::regex number("[0-9]+(\\.[0-9]+){1,3}");
  if (!std::regex_match(min, number) || (!max.empty() && !std::regex_match(max, number)) ||
      !std::regex_match(cpp, std::regex("14|17|20|23|26")) ||
      (c && !std::regex_match(cv, std::regex("90|99|11|17|23"))))
    fail("invalid standard or CMake version");
  std::map<std::string, std::string> files;
  auto& cm = files["CMakeLists.txt"];
  cm = "cmake_minimum_required(VERSION " + min + (max.empty() ? "" : "..." + max) + ")\n";
  if (cpp == "26")
    cm += "set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD \"f35a9ac6-8463-4d38-8eec-5d6008153e7d\")\n";
  cm += "project(" + n + " VERSION 0.1.0 LANGUAGES CXX" + (c ? " C" : "") +
        ")\nset(CMAKE_CXX_STANDARD " + cpp + ")\nset(CMAKE_CXX_STANDARD_REQUIRED ON)\n";
  if (c) cm += "set(CMAKE_C_STANDARD " + cv + ")\nset(CMAKE_C_STANDARD_REQUIRED ON)\n";
  cm += "include(cmake/dependencies.cmake)\n\n";
  files["cmake/dependencies.cmake"] = "# Project dependencies\n";
  if (lib) {
    files["include/" + n + ".hpp"] = "#pragma once\nint answer();\n";
    files["src/lib.cpp"] = "#include <" + n + ".hpp>\nint answer() { return 42; }\n";
    cm += "add_library(" + n + " src/lib.cpp)\ntarget_include_directories(" + n +
          " PUBLIC\n  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>\n  "
          "$<INSTALL_INTERFACE:include>)\n";
  } else {
    files["src/main.cpp"] =
        "#include <iostream>\nint main() { std::cout << \"Hello from " + n + "!\\n\"; }\n";
    cm += "add_executable(" + n + " src/main.cpp)\ntarget_include_directories(" + n +
          " PRIVATE include)\n";
  }
  cm += "\ninclude(CTest)\nif(BUILD_TESTING)\n  add_subdirectory(tests)\nendif()\n";
  auto& test = files["tests/CMakeLists.txt"];
  auto& source = files["tests/test.cpp"];
  auto expr = lib ? "answer()" : "6 * 7";
  if (cpp == "26") {
    test =
        "set(CMAKE_CXX_MODULE_STD ON)\nfind_package(AnnoTest 1.0.0 EXACT CONFIG "
        "REQUIRED)\nadd_executable(project_tests test.cpp)\ntarget_link_libraries(project_tests "
        "PRIVATE annotest::annotest";
    source = "import annotest;\nimport std;\n"s + (lib ? "#include <" + n + ".hpp>\n" : "") +
             "using namespace annotest;\nstruct Suite {\n  [[= test{}]] void smoke() { "
             "assert_equal(42, " +
             expr +
             "); }\n};\nint main(int argc, char** argv) { return run_tests<Suite>(argc, argv); }\n";
  } else {
    test =
        "find_package(GTest REQUIRED)\nadd_executable(project_tests "
        "test.cpp)\ntarget_link_libraries(project_tests PRIVATE GTest::gtest_main";
    source = "#include <gtest/gtest.h>\n"s + (lib ? "#include <" + n + ".hpp>\n" : "") +
             "TEST(Project, Smoke) { EXPECT_EQ(42, " + expr + "); }\n";
  }
  test += (lib ? " " + n : "") + ")\nadd_test(NAME smoke COMMAND project_tests)\n";
  if (!lib) test += "add_test(NAME launch COMMAND " + n + ")\n";
  if (install) {
    auto dest = "lib/cmake/" + n;
    cm += "\ninstall(TARGETS " + n + " EXPORT " + n +
          "Targets RUNTIME DESTINATION bin LIBRARY DESTINATION lib ARCHIVE DESTINATION lib)\n";
    if (lib) cm += "install(DIRECTORY include/ DESTINATION include)\n";
    cm += "install(EXPORT " + n + "Targets FILE " + n + "Config.cmake NAMESPACE " + n +
          ":: DESTINATION " + dest +
          ")\ninclude(CMakePackageConfigHelpers)\nwrite_basic_package_version_file(\"${CMAKE_"
          "CURRENT_BINARY_DIR}/" +
          n +
          "ConfigVersion.cmake\" COMPATIBILITY SameMajorVersion)\ninstall(FILES "
          "\"${CMAKE_CURRENT_BINARY_DIR}/" +
          n + "ConfigVersion.cmake\" DESTINATION " + dest +
          ")\nset(CPACK_GENERATOR TGZ)\ninclude(CPack)\n";
  }
  auto gen = available("ninja") ? "Ninja" : "Unix Makefiles";
  auto& presets = files["CMakePresets.json"];
  presets = "{\n  \"version\": 3,\n  \"configurePresets\": [\n";
  for (std::string mode : {"Debug", "Release"}) {
    auto key = mode == "Debug" ? "debug" : "release";
    presets += "    {\"name\": \""s + key + "\", \"generator\": \"" + gen +
               "\", \"binaryDir\": \"${sourceDir}/build/" + key +
               "\", \"cacheVariables\": {\"CMAKE_BUILD_TYPE\": \"" + mode + "\"}}" +
               (mode == "Debug" ? ",\n" : "\n");
  }
  presets +=
      "  ],\n  \"buildPresets\": [\n    {\"name\": \"debug\", \"configurePreset\": \"debug\"},\n   "
      " {\"name\": \"release\", \"configurePreset\": \"release\"}\n  ]\n}\n";
  for (auto dir : {"src", "include", "cmake", "tests"})
    if (fs::is_symlink(root / dir)) fail("unsafe directory " + std::string(dir));
  for (auto& [path, _] : files)
    if (fs::is_symlink(root / path) || fs::exists(root / path)) fail("already exists: " + path);
  std::vector<fs::path> created;
  try {
    fs::create_directories(root / "include");
    for (auto& [path, data] : files) {
      fs::create_directories((root / path).parent_path());
      std::ofstream out(root / path, std::ios::noreplace);
      if (!out) fail("cannot create " + path);
      created.push_back(root / path);
      out << data;
      out.close();
      if (!out) fail("write failed " + path);
    }
  } catch (...) {
    for (auto& p : created) fs::remove(p);
    throw;
  }
  std::cout << "Created " << root << "\n";
}
