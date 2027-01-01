#!/usr/bin/env python3
"""Offline provider protocol fixture. CMake, compiler and linker remain real."""
from pathlib import Path
import json
import os
import sys


def export(base, name, version):
    inc = base / 'include'
    inc.mkdir(parents=True, exist_ok=True)
    (inc / (name + '.hpp')).write_text('#define ANSWER 42\n')
    cfg = base / (name + 'Config')
    cfg.with_suffix('.cmake').write_text(f'''add_library({name}::Lib INTERFACE IMPORTED)
set_target_properties({name}::Lib PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "{inc}")
''')
    (base / (name + 'ConfigVersion.cmake')).write_text(f'''set(PACKAGE_VERSION "{version}")
if(PACKAGE_FIND_VERSION VERSION_EQUAL PACKAGE_VERSION)
 set(PACKAGE_VERSION_EXACT TRUE)
 set(PACKAGE_VERSION_COMPATIBLE TRUE)
endif()
''')


def main():
    args = sys.argv[1:]
    tool = Path(sys.argv[0]).name
    if args == ['version']:
        print('vcpkg package management program version 2026-01-01')
        return
    if args == ['--version']:
        print('Conan version 2.12.0')
        return
    assert args[0] == 'install'
    with open(os.environ['EVENTS'], 'a') as f:
        print(tool, file=f)
    mode = os.getenv('FAULT')
    if mode == 'exit':
        sys.exit(7)

    def flag(key):
        return next(a.split('=', 1)[1] for a in args if a.startswith(key+'='))

    if tool == 'vcpkg':
        root = Path(flag('--x-install-root'))
        directory = Path(flag('--x-manifest-root'))
        manifest = json.loads((directory / 'vcpkg.json').read_text())
        assert manifest['builtin-baseline'] == 'a'*40
        triplet = flag('--triplet')
        assert (Path(flag('--overlay-triplets')) / (triplet+'.cmake')).exists()
        assert 'CMAKE_CXX_COMPILER' in (directory / 'compiler.cmake').read_text()
        versions = {x['name']:x['version'] for x in manifest['overrides']}
        def record(name, ver, feature=''):
            return (f'Package: {name}\nVersion: {ver}\nArchitecture: {triplet}\n'
                    + (f'Feature: {feature}\n' if feature else '')
                    + ('Depends: transit\n' if name != 'transit' else '')
                    + 'Status: install ok installed\nAbi: abc\n\n')
        status = '' if mode == 'edge' else record('transit','3')
        for dep in manifest['dependencies']:
            port = dep['name']
            version = '0' if mode == 'version' else versions[port]
            status += record(port, version)
            if mode != 'feature':
                for feat in dep['features']:
                    status += record(port, version, feat)
            export(root / triplet, port.removeprefix('port-').title(), version)
            if mode == "multiple":
                with (root/triplet/"AlphaConfig.cmake").open("a") as config:
                    config.write("add_library(Alpha::Extra INTERFACE IMPORTED)\n")
        (root/'vcpkg').mkdir()
        (root/'vcpkg/status').write_text(status)
    else:
        assert tool == 'conan'
        base = Path(flag('--output-folder'))
        assert base == Path(args[1])
        text = (base/'conanfile.txt').read_text()
        assert 'CMakeDeps' in text and '-pr:h' in args
        assert 'compiler=' in Path(args[args.index('-pr:h')+1]).read_text()
        nodes = {'0':{'dependencies':{}}, '1':{'ref':'other/1#hash','package_id':'transitive','prev':'binary'}}
        refs = [] if mode == "pin" else ["other/1#hash"]
        for i, ref in enumerate(text.split('[options]')[0].splitlines()[1:], 2):
            if not ref:
                continue
            name, version = ref.split('/')
            refs.append(ref+'#revision')
            opts = dict(line.split(':')[1].split('=') for line in text.splitlines()
                        if line.startswith(name+'/*:'))
            nodes[str(i)] = {'ref':refs[-1], 'package_id':'identifier', 'prev':'binary',
                             'options':opts, 'dependencies':{'1':{'ref':'other/1'}}}
            nodes['0']['dependencies'][str(i)] = {'ref':ref}
            if mode != 'target':
                export(base, name.removeprefix('recipe-').title(), version)
        if mode == 'edge':
            nodes['2']['dependencies']['1']['ref']='wrong/1'
        if mode == 'binary':
            del nodes['1']['prev']
        lock = {'requires':refs}
        if flag('--lockfile'):
            assert json.loads(Path(flag('--lockfile')).read_text()) == lock
        Path(flag('--lockfile-out')).write_text(json.dumps(lock))
        print(json.dumps({'graph':{'nodes':nodes}}))


if __name__ == '__main__':
    main()
