Native projects
===============


Start with ``cdev init --native --cpp 20`` in an empty directory.
Add ``--lib`` for a static library. The native workflow uses Ninja or GNU Make
and the selected compiler directly. The examples assume Linux, GCC or
Clang, binutils, and standard Unix utilities. Python is unnecessary.
Only build trusted manifests. Commands, compilers, dependencies and test
programs run with your permissions. The examples use an installed compiler
selected with ``export CXX=g++``.

C and mixed projects
--------------------

In an empty directory run ``cdev init --native --c`` for C17. Add
``--std 11`` or ``--std 23`` to change it, or ``--lib`` for a static
library with a C++ compatible public header. Use ``cdev build``,
``cdev run``, ``cdev test``, ``cdev install --prefix stage`` and
``cdev package`` as usual. Formatting includes C files and headers.
Lint reads the per-source compiler arguments in ``compile_commands.json``.

.. code-block:: toml

   [project]
   name = "bridge"
   c_standard = 17
   standard = 20

   [targets.core]
   type = "static"
   sources = ["src/compute.c", "src/bridge.cpp"]
   c_options = ["-Wstrict-prototypes"]
   cpp_options = ["-Wold-style-cast"]

   [targets.app]
   sources = ["src/main.c"]
   links = ["core"]

By default, ``.c`` selects C17 and C++ files use C++26. Set ``standard``
to 17, 20, 23 or 26 for C++ and ``c_standard`` to 11, 17 or 23 for C.
For a C-only project, ``language = "c"`` also accepts ``standard`` for C.
The project and each target accept ``language``. Use ``"auto"`` for
extension detection, ``"cpp"`` or ``"c"`` to restrict discovery, and
``"mixed"`` to enable the C++ driver even for a C entry point linking
a C++ dependency. Use explicit C linkage in shared declarations.
Common ``options`` apply to both languages. Target ``c_options`` and
``cpp_options`` apply only to the matching translation units.
Modules and ``import std`` belong exclusively in C++ sources.

Set ``CC`` and ``CXX`` on first configure or pass ``--cc gcc`` and
``--compiler g++``. Profile keys are ``cc`` and ``compiler``. A C-only
build uses the selected GCC companion or a local C driver and needs no
C++ compiler. Mixed builds try the C++ driver's matching C executable
when CC is unset. Both must report the same target. Use a fresh build
directory to change compilers. C23 requires a driver supporting
``-std=c23``. Native C support targets GCC and Clang on Linux. MSVC C,
other hosts and live registry builds have not been verified.

Project layout
--------------

Use one ``cdev.toml`` per project. A workspace lists child directories
in ``project.members``. Each child has its own manifest. Project names,
target names and test names must be unique within their respective groups.
A leaf project with no explicit targets gets an executable named after
the project. Non-header targets discover C and C++ sources recursively in
``src`` unless ``sources`` is present.

.. code-block:: toml

   [project]
   name = "example"
   version = "1.0.0"
   standard = 23

   [targets.math]
   type = "static"
   sources = ["lib/*.cpp"]
   public_includes = ["include"]
   exclude = ["obsolete.cpp"]

   [targets.app]
   sources = ["main.cpp"]
   links = ["math"]

   [targets.app.config.Debug]
   definitions = ["TRACE"]

   [tests.smoke]
   target = "app"
   args = ["--help"]
   env = { LANGUAGE = "C" }
   labels = ["quick"]
   cwd = "."
   timeout = 10

The supported TOML subset includes tables with dotted or quoted names,
single-line strings, positive integer settings, booleans, arrays of strings
and inline environment tables. Use unique keys and simple paths relative
to the manifest. Standards are 17, 20, 23 and 26. The target types are
``executable``, ``static``, ``shared`` and ``header-only``. Set
``includes``, ``definitions``, ``options``, ``link_options`` and ``links``
privately or with a ``public_`` or ``interface_`` prefix. Use ``depends``
for explicit target ordering. Configuration tables apply additional settings.

Run ``cdev validate`` to check the model and ``cdev graph`` to
inspect links. Use ``cdev configure --compiler clang++-21`` to select
a compiler. Each ``cdev build --jobs 2`` regenerates the graph
and compilation database, then builds changed outputs. Pass ``--target app``
to narrow a build. ``--config Debug`` selects a separate directory under
``build/native``. The default is Release. Use a project-relative
``--build-dir`` consistently for a custom location. Do not put unrelated
files or symlinks in a managed directory.

Use ``cdev run --target app -- arg`` or ``cdev test`` after building.
Neither builds implicitly. ``cdev clean`` runs the selected executor’s clean rule.
``cdev version --patch`` updates an explicit project version.
The CMake source-editing commands still operate on CMake files with
``--cmake``. Edit the native manifest directly.

Generators and modules
----------------------

A generator has one output in the build tree. Reference it in a target
with ``sources = ["@gen/generated.cpp"]``. Commands are argument arrays,
with no shell expansion. List all input files for incremental rebuilds.

.. code-block:: toml

   [generate.copy]
   inputs = ["template.txt"]
   output = "generated.cpp"
   command = ["cp", "{source}/template.txt", "{output}"]

For local named modules include the interface in the provider's sources
and link the provider from the importer. GCC with P1689 scanning and
Clang with matching clang-scan-deps are supported. The build scans before
the executor runs. Set ``--cache none`` for module builds. Keep generated sources separate from module workspaces.
Use GCC with a matching libstdc++.modules.json and C++23 or newer for
``import std;``. The Clang adapter supports named modules only. Header
units, exported installed BMIs and mixed standard-library ABIs are outside
this release.

For example, in a fresh native C++26 application with managed GCC 16.2.0,
replace the generated main file with the following code.

.. code-block:: cpp

   import std;
   int main() { std::println("{}", 42); }

Run ``cdev build --cache none``, then ``cdev run``. Expect ``42``.
If scanning fails, use ``cdev toolchain show`` to identify the compiler
and check its ``-print-file-name=libstdc++.modules.json`` output. A bare
filename means GCC did not find the index. Use the matching distribution
in a fresh build tree. For CMake file sets see :doc:`cmake`.

.. _native-tests:

Tests
-----

Use ``command`` instead of ``target`` for an external executable. Optional
``discover = "gtest"`` or ``discover = "annotest"`` registers individual
cases from a built test binary. Run ``cdev test --list``, then use
``--filter``, ``--exclude``, ``--label`` with regular expressions or
``--jobs N`` for parallel execution. Timeouts are in seconds. Each discovery invocation, including
``--list``, uses the test timeout (default 60 seconds) and an 8 MiB
combined stdout and stderr limit. Timeout or overflow cancels its process
group. Use a nonempty string for ``command`` and a boolean for ``serial``.
``--import-ctest DIR`` reads configured tests with simple commands, labels,
working directory, environment and timeout. Static native target tests may
set ``will_fail = true`` or a nonempty ``pass_regex`` string for one CTest regex.
These result checks require CTest. ``--ctest DIR`` delegates to
CTest for suites requiring additional features.

Dependencies and distribution
-----------------------------

Use :doc:`providers` for dependency declarations, link names and locked builds.

Run ``cdev install --prefix stage`` or ``cdev package`` after building.
The latter writes a Linux tar.gz archive under the build directory.
Select a subset via ``[install]`` and ``targets = ["core"]`` or set
``install = false`` per target. Override the archive base name with
``[package]`` and ``name``. Libraries export native JSON, pkg-config
and CMake package metadata. Set ``headers`` to a list of header directories
or use public include paths. Install linked libraries together. Exporting
external dependencies is unsupported. Use a fresh prefix for changed files.
Use boolean values for ``install`` and ``excluded``. A selection that omits
a required local shared library fails before the archive or prefix changes.
Choose ``libdir`` before building, then rebuild after layout changes.
Executables search the build library directory and the configured relative
directory. Shared libraries resolve siblings. Static targets forward private
``links``, ``link_libraries`` and ``link_options`` to the final link while
keeping private compile settings local. For example, use
``link_libraries = ["m"]`` for a C archive that calls sqrt.
Native metadata checks compiler and configuration compatibility.
For legacy packaging use ``cdev package --cmake`` with the original
CMake and CPack configuration.

.. _quality:

Formatting and linting
----------------------

With clang-format and clang-tidy on PATH (tested with LLVM 22.1.2),
run these commands from the native project root::

   cdev format
   cdev format --check
   cdev lint
   cdev lint --fix

The first command formats in place. Check mode reports differing paths and
exits nonzero. Lint refreshes the configuration and compile database without
building, then fails on diagnostics. Build first for generated inputs,
uncached Git dependencies or module artifacts. Use Clang for module linting.
Select the configured tree with ``--config Debug`` or ``--build-dir DIR``.

Repeat ``--target NAME`` or ``--path src`` to narrow selection. Lint needs
at least one selected translation unit. Include its headers in the selection
to allow fixes there. File discovery skips symlinks, generated and vendor
directories and build trees. Check modes leave sources and configs alone.
Editing creates missing root configs with LLVM formatting or bugprone,
performance and modernize-use-nullptr checks. Existing Clang files take
precedence. Fixes use clang-tidy's single-line YAML replacements. Identical
edits are merged. Overlaps or edits outside the selection abort before
source writes. A second analysis reports remaining warnings after edits.

.. _executors:

Executors and profiles
----------------------

Ninja is the default. For GNU Make 4.3+ run::

   cdev build --executor make --build-dir build/make --jobs 2
   cdev run --build-dir build/make
   cdev clean --build-dir build/make

The chosen executor persists. Both support target selection, grouped
module outputs, compiler depfiles and ordered generators. Make records
rule changes under ``.rules`` and rejects unsupported Make metacharacters.
Use separate build directories when changing compiler, ABI, or executor.
For installed tools use ``--compiler /path/to/g++`` or set ``CXX`` before
first configure. Inspect with ``cdev toolchain show --compiler g++``.

For example, save this as ``toolchains/arm.toml``::

   compiler = "clang++"
   archiver = "llvm-ar"
   target = "aarch64-linux-gnu"
   executor = "make"
   flags = ["-Wall"]
   link_flags = []

Use ``cdev build --profile arm``. Output goes to
``build/native/arm/Release``. Supply a target ``sysroot`` for headers or
linking. A target triple sets Clang's --target and disables local execution.
For a prefixed GCC use ``cross = true`` instead. Use matching installed
native dependencies with profile flags. The Linux test examines a
freestanding AArch64 object, without executing target code.

Use ``--cache ccache``, ``--cache sccache`` or ``--cache none`` at build time,
or set the profile's ``cache``. Only ordinary compilations use launchers.
Disable caching for modules. Inspect with ``cdev cache stats ccache``.
``cdev cache reset ccache`` zeros statistics for the selected tool,
leaving cached objects intact. Set CCACHE_DIR for isolation. The launcher
contract for sccache was tested with a stand-in.

.. _managed-tools:

Managed tools
-------------

On Linux x86-64 a fresh native build defaults to managed GCC 16.2.0.
An explicit ``--compiler`` overrides the profile compiler. Otherwise a
saved compiler takes precedence over ``CXX``, followed by the managed
selection. Use a new build tree to change compilers. The quickstart sets
``CXX``, so unset it before trying the managed default.

.. code-block:: sh

   unset CXX
   cdev toolchain install 16.2.0
   cdev toolchain list
   cdev toolchain use 16.2.0
   cdev toolchain show

First installation prompts with a source and SHA-256 digest. Review them
before accepting. Downloads use curl, tar and sha256sum. The manager
checks the host, archive, compiler version and target, then records a
receipt for reuse. To switch back to an installed g++, run
``cdev toolchain use system``. Remove an inactive version with
``cdev toolchain remove 16.2.0``. Check existing build trees for
references to it first.

The built-in pins are refreshed manually. To supply a private distribution,
place ``catalog.json`` in the absolute directory ``$CDEV_HOME`` (default
``$XDG_DATA_HOME/EJainDev/cdev-cpp`` or ``~/.local/share/EJainDev/cdev-cpp``). A user catalog
**replaces all built-in entries**, including provider tools. For example,
this schematic entry requires a real archive and verified digest.

.. code-block:: json

   {"gcc":{"stable":"16.2.0","16.2.0":{
     "platform":"Linux-x86_64","bin":"bin/g++",
     "source":"/absolute/path/to/trusted-toolchain.tar.gz",
     "sha256":"replace with independently verified 64 hex digits"}}}

Use only trusted relocatable archives with a regular executable at the
specified relative path. Absolute local sources and HTTPS are accepted.
See :doc:`limits` for verification scope and distribution provenance.

Shipping named modules
----------------------

Declare public interface units separately from implementation sources.
For example, given a library in a project named SDK at version 1.2.3,
with a module named top that re-exports leaf, use this manifest:

.. code-block:: toml

   [project]
   name = "SDK"
   version = "1.2.3"
   standard = 26
   [install]
   cmake_namespace = "custom"
   [targets.leaf]
   type = "static"
   public_modules = ["api dir/leaf.cppm"]
   public_definitions = ["VALUE=42"]
   [targets.top]
   type = "static"
   public_modules = ["api dir/top.cppm"]
   public_links = ["leaf"]
   cmake_name = "api"

Run ``cdev build`` then ``cdev package``. Install all linked targets.
Each public file must provide a module. List it once, outside ``sources``.
Use static or shared libraries with C++20 or newer. Files are copied
under include relative to the first enclosing public include directory,
otherwise relative to the project. For a selective header export use
``headers = []`` and list the needed files in ``include_files``.

Move the unpacked prefix to a fresh location. For a native client with
``import top;`` and the same standard, link ``top`` and add:

.. code-block:: toml

   [dependencies.sdk]
   native = "SDK"
   version = "1.2.3"
   prefix = "../moved sdk"
   targets = ["top"]

Run ``cdev sync`` then ``cdev build --locked --cache none``. Sync
again after intentionally moving the SDK. The consumer builds module
interfaces in its own profile and links the installed libraries. Keep
compiler, flags and runtime ABI compatible. For CMake 4.4 with Ninja,
point CMAKE_PREFIX_PATH at the prefix, call
``find_package(SDK 1.2.3 EXACT CONFIG REQUIRED)`` and link
``custom::api``. Namespace and target default to project and target names.
The config uses imported C++ module file sets. pkg-config provides link
and compile flags only.

To preserve a project discovery function, list trusted scripts in the
producer's install table, for example:

.. code-block:: toml

   [install]
   cmake_namespace = "annotest"
   cmake_files = ["cmake/DiscoverTests.cmake", "cmake/DiscoverTestsRunner.cmake"]
   cmake_includes = ["DiscoverTestsRunner.cmake"]

Files are installed by basename beside the config. Listed includes execute
during find_package. Check their dependencies and use relocatable paths.
For native discovery, set ``prefix = ""`` in the test table to retain
the framework's exact names. The default adds the table name and a dot.
Use ``public_link_libraries = ["stdc++exp"]`` for library names required
after static archives. Reserve link_options for linker switches.
