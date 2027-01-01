"""Real C and mixed-language contracts, run in cli.py's isolated directory."""
import json
import os
from pathlib import Path
import shutil
import subprocess

manifest = Path("cdev.toml")
out = Path("build/native/Release")


def c_languages(call, reject, cm, tmp):
    os.environ.update(CC=shutil.which("gcc"), CXX="must-not-run")
    call("init", "--native", "--c", "--std", "11")
    main = Path("src/main.c")
    main.write_text("""#if defined(__cplusplus) || __STDC_VERSION__ != 201112L
#error wrong C dialect
#endif
int answer(void);
int main(void) { return answer() != 42; }
""")
    sub = Path("src/nested")
    sub.mkdir()
    (sub/"answer.c").write_text("int answer(void) { return 42; }\n")
    call("configure")
    call("build")
    call("run")
    call("test")
    call("package")
    call("install", "--prefix", tmp/"stage")
    subprocess.run([tmp/"stage/bin/demo"], check=True)
    db = json.loads((out/"compile_commands.json").read_text())
    assert len(db) == 2 and all(x["arguments"][:2] == [os.environ["CC"], "-std=c11"] for x in db)
    call("build", "--executor", "make", "--build-dir", "alternative")
    call("run", "--build-dir", "alternative")
    assert "ABI changed" in call("configure", "--cc", "clang", ok=False)
    call("format")
    if shutil.which("clang-tidy"):
        call("lint")
    original = manifest.read_text()
    manifest.write_text(original.replace("standard = 11", "standard = 20"))
    reject("validate")
    manifest.write_text(original + '\n[targets.demo]\ntype="static"\npublic_modules=["src/main.c"]\n')
    reject("validate")
    manifest.write_text(original.replace("standard = 11", "standard = 23"))
    main.write_text("int main(void) { return 0; }\n")
    assert os.environ["CC"] in call("toolchain", "show", "--c")
    call("configure", "--build-dir", "latest")
    if int(subprocess.check_output(["gcc", "-dumpversion"]).split(b".", 1)[0]) >= 14:
        call("build", "--build-dir", "latest")
        call("run", "--build-dir", "latest")
    assert "-std=c23" in Path("latest/compile_commands.json").read_text()


def mixed_languages(call, reject, cm, tmp):
    os.environ.update(CC=shutil.which("gcc"), CXX=shutil.which("g++"))
    Path("toolchains").mkdir()
    Path("toolchains/local.toml").write_text('cc="gcc"\ncompiler="g++"\n')
    Path("include").mkdir()
    Path("include/api.h").write_text("int result(void);\n")
    Path("one.c").write_text("""#if defined(__cplusplus) || !defined(C_ONLY) || defined(CPP_ONLY) || __STDC_VERSION__ != 201710L
#error wrong C flags
#endif
int one(void) { return 1; }
""")
    Path("two.cpp").write_text("""#include <string>
#if defined(C_ONLY) || !defined(CPP_ONLY) || __cplusplus != 202002L
#error wrong C++ flags
#endif
extern "C" int one();
extern "C" int result() { return one() + std::stoi("41"); }
""")
    Path("main.c").write_text('#include "api.h"\nint main(void) { return result() != 42; }\n')
    manifest.write_text("""[project]
name="demo"
standard=20
c_standard=17
[targets.headers]
type="header-only"
language="c"
public_includes=["include"]
headers=["include"]
[targets.core]
type="static"
sources=["one.c","two.cpp"]
public_links=["headers"]
c_options=["-DC_ONLY"]
cpp_options=["-DCPP_ONLY"]
[targets.app]
sources=["main.c"]
links=["core"]
[tests.smoke]
target="app"
""")
    for executor in ("ninja", "make"):
        args = ("--profile", "local", "--build-dir", executor)
        call("build", "--executor", executor, *args)
        call("run", *args)
        call("test", *args)
        db = json.loads(Path(executor, "compile_commands.json").read_text())
        assert len(db) == 3
        for entry in db:
            c = entry["file"].endswith(".c")
            assert entry["arguments"][:2] == [os.environ["CC" if c else "CXX"], "-std=c17" if c else "-std=c++20"]
    prefix = tmp/"prefix"
    call("install", "--prefix", prefix, *args)
    client = tmp/"consumer"
    client.mkdir()
    shutil.copy("main.c", client)
    (client/"cdev.toml").write_text(f"""[project]
name="client"
[targets.client]
sources=["main.c"]
links=["core"]
[dependencies.core]
native="demo"
prefix="{prefix}"
""")
    call("build", cwd=client)
    call("run", cwd=client)
    call("sync", cwd=client)
    call("build", "--offline", cwd=client)
    manifest.write_text(manifest.read_text().replace('type="static"', 'type="shared"'))
    call("build", "--build-dir", "dynamic")
    call("run", "--build-dir", "dynamic")


def c_migration(call, reject, cm, tmp):
    os.environ.update(CC=shutil.which("gcc"), CXX=shutil.which("g++"))
    Path("main.c").write_text("int answer(void); int main(void) { return answer() != 42; }\n")
    Path("answer.cpp").write_text('extern "C" int answer() { return 42; }\n')
    base = """cmake_minimum_required(VERSION 3.25)
project(sample LANGUAGES C CXX)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)
add_executable(sample main.c answer.cpp)
"""
    for bad in (base.replace("11", "99"), base.replace("C CXX", "CXX"), base + "unknown_operation()\n"):
        cm.write_text(bad)
        reject("migrate", "--literal")
        assert not manifest.exists()
    cm.write_text(base)
    call("migrate", "--literal")
    call("build")
    call("run")
    for mixed in (False, True):
        project = tmp/("mixed" if mixed else "pure")
        project.mkdir()
        shutil.copy("main.c", project)
        shutil.copy("answer.cpp", project)
        (project/"answer.c").write_text("int answer(void) { return 42; }\n")
        (project/cm).write_text(base if mixed else base.replace("C CXX", "C").replace("answer.cpp", "answer.c"))
        call("migrate", "--trust-cmake", cwd=project)
        call("build", cwd=project)
        call("run", cwd=project)
        db = json.loads((project/out/"compile_commands.json").read_text())
        for entry in db:
            opts = entry["arguments"]
            assert ("-std=c11" if entry["file"].endswith(".c") else "-std=c++20") in opts


def c_providers(call, reject, cm, tmp):
    os.environ.update(CC=shutil.which("gcc"), CXX="must-not-run")
    call("init", "--native", "--c", "--lib")
    call("build")
    prefix = tmp/"sdk"
    call("install", "--prefix", prefix)
    client = tmp/"client"
    client.mkdir()
    (client/"main.c").write_text('#include "api.h"\nint main(void) { return answer() != 42; }\n')
    for provider, alias in (("native", "demo"), ("cmake", "demo::demo"), ("pkg_config", "demo")):
        (client/manifest).write_text(f"""[project]
name="client"
[targets.client]
sources=["main.c"]
links=["{alias}"]
[dependencies.api]
{provider}="demo"
targets=["{alias}"]
prefix="{prefix}"
""")
        call("sync", "--build-dir", provider, cwd=client)
        call("build", "--locked", "--build-dir", provider, cwd=client)
        call("run", "--build-dir", provider, cwd=client)
    os.environ["CXX"] = shutil.which("g++")
    (client/manifest).write_text((client/manifest).read_text().replace("pkg_config=", "native=")
                                 .replace("main.c", "main.cpp").replace("[project]", "[project]\nstandard=20"))
    (client/"main.c").rename(client/"main.cpp")
    call("build", "--build-dir", "cpp", cwd=client)
    call("run", "--build-dir", "cpp", cwd=client)
