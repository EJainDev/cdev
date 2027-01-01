from release_cases import runtime_layout, static_link, strict_manifest, discovery_limits
from c_languages import c_providers, c_languages, mixed_languages, c_migration
from interop import adapters, system_providers
from audit import audit
from registries import locking, registries, migration_rollback
from executors import executors, toolchains
import json
import os
from pathlib import Path
import shutil

from migration_matrix import migration_matrix
from migration import migration, module_migration, evaluated_migration, snapshot_migration, evaluated_test_properties
from quality import quality

manifest = Path('cdev.toml')
out = Path('build/native/Release')


def native_build(call,reject,cm,tmp):
    tools = tmp/'tools'
    tools.mkdir()
    for exe in ('ninja','as','ld','ar','rm'):
        (tools/exe).symlink_to(shutil.which(exe))
    os.environ.update(PATH=str(tools),CXX=shutil.which('g++') or '/usr/bin/g++')
    assert not shutil.which('cmake') and not shutil.which('python3')
    call('init','--native','--cpp','20')
    call('validate')
    original = manifest.read_bytes()
    # Exercise a full block, a partial tail and an escape across the boundary.
    escaped = original.replace(b'"0.1.0"', br'"\u0030.1.0"')
    pad = 16383 - escaped.index(br'\u0030')
    manifest.write_bytes(b'#' * (pad - 1) + b'\n' + escaped)
    call('validate')
    manifest.write_bytes(original + b'\n' + b'#' * (16383 - len(original)))
    call('validate')
    for bad in (br'"\q"', br'"\u0000"', b'"unfinished'):
        manifest.write_bytes(original.replace(b'"0.1.0"', bad))
        reject('validate')
    manifest.write_bytes(original)
    legacy = Path('cpp-init.toml')
    legacy.write_bytes(manifest.read_bytes())
    assert 'conflicting files' in reject('validate')
    legacy.unlink()
    manifest.rename(legacy)
    call('validate')
    assert 'already exists' in reject('migrate')
    assert 'already exists' in reject('init', '--native')
    legacy.rename(manifest)
    for lock in ('cpp-init.lock', 'cdev.lock'):
        Path(lock).touch()
    assert 'conflicting files' in reject('validate')
    for lock in ('cpp-init.lock', 'cdev.lock'):
        Path(lock).unlink()
    original = manifest.read_text()
    manifest.write_text(original+'\n[targets.demo]\nsources=["src/*.cpp","src/main.cpp"]\n')
    assert 'duplicate source' in call('validate',ok=False)
    manifest.write_text(original)
    # Exercise source-content detection without requiring a module scanner.
    (tools/'ccache').symlink_to(tools/'ar')
    main = Path('src/main.cpp')
    body = main.read_text()
    main.write_text('// important module names\n'+body)
    call('configure','--cache','ccache','--build-dir','check-scan')
    for declaration in ('import math;', 'int x; export\tmodule math;'):
        main.write_text(' ' * 2 + declaration + '\n' + body)
        assert 'modules require' in call('configure','--build-dir','check-scan',ok=False)
    main.write_text(body)
    reject('run')
    assert 'unsafe path' in call('build','--build-dir','.git/objects',ok=False)
    assert not Path('.git').exists()
    call('build')
    call('test')
    manifest.chmod(0o640)
    original=manifest.read_text()
    manifest.write_text(original+'\n[dependencies.dep]\ncmake="dep"\nversion="0.1.0"\n')
    call('version','--minor')
    assert manifest.read_text().endswith('version="0.1.0"\n')
    assert manifest.stat().st_mode & 0o777 == 0o640
    manifest.write_text(original.replace("0.1.0","0.1.18446744073709551615"))
    assert "overflow" in call("version","--patch",ok=False)
    for suffix in ('\0ignored','\n[targets.demo]\nconfig=23','\n[tests.bad]\ncommand="true"\nenv={A=["a"]}'):
        manifest.write_text(original+suffix)
        call("validate",ok=False)
    manifest.write_text(original)
    call('version','--minor')
    assert call('version').strip()=='0.2.0'
    Path('src/main.cpp').write_text('#include "api.hpp"\nint main(){return value()!=42;}')
    lib = Path('child lib')
    lib.mkdir()
    (lib/manifest).write_text("""[project]
name="lib"
standard=20
[targets.api]
type="header-only"
interface_includes=["."]
interface_definitions=["BASE=40"]
[targets.math]
type="static"
sources=["calc.cpp"]
public_links=["api"]
""")
    header = lib/'api.hpp'
    header.write_text('int value();\n')
    (lib/'calc.cpp').write_text('#include "api.hpp"\nint value(){return BASE+2;}')
    manifest.write_text(manifest.read_text().replace('[project]','[project]\nmembers=["child lib"]')+
                        '\n[targets.demo]\nlinks=["math"]\nexclude=["bad.cpp"]\n')
    Path('src/bad.cpp').write_text('invalid')
    call('build','--jobs',os.getenv("CDEV_TEST_JOBS", "2"))
    call('run')
    exe = out/'bin/demo'
    stamp = exe.stat().st_mtime_ns
    call('build')
    assert stamp==exe.stat().st_mtime_ns
    header.write_text('int value(); // changed')
    call('build')
    assert stamp<exe.stat().st_mtime_ns
    assert len(json.loads((out/'compile_commands.json').read_text()))==2
    call('build','--config','Debug')
    call('clean','--config','Debug')
    assert exe.exists() and not Path('build/native/Debug/bin/demo').exists()
    manifest.write_text(manifest.read_text()+'depends=["demo"]\n')
    assert 'cycle' in reject('build')


def native_modules(call,reject,cm,tmp):
    manifest.write_text("""[project]
name="demo"
standard=23
[targets.lib]
type="static"
sources=["math.cppm"]
[targets.demo]
sources=["main.cpp"]
links=["lib"]
""")
    module = Path('math.cppm')
    module.write_text('export module math;\nexport int calc(){return 42;}\n')
    src = Path('main.cpp')
    src.write_text('import math;\nint main(){return calc()!=42;}\n')
    gcc = os.getenv('CPP_INIT_CXX') or shutil.which('g++-16') or 'g++'
    for compiler,backend in ((gcc,"ninja"),(gcc,"make"),(shutil.which("clang++-21") or "clang++","make"),(shutil.which("clang++-21") or "clang++","ninja")):
        dest = Path("build")/(Path(compiler).name+backend)
        opts = ['--build-dir',dest]
        call("build",*opts,"--executor",backend,"--compiler",compiler,'--jobs',os.getenv("CDEV_TEST_JOBS", "2"))
        call('run',*opts)
        exe = dest/'bin/demo'
        stamp = exe.stat().st_mtime_ns
        call('build',*opts)
        assert exe.stat().st_mtime_ns==stamp
        module.write_text(module.read_text()+'// edit\n')
        call('build',*opts)
        assert exe.stat().st_mtime_ns>stamp
    src.write_text('import std;\nimport math;\nint main(){std::cout<<calc();}\n')
    call('build','--compiler',gcc)
    assert call('run')=='42'
    assert 'import std' in call('build',"--build-dir","build/clang-std","--compiler",compiler,ok=False)
    pristine=manifest.read_text()
    src.write_text("import math;\nint main(){return calc()!=42;}\n")
    manifest.write_text(pristine.replace('links=["lib"]',''))
    assert 'must link module provider' in call('build',ok=False)
    manifest.write_text(pristine.replace('["math.cppm"]','["math.cppm","other.cppm"]'))
    other=Path('other.cppm')
    other.write_text('export module math;\n')
    assert 'duplicate module' in call('build',ok=False)
    module.write_text('export module math;\nimport other;\n')
    other.write_text('export module other;\nimport math;\n')
    assert 'module cycle' in call('build',ok=False)
    module.write_text('export module math;\nexport int calc(){return 42;}\n')
    manifest.write_text(pristine)
    src.write_text('import absent;\n')
    assert 'missing module provider' in call('build','--compiler',gcc,ok=False)


def native_exports(call,reject,cm,tmp):
    import subprocess
    import tarfile
    call('init','--native','--lib','--cpp','20')
    call('build')
    prefix = tmp/'install prefix'
    call('install','--prefix',prefix)
    call('install','--prefix',prefix)
    call('package')
    with tarfile.open(out/'demo-0.1.0-Linux.tar.gz') as tar:
        assert 'demo-0.1.0-Linux/lib/libdemo.a' in tar.getnames()
    original = manifest.read_text()
    manifest.write_text(original.replace('headers = ["include"]','headers = ["."]'))
    Path("extra.tpp").write_text("// public")
    call("package")
    with tarfile.open(out/'demo-0.1.0-Linux.tar.gz') as tar:
        assert 'demo-0.1.0-Linux/include/extra.tpp' in tar.getnames()
        assert not any('/include/build/' in name for name in tar.getnames())
    manifest.write_text(original)
    consumer = tmp/'consumer'
    consumer.mkdir()
    code = '#include <api.hpp>\nint main(){return answer()!=42;}'
    (consumer/'main.cpp').write_text(code)
    for provider,target in [('native','lib'),('pkg_config','lib'),('cmake','demo::demo')]:
        alias = 'demo' if provider=='native' else target
        (consumer/manifest).write_text(f'''[project]
name="client"
standard=20
[dependencies.api]
{provider}="demo"
prefix="{prefix}"
version="0.1.0"
targets=["{alias}"]
[targets.client]
links=["{alias}"]
sources=["main.cpp"]
''')
        if provider=='native':
            assert 'mismatch' in call('build','--config','Debug',cwd=consumer,ok=False)
        call('sync','--build-dir',provider,cwd=consumer)
        call('build','--locked','--build-dir',provider,cwd=consumer)
        if provider=='pkg_config':
            pc=prefix/'lib/pkgconfig/demo.pc'
            old=pc.read_bytes()
            pc.write_bytes(old+b'\n# changed metadata\n')
            assert 'identity' in call('sync','--locked','--build-dir',provider,cwd=consumer,ok=False)
            pc.write_bytes(old)
        call('run','--build-dir',provider,cwd=consumer)
    (consumer/cm).write_text('''cmake_minimum_required(VERSION 3.25)
project(client LANGUAGES CXX)
find_package(demo 0.1.0 EXACT CONFIG REQUIRED)
add_executable(client main.cpp)
target_link_libraries(client PRIVATE demo::demo)
''')
    def run(*args):
        subprocess.run(args,cwd=consumer,check=True)
    run('cmake','-S','.','-B','legacy','-DCMAKE_PREFIX_PATH='+str(prefix))
    run('cmake','--build','legacy')
    run('legacy/client')
    blocked = tmp / 'partly writable'
    library = blocked / 'lib'
    library.mkdir(parents=True)
    (blocked / 'keep').write_text('original')
    library.chmod(0o555)
    try:
        if not os.access(library, os.W_OK):
            call('install', '--prefix', blocked, ok=False)
            assert not (blocked / 'include').exists()
            assert list(library.iterdir()) == []
            assert (blocked / 'keep').read_text() == 'original'
    finally:
        library.chmod(0o755)
    (prefix/'include/api.hpp').write_text('keep')
    call('install','--prefix',prefix,ok=False)
    assert (prefix/'include/api.hpp').read_text()=='keep'


def native_git(call,reject,cm,tmp):
    import subprocess
    repo = tmp/'local remote'
    repo.mkdir()
    def git(*args):
        return subprocess.check_output(['git','-C',repo,*args],text=True).strip()
    git('init','-q')
    (repo/'api.cpp').write_text('int calc(){return 42;}')
    (repo/cm).write_text('''cmake_minimum_required(VERSION 3.25)
project(api LANGUAGES CXX)
add_library(real STATIC api.cpp)
add_library(api::math ALIAS real)
''')
    git('add','.')
    git('-c','user.name=Test','-c','user.email=test@localhost','commit','-qm','baseline')
    Path('main.cpp').write_text('int calc(); int main(){return calc()!=42;}')
    manifest.write_text(f'''[project]
name="client"
standard=20
[dependencies.api]
git="{os.path.relpath(repo)}"
ref="{git('rev-parse','HEAD')}"
targets=["api::math"]
[targets.client]
sources=["main.cpp"]
links=["api::math"]
''')
    assert "build first" in call("lint",ok=False)
    assert not list(Path(".cdev-cpp/cache").rglob("libreal.a"))
    call('build')
    call('run')
    archive = next(Path('.cdev-cpp/cache').rglob('libreal.a'))
    stamp = archive.stat().st_mtime_ns
    call('build')
    assert stamp==archive.stat().st_mtime_ns
    archive.write_bytes(b'corrupt')
    assert 'cache artifact mismatch' in call('build',ok=False)
    (repo/manifest).write_text("""[project]
name="api"
standard=20
[targets.math]
type="static"
sources=["api.cpp"]
""")
    git('add','.')
    git('-c','user.name=Test','-c','user.email=test@localhost','commit','-qm','native')
    manifest.write_text(manifest.read_text().replace(git('rev-parse','HEAD~1'),git('rev-parse','HEAD')))
    call('build')
    call('run')
    assert len(list(Path('.cdev-cpp/cache').glob('*/usage.json')))==2
    manifest.write_text(manifest.read_text().replace(git('rev-parse','HEAD'),'HEAD'))
    call('sync')
    lock=Path('cdev.lock')
    before=lock.read_bytes()
    (repo/'api.cpp').write_text('int calc(){return 39;}')
    git('add','.')
    git('-c','user.name=Test','-c','user.email=test@localhost','commit','-qm','move HEAD')
    call('sync','--locked')
    call('build','--locked')
    call('run')
    assert lock.read_bytes()==before
    moved=repo.rename(tmp/'offline')
    malformed = json.loads(before)
    resolution, = malformed["resolutions"].values()
    dependency, = resolution["dependencies"].values()
    dependency["revision"] = "a" * 41
    lock.write_text(json.dumps(malformed))
    trace = tmp / 'git-trace'
    error = call('sync', '--offline', ok=False, env=dict(os.environ, GIT_TRACE=str(trace)))
    assert not trace.exists(), 'offline replay invoked Git'
    assert 'missing locked Git revision' in error, error
    lock.write_bytes(before)
    call('build','--locked')
    call('run')
    moved.rename(repo)
    call('update','api')
    assert git('rev-parse','HEAD') in lock.read_text()
    call('build','--locked')
    call('run',ok=False)


def native_generated(call,reject,cm,tmp):
    manifest.write_text('''[project]
name="demo"
standard=20
[generate.code]
command=["cp","{source}/template.txt","{output}"]
inputs=["template.txt"]
output="code.cpp"
[targets.calc]
type="shared"
sources=["@gen/code.cpp"]
[targets.demo]
sources=["main.cpp"]
links=["calc"]
[targets.demo.config.Debug]
definitions=["DEBUGGING"]
''')
    Path('main.cpp').write_text('int value(); int main(){return value()!=42;}')
    src = Path('template.txt')
    src.write_text('int value(){return 42;}')
    call('build','--jobs',os.getenv("CDEV_TEST_JOBS", "2"))
    call('run')
    call('configure','--config','Debug')
    assert '-DDEBUGGING' in Path('build/native/Debug/compile_commands.json').read_text()
    src.write_text('int value(){return 41;}')
    call('build')
    call('run',ok=False)
    src.write_text('syntax error')
    call('build',ok=False)
    original = manifest.read_text()
    for edit in ('[project]\n','unknown = 2\n','options = [1]\n'):
        manifest.write_text(original+edit)
        reject('validate')
    manifest.write_text(original)
    Path('build/redirect').symlink_to(tmp)
    reject('build','--build-dir','build/redirect')


def native_tests(call,reject,cm,tmp):
    import subprocess
    suite = Path(os.environ['CLI']).with_name('cli_tests')
    assert suite.exists()
    (tmp/'demo'/'sub').mkdir()
    manifest.write_text(f'''[project]
name="demo"
standard=20
[dependencies.GTest]
cmake="GTest"
targets=["GTest::gtest_main"]
[targets.example]
sources=["test.cpp"]
links=["GTest::gtest_main"]
[tests.g]
target="example"
discover="gtest"
[tests.a]
command="{suite}"
discover="annotest"
[tests.env]
command="sh"
args=["-c",'test "$VALUE" = hello && test -f ../cdev.toml']
cwd="sub"
env={{VALUE="hello"}}
labels=["quick"]
[tests.slow]
command="sleep"
args=["5"]
timeout=1
[tests.error]
command="sh"
args=["-c","exit 17"]
''')
    Path('test.cpp').write_text('#include <gtest/gtest.h>\nTEST(Arithmetic, Add){ EXPECT_EQ(2,1+1); }\n')
    call('build')
    original=manifest.read_text()
    manifest.write_text(original+'\n[tests.invalid]\ncommand="sh"\nargs=["-c","echo {}"]\ndiscover="annotest"\n')
    assert "invalid AnnoTest" in call("test","--list",ok=False)
    manifest.write_text(original)
    listing = call('test','--list')
    assert 'a.Cli.increments' in listing and 'g.Arithmetic.Add' in listing
    bare = original.replace('discover="annotest"','discover="annotest"\nprefix=""').replace('discover="gtest"','discover="gtest"\nprefix="case:"')
    manifest.write_text(bare)
    names = call('test','--list').splitlines()
    assert 'Cli.increments' in names and 'case:Arithmetic.Add' in names
    manifest.write_text(bare+'\n[tests."Cli.increments"]\ncommand="true"\n')
    assert 'duplicate test' in call('test','--list',ok=False)
    manifest.write_text(original)
    passed = call('test','--filter','increments|Arithmetic|env','--jobs',os.getenv("CDEV_TEST_JOBS", "2"))
    assert passed.count(' passed 0')==3
    assert call('test','--list','--label','quick').strip()=='env'
    assert call('test','--list','--filter','^(env|slow|error)$','--exclude','^e').strip()=='slow'
    assert call('test','--filter','^(env|slow)$','--jobs',os.getenv("CDEV_TEST_JOBS", "2"),ok=False).count('env passed 0')==1
    assert 'timeout' in call('test','--filter','slow',ok=False)
    assert subprocess.run([os.environ['CLI'],'test','--filter','^error$']).returncode==17
    cm.write_text('''cmake_minimum_required(VERSION 3.25)
project(legacy NONE)
enable_testing()
add_test(NAME old COMMAND "${CMAKE_COMMAND}" -E true)
''')
    subprocess.run(['cmake','-S','.','-B','old'],check=True)
    assert 'old passed' in call('test','--import-ctest','old','--filter','^old$')
    assert '100% tests passed' in call('test','--ctest','old')




def module_exports(call, reject, cm, tmp):
    import subprocess
    import tarfile
    prefix = tmp / 'moved sdk'
    Path('api dir').mkdir()
    Path('api dir/leaf.cppm').write_text('export module leaf;\nexport int value(){return VALUE;}\n')
    Path('api dir/top.cppm').write_text('export module top;\nexport import leaf;\n')
    Path('helper.cmake').write_text('include("${CMAKE_CURRENT_LIST_DIR}/support.cmake")\n')
    Path('support.cmake').write_text('function(register_check)\nadd_test(NAME exact.id COMMAND app)\nendfunction()\n')
    doc = '''[project]
name="SDK"
standard=26
version="1.2.3"
[install]
cmake_namespace="custom"
cmake_files=["helper.cmake","support.cmake"]
cmake_includes=["helper.cmake"]
[targets.leaf]
type="static"
public_modules=["api dir/leaf.cppm"]
public_includes=["api dir"]
public_definitions=["VALUE=42"]
[targets.top]
type="static"
cmake_name="api"
public_modules=["api dir/top.cppm"]
public_links=["leaf"]
public_link_libraries=["m"]
'''
    manifest.write_text(doc)
    call('build')
    call('install','--prefix',tmp/'stage')
    call('package')
    archive = out/'SDK-1.2.3-Linux.tar.gz'
    before = archive.read_bytes()
    Path('api dir/top.cppm').write_text('int ordinary;\n')
    assert 'expected module interface' in call('build',ok=False)
    Path('api dir/top.cppm').write_text('export module top;\nexport import leaf;\n')
    for old,new in [('api dir/top.cppm','../escape'), ('custom','bad;name'),
                    ('"api"','"leaf"'), ('support.cmake','../bad.cmake')]:
        manifest.write_text(doc.replace(old,new))
        call('package',ok=False)
        assert archive.read_bytes() == before
    manifest.write_text(doc)
    with tarfile.open(archive) as tar:
        assert not any(n.endswith(('.gcm','.pcm')) for n in tar.getnames())
        tar.extractall(tmp, filter='data')
    (tmp/'SDK-1.2.3-Linux').rename(prefix)
    assert (prefix/'include/leaf.cppm').is_file()
    shutil.rmtree('build')
    shutil.rmtree('api dir')
    cm.write_text('''cmake_minimum_required(VERSION 4.4)
project(client LANGUAGES CXX)
enable_testing()
find_package(SDK 1.2.3 EXACT CONFIG REQUIRED)
find_package(SDK CONFIG REQUIRED)
add_executable(app main.cpp)
target_link_libraries(app PRIVATE custom::api)
register_check()
''')
    Path('main.cpp').write_text('import top;\nint main(){return value()!=42;}\n')
    original = cm.read_text()
    cm.write_text(original.replace('enable_testing()', 'add_library(custom::api INTERFACE IMPORTED)'))
    conflict = subprocess.run(['cmake','-S','.','-B','conflict','-G','Ninja',
                               f'-DCMAKE_PREFIX_PATH={prefix}'],capture_output=True,text=True)
    assert conflict.returncode and 'Conflicting target custom::api' in conflict.stderr
    cm.write_text(original)
    for args in [('cmake','-S','.','-B','cb','-G','Ninja',f'-DCMAKE_PREFIX_PATH={prefix}'),
                 ('cmake','--build','cb'),('ctest','--test-dir','cb','--no-tests=error')]:
        subprocess.run(args, check=True)
    import json
    listing = subprocess.check_output(['ctest','--test-dir','cb','--show-only=json-v1'])
    assert [t['name'] for t in json.loads(listing)['tests']] == ['exact.id']
    manifest.write_text(f'''[project]
name="use"
standard=26
[targets.client]
sources=["main.cpp"]
links=["top"]
[dependencies.sdk]
native="SDK"
prefix="{prefix}"
targets=["top"]
version="1.2.3"
''')
    call('sync')
    Path('toolchains').mkdir()
    Path('toolchains/different.toml').write_text(f'compiler="{os.getenv("CPP_INIT_CXX", "g++-16")}"\nflags=["-DOTHER=1"]\n')
    locked = Path('cdev.lock').read_bytes()
    assert 'configuration mismatch' in call('sync','--profile','different',ok=False)
    assert 'configuration mismatch' in call('sync','--config','Debug',ok=False)
    assert 'modules require' in call('build','--cache','ccache',ok=False)
    assert Path('cdev.lock').read_bytes() == locked
    for executor in ['ninja','make']:
        call('build','--executor',executor,'--locked','--cache','none','--jobs',os.getenv("CDEV_TEST_JOBS", "2"))
        subprocess.run([out/'bin/client'],check=True)
        assert not list(out.glob('**/libtop.a'))
        shutil.rmtree(out)
    leaf = next(prefix.rglob('leaf.cppm'))
    lock = Path('cdev.lock').read_bytes()
    leaf.write_text('// changed')
    call('build','--locked',ok=False)
    assert Path('cdev.lock').read_bytes() == lock
    leaf.unlink()
    call('sync',ok=False)

    # A fresh Git probe must expose the reachable public file sets only.
    repo = Path('module repo')
    repo.mkdir()
    (repo/'CMakeLists.txt').write_text('''cmake_minimum_required(VERSION 4.4)
project(pkg LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 26)
add_library(api STATIC)
target_sources(api PUBLIC FILE_SET modules TYPE CXX_MODULES FILES top.cppm)
add_library(unused STATIC)
target_sources(unused PUBLIC FILE_SET modules TYPE CXX_MODULES FILES unused.cppm)
''')
    (repo/'top.cppm').write_text('export module top;\nexport int value(){return 42;}\n')
    (repo/'unused.cppm').write_text('export module top;\n')
    def git(*args):
        return subprocess.check_output(['git','-C',repo,*args],text=True).strip()
    git('init','-q')
    git('add','.')
    git('-c','user.name=Test','-c','user.email=test@localhost','commit','-qm','module')
    manifest.write_text(f'''[project]
name="probe"
standard=26
[targets.client]
sources=["main.cpp"]
links=["api"]
[dependencies.pkg]
git="{repo}"
ref="{git('rev-parse','HEAD')}"
targets=["api"]
''')
    call('sync')
    call('build','--locked')
    subprocess.run([out/'bin/client'],check=True)
