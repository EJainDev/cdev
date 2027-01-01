#!/usr/bin/env python3
"""Trusted adapter for the actual cdev evaluated/native migration workflow."""

import json
import os
from pathlib import Path
import re
import subprocess
import sys


def main():
    request = json.loads(Path(sys.argv[1]).read_text())
    src, build, stage = (Path(request[key]) for key in ('source', 'build', 'stage'))
    cdev = Path(os.environ['CDEV']).resolve(strict=True)
    native = Path('build/native') / request['configuration']
    config = ['--config', request['configuration'], '--build-dir', str(native)]

    def invoke(*args, check=True):
        result = subprocess.run([cdev, *args], cwd=src, stdin=subprocess.DEVNULL,
                                capture_output=True, text=True)
        if check and result.returncode:
            raise RuntimeError(f'{args}: {result.returncode}\n{result.stdout}\n{result.stderr}')
        return result

    if request['case'] == 'reject':
        result = invoke('migrate', '--literal', check=False)
        print(result.stderr, file=sys.stderr)
        diagnostic = 'execute_process(COMMAND): Unsupported CMake command or arguments'
        return 42 if result.returncode == 1 and diagnostic in result.stderr else 1

    cache = dict(request['cache'])
    # CMake 4 removed compatibility with the minimum version declared in
    # cJSON 1.7.18. Explicitly opt into the documented compatibility floor.
    if request['case'] == 'json':
        version = subprocess.check_output(['cmake', '--version'], text=True)
        if re.match(r'cmake version [4-9]\.', version):
            cache['CMAKE_POLICY_VERSION_MINIMUM'] = '3.5'

    invoke('migrate', '--trust-cmake', '--snapshot', '--config', request['configuration'],
           *[f'-D{k}={v}' for k, v in cache.items()])
    invoke('build', *config, '--jobs', '1')
    found = invoke('test', *config, '--list').stdout.splitlines()
    passing = []
    if found:
        result = invoke('test', *config, '--jobs', '1').stdout
        passing = [m.group(1) for line in result.splitlines()
                   if (m := re.fullmatch(r'(.+) passed 0', line))]
        if sorted(found) != sorted(passing):
            raise RuntimeError(f'Test discovery and passing results differ: {found!r}, {passing!r}')
    Path('tests.json').write_text(json.dumps(passing))

    # Native builds are deliberately source-contained. Expose the actual
    # artifacts at the contract paths, without relocating the shared libraries.
    build.mkdir()
    for folder in ('bin', 'lib'):
        directory = src / native / folder
        if directory.exists():
            for path in directory.iterdir():
                (build / path.name).symlink_to(path)
    if request['case'] == 'install':
        invoke('install', *config, '--prefix', str(stage))
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except Exception as exc:
        print(exc, file=sys.stderr)
        sys.exit(1)
