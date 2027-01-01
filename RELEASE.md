# EJainDev/cdev 1.0.0-rc.4

Linux x86-64 release candidate. See the [MIT License](LICENSE),
[third-party notices](THIRD-PARTY.md), [installation](docs/start.rst)
and [upgrade](docs/upgrade.rst). Always use a fresh private prefix.

Literal migration now accepts project-relative files in private
`target_sources` lists. Evaluated snapshots retain generated headers
even when another target has already copied a source into the same
directory. Linux shared-library graphs now use native runtime paths
in place of CMake's temporary local library directories. Re-run migration from a clean copy to refresh existing snapshots.

## Reproduce the release checks

Use the [pinned SDK](RELEASE-PINS.md) and the full test prerequisites in
[Install and start](docs/start.rst). Set CXX to the absolute path of the
GCC C++26 driver used for the SDK, and export AnnoTest_DIR. The local
g++-16 executable reported GNU 17.0.0. Check the actual version and module
support. Use Sphinx for documentation and GNU coreutils for checksums.

```sh
out=$(mktemp -d)
export CMAKE_BUILD_PARALLEL_LEVEL=1 CDEV_TEST_JOBS=1
cmake -S . -B "$out" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DAnnoTest_DIR="$AnnoTest_DIR" -DCMAKE_CXX_COMPILER="$CXX"
cmake --build "$out" -j1
CPP_INIT_CXX="$CXX" CXX=g++ ctest --test-dir "$out" -j1 --output-on-failure
sphinx-build -W -j 1 -b html docs "$out/html"
cpack --config "$out/CPackConfig.cmake" -G TGZ -B "$out"
(cd "$out" && for f in *.tar.gz; do sha256sum "$f" > "$f.sha256"; done)
```

The 47-case suite includes the offline differential migration matrix.
To run just the matrix after building, use
`CLI="$out/cdev" CXX=g++ python3 tests/cli.py migration_matrix`.
The large [external migration trials](docs/trials.rst) and coverage figures refer
to earlier versions. Preserve earlier archives for rollback.

## Assemble the source archive

Run from a clean, reviewed source root with GNU tar. Use the same
`out` as above. Check the file list for unexpected inputs before
distribution. The binary archive includes the CLI, guides and notices.
Only the source archive includes the test suite and Sphinx configuration.

```sh
src=EJainDev-cdev-1.0.0-rc.4-source.tar.gz
tar --sort=name --owner=0 --group=0 --mtime=@0 --mode='u=rwX,go=rX' \
  --exclude=__pycache__ --exclude=_build --exclude='*.pyc' \
  -czf "$out/$src" src docs tests README.md RELEASE.md RELEASE-PINS.md \
  .github .devcontainer LICENSE THIRD-PARTY.md .readthedocs.yaml .clang-format .clang-tidy .clangd CMakeLists.txt
tar -tzf "$out/$src"
(cd "$out" && sha256sum "$src" > "$src.sha256")
```

Keep the two archives and their sidecars together. A documentation
change also changes the archive digests. Verify each fresh extraction
with the [installation walkthrough](docs/start.rst) and run the matrix
using the extracted CLI and source tests.
