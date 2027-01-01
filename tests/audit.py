"""Offline workspace audit using provider fixtures and a real C++ build."""
import json
import os
from pathlib import Path

from provider_fixture import export
from registries import add, doc, entry, lock, preserved, setup


def audit(call, reject, cm, tmp):
    events = setup(call, tmp)
    prefix = tmp / 'installed packages'
    export(prefix, 'Beta', '1.2')
    header = prefix / 'include/AuditCore'
    header.write_text('#define EXPECTED 42\n')
    child = Path('child project')
    child.mkdir()
    member = child / doc
    manifest = '''[project]
name="child"
standard=20
[targets.helper]
type="header-only"
interface_links=["Alpha::Lib"]
[dependencies.alpha]
package="Alpha"
version="1.2"
targets=["Alpha::Lib"]
vcpkg="port-alpha"
conan="recipe-alpha"
features=["fast"]
conan_options=["fast=True"]
'''
    root = doc.read_text().replace('[project]', '[project]\nmembers=["child project"]')
    doc.write_text(root + 'provider="conan"\n[targets.demo]\nlinks=["helper"]\n')
    member.write_text(manifest + '[packages]\nprovider="vcpkg"\n')
    assert 'workspace root' in preserved(call, 'sync')
    member.write_text(manifest.replace('["fast=True"]', '["fast=True","fast=False"]'))
    assert 'conflicting' in preserved(call, 'sync')
    member.write_text(manifest)
    assert not events.read_text()
    call(*add('beta'), '--prefix', prefix)
    assert events.read_text().split() == ['conan']
    first = entry()
    assert first['dependencies']['Beta::Lib']['source'] == 'installed'
    assert first['dependencies']['Alpha::Lib']['source'] == 'conan'
    cache = Path('.cdev-cpp/packages')
    recipe, = cache.rglob('conanfile.txt')
    assert 'recipe-alpha/*:fast=True' in recipe.read_text()
    assert 'recipe-beta' not in recipe.read_text()
    conflict = add('gamma')
    conflict[conflict.index('--conan') + 1] = 'recipe-alpha'
    assert 'conflicting requirements' in preserved(call, *conflict)
    assert events.read_text().split() == ['conan']
    Path('src/main.cpp').write_text(
        '#include <Alpha.hpp>\n#include <Beta.hpp>\n#include <AuditCore>\n'
        'int main(){return ANSWER!=EXPECTED;}\n')
    call('build', '--locked')
    call('run')

    # A forced refresh replaces an existing cache entry at the same path.
    failure = dict(os.environ, FAULT='exit')
    preserved(call, 'update', env=failure)
    assert recipe.exists()
    call('sync', '--locked')
    assert events.read_text().split() == ['conan'] * 2
    migrate = ('sync', '--provider', 'vcpkg')
    preserved(call, *migrate, stdin='yes\n', env=failure)
    assert member.read_text() == manifest
    call('sync', '--locked')
    call(*migrate, stdin='yes\n')
    assert events.read_text().split() == ['conan'] * 2 + ['vcpkg'] * 2
    assert member.read_text() == manifest
    assert entry()['dependencies']['Beta::Lib']['source'] == 'installed'
    assert entry()['dependencies']['Alpha::Lib']['source'] == 'vcpkg'
    ports, = (p for p in cache.rglob('vcpkg.json') if p.with_name('receipt').is_file())
    assert json.loads(ports.read_text())['dependencies'] == [
        {'name': 'port-alpha', 'features': ['fast']}]
    call('build', '--locked')
    call('run')
    release = entry()
    call('sync', '--config', 'Debug')
    profiles = json.loads(lock.read_text())['resolutions']
    assert len(profiles) == 2 and release in profiles.values()
    before = lock.read_bytes()
    call('build', '--locked', '--config', 'Debug')
    call('run', '--config', 'Debug')
    call('sync', '--locked')
    assert lock.read_bytes() == before
    assert events.read_text().split() == ['conan'] * 2 + ['vcpkg'] * 3
    header.write_text('#define EXPECTED 0\n')
    assert 'identity' in preserved(call, 'sync', '--locked')
