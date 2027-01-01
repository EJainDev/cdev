![cdev — three build targets converge into a C++ package](docs/_static/banner.svg)

# cdev

Build, test and package C and C++ projects with one CLI. Start with a
small `cdev.toml` and run Ninja or GNU Make directly, or keep an existing
CMake project’s presets, CTest and CPack.

**1.0.0-rc.4 · Linux x86-64 · release candidate**

cdev is available under the [MIT License](LICENSE). See the
[third-party notices](THIRD-PARTY.md) and [release checks](RELEASE.md).

- **New project** — [Install cdev](#install-locally-on-linux-x86-64) and [build a C++23 application](#build-your-first-project).
- **Existing CMake project** — [Use CMake directly](docs/cmake.rst) or [compare a conversion on a copy](docs/migration.rst).
- **Upgrading from cpp-init** — [Back up your workspace](docs/upgrade.rst) before switching tools.

## Install locally on Linux x86-64

If you have the Linux tarball, follow the
[archive instructions](docs/start.rst) and continue at **Build your first project**.
Other tools also use the name `cdev`. Use a fresh prefix and check which
executable your shell selects.

For a **source build**, start in the directory containing `CMakeLists.txt`.
Use Bash, CMake 4.4 or 4.5, Ninja, json-c development files and a C++26
compiler with its matching runtime. Replace `g++-16` with your driver.
The CLI alone needs no AnnoTest SDK. Stop if any command fails.

```sh
work=$(mktemp -d)
cmake -S . -B "$work/cli" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER=g++-16 -DBUILD_TESTING=OFF
cmake --build "$work/cli" --target cdev -j1
cmake --install "$work/cli" --prefix "$work/tools"
"$work/tools/bin/cdev" --version
export PATH="$work/tools/bin:$PATH"
hash -r
test "$(command -v cdev)" = "$work/tools/bin/cdev" || exit 1
cdev --version
cdev --tools
```

Check that both version lines read `EJainDev/cdev C/C++ project manager 1.0.0-rc.4`.
See [installation](docs/start.rst) for archive and test builds. The
application below needs a C++23 GCC, binutils, Ninja, tar and gzip.
You can run this native workflow without CMake or Python.

## Build your first project

Continue in the same shell. The explicit compiler selection skips the managed
compiler download. Only build trusted projects, as build rules and tests can
run arbitrary commands.

```sh
cd "$work"
export CXX=g++
cdev -d . -p hello init --native --cpp 23
cd hello
cdev validate
cdev build
cdev run
cdev test
cdev install --prefix "$PWD/stage"
stage/bin/hello
cdev package
```

The sample exits silently. Look for a passing smoke test, the installed
`stage/bin/hello` and `build/native/Release/hello-0.1.0-Linux.tar.gz`.

The generated `cdev.toml` is enough to build an executable named
`hello` from sources under `src/` and run it as a test.

```toml
[project]
name = "hello"
version = "0.1.0"
standard = 23

[tests.smoke]
target = "hello"
```

Change `src/main.cpp` and repeat `cdev build`. The executor rebuilds
affected outputs. Use `cdev graph` to inspect the targets or
`cdev test --list` to see what will run.

For C17, start a separate project with `cdev init --native --c`.
For mixed sources, set `c_standard = 17` and `standard = 20` in
`[project]` and put both languages in `src/`. See
[driver selection and linking](docs/native.rst).

## Choose your next step

| Goal | First command | Guide |
| --- | --- | --- |
| Start a static library in an empty directory | `cdev init --native --lib` | [Native targets and modules](docs/native.rst) |
| Build an existing CMake preset named release | `cdev configure --preset release` | [CMake workflow](docs/cmake.rst) |
| Check a source-only conversion on a copy | `cdev migrate --literal` | [Migration](docs/migration.rst) |
| Resolve declared packages | `cdev sync` | [Providers and locks](docs/providers.rst) |
| Find a flag or inspect a project | `cdev --help` | [Command reference](docs/commands.rst) |

### Repeatable builds

Commit `cdev.toml` and `cdev.lock` together after reviewing the resolution.
Use `cdev build --locked` in CI. Use `cdev build --offline` once the
required inputs are local. Prepare each configuration and toolchain
separately. A lock alone does not populate an empty cache.

Compatible installed targets take precedence for external packages.
Otherwise the explicit provider wins, followed by the project provider,
then vcpkg. Review a system package proposal with
`cdev sync --provider apt --plan`. Installation requires a separate
`--install-system` request and interactive approval.

### Moving from CMake

Run `cdev migrate` in a disposable copy after recording a passing baseline.
**Evaluating CMake runs project and dependency code with your permissions.**
Review it before confirming. Compare test names, results and installed
consumers. Keep `cdev-migration/` with the generated manifest. The evaluated
graph captures one configuration. Use `--cmake` to return to the original
workflow, or keep it for projects with unsupported custom logic.

The [RC4 migration matrix](docs/limits.rst) compares 16 configurations
against CMake and checks six unsupported projects for a clean rollback.
The [SerialXML and AnnoTest trials](docs/trials.rst) used an earlier
C++-only candidate.

## Support

The candidate was tested on Linux x86-64. Windows and macOS
remain experimental. Public registry resolution, empty-cache offline
replay and real sccache operation remain unverified.

[Documentation](docs/index.rst) · [Architecture](docs/architecture.rst) ·
[Verification and limits](docs/limits.rst)
