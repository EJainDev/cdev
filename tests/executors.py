import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tarfile


def executors(call, reject, cm, tmp):
    doc=Path("cdev.toml")
    doc.write_text('''[project]
name="demo"
standard=20
[generate.gen]
inputs=["template file"]
output="code.cpp"
command=["cp","{source}/template file","{output}"]
[targets.lib]
type="static"
sources=["@gen/code.cpp"]
[targets.demo]
sources=["main file.cpp"]
links=["lib"]
definitions=["WANT=42"]
[targets.unused]
sources=["broken.cpp"]
''')
    Path("broken.cpp").write_text("#error should not compile")
    Path("main file.cpp").write_text('#include "my header.h"\nint f();int main(){return f()+X!=WANT;}')
    for backend in ("ninja","make"):
        header=Path("my header.h")
        header.write_text("#define X 2\n")
        source=Path("template file")
        source.write_text("int f(){return 40;}")
        dest=Path("build")/(backend+" build")
        opts=["--build-dir",dest]
        build=["build",*opts,"--target","demo","--jobs",os.getenv("CDEV_TEST_JOBS", "2")]
        call(*build,"--executor",backend)
        call("run",*opts,"--target","demo")
        exe=dest/"bin/demo"
        stamp=exe.stat().st_mtime_ns
        call(*build)
        assert stamp==exe.stat().st_mtime_ns
        header.write_text("#define X 1\n")
        call(*build)
        call("run",*opts,"--target","demo",ok=False)
        source.write_text("int f(){return 41;}")
        call(*build)
        call("run",*opts,"--target","demo")
        doc.write_text(doc.read_text().replace("WANT=42","WANT=41"))
        call(*build)
        call("run",*opts,"--target","demo",ok=False)
        doc.write_text(doc.read_text().replace("WANT=41","WANT=42"))
        assert "executor changed" in call(*build,"--executor","ninja" if backend=="make" else "make",ok=False)
        call("clean",*opts)
        assert not exe.exists() and header.exists()
    call("configure","--executor","unknown",ok=False)


def toolchains(call,reject,cm,tmp):
    home=tmp/"tool store"
    home.mkdir()
    os.environ.update(CDEV_HOME=str(home/".."/home.name),CCACHE_DIR=str(tmp/"test cache"))
    os.environ.pop("CXX",None)
    call("init","--native","--cpp","20")
    prompt = call("build",stdin="no\n",ok=False)
    assert "Install gcc 16.2.0" in prompt and "installation cancelled" in prompt
    # Fixture distribution wraps a real compiler. No remote install.
    exe=Path(shutil.which("g++"))
    # execvp accepts executable shell scripts without a shebang. The
    # compiler probes must still capture their output through the pipe.
    script=tmp/"plain-compiler"
    script.write_text(f'exec "{exe}" "$@"\n')
    script.chmod(0o755)
    call("configure","--build-dir","plain","--compiler",script)
    version=subprocess.check_output([exe,"-dumpfullversion"],text=True).strip()
    wrapper=tmp/"g++"
    lib = home/"runtime"/"libstdc++.so.6"
    lib.parent.mkdir()
    shutil.copyfile(subprocess.check_output([exe,"-print-file-name=libstdc++.so.6"],text=True).strip(),lib)
    wrapper.write_text(f'#!/bin/sh\nif [ "$1" = "-print-file-name=libstdc++.so.6" ]; then echo "{lib}"; exit; fi\nexec "{exe}" "$@"\n')
    wrapper.chmod(0o755)
    package=tmp/"gcc.tar"
    with tarfile.open(package,"w") as tar:
        tar.add(wrapper,"bin/g++")
    spec={"platform":platform.system()+"-"+platform.machine(),"bin":"bin/g++",
          "source":str(package),"sha256":"0"*64}
    catalog=home/"catalog.json"
    def save():
        catalog.write_text(json.dumps({"gcc":{"stable":version,version:spec}}))
    save()
    assert "cancelled" in call("build",stdin="no\n",ok=False)
    assert "checksum mismatch" in call("toolchain","install",version,stdin="yes\n",ok=False)
    assert not call("toolchain","list")
    spec["sha256"]=hashlib.sha256(package.read_bytes()).hexdigest()
    save()
    call("build",stdin="y\n")
    assert version in call("toolchain","list")
    assert str(lib.parent) in subprocess.check_output(["readelf","-d","build/native/Release/bin/demo"],text=True)
    call("toolchain","use",version)
    catalog.unlink()
    assert version in call("toolchain","show")
    call("run")
    call("toolchain","remove",version,ok=False)
    call("toolchain","use","system")
    call("toolchain","remove",version)
    assert not call("toolchain","list")
    call("toolchain","remove","..",ok=False)
    call("build",ok=False)
    call("build","--config","Debug","--cache","ccache")
    call("cache","reset")
    call("clean","--config","Debug")
    call("build","--config","Debug")
    assert "Hits:" in call("cache","stats")
    stats=subprocess.check_output(["ccache","--print-stats"],text=True)
    assert sum(int(row.split()[1]) for row in stats.splitlines() if "cache_hit\t" in row)>0
    call("cache","clear",ok=False)
    call("build","--config","Debug","--compiler","clang++",ok=False)
    call("build","--config","Debug","--cache","bogus",ok=False)
    p=Path("toolchains")
    p.mkdir()
    (p/"host.toml").write_text('compiler="clang++"\nflags=["-DPROFILE=1"]\nexecutor="make"\n')
    call("build","--profile","host")
    call("run","--profile","host")
    for op in ("run", "test", "clean"):
        assert "profile mismatch" in call(op, "--build-dir", "build/native/host/Release", ok=False)
    assert "-DPROFILE=1" in Path("build/native/host/Release/compile_commands.json").read_text()
    (p/"cross.toml").write_text('compiler="clang++"\ntarget="aarch64-linux-gnu"\narchiver="llvm-ar"\n')
    Path("cdev.toml").write_text('[project]\nname="demo"\nstandard=20\n[targets.demo]\ntype="static"\nsources=["src/main.cpp"]\n')
    Path("src/main.cpp").write_text('int add(int i){return i+1;}')
    call("build","--profile","cross")
    obj=Path("build/native/cross/Release/obj/demo/0.o")
    assert "AArch64" in subprocess.check_output(["readelf","-h",obj],text=True)
    assert "cross binaries" in call("test","--profile","cross",ok=False)
    (p/"cross.toml").write_text('compiler="clang++"\ntarget="x86_64-linux-gnu"\n')
    assert "ABI changed" in call("build","--profile","cross",ok=False)
    for profile, triple, magic in (("apple", "arm64-apple-darwin", b"\xcf\xfa\xed\xfe"),
                                   ("win", "x86_64-w64-windows-gnu", b"\x64\x86")):
        (p/(profile+".toml")).write_text(f'compiler="clang++"\ntarget="{triple}"\narchiver="llvm-ar"\n')
        call("build","--profile",profile)
        out = Path("build/native")/profile/"Release"
        assert (out/"obj/demo/0.o").read_bytes().startswith(magic)
        assert "cross binaries" in call("run","--profile",profile,ok=False)
        doc = Path("cdev.toml")
        saved = doc.read_text()
        doc.write_text(saved.replace('"static"', '"shared"'))
        if profile == "win":
            assert "DLL exports" in reject("configure","--profile",profile)
        else:
            call("configure","--profile",profile)
            graph = (out/"build.ninja").read_text()
            assert "@rpath/libdemo.dylib" in graph and "@loader_path" in graph and "-soname" not in graph
        doc.write_text(saved)
    cl=tmp/"cl.exe"
    cl.symlink_to(exe)
    assert "SDK" in call("configure","--profile","host","--executor","ninja","--build-dir","ms","--compiler",cl,ok=False)
    assert "requires Ninja" in call("configure","--executor","make","--build-dir","ms","--compiler",cl,ok=False)
    # Substitute only the unavailable launcher. Real compiler produces the object.
    launcher=tmp/"sccache"
    launcher.write_text('#!/bin/sh\necho "$@" >> "$CDEV_HOME/launched"\nexec "$@"\n')
    launcher.chmod(0o755)
    env=dict(os.environ,PATH=str(tmp)+":"+os.environ["PATH"])
    call("build","--build-dir","other","--cache","sccache","--compiler",exe,env=env)
    assert "-c " in (home/"launched").read_text()
    call("build","--build-dir","other","--cache","none")
    spec["platform"]="unknown"
    save()
    assert "incompatible" in call("toolchain","install",version,stdin="yes\n",ok=False)
    spec["platform"]=platform.system()+"-"+platform.machine()
    spec["source"]="http://untrusted.invalid/archive"
    save()
    assert "untrusted" in call("toolchain","install",version,stdin="yes\n",ok=False)
