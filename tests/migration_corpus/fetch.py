"""Recreate the two pinned Git exports used for the original baselines."""
import hashlib
from pathlib import Path
import subprocess
import tempfile

from run import PINS, ROOT

RELEASES = {
    'cJSON': ('DaveGamble', 'v1.7.18', 'acc76239bee01d8e9c858ae2cab296704e52d916'),
    'tinyxml2': ('leethomason', '10.0.0', '321ea883b7190d4e85cae5512a12e5eaa8f8731f'),
}


def fetch(name, owner, tag, revision):
    dest = ROOT / 'upstream' / f'{name}.tar.gz'
    dest.parent.mkdir(exist_ok=True)
    if dest.exists():
        if hashlib.sha256(dest.read_bytes()).hexdigest() != PINS[name]:
            raise ValueError(f'Unexpected existing file {dest}')
        return
    with tempfile.TemporaryDirectory(dir=dest.parent) as temp:
        repo = Path(temp) / 'source'
        url = f'https://github.com/{owner}/{name}.git'
        subprocess.run(['git', 'clone', '--depth', '1', '--no-checkout',
                        '--branch', tag, url, repo], check=True)
        head = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=repo, text=True)
        if head.strip() != revision:
            raise ValueError(f'Unexpected commit for {name} {tag}')
        data = subprocess.check_output(['git', 'archive', '--format=tar.gz', revision], cwd=repo)
        if hashlib.sha256(data).hexdigest() != PINS[name]:
            raise ValueError(f'Git export mismatch for {name}. Check Git version and archive settings.')
        with dest.open('xb') as out:
            out.write(data)


if __name__ == '__main__':
    for project, release in RELEASES.items():
        fetch(project, *release)
