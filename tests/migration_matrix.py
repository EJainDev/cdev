"""Offline differential tests. Every input tree starts as plain CMake."""
from dataclasses import dataclass
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import traceback


@dataclass(frozen=True)
class Case:
    name: str
    languages: str
    cmake: str
    files: dict
    # CMake executable path -> expected integer printed for the normal input.
    programs: dict
    literal: bool = False
    config: str = "Release"
    options: tuple = ()
    error: str = ""
    version: str = "1.0.0"


def program(expression, declarations=""):
    return declarations + r"""
#include <stdio.h>
int main(int argc, char **argv) {
    int offset;
    if (argc != 2 || scanf("%d", &offset) != 1) {
        fputs("invalid input\n", stderr);
        return 7;
    }
    printf("%s=%d\n", argv[1], (int)(EXPR) + offset);
    return 0;
}
""".replace("EXPR", expression)


def cases():
    yield Case("low-c", "C", "add_executable(count main.c)",
               {"main.c": program("6 * 7")}, {"count": 42}, literal=True)
    yield Case("low-cpp", "CXX", """
set(CMAKE_CXX_STANDARD 20)
add_executable(square main.cpp)
""", {"main.cpp": program("square(9)", "consteval int square(int x){return x*x;}")},
               {"square": 81}, literal=True)
    yield Case("low-headers", "CXX", """
add_library(constants INTERFACE)
target_include_directories(constants INTERFACE include)
target_compile_definitions(constants INTERFACE SCALE=5)
add_executable(readout read.cpp)
target_link_libraries(readout PRIVATE constants)
""", {"include/value.hpp": "constexpr int value = SCALE * 4;",
      "read.cpp": program("value", '#include <value.hpp>')}, {"readout": 20}, literal=True)

    yield Case("medium-workspace", "CXX", """
add_subdirectory(parts)
add_executable(client main.cpp)
target_link_libraries(client PRIVATE calc)
""", {"parts/CMakeLists.txt": "add_subdirectory(math)",
      "parts/math/CMakeLists.txt": """add_library(calc STATIC calc.cpp)
target_include_directories(calc PUBLIC include)
target_compile_definitions(calc PRIVATE HIDDEN=3 PUBLIC BASE=10)
""", "parts/math/include/calc.h": "int calc();",
      "parts/math/calc.cpp": "int calc(){return BASE * HIDDEN;}",
      "main.cpp": program("calc()+BASE", """#include <calc.h>
#ifdef HIDDEN
#error leaked private definition
#endif""")}, {"client": 40}, literal=True)

    yield Case("medium-mixed", "C CXX", """
add_executable(bridge main.cpp)
target_sources(bridge PRIVATE "c part.c")
target_compile_definitions(bridge PRIVATE
  $<$<COMPILE_LANGUAGE:C>:FACTOR=11> $<$<COMPILE_LANGUAGE:CXX>:SHIFT=3>)
""", {"c part.c": """#ifdef SHIFT
#error C++ flag on C
#endif
int factor(void){return FACTOR;}""",
      "main.cpp": program("factor()<<SHIFT", """#ifdef FACTOR
#error C flag on C++
#endif
extern "C" int factor();""")}, {"bridge": 88})

    for config, option, value in (("Release", "ON", 21), ("Debug", "OFF", 8)):
        yield Case("medium-choice-" + config, "C", """
option(TRIPLE "Select implementation" OFF)
add_executable(choice main.c)
target_sources(choice PRIVATE $<IF:$<BOOL:${TRIPLE}>,triple.c,single.c>)
target_compile_definitions(choice PRIVATE $<IF:$<CONFIG:Debug>,N=8,N=7>)
""", {"main.c": program("compute()", "int compute(void);"),
      "triple.c": "int compute(void){return 3*N;}",
      "single.c": "int compute(void){return N;}"}, {"choice": value},
                   config=config, options=("-DTRIPLE=" + option,))

    yield Case("medium-shared", "C", """
add_library(engine SHARED engine.c)
add_executable(drive main.c)
target_link_libraries(drive PRIVATE engine)
set_target_properties(drive PROPERTIES BUILD_RPATH "${CMAKE_CURRENT_SOURCE_DIR}/extras")
""", {"engine.c": "int speed(void){return 55;}",
      "main.c": program("speed()", "int speed(void);")}, {"drive": 55})

    yield Case("medium-snapshot", "CXX", """
set(REV 37)
configure_file(value.in inc/value.hpp @ONLY)
configure_file(extra.in inc/extra.cpp @ONLY)
add_executable(version main.cpp "${CMAKE_BINARY_DIR}/inc/extra.cpp")
target_include_directories(version PRIVATE "${CMAKE_BINARY_DIR}/inc")
""", {"value.in": "#define REV @REV@", "extra.in": "int extra(){return @REV@;}",
      "main.cpp": program("REV+extra()", '#include <value.hpp>\nint extra();')}, {"version": 74})

    yield Case("medium-generator", "C", """
set(out "${CMAKE_BINARY_DIR}/generated.c")
set(src "${CMAKE_SOURCE_DIR}/code.in")
add_custom_command(OUTPUT "${out}" COMMAND "COPY_TOOL" "${src}" "${out}"
  DEPENDS "${src}" VERBATIM)
add_executable(generated main.c "${out}")
""".replace("COPY_TOOL", shutil.which("cp")), {"code.in": "int code(void){return 19;}",
      "main.c": program("code()", "int code(void);")}, {"generated": 19})

    yield Case("high-diamond", "CXX", """
add_library(policy INTERFACE)
target_include_directories(policy INTERFACE include)
target_compile_definitions(policy INTERFACE UNIT=4)
add_library(base STATIC base.cpp)
target_link_libraries(base PUBLIC policy)
add_library(left STATIC left.cpp)
target_link_libraries(left PUBLIC base)
target_compile_options(left PUBLIC -DBONUS=3)
add_library(right STATIC right.cpp)
target_link_libraries(right PRIVATE base)
target_compile_definitions(right PRIVATE SECRET=7)
add_library(bundle STATIC bundle.cpp)
target_link_libraries(bundle PUBLIC left PRIVATE right)
add_executable(total main.cpp)
target_link_libraries(total PRIVATE bundle)
add_executable(check_right check.cpp)
target_link_libraries(check_right PRIVATE right)
""", {"include/unit.h": "int base();",
      "base.cpp": "int base(){return UNIT;}",
      "left.cpp": "#include <unit.h>\nint left(){return base()+BONUS;}",
      "right.cpp": "#include <unit.h>\nint right(){return base()*SECRET;}",
      "bundle.cpp": "int left(),right(); int total(){return left()+right();}",
      "main.cpp": program("total()+UNIT+BONUS", """#include <unit.h>
#ifdef SECRET
#error leaked right
#endif
int total();"""),
      "check.cpp": program("right()", """#if defined(UNIT) || defined(SECRET) || defined(BONUS)
#error private usage leaked
#endif
int right();""")}, {"total": 42, "check_right": 28}, literal=True)

    yield Case("high-components", "C CXX", """
add_subdirectory(vendor)
add_subdirectory(lib)
add_subdirectory(tools)
""", {"vendor/CMakeLists.txt": """add_library(seed STATIC seed.c)
target_compile_definitions(seed PUBLIC LIMIT=9)
set_target_properties(seed PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(local::seed ALIAS seed)
""", "vendor/seed.c": "int seed(void){return LIMIT;}",
      "lib/CMakeLists.txt": """add_library(core SHARED core.cpp)
target_link_libraries(core PRIVATE local::seed)
add_library(view SHARED view.cpp)
target_link_libraries(view PRIVATE core)
""", "lib/core.cpp": 'extern "C" int seed(); int core(){return seed()+LIMIT;}',
      "lib/view.cpp": "int core(); int view(){return 2*core();}",
      "tools/CMakeLists.txt": """add_executable(report report.cpp)
target_link_libraries(report PRIVATE view)
add_executable(probe probe.cpp)
target_link_libraries(probe PRIVATE core)
""", "tools/report.cpp": program("view()", "int view();"),
      "tools/probe.cpp": program("core()", """#ifdef LIMIT
#error leaked seed
#endif
int core();""")}, {"tools/report": 36, "tools/probe": 18})

    yield Case("high-export", "CXX", """
include(GNUInstallDirs)
add_library(api STATIC api.cpp)
target_include_directories(api PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:include>)
target_compile_definitions(api INTERFACE $<$<BOOL:ON>:EXPORT_ENABLED> $<$<BOOL:OFF>:EXPORT_DISABLED>)
add_library(matrix::api ALIAS api)
add_executable(reader main.cpp)
target_link_libraries(reader PRIVATE matrix::api)
install(FILES include/api.hpp DESTINATION include)
install(TARGETS api EXPORT MatrixTargets DESTINATION lib)
install(EXPORT MatrixTargets FILE MatrixConfig.cmake NAMESPACE matrix:: DESTINATION lib/cmake/Matrix)
""", {"include/api.hpp": "int answer();",
      "api.cpp": "#include <api.hpp>\nint answer(){return 63;}",
      "main.cpp": program("answer()", "#include <api.hpp>\n#if !defined(EXPORT_ENABLED) || defined(EXPORT_DISABLED)\n#error invalid export\n#endif")}, {"reader": 63})

    yield Case("medium-sources", "C", """
add_library(calc STATIC)
target_sources(calc PRIVATE calc.c calc.h)
add_executable(sum main.c)
target_sources(sum PRIVATE offset.c)
target_link_libraries(sum PRIVATE calc)
""", {"calc.c": "int calc(void){return 31;}", "calc.h": "int calc(void);",
      "offset.c": "int bias(void){return 5;}",
      "main.c": program("calc()+bias()", '#include "calc.h"\nint bias(void);')},
               {"sum": 36}, literal=True)

    yield Case("high-configured", "C", """
configure_file(seed.in generated/seed.c @ONLY)
configure_file(id.in generated/id.h @ONLY)
add_library(seed STATIC "${CMAKE_BINARY_DIR}/generated/seed.c")
add_executable(tool main.c)
target_include_directories(tool PRIVATE "${CMAKE_BINARY_DIR}/generated")
target_link_libraries(tool PRIVATE seed)
""", {"seed.in": "int seed(void){return @PROJECT_VERSION_MAJOR@;}",
      "id.in": "#define ID 26\nint seed(void);",
      "main.c": program("seed()+ID", "#include <id.h>")}, {"tool": 27})

    yield Case("high-fetch", "CXX", """
include(FetchContent)
FetchContent_Declare(tiny SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tiny")
FetchContent_MakeAvailable(tiny)
add_library(wrapper STATIC wrapper.cpp)
target_link_libraries(wrapper PRIVATE tiny::lib)
add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE wrapper)
""", {"tiny/CMakeLists.txt": """add_library(tinylib STATIC tiny.cpp)
add_library(tiny::lib ALIAS tinylib)
target_include_directories(tinylib PUBLIC include)
target_compile_definitions(tinylib INTERFACE RATE=5)
""", "tiny/tiny.cpp": "int tiny(){return 13;}", "tiny/include/tiny.hpp": "int tiny();",
      "wrapper.cpp": "#include <tiny.hpp>\nint result(){return tiny()*RATE;}",
      "main.cpp": program("result()", """#ifdef RATE
#error leaked dependency
#endif
int result();""")}, {"consumer": 65})

    # CMake accepts four components. Native validation rejects this after staging.
    yield Case("reject-version", "C", "add_executable(app main.c)",
               {"main.c": program("3")}, {"app": 3}, version="1.2.3.4",
               error="Native validation failed")

    for name, extra, error in (
        ("post", 'add_custom_command(TARGET app POST_BUILD COMMAND "${CMAKE_COMMAND}" -E echo done)',
         "add_custom_command cannot preserve custom operation TARGET"),
        ("groups", 'set_source_files_properties(extra.c PROPERTIES COMPILE_DEFINITIONS LOCAL=1)',
         "app: expected one compile group per language"),
        ("ordering", "add_library(helper STATIC extra.c)\nadd_dependencies(app helper)",
         "add_dependencies explicit build ordering needs a CMake adapter"),
        ("rpath", 'set_target_properties(app PROPERTIES BUILD_RPATH "${CMAKE_BINARY_DIR}/unknown")',
         "Unresolved temporary build path"),
        ("objects", "add_library(parts OBJECT extra.c)", "Unsupported target parts"),
    ):
        yield Case("reject-" + name, "C", "add_executable(app main.c extra.c)\n" + extra,
                   {"main.c": program("extra()", "int extra(void);"),
                    "extra.c": "int extra(void){return 17;}"}, {"app": 17}, error=error)


def observe(exe, value, cwd):
    env = dict(os.environ)
    env.pop("LD_LIBRARY_PATH", None)
    results = []
    for data, expected in [(b"-2\n", (0, f"sample key={value-2}\n".encode(), b"")),
                           (b"bad\n", (7, b"", b"invalid input\n"))]:
        result = subprocess.run([exe, "sample key"], cwd=cwd, env=env, input=data,
                                capture_output=True, timeout=10)
        actual = result.returncode, result.stdout, result.stderr
        assert actual == expected, (exe, actual, expected)
        results.append(actual)
    return results


def snapshot(root):
    return {p.relative_to(root): p.read_bytes() if p.is_file() else None
            for p in root.rglob("*")}


def cmake_build(source, build, config, *options):
    for command in (["cmake", "-S", source, "-B", build, "-G", "Ninja",
                     "-DCMAKE_BUILD_TYPE=" + config, *options],
                    ["cmake", "--build", build, "-j1"]):
        result = subprocess.run(command, capture_output=True, timeout=90)
        if result.returncode:
            raise AssertionError((command, result.stdout[-1800:], result.stderr[-1800:]))


def consume(prefix, root):
    # A separate CMake client is invoked only after installation, never as the native app.
    client = prefix.parent / (prefix.name + "-client")
    client.mkdir()
    (client / "CMakeLists.txt").write_text("""cmake_minimum_required(VERSION 3.24)
project(Client LANGUAGES CXX)
find_package(Matrix CONFIG REQUIRED PATHS "${SDK}" NO_DEFAULT_PATH)
add_executable(client main.cpp)
target_link_libraries(client PRIVATE matrix::api)
""")
    (client / "main.cpp").write_text(program("answer()+2", "#include <api.hpp>\n#if !defined(EXPORT_ENABLED) || defined(EXPORT_DISABLED)\n#error invalid export\n#endif"))
    cmake_build(client, client / "out", "Release", "-DSDK=" + str(prefix))
    return observe(client / "out/client", 65, root)


def exercise(call, case, root):
    original = root / "original"
    original.mkdir()
    source = root / "native"
    files = {"CMakeLists.txt": "cmake_minimum_required(VERSION 3.24)\n"
             f"project(Matrix VERSION {case.version} LANGUAGES {case.languages})\n" + case.cmake,
             **case.files}
    for name, text in files.items():
        path = original / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text + "\n")
    shutil.copytree(original, source)
    pristine = snapshot(original)
    assert not list(source.rglob("cdev.toml"))
    # All reference artifacts, including the installed SDK, are isolated here.
    with tempfile.TemporaryDirectory(dir=root) as build:
        cmake_build(original, build, case.config, *case.options)
        if case.name == "high-export":
            prefix = Path(build) / "reference"
            subprocess.run(["cmake", "--install", build, "--prefix", prefix],
                           check=True, timeout=30)
            client = consume(prefix, root)
        baseline = {Path(name).name: observe(Path(build) / name, value, root)
                    for name, value in case.programs.items()}
    assert snapshot(source) == pristine
    mode = ["--literal"] if case.literal else ["--trust-cmake", "--snapshot", "--config", case.config]
    if case.name == "high-fetch":
        mode.extend(["--fetch", "tiny=tiny"])
    message = call("migrate", *mode, *case.options, cwd=source, ok=not case.error)
    if case.error:
        assert case.error in message and "Migration stopped:" in message, message
        assert snapshot(source) == pristine
        if case.name == "reject-version":
            assert "invalid version" in message, message
        print("ROLLBACK", case.name, case.error, flush=True)
        return
    migrated = snapshot(source)
    assert Path("cdev.toml") in migrated
    assert pristine.items() <= migrated.items()
    if case.name == "medium-shared":
        assert str(source / "extras") in (source / "cdev.toml").read_text()
    if case.name == "high-fetch":
        assert (source / "cdev-migration/deps/TINY/tiny.cpp").is_file()
        # Verify the snapshot in a separate build copy without the local checkout.
        source = shutil.copytree(source, root / "relocated", ignore=shutil.ignore_patterns("tiny"))
        migrated = snapshot(source)
    guard = root / "guard"
    guard.mkdir()
    cmake = guard / "cmake"
    cmake.write_text('#!/bin/sh\ntouch "$0.used"\nexit 99\n')
    cmake.chmod(0o755)
    env = dict(os.environ, PATH=str(guard) + os.pathsep + os.environ["PATH"])
    for executor, plan in (("ninja", "build.ninja"), ("make", "Makefile")):
        out = source / "build" / executor
        assert not out.exists()
        call("build", "--executor", executor, "--jobs", "1", "--cache", "none",
             "--config", case.config, "--build-dir", out.relative_to(source), cwd=source, env=env)
        assert not (guard / "cmake.used").exists()
        assert (out / ".cdev.json").is_file()
        assert (out / plan).is_file() and not list(source.rglob("CMakeCache.txt"))
        for path, value in case.programs.items():
            name = Path(path).name
            exe = out / "bin" / name
            assert exe.resolve().is_relative_to(out) and exe.is_file()
            assert observe(exe, value, root) == baseline[name]
        if case.name == "high-export":
            prefix = root / executor
            call("install", "--build-dir", out.relative_to(source), "--config", case.config,
                 "--prefix", prefix, cwd=source, env=env)
            assert (prefix / "include/api.hpp").read_bytes() == (original / "include/api.hpp").read_bytes()
            assert (prefix / "lib/libapi.a").is_file()
            assert consume(prefix, root) == client
    assert all((source / p).read_bytes() == data for p, data in migrated.items() if data is not None)
    print("PASS", case.name, mode[0], "ninja make", *baseline, flush=True)


def migration_matrix(call, reject, cm, tmp):
    os.environ.setdefault("CC", "gcc")
    failures = []
    for case in cases():
        print("CASE", case.name, flush=True)
        with tempfile.TemporaryDirectory(dir=tmp) as root:
            try:
                exercise(call, case, Path(root))
            except (AssertionError, subprocess.SubprocessError, OSError):
                traceback.print_exc()
                failures.append(case.name)
    assert not failures, failures
