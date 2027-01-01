"""Isolated command contracts, also runnable separately for diagnostics."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import tarfile

cli = os.environ["CLI"]


def run(*args, ok=True, cwd=None, stdin="", env=None):
    result = subprocess.run(args, cwd=cwd, input=stdin, env=env, text=True,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240)
    if (result.returncode == 0) != ok:
        raise AssertionError((args, result.returncode, result.stdout[-1800:]))
    return result.stdout


def call(*args, **opts):
    return run(cli, *args, **opts)


def snapshot():
    return {p: p.read_bytes() for p in Path('.').rglob('*')
            if p.is_file() and p.parts[0] != 'build'}


def reject(*args):
    before = snapshot()
    message = call(*args, ok=False)
    assert snapshot() == before, args
    return message


def lifecycle():
    assert call("--version").strip() == "EJainDev/cdev C/C++ project manager 1.0.0-rc.4"
    assert "configure" in call("--help")
    assert "cmake found" in call("--tools")
    call("init")
    reject("init")
    for action in ("build", "test", "install", "package", "clean", "run"):
        assert 'configure' in reject(action)
    call("configure", "-DCMAKE_INSTALL_PREFIX=" + str(tmp / "first"))
    assert "build" in reject("run", "--target", "demo")
    for action in ("test", "install", "package"):
        call(action, ok=False)
    assert not Path("build/debug/demo").exists()
    call("build")
    assert "Hello" in call("run")
    assert "Hello from demo!" in call("run", "--target", "demo", "--", "one two")
    assert "100% tests passed" in call("test")
    call("install")
    assert (tmp / "first/bin/demo").exists()
    call("install", "--prefix", str(tmp / "second"))
    assert (tmp / "second/bin/demo").exists()
    call("package")
    with tarfile.open(next(Path("build/debug").glob("demo-0.1.0-*.tar.gz"))) as archive:
        assert any(n.endswith("/bin/demo") for n in archive.getnames())
    call("clean")
    assert not Path("build/debug/demo").exists()
    assert Path("src/main.cpp").exists()


def library():
    call("init", "-l", "-c", "--c-version", "11", "--cpp-version", "17")
    call("version", "--minor")
    run("cmake", "--preset", "release")
    run("cmake", "--build", "--preset", "release")
    run("ctest", "--test-dir", "build/release", "--no-tests=error")
    run("cmake", "--install", "build/release", "--prefix", tmp / "stage")
    consumer = tmp / "consumer"
    consumer.mkdir()
    (consumer / "CMakeLists.txt").write_text("""cmake_minimum_required(VERSION 3.24)
project(client LANGUAGES CXX)
find_package(demo 0.2.0 EXACT CONFIG REQUIRED PATHS "../stage" NO_DEFAULT_PATH)
add_executable(client main.cpp)
target_link_libraries(client PRIVATE demo::demo)
""")
    (consumer / "main.cpp").write_text("#include <demo.hpp>\nint main(){return answer()!=42;}\n")
    run("cmake", "-S", consumer, "-B", consumer / "out", "-G", "Ninja")
    run("cmake", "--build", consumer / "out")
    run(consumer / "out/client")
    call("package", "--preset", "release")
    assert list(Path("build/release").glob("demo-0.2.0-*.tar.gz"))


def versions():
    call("init")
    cm.write_text("# project(fake VERSION 2.3.4)\n" + cm.read_text().replace(
        "include(CPack)", 'set(CPACK_PACKAGE_VERSION "0.1.0")\ninclude(CPack)'))
    assert call("version").strip() == "0.1.0"
    for opt, expected in [(("--set", "1.2.3"), "1.2.3"), (("--patch",), "1.2.4"),
                          (("--minor",), "1.3.0"), (("--major",), "2.0.0")]:
        assert call("version", *opt).strip() == expected
        assert cm.read_text().count(expected) == 2
    original = cm.read_text()
    cm.write_text(original.replace('"2.0.0"', '"${PROJECT_VERSION}-custom"'))
    reject("version","--minor")
    cm.write_text(original)
    reject("version", "--set", "1.x.2")
    reject("version", "--major", "--patch")
    cm.write_text(cm.read_text() + "\nproject(second VERSION 2.0.0)\n")
    reject("version", "--patch")


def targets():
    cm.write_text("""cmake_minimum_required(VERSION 3.24)
project(demo LANGUAGES CXX)
# keep this comment
add_executable(demo main.cpp)
""")
    Path("main.cpp").write_text("int main(){}\n")
    Path("aux.cpp").write_text("void aux(){}\n")
    reject("add", "UnavailableLocalFixture")
    assert not Path("cmake").exists()
    call("add-target", "temporary", "main.cpp")
    call("remove-target", "temporary")
    assert Path("main.cpp").exists()
    call("add-target", "helper", "--lib", "aux.cpp")
    call("link", "demo", "helper")
    call("add-source", "demo", "aux.cpp")
    reject("remove-target", "helper")
    reject("add-source", "demo", "bad.cpp")
    assert "# keep this comment" in cm.read_text()
    call("build")
    call("run")


def safety():
    Path("src").symlink_to(tmp)
    reject("init")
    Path("src").unlink()
    call("init")
    reject("clean", "--build-dir", "..")
    reject("configure", "--build-dir", "src")
    Path("build").symlink_to(tmp)
    reject("clean")
    Path("build").unlink()
    reject("configure", "--build-dir", "src/../..")
    reject("add", "NoSuchLocalPackage")
    reject("add", "X", "--exact")
    reject("add", "X", "--min-version", "2", "--max-version", "1")
    reject("add", "X", "--force-fetch")
    reject("add", "X", "--tag", "unsafe")
    for line in ["add_library(fake ALIAS demo)", "add_library(${which} STATIC a.cpp)",
                 "function(make)\n add_library(fake STATIC a.cpp)\nendfunction()",
                 "add_library(fake STATIC a.cpp)\nadd_library(fake STATIC b.cpp)"]:
        cm.write_text("project(demo)\n" + line + "\n")
        reject("add-source", "fake", "src/main.cpp")


def presets():
    call("init", "--no-install")
    path = Path("CMakePresets.json")
    data = json.loads(path.read_text())
    data["configurePresets"].append(dict(name="custom", inherits="debug", binaryDir="out/custom"))
    path.write_text(json.dumps(data))
    call("configure", "--preset", "custom", "--generator", "Unix Makefiles",
         "--compiler", "g++", "-DBUILD_TESTING=OFF")
    assert Path("out/custom/Makefile").exists()
    call("build", "--preset", "custom")
    assert "Hello" in call("run", "--preset", "custom")
    call("configure", "--preset", "release", "--build-dir", "out/opt")
    assert "CMAKE_BUILD_TYPE:STRING=Release" in Path("out/opt/CMakeCache.txt").read_text()
    assert json.loads(path.read_text()) == data
    reject("configure", "--preset", "missing")


def annotations():
    call("init", "--cpp", "26")
    assert "AnnoTest 1.0.0 EXACT" in Path("tests/CMakeLists.txt").read_text()
    call("configure", "--compiler", os.getenv("CPP_INIT_CXX", "g++-16"), "-DAnnoTest_DIR=" + os.environ["AnnoTest_DIR"])
    call("build")
    call("test")


def dependencies():
    call("init")
    remote = tmp / "provider"
    remote.mkdir()
    marker = tmp / "fetched"
    provider = "add_library(serial_xml::serial_xml INTERFACE IMPORTED GLOBAL)\n"
    (remote / cm).write_text(f'cmake_minimum_required(VERSION 3.24)\nproject(SerialXML)\nfile(WRITE "{marker}" yes)\n' + provider)

    def git(*args):
        return run("git", "-c", "user.name=Fixture", "-c", "user.email=test@example.invalid",
                   *args, cwd=remote).strip()

    git("init", "-b", "master")
    git("add", ".")
    git("commit", "-m", "provider")
    git("tag", "v1.0.4.1")
    git("commit", "--allow-empty", "-m", "latest")
    local = tmp / "installed"
    local.mkdir()
    config = local / "SerialXMLConfig.cmake"
    config.write_text(provider)
    (local / "SerialXMLConfigVersion.cmake").write_text("""set(PACKAGE_VERSION 1.0.4)
if(PACKAGE_FIND_VERSION VERSION_EQUAL PACKAGE_VERSION)
  set(PACKAGE_VERSION_EXACT TRUE)
  set(PACKAGE_VERSION_COMPATIBLE TRUE)
endif()
""")
    call("configure", "-DCMAKE_PREFIX_PATH=" + str(local))
    deps = Path("cmake/dependencies.cmake")
    deps.write_text("# preserve this\n")
    common = ["SerialXML", "--link", "serial_xml::serial_xml", "--min-version", "1.0.4", "--exact"]
    url = ["--url", remote.as_uri()]
    args = common + url + ["--tag", "v1.0.4.1"]
    call("add", *args)
    call("add", *args)
    assert not marker.exists()
    assert deps.read_text().count("find_package(") == 1
    assert "serial_xml::serial_xml" in call("list")
    saved = deps.read_text()
    deps.write_text(saved.replace("find_package", "# manually changed\nfind_package"))
    reject("remove", "SerialXML")
    reject("update", "SerialXML")
    deps.write_text(saved)
    call("update", "SerialXML")
    assert git("rev-parse", "HEAD") in deps.read_text()
    assert "1.0.4 EXACT" in deps.read_text() and not marker.exists()
    call("remove", "SerialXML")
    config.write_text("# found without target\n")
    assert "--link" in reject("add", *args)
    assert not marker.exists()
    config.write_text(provider)
    call("add", *common)
    assert "1.0.4" in call("update")
    call("add-target", "other", "src/main.cpp")
    call("add", *common, "--target", "other")
    call("remove", "SerialXML", stdin="other\n")
    assert "find_package" in deps.read_text()
    call("remove", "SerialXML")
    call("remove-target", "other")
    call("add", *common, *url, "--force-fetch")
    assert marker.exists() and "GIT_TAG" not in deps.read_text()
    call("remove", "SerialXML")
    marker.unlink()
    args[4] = "1.0.5"
    call("add", *args)
    assert marker.exists()
    call("build")
    call("test")
    cm.write_text(cm.read_text() + "\ntarget_link_libraries(demo PRIVATE serial_xml::serial_xml)\n")
    reject("remove", "SerialXML")
    assert "# preserve this" in deps.read_text()


sys.dont_write_bytecode = True
import workspace

if __name__ == "__main__":
    os.environ.setdefault("CXX","g++")
    os.environ.update(GIT_ALLOW_PROTOCOL="file", GIT_CONFIG_NOSYSTEM="1",
                      GIT_CONFIG_GLOBAL=os.devnull, CMAKE_BUILD_PARALLEL_LEVEL="1")
    with tempfile.TemporaryDirectory(prefix="cpp init ") as folder:
        tmp = Path(folder)
        (tmp / "demo").mkdir()
        os.chdir(tmp / "demo")
        cm = Path("CMakeLists.txt")
        name = sys.argv[1]
        if name in ("module_exports", "module_migration"):
            os.environ["CXX"] = os.getenv("CPP_INIT_CXX") or "g++-16"
        import native_cases
        if hasattr(native_cases, name):
            getattr(native_cases, name)(call, reject, cm, tmp)
        elif hasattr(workspace, name):
            getattr(workspace, name)(call, reject, cm, tmp)
        else:
            globals()[name]()
