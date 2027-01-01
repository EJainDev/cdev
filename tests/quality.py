import json
import os
from pathlib import Path


def quality(call,reject,cm,tmp):
    manifest = Path("cdev.toml")
    out = Path("build/native/Release")
    call('init','--native','--cpp','20')
    src = Path('src/main.cpp')
    src.write_text('int  main( ){int *x=0;return x!=0;}\n')
    ignored = []
    for name in ('vendor','build','.cdev-cpp/cache','generated','third_party','external'):
        f = Path(name)/'bad.cpp'
        f.parent.mkdir(parents=True,exist_ok=True)
        f.write_text('int    i;')
        ignored.append(f)
    outside = tmp/'outside.cpp'
    outside.write_text('int    i;')
    Path('link.cpp').symlink_to(outside)
    ignored.append(outside)
    assert 'main.cpp' in reject('format','--check')
    reject('format','--path','link.cpp')
    assert not Path('.clang-format').exists()
    call('format','--target','demo')
    call('format','--check')
    assert Path('.clang-format').exists()
    assert all(p.read_text()=='int    i;' for p in ignored)
    style = Path('.clang-format')
    style.write_text('BasedOnStyle: LLVM\nBreakBeforeBraces: Allman\n')
    call('format','--path','src')
    assert 'main()\n{' in src.read_text() and 'Allman' in style.read_text()
    before = src.read_bytes()
    assert 'modernize-use-nullptr' in call('lint',ok=False)
    assert before==src.read_bytes() and not Path('.clang-tidy').exists()
    assert (out/'compile_commands.json').exists() and not (out/'bin/demo').exists()
    call('lint','--fix')
    assert 'nullptr' in src.read_text()
    tidy = Path('.clang-tidy')
    assert tidy.exists()
    config = "Checks: '-*,modernize-use-nullptr'\nHeaderFilterRegex: '.*'\n"
    tidy.write_text(config)
    manifest.write_text(manifest.read_text()+'\n[targets.demo]\nincludes=["src"]\n')
    header = Path('src/api.hpp')
    header.write_text('#pragma once\ninline int *answer() { return 0; }\n')
    src.write_text('#include "api.hpp"\nint main(){return answer()!=nullptr;}\n')
    Path('src/other.cpp').write_text('#include "api.hpp"\n')
    call('lint','--fix','--target','demo')
    assert header.read_text().count('nullptr')==1 and tidy.read_text()==config
    call('lint','--path','src/main.cpp')
    assert len(json.loads((out/'compile_commands.json').read_text()))==2
    call("lint","--config","Debug","--target","demo")
    assert (out.parent/"Debug/compile_commands.json").exists()
    call("lint","--target","unknown",ok=False)
    call("format","--path","vendor",ok=False)
    call("lint","--path","src/api.hpp",ok=False)
    assert all(p.read_text()=='int    i;' for p in ignored)
    assert 'missing clang-tidy' in call('lint',env=dict(os.environ,PATH=''),ok=False)
    assert 'missing clang-format' in call('format',env=dict(os.environ,PATH=''),ok=False)
    manifest.write_text(manifest.read_text()+'\n[generate.x]\noutput="api.h"\ncommand=["false"]\n')
    assert 'build first' in call('lint',ok=False)
