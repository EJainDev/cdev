"""Offline v0.8 consumers. System writes are simulated by private executables."""
import json
import os
from pathlib import Path
import shutil
import subprocess

from registries import doc, lock, entry, preserved, setup
from provider_fixture import export


def adapters(call, reject, cm, tmp):
    makefile = r'''all:
	"$(CXX)" $(CXXFLAGS) -c answer.cpp -o answer.o
	"$(AR)" rcs libanswer.a answer.o
install:
	mkdir -p "$(PREFIX)/include" "$(PREFIX)/lib"
	cp answer.h "$(PREFIX)/include"
	cp libanswer.a "$(PREFIX)/lib"
'''
    configure = '''#!/bin/sh
set -eu
test "$PWD" != "$(dirname "$0")"
cp "$(dirname "$0")"/answer.* .
echo "PREFIX := ${1#--prefix=}" >Makefile
cat >>Makefile <<'RULES'
''' + makefile.replace('$(PREFIX)', '$(DESTDIR)$(PREFIX)') + 'RULES\n'
    meson = """project('answer','cpp')
static_library('answer','answer.cpp',install:true)
install_headers('answer.h')
"""
    Path('main.cpp').write_text('#include <answer.h>\nint main(){return answer()!=42;}')
    Path("toolchains").mkdir()
    Path("toolchains/check.toml").write_text('flags=["-DVALUE=42"]\n')
    for name, filename, content in [('make','Makefile',makefile),('autotools','configure',configure),
                                    ('meson','meson.build',meson)]:
        repo = tmp / ('origin '+name)
        repo.mkdir()
        def git(*args):
            return subprocess.check_output(['git','-C',repo,*args],text=True).strip()
        git('init','-q')
        (repo/'answer.h').write_text('int answer();')
        (repo/'answer.cpp').write_text('int answer(){return VALUE;}')
        (repo/filename).write_text(content)
        git('add','.')
        git('-c','user.name=Test','-c','user.email=test@localhost','commit','-qm','fixture')
        rev = git('rev-parse','HEAD')
        doc.write_text(f'''[project]
name="consumer"
standard=20
[dependencies.dep]
git="{repo}"
ref="HEAD"
library="answer"
targets=["answer::answer"]
[targets.consumer]
sources=["main.cpp"]
links=["answer::answer"]
''')
        profile = ['--profile','check']
        call('sync',*profile)
        record = entry()['dependencies']['answer::answer']
        assert record['adapter']==name and record['revision']==rev
        cache = Path('.cdev-cpp/cache')/record['cache_key']
        assert (cache/'prefix/lib/libanswer.a').is_file()
        assert not git('status','--porcelain')
        offline = repo.rename(tmp/('offline '+name))
        for backend in ('ninja','make'):
            opts = [*profile,'--build-dir',Path('build')/(name+' '+backend)]
            call('build','--locked','--executor',backend,*opts)
            call('run',*opts)
        offline.rename(repo)
        preserved(call,'sync','--locked',*profile,env=dict(os.environ,CXXFLAGS='-DOTHER=1'))
        if name == 'meson':
            (repo/'Makefile').write_text('all:\n\tfalse\n')
            git('add','.')
            git('-c','user.name=Test','-c','user.email=test@localhost','commit','-qm','ambiguous')
            assert 'ambiguous' in preserved(call,'update',*profile)
            doc.write_text(doc.read_text().replace('ref=', 'adapter="make"\nref='))
            preserved(call,'sync',*profile)
            assert all((p/"usage.json").exists() for p in cache.parent.iterdir())
            doc.write_text(doc.read_text().replace('adapter="make"', 'adapter="meson"'))
            call('sync',*profile)
            assert entry()['dependencies']['answer::answer']['revision']!=rev
            assert 'missing dependency tool meson' in preserved(
                call,'update',*profile,env=without(tmp,'meson',CFLAGS='-DTEST=1'))


def without(tmp, name, **overrides):
    tools = tmp/('no-'+name)
    tools.mkdir(exist_ok=True)
    for tool in ('git','sha256sum','ninja','g++','g++-16','ar','as','ld','env','cmake','make'):
        if tool!=name and shutil.which(tool):
            (tools/tool).symlink_to(shutil.which(tool))
    return dict(os.environ, PATH=str(tools), **overrides)


def system_providers(call, reject, cm, tmp):
    events = setup(call,tmp)
    tools = tmp/'tools'
    config = tmp/'system prefix'
    doc.write_text(doc.read_text()+f'''
[dependencies.alpha]
package="Alpha"
version="1.2"
targets=["Alpha::Lib"]
prefix="{config}"
apt="libalpha-dev"
dnf="alpha-devel"
pacman="alpha"
''')
    original = doc.read_text()
    def mock(name, script):
        path = tools/name
        path.write_text('#!/bin/sh\n'+script+'\n')
        path.chmod(0o755)
    mock('apt-cache', 'echo "  Candidate: ${CANDIDATE:-1.2-3}"')
    mock('apt-get', 'echo "$@" >>"$EVENTS"; exit 3')
    mock('dnf','test "$1" = --cacheonly || exit 5; echo 1.2')
    mock('pacman','test "$1" = -Si || exit 5; echo "Version : 1.2-1"')
    for tool,cmd in [('apt','apt-get install libalpha-dev'),('dnf','dnf install alpha-devel'),
                     ('pacman','pacman -S --needed alpha')]:
        args=['sync','--provider',tool]
        assert cmd in call(*args,'--plan')
        assert cmd in preserved(call,*args)
        assert 'cancelled' in preserved(call,*args,'--install-system',stdin='yes\n')
        preserved(call,*args,'--locked','--install-system')
        assert not events.read_text() and not lock.exists()
    for tool in ('brew','winget'):
        assert 'unsupported on Linux' in preserved(call,'sync','--provider',tool,'--plan')
    assert 'Compatible candidate' in preserved(call,'sync')
    args=['sync','--provider','apt']
    assert 'no compatible' in preserved(call,*args,'--plan',env=dict(os.environ,CANDIDATE='1.20'))
    assert 'missing apt' in preserved(call,*args,'--plan',env=without(tmp,'apt-cache'))
    doc.write_text(original.replace('libalpha-dev','--bad'))
    assert 'invalid apt' in preserved(call,*args,'--plan')
    doc.write_text(original)
    mock('apt-cache', 'if test -f "$EVENTS.seen"; then echo "Candidate: 1.2-4"; else touch "$EVENTS.seen"; echo "Candidate: 1.2-3"; fi')
    assert 'candidate changed' in preserved(call,*args,'--install-system',stdin='install apt\n')
    assert not events.read_text()
    mock('apt-cache', 'echo "Candidate: 1.2-3"')
    assert 'installation failed' in preserved(call,*args,'--install-system',stdin='install apt\n')
    assert events.read_text().splitlines()==['install libalpha-dev']
    mock('apt-get','exit 0')
    assert 'does not supply' in preserved(call,*args,'--install-system',stdin='install apt\n')
    export(config,'Alpha','1.2')
    call(*args)
    assert entry()['dependencies']['Alpha::Lib']['source']=='installed'
    call('sync','--locked')
    assert doc.read_text()==original
