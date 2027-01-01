"""Offline dependency resolution and migration regression tests."""
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import tarfile

from provider_fixture import export

doc = Path('cdev.toml')
lock = Path('cdev.lock')


def setup(call, tmp):
    call('init', '--native', '--cpp', '20')
    doc.write_text(doc.read_text() + '\n# keep this comment\n[packages]\nbaseline="'+'a'*40+'"\n')
    tools = tmp/'tools'
    tools.mkdir()
    for tool in ['vcpkg','conan']:
        path = tools/tool
        shutil.copyfile(Path(__file__).with_name('provider_fixture.py'),path)
        path.chmod(0o755)
    events = tmp/'events'
    events.touch()
    os.environ.update(PATH=str(tools)+os.pathsep+os.environ['PATH'], EVENTS=str(events),
                      CDEV_HOME=str(tmp/'managed'))
    return events


def add(key='alpha', version='1.2'):
    return ['add', key, '--package',key.title(),'--version',version,'--target','demo',
            '--link',key.title()+'::Lib','--vcpkg','port-'+key,'--conan','recipe-'+key]


def entry():
    return next(iter(json.loads(lock.read_text())['resolutions'].values()))


def preserved(call, *args, **kwargs):
    before = doc.read_bytes(), lock.read_bytes() if lock.exists() else None
    result = call(*args, ok=False, **kwargs)
    assert before == (doc.read_bytes(), lock.read_bytes() if lock.exists() else None)
    return result


def locking(call, reject, cm, tmp):
    events = setup(call, tmp)
    preserved(call,'sync','--locked')
    call('sync')
    call('sync','--locked')
    prefix = tmp/'local install'
    export(prefix,'Alpha','1.2')
    # A partial installation cannot split one dependency across providers.
    call(*add(),'--prefix',prefix,'--link','Alpha::Extra',env=dict(os.environ,FAULT="multiple"))
    assert {v["source"] for v in entry()["dependencies"].values()} == {"vcpkg"}
    assert len(entry()["dependencies"])==2
    call("remove","alpha")
    events.write_text("")
    call(*add(),'--prefix',prefix,'--provider','conan')
    assert entry()['dependencies']['Alpha::Lib']['source']=='installed'
    assert 'Alpha::Lib' in call('list') and not events.read_text()
    Path('src/main.cpp').write_text('#include <Alpha.hpp>\nint main(){return ANSWER!=42;}')
    call('build','--locked')
    call('run')
    call('build','--offline')
    for key in ('CPATH', 'PKG_CONFIG_LIBDIR', 'PKG_CONFIG_SYSROOT_DIR', 'CMAKE_LIBRARY_PATH'):
        changed = dict(os.environ, **{key: str(tmp)})
        assert 'environment mismatch' in preserved(call, 'sync', '--offline', env=changed)
    before = doc.read_bytes()
    doc.write_text(doc.read_text()+'\n[dependencies.other]\npackage="Alpha"\nversion="2"\ntargets=["Other::Lib"]\n')
    assert 'conflicting versions for Alpha' in preserved(call,'sync')
    assert not events.read_text()
    doc.write_bytes(before)
    original = lock.read_bytes()
    call('sync','--locked')
    assert lock.read_bytes()==original
    preserved(call,'add','alpha','--native','bad')
    preserved(call,'remove','absent')
    preserved(call,'update','--locked')
    preserved(call,'sync','--config','Debug','--locked')
    call('sync','--config','Debug')
    entries = json.loads(lock.read_text())['resolutions']
    assert len(entries)==2
    call('sync','--locked')
    Path('toolchains').mkdir()
    Path('toolchains/local.toml').write_text('compiler="'+os.environ['CXX']+'"\n')
    preserved(call,'sync','--locked','--profile','local')
    call('sync','--profile','local')
    call('sync','--profile','local','--locked')
    assert len(json.loads(lock.read_text())['resolutions'])==3
    header = prefix/'include/Alpha.hpp'
    header.write_text('#define ANSWER 0\n')
    assert 'identity' in preserved(call,'sync','--locked')
    header.write_text('#define ANSWER 42\n')
    call('update','alpha','--version','1.2')
    call('remove','alpha')
    assert '# keep this comment' in doc.read_text() and not call('list')
    assert len(json.loads(lock.read_text())['resolutions'])==3
    preserved(call,'sync','--locked','--config','Debug')
    lock.write_text('{"schema":"2"}')
    preserved(call,'sync')
    lock.write_bytes(original+b'unexpected')
    preserved(call,'sync')
    lock.write_bytes(original+b'\x00ignored')
    preserved(call,'sync')
    lock.write_text('bad')
    preserved(call,'sync')


def registries(call, reject, cm, tmp):
    events = setup(call,tmp)
    preserved(call,'add','alpha','--package','Alpha')
    preserved(call,*add(),'--provider','apt')
    assert 'mapping' in preserved(call,*add()[:-4])
    args = add()+['--feature','fast','--conan-option','fast=True']
    preserved(call,*args,'--feature','fast')
    for mode in ('feature','version','edge'):
        preserved(call,*args,env=dict(os.environ,FAULT=mode))
    call(*args)
    assert events.read_text().split()==['vcpkg']*4
    provider = entry()['provider']
    assert provider['name']=='vcpkg' and 'transit' in provider['graph']
    assert provider['graph']['port-alpha']['core']['Depends']=='transit'
    Path('src/main.cpp').write_text('#include <Alpha.hpp>\nint main(){return ANSWER!=42;}')
    call('build','--locked')
    call('run')
    call('sync','--locked')
    assert events.read_text().split()==['vcpkg']*4
    call('build','--offline')
    receipt, = Path('.cdev-cpp/packages').glob('*/*/receipt')
    content = receipt.read_bytes()
    receipt.unlink()
    assert 'sync packages first' in preserved(call,'build','--offline')
    assert not receipt.exists() and events.read_text().split()==['vcpkg']*4
    receipt.write_bytes(content)
    call('sync','--offline')
    call('sync','--config','Debug')
    assert len(json.loads(lock.read_text())['resolutions'])==2
    assert events.read_text().split()==['vcpkg']*5
    preserved(call,*add('beta'),'--conan-version','>=1')
    preserved(call,'add','bad','--native','lib','--vcpkg','lib')
    call('update','alpha','--version','1.3')
    assert '1.3' in call('list')
    for config in Path('.cdev-cpp/packages').rglob('AlphaConfig.cmake'):
        config.write_text(config.read_text()+'# drift\n')
    assert 'cache mismatch' in preserved(call,'sync','--locked')
    call('update')
    for status in Path('.cdev-cpp/packages').rglob('status'):
        status.write_text(status.read_text()+'#tamper\n')
    assert 'cache mismatch' in preserved(call,'sync','--locked')
    call('update')
    call('sync','--locked')
    # The old provider tree and lock must survive failure after a successful install.
    receipt, = (p for p in Path('.cdev-cpp/packages').glob('*/*/receipt')
                if '"1.3"' in (p.parent/'vcpkg.json').read_text())
    token=receipt.stat().st_ino
    os.link(lock,tmp/'shared lock')
    assert 'shared' in preserved(call,'update')
    assert receipt.stat().st_ino==token
    (tmp/'shared lock').unlink()
    call('sync','--locked')
    call('remove','alpha')
    assert not call('list')


def migration_rollback(call, reject, cm, tmp):
    events = setup(call,tmp)
    call(*add())
    call(*add('beta'),'--conan-version','1.2.0')
    args = ['sync','--provider','conan']
    assert 'cancelled' in preserved(call,*args,stdin='no\n')
    preserved(call,*args,'--locked',stdin='y\n')
    for mode in ('exit','target','edge','binary','pin'):
        preserved(call,*args,stdin='yes\n',env=dict(os.environ,FAULT=mode))
        call('sync','--locked')
    call(*args,stdin='yes\n')
    assert 'conan' in doc.read_text() and '# keep this comment' in doc.read_text()
    meta = entry()['provider']
    assert meta['name']=='conan' and len(json.loads(meta['lock'])['requires'])==3
    assert 'recipe-beta/1.2.0#revision' in json.loads(meta['lock'])['requires']
    assert meta['graph']['2']['edges']['1']=='other/1'
    assert set(v['source'] for v in entry()['dependencies'].values())=={'conan'}
    assert events.read_text().split()==['vcpkg']*2+['conan']*6
    call('sync','--locked')
    for folder in Path('.cdev-cpp/packages').glob('*/conanfile.txt'):
        folder.parent.rename(tmp/folder.parent.name)
    call('sync','--locked')
    call('build','--locked')
    home = Path(os.environ['CDEV_HOME'])
    home.mkdir(exist_ok=True)
    conan = tmp/'tools/conan'
    archive = tmp/'conan.tar'
    with tarfile.open(archive, 'w') as tar:
        tar.add(conan,'bin/conan')
    conan.unlink()
    # Do not fall through to a real Conan installation during the prompt test.
    if shutil.which('conan'):
        sandbox = tmp/'restricted'
        sandbox.mkdir()
        for name in ('as','ld','ar','cmake','ninja','g++','make','sha256sum','python3',
                     'tar','rm','uname','strip','ranlib','objdump','nm'):
            if exe := shutil.which(name):
                (sandbox/name).symlink_to(exe)
        os.environ['PATH']=str(sandbox)
    spec={'platform':platform.system()+'-'+platform.machine(),'bin':'bin/conan',
          'source':str(archive),'sha256':hashlib.sha256(archive.read_bytes()).hexdigest()}
    prompt=preserved(call,'sync',stdin='n\n')
    assert 'Install conan 2.36.0' in prompt and 'installation cancelled' in prompt
    (home/'catalog.json').write_text(json.dumps({'conan':{'stable':'2.12.0','2.12.0':spec}}))
    assert 'cancelled' in preserved(call,'sync',stdin='n\n')
    call('sync',stdin='y\n')
    archive.unlink()
    call('sync','--locked')
