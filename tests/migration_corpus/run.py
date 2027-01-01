"""Run isolated CMake baselines or check an external migration adapter."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parent
ENV = dict(os.environ, LC_ALL='C', TZ='UTC', CTEST_PARALLEL_LEVEL='1')
PINS = {
    'cJSON': '1bc1fcccf4dce5e49531591b71102a659eb7d69bf15b637780703aa9f3b26050',
    'tinyxml2': 'dc9681c16037decfceed6310f82d8a2685fa77f5905cd26871312af3fc68405f',
}
# source, cache values, probes (command, stdout, status, stderr)
CASES = {
    'io': ('01-io', {}, [(['greet', 'two words'], 'hello [two words]\n', 0, ''),
                         (['greet'], '', 7, 'missing name\n')]),
    'static': ('02-static', {}, [(['answer'], '42\n', 0, '')]),
    'graph': ('03-graph', {}, [(['app1'], '27\n', 0, ''), (['app2'], '42\n', 0, '')]),
    'default': ('04-options', {}, [(['configured'], 'quiet.\n', 0, '')]),
    'loud': ('04-options', {'LOUD':'ON', 'LABEL':'two words'},
             [(['configured'], 'two words!\n', 0, '')]),
    'mixed': ('05-mixed', {}, [(['mixed'], '45\n', 0, '')]),
    'install': ('06-install', {}, [(['@stage/bin/reader', '@stage/share/demo/data.txt'],
                                    'staged payload\n', 0, ''), (['reader'], '', 2, '')]),
    'reject': ('07-reject', {}, [(['dynamic'], 'dynamic\n', 0, '')]),
    'json': ('cJSON', {'BUILD_SHARED_LIBS':'OFF', 'ENABLE_CJSON_TEST':'ON'},
             [(['@probe'], 'JSON 42\n', 0, '')]),
    'xml': ('tinyxml2', {'BUILD_SHARED_LIBS':'OFF', 'tinyxml2_BUILD_TESTING':'ON'},
            [(['@probe'], 'XML 42\n', 0, '')]),
}


def run(cmd, cwd, check=True):
    p = subprocess.run(cmd, cwd=cwd, env=ENV, capture_output=True, timeout=180,
                       stdin=subprocess.DEVNULL)
    if check and p.returncode:
        raise RuntimeError(f'{cmd} returned {p.returncode}\n' +
                           (p.stdout+p.stderr)[-2500:].decode(errors='replace'))
    return p


def snapshot(folder):
    result = {}
    for path in [folder, *sorted(folder.rglob('*'))]:
        mode = path.lstat().st_mode
        if stat.S_ISLNK(mode):
            data = os.readlink(path)
        elif stat.S_ISREG(mode):
            data = hashlib.sha256(path.read_bytes()).hexdigest()
        elif stat.S_ISDIR(mode):
            data = None
        else:
            raise ValueError(f'unexpected object: {path}')
        result[str(path.relative_to(folder))] = [mode, data]
    return result


def compare(expected, actual):
    if expected != actual:
        keys = sorted(k for k in expected.keys() | actual.keys()
                      if expected.get(k) != actual.get(k))
        raise ValueError(f'differing fields or paths {keys[:20]}: ' +
                         str([(expected.get(k), actual.get(k)) for k in keys[:2]])[:900])


def prepare(project, src):
    if project in PINS:
        archive = ROOT/'upstream'/f'{project}.tar.gz'
        if hashlib.sha256(archive.read_bytes()).hexdigest() != PINS[project]:
            raise ValueError('upstream checksum mismatch')
        with tarfile.open(archive) as package:
            package.extractall(src, filter='data')
    else:
        shutil.copytree(ROOT/'fixtures'/project, src, symlinks=True)


def observe(name, work, adapter=None):
    project, cache, probes = CASES[name]
    src, build, stage = (work/x for x in ['source', 'build', 'stage'])
    prepare(project, src)
    if name == 'reject':
        (src/'.local').write_bytes(b'keep\x00me')
        (src/'empty').mkdir()
        (src/'link').symlink_to('main.c')
        (src/'local-tool').touch(mode=0o755)
    original = snapshot(src)
    tests = []
    if adapter:
        request = dict(case=name, source=str(src), build=str(build), stage=str(stage),
                       cache=cache, configuration='Release')
        (work/'request.json').write_text(json.dumps(request))
        result = run([adapter, work/'request.json'], work, False)
        if name == 'reject':
            compare(original, snapshot(src))
            if build.exists() or stage.exists() or build.is_symlink() or stage.is_symlink():
                raise ValueError('rejection left build or stage output')
            if result.returncode != 42 or not result.stderr.strip():
                raise ValueError(f'expected explicit rejection (42 + diagnostic), got {result.returncode}')
            return None
        if result.returncode:
            raise RuntimeError(f'adapter returned {result.returncode}: {result.stderr[-1000:]!r}')
        tests = json.loads((work/'tests.json').read_text())
    else:
        run(['cmake', '-S', src, '-B', build, '-G', 'Unix Makefiles',
             '-DCMAKE_BUILD_TYPE=Release', *[f'-D{k}={v}' for k,v in cache.items()]], work)
        run(['cmake', '--build', build, '-j', '4'], work)
        run(['ctest', '--output-on-failure', '--output-junit', work/'tests.xml'], build)
        for case in ET.parse(work/'tests.xml').iter('testcase'):
            if case.get('status') != 'run' or any(case.find(x) is not None
                                                  for x in ('failure','error','skipped')):
                raise ValueError(f'test did not pass: {case.attrib}')
            tests.append(case.attrib['name'])
        if (name in ('install','json','xml')) != bool(tests):
            raise ValueError('unexpected test discovery')
        if name == 'install':
            run(['cmake', '--install', build, '--prefix', stage], work)
    if project in PINS:
        compiler, ext, lib = ('cc','c','cjson') if name == 'json' else ('c++','cpp','tinyxml2')
        run([compiler, '-I', src, ROOT/'probes'/f'{project}.{ext}',
             build/f'lib{lib}.a', '-lm', '-o', work/'probe'], work)
    outputs = []
    for args, stdout, status, stderr in probes:
        cmd = [a.replace('@stage', str(stage)).replace('@probe', str(work/'probe')) for a in args]
        cmd[0] = build/cmd[0]
        p = run(cmd, work, False)
        output = dict(argv=args, status=p.returncode, stdout=p.stdout.decode(), stderr=p.stderr.decode())
        compare(dict(argv=args, status=status, stdout=stdout, stderr=stderr), output)
        outputs.append(output)
    installed = snapshot(stage) if name == 'install' else {}
    if installed:
        # Executable bytes can differ by toolchain. Check its mode and actual behavior.
        installed['bin/reader'][1] = '<executable>'
        if (stage/'share/demo/data.txt').read_bytes() != b'staged payload\n':
            raise ValueError('unexpected staged payload')
    return dict(source=project, cache=cache, tests=sorted(tests), probes=outputs, installed=installed)


def main():
    os.umask(0o022)
    parser = argparse.ArgumentParser()
    parser.add_argument('mode', choices=['record','check','compare'])
    parser.add_argument('--adapter', type=Path)
    parser.add_argument('--case', choices=CASES, action='append')
    args = parser.parse_args()
    if bool(args.adapter) != (args.mode == 'compare') or (args.case and args.mode == 'record'):
        parser.error('compare requires --adapter, record requires all cases')
    adapter = args.adapter.resolve(strict=True) if args.adapter else None
    path = ROOT/'baseline.json'
    records = {} if args.mode == 'record' else json.loads(path.read_text())
    failed = 0
    for name in args.case or CASES:
        try:
            with tempfile.TemporaryDirectory(prefix='migration case ') as tmp:
                actual = observe(name, Path(tmp), adapter)
                if args.mode == 'record':
                    records[name] = actual
                elif actual is not None:
                    compare(records[name], actual)
                print('OK', args.mode, name, len(actual['tests']) if actual else 'rollback', flush=True)
        except Exception as e:
            failed += 1
            print('FAIL', name, e, file=sys.stderr)
    if not failed and args.mode == 'record':
        path.write_text(json.dumps(records, indent=2, sort_keys=True)+'\n')
    return int(bool(failed))


if __name__ == '__main__':
    sys.exit(main())
