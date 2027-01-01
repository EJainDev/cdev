"""Local release contracts, run against either the build or an extracted CLI."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import time

manifest = Path("cdev.toml")
base = '[project]\nname="demo"\nlanguage="c"\n'
app = '[targets.app]\nsources=["main.c"]\nlinks=["calc"]\n'


def unpack(build, prefix):
    with tarfile.open(Path(build)/"demo-0.1.0-Linux.tar.gz") as archive:
        archive.extractall(prefix.parent, filter="data")
    (prefix.parent/"demo-0.1.0-Linux").rename(prefix)


def runtime_layout(call, reject, cm, tmp):
    os.environ["CC"] = "gcc"
    Path("leaf.c").write_text("int leaf(void){return 42;}\n")
    Path("calc.c").write_text("int leaf(void); int calc(void){return leaf();}\n")
    Path("main.c").write_text("int calc(void); int main(void){return calc()!=42;}\n")
    doc = base + app + """
[targets.calc]
type="shared"
sources=["calc.c"]
links=["leaf"]
[targets.leaf]
type="shared"
sources=["leaf.c"]
[install]
"""
    for backend in ("ninja", "make"):
        opts = ("--build-dir", backend)
        for layout in ("lib", "lib64", "lib/custom/abi"):
            text = doc + f'libdir="{layout}"\n'
            manifest.write_text(text)
            call("build", "--executor", backend, *opts)
            call("run", *opts)
            call("package", *opts)
            dest = tmp/(backend + layout.replace("/", "-"))
            unpack(backend, dest)
            subprocess.run([dest/"bin/app"], check=True, env={"PATH": "/usr/bin:/bin"})
            assert (dest/layout/"libleaf.so").is_file()
            stage = tmp/"stage"
            call("install", "--prefix", stage, *opts)
            moved = dest.with_name(dest.name + "-installed")
            stage.rename(moved)
            subprocess.run([moved/"bin/app"], check=True, env={"PATH": "/usr/bin:/bin"})
            for selection, missing in [('["app"]', "calc"), ('["app","calc"]', "leaf")]:
                manifest.write_text(text + "targets=" + selection + "\n")
                assert missing in call("package", *opts, ok=False)
                assert missing in call("install", "--prefix", stage, *opts, ok=False)
                assert not stage.exists()
            manifest.write_text(text.replace("[targets.leaf]", "[targets.leaf]\ninstall=false"))
            assert "leaf" in call("package", *opts, ok=False)


def static_link(call, reject, cm, tmp):
    os.environ["CC"] = "gcc"
    Path("detail.c").write_text("double detail(double x){return x;}\n")
    Path("calc.c").write_text("#include <math.h>\ndouble detail(double); double calc(double x){return sqrt(detail(x));}\n")
    Path("main.c").write_text("#ifdef HIDDEN\n#error leaked\n#endif\ndouble calc(double); int main(void){return calc(4)!=2;}\n")
    doc = base + app + """
[targets.calc]
type="static"
sources=["calc.c"]
links=["details"]
link_libraries=["m"]
[targets.details]
type="static"
sources=["detail.c"]
interface_definitions=["HIDDEN"]
[install]
libdir="lib64"
"""
    for backend in ("ninja", "make"):
        opts = ("--build-dir", backend, "--executor", backend)
        manifest.write_text(doc)
        call("build", *opts)
        call("run", "--build-dir", backend)
        manifest.write_text(doc.replace('["m"]', '[]'))
        assert "sqrt" in call("build", *opts, ok=False)
        manifest.write_text(doc)
        call("build", *opts)
    call("package", "--build-dir", "make")
    sdk = tmp/"moved"
    unpack("make", sdk)
    for kind, name in (("native", "demo"), ("pkg_config", "calc")):
        folder = tmp/kind
        folder.mkdir()
        shutil.copy("main.c", folder)
        (folder/manifest).write_text(base + app + f'[dependencies.calc]\n{kind}="{name}"\nprefix="{sdk}"\n')
        call("sync", cwd=folder)
        call("build", "--offline", cwd=folder)
        call("run", cwd=folder)
    cm.write_text("""cmake_minimum_required(VERSION 3.25)
project(client C)
find_package(demo CONFIG REQUIRED)
add_executable(client main.c)
target_link_libraries(client PRIVATE demo::calc)
""")
    subprocess.run(["cmake", "-S", ".", "-B", "client", "-G", "Ninja",
                    "-Ddemo_DIR=" + str(sdk/"lib64/cmake/demo")], check=True)
    subprocess.run(["cmake", "--build", "client", "-j1"], check=True)
    subprocess.run(["client/client"], check=True)


def strict_manifest(call, reject, cm, tmp):
    Path("main.c").write_text("int main(void){return 0;}\n")
    doc = base + '[targets.app]\nsources=["main.c"]\n'
    for extra in ['install=1', 'install="maybe"', 'excluded="true"', '[install]\ntargets=["missing"]',
                  '[install]\ntargets=["app","app"]', '[tests.t]\ncommand=[]',
                  '[tests.t]\ncommand=""', '[tests.t]\ntarget="app"\nserial=1',
                  '[tests.t]\ntarget="app"\ntimeout=2147483648']:
        manifest.write_text(doc + extra + "\n")
        reject("validate")
    manifest.write_text(doc + 'install=false\nexcluded=true\n')
    call("validate")
    assert "gcc found" in call("--tools") and "ar found" in call("--tools")
    assert "init --native" in call("--help") and "--cmake" in call("--help")


def discovery_limits(call, reject, cm, tmp):
    Path("main.c").write_text("int main(void){return 0;}\n")
    doc = base + '[targets.app]\nsources=["main.c"]\n[tests.scan]\ncommand="/bin/sh"\n'
    def register(script):
        manifest.write_text(doc + 'discover="gtest"\ntimeout=1\nargs=' + json.dumps(["-c", script]) + "\n")
    register("(sleep 2 && touch leaked) & wait")
    start = time.monotonic()
    assert "discovery timeout" in call("test", "--list", ok=False)
    assert time.monotonic() - start < 5
    register("head -c 8388609 /dev/zero >&2")
    assert "output exceeds" in call("test", ok=False)
    register("exec 1>&- 2>&-; sleep 3")
    assert "timeout" in call("test", "--list", ok=False)
    time.sleep(.2)
    assert not Path("leaked").exists()
    register("printf 'Suite.\\n  Good\\n'")
    assert "scan.Suite.Good" in call("test", "--list")
