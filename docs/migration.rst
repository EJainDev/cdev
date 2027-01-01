Migrating a CMake project
=========================

Start in a disposable copy with a passing CMake baseline. Run these
commands from the directory containing your top-level ``CMakeLists.txt``.
Select the same compiler as the baseline, for example with ``export CXX=g++``.
For a complete example see :ref:`side-by-side`.

.. code-block:: console

   $ cdev migrate
   $ cdev build
   $ cdev test

Evaluating a trusted project
----------------------------

From a terminal, run ``cdev migrate`` and confirm only after
reviewing the source and dependencies. **Configuration runs project
scripts with your permissions.** The importer requests disconnected
FetchContent and uses a temporary build directory. It cannot prevent
arbitrary CMake scripts from running commands, writing files or making
network requests. Use an isolated, network-disabled environment if
those actions must be prevented. Declining the prompt stops configuration.

The command asks about a conventional BUILD_TESTS option, local sources
for visible FetchContent declarations and whether to accept a snapshot.
Nested declarations may need additional ``--fetch`` entries. For unattended
use, supply consent and selections explicitly. For example, from a clean
copy of a project using a local fmt checkout, run

.. code-block:: sh

   cdev migrate --trust-cmake --snapshot --config Release \
     -DBUILD_TESTS=ON --fetch fmt=/path/to/fmt
   cdev sync --config Release
   cdev build --config Release --locked
   cdev test --config Release

The C++26 importer reads JSON with json-c. No Python interpreter or
helper script is required by cdev. Project scripts and tests can
still require additional tools. Use CMake with File API codemodel v2 and cache v2,
CTest and Ninja for evaluation. Linux was exercised with CMake 4.5.1.
Use a GNU or Clang style C or C++ compiler. The importer reads one evaluated
configuration, including subdirectories, enabled options, conditional flags,
generator expressions, alias uses, target sources and module file sets.
It writes a flat native graph to ``cdev.toml``. It also creates
``cdev-migration/`` for generated inputs, local dependency copies,
test working directories and selected adapters. Keep both together.
Validation failure rolls back these outputs. Existing outputs are refused.

For GNUInstallDirs projects you can pass, for example,
``-DCMAKE_INSTALL_LIBDIR=lib64 -DCMAKE_INSTALL_INCLUDEDIR=headers``.
Use relative paths within the prefix. The manifest records nondefault
``libdir`` and ``includedir`` under ``[install]``. Native SDK metadata
remains under ``lib/cdev``. CMake configs and pkg-config files follow
the library directory. For a nonstandard directory, point CMake at
``<prefix>/<libdir>/cmake/<project>`` with ``<project>_DIR``.

Review the result before use. The compiler path and configuration must
match. Repeat the migration in a fresh copy to change options or refresh
generated inputs. ``--snapshot`` accepts copying local FetchContent trees
and freezing configure-time files. Installed packages can leave absolute
paths to headers and libraries on this host. Those paths require the same
SDK and are outside managed provider replay. Inspect licenses before
redistributing copied sources. The importer never requests a system install.

CTest JSON supplies commands, arguments, labels, environments, working
directories, serial execution and integer timeouts. Static native executable
tests with ``WILL_FAIL`` or a single ``PASS_REGULAR_EXPRESSION`` delegate
the result check to CTest (with the native artifact, never the original
build). Regex lists and these properties on external commands remain
unsupported. Simple AnnoTest and
GoogleTest discovery runs against the native binaries. Rebuild after
renaming a discovered test and run ``cdev test --config Release --list``
to see the new names. Changing a configure option or a static CTest
registration requires a new conversion in a clean copy. ``--test-adapter``
allows a diagnostic script to invoke the generated Ninja target in place
of a nested CMake build. This requires Ninja and CMake script mode at test
time. The normal native build uses the C++ manager and its executor.

A single-output custom command can become a native generator when it
uses explicit absolute file inputs, an executable path, a literal output
argument and VERBATIM. Keep unsupported build hooks and utilities in
CMake. Use the original CMake workflow with ``--cmake``, or isolate a
dependency with the :doc:`providers` adapters. Check installer destinations
and downstream consumers. Native exports regenerate package metadata for
the selected configuration and can bundle linked dependencies. Arbitrary
package configuration code, CPack policy and standalone alias targets
are outside this conversion. Each target can have one C and one C++ compile group.
Source language overrides and extra groups are rejected.

On Linux, the importer removes generated GNU linker search entries for
temporary local shared-library directories. Native builds supply relative
runtime paths. Other references to the temporary build tree can still
stop migration. Verify runtime paths, generated files and external commands
independently.

Literal conversion
------------------

Without a terminal or explicit trust the default is the original literal
converter. Select it explicitly with ``cdev migrate --literal``.
Literal migration reads CMake source without executing it. It creates
``cdev.toml`` in the root and in each converted subdirectory, then
validates the graph. It refuses to overwrite existing manifests and removes
new manifests if validation fails. The original CMake files remain in place.
Review the manifests and compare the new test results with your CMake build.
For instance, use ``cdev test --cmake`` to select the old workflow in
a project that already has a manifest and a configured CMake build.

Supported input
---------------

* A literal ``project`` name, optional three-part version, C or C++ standard
  17, 20, 23 or 26, and relative ``add_subdirectory`` paths. Children inherit
  the standard and use their directory name if they omit ``project``.
  Missing versions and standards use native defaults.
* Executables, static and shared libraries with explicit C or C++ source paths,
  and interface libraries. An untyped library uses the default static build.
  Use a single ``PRIVATE`` list per ``target_sources`` call to append
  literal source paths to an existing compiled target in the same directory.
  Use evaluated migration for conditional source lists.
* Literal public CXX_MODULES file sets in target_sources and simple
  annotest_discover_tests calls. A narrow CMake 4.4 version guard for
  experimental standard library imports is recognized. Review dependency
  staging, options, generators and diagnostic checks manually. Use evaluated migration for
  the complete SerialXML and AnnoTest trials.
* Scoped include directories, compile definitions, compile and link options,
  and links to other targets. Write the visibility explicitly, for example
  ``target_link_libraries(app PRIVATE core)``.
* ``enable_testing()`` or ``include(CTest)`` with
  ``add_test(NAME smoke COMMAND app ...)``. Tests use the native working
  directory default. Check tests that use relative files.
* The v0.2 C++ templates created with ``init --no-install``, including
  the generated GTest and AnnoTest package declarations. Building those tests
  still needs the corresponding dependencies. Use ``--no-tests`` to omit
  the generated BUILD_TESTING block and disable BUILD_TESTS. Other test
  registrations remain.

Select a configuration
----------------------

.. code-block:: console

   $ cdev migrate --option BUILD_EXAMPLES=OFF --option BUILD_TESTS=ON
   $ cdev migrate --cmake-version 4.3

These are separate examples for fresh conversions. The first selects
SerialXML-style options. BUILD_TESTS, BUILD_EXAMPLES and BUILD_BENCHMARKS
accept ON, OFF or ``${PROJECT_IS_TOP_LEVEL}`` defaults. Simple guards
can select literal subdirectories. Review the reported selections.
The manifest records one graph, so supply any cache overrides explicitly.

The second selects the pre-4.4 branch of AnnoTest's exact conditional
CMAKE_CXX_FLAGS append. This adds ``-freflection`` to compilation and
applicable links. Choose 4.4 to omit the workaround. Explicit target
flags remain. The recognized GNU version check sets ``requires_gcc = 16``
in the project. Other compiler conditions need manual review.

Both full projects still require staging and packaging decisions.
Conversion stops at GNUInstallDirs in SerialXML and FetchContent in
AnnoTest. The evaluated path below handles these cases.

If migration stops
------------------

The literal converter handles a small literal subset. Variables, arbitrary generator
expressions, package lookups outside the template cases, custom commands,
general control flow, and install or CPack rules need manual review. Keep
using the existing CMake project for those operations. For example, after
a manual conversion, use ``cdev package --cmake`` for the original CPack
configuration. A successful validation checks the native graph only.
It does not check compiler availability or reproduce CMake cache overrides.

.. _side-by-side:

Try both builds side by side
----------------------------

Start in an empty scratch directory with CMake, Ninja and GCC on PATH.
This complete input uses a static library, an executable and a test with
a meaningful failure status. For a real trial, work in a clean local
copy, keep a backup of manifests and locks and record the original
compiler, flags, package versions and test list first.

.. code-block:: sh

   export CXX=g++
   cat > CMakeLists.txt <<'CMAKE'
   cmake_minimum_required(VERSION 3.20)
   project(counter VERSION 1.0.0 LANGUAGES CXX)
   set(CMAKE_CXX_STANDARD 20)
   add_library(core STATIC core.cpp)
   add_executable(counter main.cpp)
   target_link_libraries(counter PRIVATE core)
   enable_testing()
   add_test(NAME answer COMMAND counter)
   CMAKE
   echo 'int answer() { return 42; }' > core.cpp
   echo 'int answer(); int main() { return answer() == 42 ? 0 : 1; }' > main.cpp
   cmake -S . -B build/baseline -G Ninja -DCMAKE_BUILD_TYPE=Release
   cmake --build build/baseline
   ctest --test-dir build/baseline --output-on-failure

.. code-block:: sh

   cdev migrate --literal
   cdev validate
   cdev graph
   cdev build
   cdev test --list
   cdev test
   cdev run --target counter
   cdev test --cmake --build-dir build/baseline

Compare the same passing test, ``answer``, in both trees. Inspect the
generated target for ``counter`` and its link to ``core``. The native
Release tree is separate from ``build/baseline``.

Review a real conversion
------------------------

#. Map each CMake target to a :doc:`native` target. Compare source lists,
   include visibility, definitions and configuration-specific flags.
   Inspect ``compile_commands.json`` and check module imports separately.
   A generated source needs a declared generator and inputs.
#. Map package lookups to :doc:`providers` entries with explicit link
   names. Sync and review the lock before a locked build. Match the
   original compiler, standard library, ABI and dependency revisions.
#. Compare discovered case names, counts, exit status, working directories
   and fixtures. A single smoke test can hide a missing suite. Use
   ``discover = "annotest"`` or ``discover = "gtest"`` on the corresponding
   test binary. Keep complex suites under CTest until parity is established.
#. For libraries, install to a fresh prefix and compile a separate consumer
   against the installed headers and library. Compare exports and archive
   contents before replacing the existing release process.

To back out, select the original build with ``--cmake`` or discard only
the disposable copy. Preserve logs and the first unsupported construct
for review. Keep original project files, locks and caches intact.

SerialXML and AnnoTest trials
-----------------------------

Start with independent CMake-only trees. Use the matching reflection
compiler, standard library and dependency checkouts. In the examples
below each path variable points to a local source directory, and each
command runs in its own project's root.

.. code-block:: sh

   # SerialXML
   cdev migrate --trust-cmake --snapshot --config Debug \
     -DBUILD_TESTS=ON -DBUILD_BENCHMARKS=ON --fetch "pugixml=$PUGI"

   # AnnoTest
   cdev migrate --trust-cmake --snapshot --test-adapter --config Release \
     -DBUILD_TESTS=ON -DBUILD_BENCHMARKS=ON \
     --fetch "structural_tuple=$STRUCTURAL" --fetch "serial_xml=$SERIAL" \
     --fetch "googletest=$GTEST"

Use the corresponding configuration for sync, build, test, install
and package. The SerialXML benchmark uses installed Boost.Serialization.
SerialXML also needs installed GoogleTest. AnnoTest generates benchmark
inputs during configuration. Build its excluded benchmark targets
explicitly. Its negative compilation tests still run diagnostic scripts
and its integration tests use Python. The CLI preserves the original
sources and CMake files. Compare test names and results, then test
relocated SDKs independently. See PROGRESS.md for the Linux evidence.
