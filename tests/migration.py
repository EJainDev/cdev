"""CMake migration contracts in the isolated CLI fixture."""
from pathlib import Path


def migration(call, reject, cm, tmp):
    manifest = Path("cdev.toml")
    main = Path("main.cpp")
    main.write_text("int main(){return 0;}\n")
    base = ("cmake_minimum_required(VERSION 3.20)\n"
            "project(demo VERSION 1.2.3 LANGUAGES CXX)\n"
            "set(CMAKE_CXX_STANDARD 20)\n")
    app = "add_executable(demo main.cpp)\n"
    options = """option(BUILD_TESTS "Enable building of tests" OFF)
option(BUILD_EXAMPLES "Enable building of examples" ${PROJECT_IS_TOP_LEVEL})
option(BUILD_BENCHMARKS "Enable building of benchmarks" ${PROJECT_IS_TOP_LEVEL})
if(BUILD_TESTS)
  include(CTest)
  enable_testing()
endif()
if(BUILD_TESTS)
  add_subdirectory(checks)
endif()
if(BUILD_EXAMPLES)
  add_subdirectory(samples)
endif()
if(BUILD_BENCHMARKS)
  add_subdirectory(perf)
endif()
"""
    for sub in ("checks", "samples", "perf"):
        folder = Path(sub)
        folder.mkdir()
        (folder/"main.cpp").write_text(main.read_text())
        (folder/"CMakeLists.txt").write_text(f"add_executable({sub}_app main.cpp)\n" +
            ("add_test(NAME verify COMMAND checks_app)\n" if sub == "checks" else ""))
    cm.write_text(base + options + app)
    call("migrate")
    assert 'members = ["samples", "perf"]' in manifest.read_text()
    assert not Path("checks/cdev.toml").exists()
    for path in [manifest, Path("samples/cdev.toml"), Path("perf/cdev.toml")]:
        path.unlink()
    call("migrate", "--option", "BUILD_TESTS=ON", "--option", "BUILD_EXAMPLES=OFF",
         "--option", "BUILD_BENCHMARKS=OFF")
    assert 'members = ["checks"]' in manifest.read_text()
    assert "verify" in Path("checks/cdev.toml").read_text()
    Path("checks/cdev.toml").unlink()
    manifest.unlink()
    for bad in (options.replace("OFF", "${OTHER}"), options.replace("if(BUILD_TESTS)", 'if("BUILD_TESTS")'),
                options.replace("enable_testing()", "else()"), options.replace("include(CTest)", "execute_process(COMMAND false)")):
        cm.write_text(base + bad + app)
        assert "CMakeLists.txt:" in reject("migrate")
        assert not manifest.exists()
    cm.write_text(base + options + app)
    assert "Unknown option" in reject("migrate", "--option", "TYPO=ON")
    assert not Path("samples/cdev.toml").exists()
    cm.write_text(base + app + "add_subdirectory(samples)\n")
    child = Path("samples/CMakeLists.txt")
    original = child.read_text()
    child.write_text('option(BUILD_TESTS "Nested" ${PROJECT_IS_TOP_LEVEL})\n' + original)
    assert "root project" in reject("migrate")
    assert not manifest.exists()
    child.write_text(original)
    for command in ("include(untrusted)", "execute_process(COMMAND touch surprise)",
                    "if(UNIX)\nendif()", "target_sources(demo PRIVATE ${files})"):
        cm.write_text(base + app + command + "\n")
        assert command.split("(")[0] in reject("migrate")
    cm.write_text(base + app + "target_link_libraries(demo PRIVATE missing)\n")
    assert "missing" in reject("migrate")
    cm.write_text(base + app)
    call("migrate")
    assert cm.read_text() == base + app
    assert 'version = "1.2.3"' in manifest.read_text()
    assert "standard = 20" in manifest.read_text()
    reject("migrate")
    manifest.unlink()

    lib = Path("lib")
    lib.mkdir()
    child = lib / cm.name
    child_manifest = lib / manifest.name
    (lib / "api.cpp").write_text("int answer(){return 42;}\n")
    (lib / "api.h").write_text("int answer();\n")
    main.write_text('#include "api.h"\nstatic_assert(VALUE==42);\n'
                    'int main(int argc,char**){return argc!=2 || answer()!=42;}\n')
    cm.write_text(base + "add_subdirectory(lib)\n" + app +
                  "target_link_libraries(demo PRIVATE api)\n"
                  "enable_testing()\nadd_test(NAME smoke COMMAND demo \"one argument\")\n")
    child.write_text("find_package(Unknown REQUIRED)\n")
    assert "lib/CMakeLists.txt" in reject("migrate")
    child.write_text("add_library(api STATIC api.cpp)\n"
                     "target_include_directories(api PUBLIC .)\n"
                     "target_compile_definitions(api PUBLIC VALUE=42)\n")
    child_manifest.write_text("reserved")
    reject("migrate")
    child_manifest.unlink()
    originals = [p.read_bytes() for p in (cm, child)]
    call("migrate")
    assert originals == [p.read_bytes() for p in (cm, child)]
    assert 'members = ["lib"]' in manifest.read_text()
    assert 'public_definitions = ["VALUE=42"]' in child_manifest.read_text()
    call("build")
    call("test")

    for kind, option in (("sample", []), ("library", ["--lib"])):
        project = tmp / kind
        project.mkdir()
        call("init", "--cpp", "23", "--no-install", *option, cwd=project)
        source = project / cm.name
        original = source.read_bytes()
        call("migrate", cwd=project)
        assert original == source.read_bytes()
        assert "GTest::gtest_main" in (project / "tests" / manifest.name).read_text()


def module_migration(call, reject, cm, tmp):
    guard = '''if(CMAKE_VERSION VERSION_LESS 4.4)
  set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "451f2fe2-a8a2-47c3-bc32-94786d8fc91b")
elseif(CMAKE_VERSION VERSION_GREATER_EQUAL 4.4)
  set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "f35a9ac6-8463-4d38-8eec-5d6008153e7d")
endif()
set(CMAKE_CXX_MODULE_STD 1)
'''
    doc = guard + '''project(Sample LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 26)
add_library(api STATIC)
target_sources(api PUBLIC FILE_SET modules TYPE CXX_MODULES FILES api.cxx)
'''
    Path("api.cxx").write_text('export module api;\n')
    flags = """if(CMAKE_VERSION VERSION_LESS 4.4 AND NOT CMAKE_CXX_FLAGS MATCHES
                                      "(^| )-freflection( |$)")
  string(APPEND CMAKE_CXX_FLAGS " -freflection")
endif()
if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_VERSION
                                               VERSION_LESS 16)
  message(FATAL_ERROR "Requires GCC 16")
endif()
"""
    guarded = doc.replace("add_library", flags+"add_library")
    cm.write_text(guarded)
    assert "--cmake-version" in reject("migrate")
    for version in ("4.3","4.4"):
        call("migrate", "--cmake-version", version)
        path = Path("cdev.toml")
        assert ('options = ["-freflection"]' in path.read_text()) == (version == "4.3")
        assert "requires_gcc = 16" in path.read_text()
        assert "requires GCC" in reject("configure","--compiler","clang++","--build-dir","old")
        path.unlink()
    for bad in (guarded.replace(" -freflection", " -fother"), guarded.replace("AND NOT","OR NOT"),
                guarded.replace("VERSION_LESS 16", "VERSION_LESS 17")):
        cm.write_text(bad)
        assert "if(" in reject("migrate","--cmake-version","4.3")
        assert not Path("cdev.toml").exists()
    for bad in (doc.replace("4.4)", "4.3)", 1), doc.replace("endif()", "message(bad)\nendif()"),
                doc.replace("api.cxx", "../escape.cxx"), doc.replace("PUBLIC", "PRIVATE")):
        cm.write_text(bad)
        reject("migrate")
    cm.write_text(doc)
    call("migrate")
    assert 'public_modules = ["api.cxx"]' in Path("cdev.toml").read_text()
    call("build")
    assert cm.read_text() == doc
    Path("cdev.toml").unlink()
    Path("client.cpp").write_text("int main() {}\n")
    Path('include').mkdir()
    Path('api.cxx').rename('include/api.cxx')
    based = doc.replace('FILES api.cxx',
                        'BASE_DIRS include FILES ${CMAKE_CURRENT_SOURCE_DIR}/include/api.cxx')
    cm.write_text(based + '''enable_testing()
find_package(AnnoTest 1.0.0 EXACT CONFIG REQUIRED)
add_executable(client client.cpp)
target_link_libraries(client PRIVATE annotest::annotest)
annotest_discover_tests(client)
''')
    call("migrate")
    converted = Path("cdev.toml").read_text()
    assert 'public_modules = ["include/api.cxx"]' in converted
    assert 'discover = "annotest"' in converted and 'prefix = ""' in converted


def evaluated_migration(call, reject, cm, tmp):
    import os
    import shutil
    import tomllib

    manifest = Path("cdev.toml")
    if os.name == "posix":
        import pty
        import subprocess

        terminal = tmp / "terminal"
        terminal.mkdir()
        local = tmp / "dep"
        local.mkdir()
        (local / "CMakeLists.txt").write_text("add_library(local STATIC local.cpp)\n")
        (local / "local.cpp").write_text("int answer(){return 0;}\n")
        (terminal / "main.cpp").write_text(
            "int answer(); int main(){return answer();}\n"
        )
        (terminal / "CMakeLists.txt").write_text("""
cmake_minimum_required(VERSION 3.28)
project(Terminal VERSION 1.0 LANGUAGES CXX)
option(BUILD_TESTS "tests" ON)
if(BUILD_TESTS OR NOT FETCHCONTENT_FULLY_DISCONNECTED)
  message(FATAL_ERROR "ignored selection")
endif()
include(FetchContent)
FetchContent_Declare(local SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/missing")
FetchContent_MakeAvailable(local)
add_executable(app main.cpp)
target_link_libraries(app PRIVATE local)
""")
        for reply, accepted in [("no\n", False), (f"yes\nno\n{local}\nyes\n", True)]:
            master, slave = pty.openpty()
            try:
                os.write(master, reply.encode())
                result = subprocess.run(
                    [os.environ["CLI"], "migrate"],
                    cwd=terminal,
                    stdin=slave,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.STDOUT,
                    timeout=30,
                )
            finally:
                os.close(slave)
                os.close(master)
            assert (result.returncode == 0) == accepted, result.stdout[-800:]
            assert (terminal / manifest).exists() == accepted
            if not accepted:
                assert b"Configure declined" in result.stdout
        assert (terminal / "cdev-migration/deps/LOCAL/local.cpp").is_file()
    Path("lib").mkdir()
    Path("lib/value.hpp").write_text("int answer();")
    Path("lib/value.cpp").write_text("""
#ifndef SECRET
#error missing private setting
#endif
int answer(){return VALUE;}
""")
    Path("lib/CMakeLists.txt").write_text("""
add_library(core STATIC value.cpp)
add_library(sample::core ALIAS core)
target_compile_definitions(core PRIVATE SECRET PUBLIC $<$<CONFIG:Release>:VALUE=42>)
install(FILES value.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(TARGETS core EXPORT SampleTargets DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(EXPORT SampleTargets NAMESPACE sample:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Sample)
""")
    Path("template").write_text("""
#include <cstdlib>
#ifdef SECRET
#error leaked private setting
#endif
int answer();
int main(){return !(answer()==42 && VALUE==42 && std::getenv("EVALUATED"));}
""")
    base = f"""
cmake_minimum_required(VERSION 3.28)
project(Sample VERSION 1.0.0 LANGUAGES CXX)
include(GNUInstallDirs)
option(WITH_TOOL "Build executable" OFF)
set(CMAKE_CXX_STANDARD 20)
add_subdirectory(lib)
if(WITH_TOOL AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_custom_command(OUTPUT "${{CMAKE_BINARY_DIR}}/main.cpp"
    COMMAND "{shutil.which("cp")}" "${{CMAKE_SOURCE_DIR}}/template" "${{CMAKE_BINARY_DIR}}/main.cpp"
    DEPENDS "${{CMAKE_SOURCE_DIR}}/template" VERBATIM)
  add_executable(tool "${{CMAKE_BINARY_DIR}}/main.cpp")
  target_link_libraries(tool PRIVATE sample::core)
  enable_testing()
  add_test(NAME check COMMAND tool)
  set_tests_properties(check PROPERTIES ENVIRONMENT EVALUATED=yes RUN_SERIAL ON)
endif()
"""
    cm.write_text(base + 'message(FATAL_ERROR "executed untrusted build")\n')
    assert "executed untrusted build" not in reject("migrate")
    args = ("migrate", "--trust-cmake", "-DWITH_TOOL=ON")
    for extra, error in [
        ("add_custom_target(run ALL COMMAND echo run)", "custom operation"),
        ("add_dependencies(tool core)", "explicit build ordering"),
        ('set(CMAKE_BUILD_TYPE Debug CACHE STRING "" FORCE)', "differs from evaluated"),
        ('install(FILES template DESTINATION ../outside)', "unsafe install file"),
        ('install(PROGRAMS template DESTINATION bin)', "install permissions"),
        ('install(FILES template DESTINATION share PERMISSIONS OWNER_EXECUTE)', "install permissions"),
        ('message(FATAL_ERROR "stop configure")', "configure failed"),
        ("install(FILES template DESTINATION share)", "invalid version"),
        ("set_tests_properties(check PROPERTIES WILL_FAIL TRUE)", "WILL_FAIL"),
        ("set_tests_properties(check PROPERTIES TIMEOUT 0.5)", "whole seconds"),
        ('install(CODE "message(STATUS hello)")', "install rule"),
    ]:
        source = (
            base.replace("VERSION 1.0.0", "VERSION 1.2.3.4")
            if error == "invalid version"
            else base
        )
        cm.write_text(source + extra + "\n")
        message = reject(*args)
        assert error in message, message[-400:]
    cm.write_text(base)
    restricted = tmp / "evaluate-bin"
    restricted.mkdir()
    for tool in ("cmake", "ctest", "ninja", "as", "ld", "ar", "ranlib", "c++", "gcc", "g++", "uname", "rm"):
        if path := shutil.which(tool):
            (restricted / tool).symlink_to(path)
    env = dict(os.environ, PATH=str(restricted), CXX=shutil.which(os.environ.get("CXX", "c++")))
    assert not shutil.which("python3", path=env["PATH"])
    call(*args, "-DCMAKE_INSTALL_LIBDIR=lib64", "-DCMAKE_INSTALL_INCLUDEDIR=headers", env=env)
    assert cm.read_text() == base
    data = tomllib.loads(manifest.read_text())
    assert data["targets"]["core"]["definitions"] == ["SECRET"]
    assert data["targets"]["tool"]["links"] == ["core"]
    assert data["generate"]["step0"]["output"] == "main.cpp"
    assert "already exists" in reject(*args)
    assert "configuration differs" in call("configure", "--config", "Debug", ok=False)
    tools = tmp / "bin"
    tools.mkdir()
    for tool in ("ninja", "as", "ld", "ar", "rm"):
        (tools / tool).symlink_to(shutil.which(tool))
    original = dict(os.environ)
    os.environ.update(PATH=str(tools), CXX=data["project"]["snapshot_compiler"])
    call("build", "--config", "Release", "--cache", "none")
    assert "check passed" in call("test", "--config", "Release")
    os.environ.update(original)
    sdk = tmp / "sdk"
    call("install", "--config", "Release", "--prefix", str(sdk))
    assert (sdk / "lib64/libcore.a").is_file()
    assert (sdk / "headers/value.hpp").is_file()
    config = (sdk / "lib64/cmake/Sample/SampleConfig.cmake").read_text()
    assert "/headers" in config and "lib64/libcore.a" in config
    live_discovery(call, tmp)


def snapshot_migration(call, reject, cm, tmp):

    prefix = tmp / "LocalConfig.cmake"
    prefix.write_text("""
add_library(Local::deps INTERFACE IMPORTED)
set_property(TARGET Local::deps PROPERTY INTERFACE_COMPILE_DEFINITIONS LOCAL=6)
""")
    Path("config.h.in").write_text("#define EXPECTED @NUMBER@\n")
    Path("main.cpp").write_text(
        '#include "config.h"\nint main(){return EXPECTED!=LOCAL;}\n'
    )
    cm.write_text("""
cmake_minimum_required(VERSION 3.28)
project(Example VERSION 1.2 LANGUAGES CXX)
find_package(Local CONFIG REQUIRED)
set(NUMBER 6)
configure_file(config.h.in generated/config.h @ONLY)
add_executable(runme main.cpp)
target_include_directories(runme PRIVATE "${CMAKE_BINARY_DIR}/generated")
target_link_libraries(runme PRIVATE Local::deps)
enable_testing()
add_test(NAME "local package" COMMAND runme)
""")
    opts = ("migrate", "--trust-cmake", "-DLocal_DIR=" + str(tmp))
    assert "--snapshot" in reject(*opts)
    call(*opts, "--snapshot")
    prefix.unlink()
    call("build", "--config", "Release")
    assert "local package passed" in call("test", "--config", "Release")


def live_discovery(call, tmp):
    for value in ("OFF", "ON"):
        project = tmp / ("live " + value)
        project.mkdir()
        (project / "CMakeLists.txt").write_text("""
cmake_minimum_required(VERSION 3.28)
project(Discovery VERSION 1.0 LANGUAGES CXX)
option(REGISTER "Discover tests" OFF)
find_package(GTest REQUIRED)
add_executable(probe probe.cpp)
target_link_libraries(probe PRIVATE GTest::gtest_main)
if(REGISTER)
  enable_testing()
  include(GoogleTest)
  gtest_discover_tests(probe)
endif()
""")
        source = project / "probe.cpp"
        code = "#include <gtest/gtest.h>\nTEST(Live, First) {}\n"
        source.write_text(code)
        call("migrate", "--trust-cmake", "--snapshot", "-DREGISTER=" + value, cwd=project)
        text = (project / "cdev.toml").read_text()
        assert ("discover =" in text) == (value == "ON"), text
        assert "First" not in text and str(tmp) not in text
    for name in ("First", "Renamed"):
        source.write_text(code.replace("First", name))
        call("build", "--config", "Release", cwd=project)
        listed = call("test", "--config", "Release", "--list", cwd=project)
        assert listed.splitlines() == ["Live." + name], listed
        assert "Live." + name + " passed" in call("test", "--config", "Release", cwd=project)


def evaluated_test_properties(call, reject, cm, tmp):
    cm.write_text("""cmake_minimum_required(VERSION 3.20)
project(test_properties LANGUAGES C)
enable_testing()
add_executable(probe probe.c)
add_test(NAME nonzero_match COMMAND probe "two words" 7)
set_tests_properties(nonzero_match PROPERTIES PASS_REGULAR_EXPRESSION "two words")
add_test(NAME wrong_regex COMMAND probe something 0)
set_tests_properties(wrong_regex PROPERTIES PASS_REGULAR_EXPRESSION "missing")
add_test(NAME expected_failure COMMAND probe "expected" 7)
set_tests_properties(expected_failure PROPERTIES WILL_FAIL TRUE)
add_test(NAME unexpected_success COMMAND probe "unexpected" 0)
set_tests_properties(unexpected_success PROPERTIES WILL_FAIL TRUE)
add_test(NAME abnormal_exit COMMAND probe "crash" 0)
set_tests_properties(abnormal_exit PROPERTIES WILL_FAIL TRUE)
install(TARGETS probe RUNTIME DESTINATION bin)
install(FILES payload.txt DESTINATION share/demo)
""")
    payload = Path("payload.txt")
    payload.write_text("data\n")
    payload.chmod(0o664)
    Path("probe.c").write_text("""#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
int main(int argc, char **argv) {
    if (argc != 3) return 2;
    if (!strcmp(argv[1], "crash")) raise(SIGTERM);
    puts(argv[1]);
    return atoi(argv[2]);
}
""")
    call("migrate", "--trust-cmake", "--snapshot", "--config", "Release")
    call("build", "--config", "Release")
    listed = call("test", "--config", "Release", "--list").splitlines()
    assert sorted(listed) == ["abnormal_exit", "expected_failure", "nonzero_match",
                              "unexpected_success", "wrong_regex"]
    for name in ("expected_failure", "nonzero_match"):
        result = call("test", "--config", "Release", "--filter", "^" + name + "$")
        assert name + " passed 0" in result
    for name in ("wrong_regex", "unexpected_success", "abnormal_exit"):
        result = call("test", "--config", "Release", "--filter", "^" + name + "$", ok=False)
        assert name + " failed " in result
    prefix = tmp / "install"
    call("install", "--config", "Release", "--prefix", prefix)
    assert {p.relative_to(prefix).as_posix() for p in prefix.rglob("*")} == {
        "bin", "bin/probe", "share", "share/demo", "share/demo/payload.txt"}
    assert (prefix / "share/demo/payload.txt").read_bytes() == b"data\n"
    assert (prefix / "share/demo/payload.txt").stat().st_mode & 0o777 == 0o644
