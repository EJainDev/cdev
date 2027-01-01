#include "../src/native/export_path.h"
#include "../src/native/provider_version.h"
#include "../src/semver.h"
#include "../src/native/tool_version.h"
#include "../src/native/replacements.h"
import annotest;
import std;
using namespace annotest;
struct Cli {
  [[= test{}]] void export_paths() {
    assert_true(native::export_path("api dir/part.cxx"));
    for (auto path : {"", "/abs", "a/../b", "./x", "a//b", "a/", "a;b", "a$<x>", "a\"b", "a\nb"})
      assert_true(!native::export_path(path));
  }
  [[= test{}]] void provider_identity() {
    using native::provider_version;
    assert_true(provider_version("conan","Conan version 2.12.0"));
    assert_true(!provider_version("conan","Conan version 1.60"));
    assert_true(!provider_version("conan","Conan version 2."));
    assert_true(provider_version("vcpkg","vcpkg package management program version 2026-01-01"));
    assert_true(!provider_version("vcpkg","bad vcpkg package management program version 1"));
    assert_true(!provider_version("unknown","Conan version 2.5"));
  }
  [[= test{}]] void version_identity() {
    using native::reports_version;
    assert_true(reports_version("tool version 1.2.3\n", "1.2.3"));
    assert_true(!reports_version("tool 11.2.3 1.2.30 1.2.3-rc1", "1.2.3"));
    assert_true(!reports_version("tool 1.2.3", ""));
  }
  [[= test{}]] void replacements() {
    using native::replace_ranges;
    assert_true(replace_ranges("abcd", {{0,1,"xy"},{0,1,"xy"},{2,2,"!"}}) == "xyb!");
    assert_throws<std::invalid_argument>([] { replace_ranges("abc", {{0,2,"a"},{1,1,"b"}}); });
    assert_throws<std::invalid_argument>([] { replace_ranges("abc", {{1,0,"a"},{1,0,"b"}}); });
    assert_throws<std::invalid_argument>([] { replace_ranges("", {{1,0,"x"}}); });
  }
  [[= test{}]] void increments() {
    assert_true(increment_version("9.8.7", 0) == "10.0.0");
    assert_true(increment_version("1.9.9", 1) == "1.10.0");
    assert_true(increment_version("0.0.9", 2) == "0.0.10");
    assert_throws<std::invalid_argument>([] { increment_version("1.0.18446744073709551615", 2); });
  }
  static void check(std::string name) {
    assert_equal(0, std::system(("\"$PYTHON\" \"$SCRIPT\" " + name).c_str()));
  }
  [[= test{}]] void runtime_layout() { check("runtime_layout"); }
  [[= test{}]] void static_link() { check("static_link"); }
  [[= test{}]] void strict_manifest() { check("strict_manifest"); }
  [[= test{}]] void discovery_limits() { check("discovery_limits"); }
  [[= test{}]] void lifecycle() { check("lifecycle"); }
  [[= test{}]] void library() { check("library"); }
  [[= test{}]] void versions() { check("versions"); }
  [[= test{}]] void targets() { check("targets"); }
  [[= test{}]] void workspace() { check("workspace"); }
  [[= test{}]] void generated() { check("generated"); }
  [[= test{}]] void providers() { check("providers"); }
  [[= test{}]] void selection() { check("selection"); }
  [[= test{}]] void modules() { check("modules"); }
  [[= test{}]] void dependencies() { check("dependencies"); }
  [[= test{}]] void safety() { check("safety"); }
  [[= test{}]] void presets() { check("presets"); }
  [[= test{}]] void annotations() { check("annotations"); }
  [[= test{}]] void c_providers() { check("c_providers"); }
  [[= test{}]] void c_languages() { check("c_languages"); }
  [[= test{}]] void mixed_languages() { check("mixed_languages"); }
  [[= test{}]] void c_migration() { check("c_migration"); }
  [[= test{}]] void native_build() { check("native_build"); }
  [[= test{}]] void quality() { check("quality"); }
  [[= test{}]] void executors() { check("executors"); }
  [[= test{}]] void toolchains() { check("toolchains"); }
  [[= test{}]] void locking() { check("locking"); }
  [[= test{}]] void audit() { check("audit"); }
  [[= test{}]] void registries() { check("registries"); }
  [[= test{}]] void migration_rollback() { check("migration_rollback"); }
  [[= test{}]] void module_migration() { check("module_migration"); }
  [[= test{}]] void module_exports() { check("module_exports"); }
  [[= test{}]] void native_exports() { check("native_exports"); }
  [[= test{}]] void native_generated() { check("native_generated"); }
  [[= test{}]] void native_tests() { check("native_tests"); }
  [[= test{}]] void native_git() { check("native_git"); }
  [[= test{}]] void adapters() { check("adapters"); }
  [[= test{}]] void system_providers() { check("system_providers"); }
  [[= test{}]] void native_modules() { check("native_modules"); }
  [[= test{}]] void migration() { check("migration"); }
  [[= test{}]] void migration_matrix() { check("migration_matrix"); }
  [[= test{}]] void evaluated_migration() { check("evaluated_migration"); }
  [[= test{}]] void evaluated_test_properties() { check("evaluated_test_properties"); }
  [[= test{}]] void snapshot_migration() { check("snapshot_migration"); }
};
int main(int argc, char** argv) { return run_tests<Cli>(argc, argv); }
