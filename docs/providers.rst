Native dependency resolution
============================

Commit **cdev.toml** and **cdev.lock** together. At the native
workspace root select the same compiler as for the build.

.. code-block:: sh

   cdev sync
   cdev list
   cdev build --locked
   cdev sync --config Debug
   cdev sync --config Debug --locked

A first sync creates a resolution. Each configuration, toolchain identity
and named profile has its own entry. An ordinary build resolves external
packages automatically. Use ``--locked`` on sync, configure or build in CI.
A missing entry, changed requirement or changed dependency identity fails
the command and leaves the lock untouched. A cold sync can still fetch and
build dependencies.

Installed libraries
-------------------

A dependency key identifies a declaration. Its ``targets`` are link names
and its ``consumers`` are local targets. Alternatively, put the link names
in the consuming target's ``links`` array. Choose one source per declaration.

Try a native library and a separate application in a fresh directory.
Use the same compiler and configuration for both.

.. code-block:: sh

   export CXX=g++
   cdev -d . -p mathlib init --native --lib --cpp 23
   (cd mathlib && cdev build && cdev install --prefix "$PWD/stage")
   cdev -d . -p client init --native --cpp 23
   cd client
   echo '#include "api.hpp"' > src/main.cpp
   echo 'int main() { return answer() == 42 ? 0 : 1; }' >> src/main.cpp
   cdev add arithmetic --native mathlib --prefix ../mathlib/stage \
     --version 0.1.0 --link mathlib --target client
   cdev sync --locked
   cdev build --locked
   cdev test

The add command writes the equivalent of this declaration and updates
the lock. Native JSON metadata checks compiler and configuration
compatibility. The smoke test calls the library through its installed header.

.. code-block:: toml

   [dependencies.arithmetic]
   native = "mathlib"
   prefix = "../mathlib/stage"
   version = "0.1.0"
   targets = ["mathlib"]
   consumers = ["client"]

The same prefix exports two other interfaces. To use one, replace the
source and link name in the declaration, then run ``cdev sync`` and
``cdev build --locked`` again.

* **pkg-config** — replace ``native`` with ``pkg_config = "mathlib"``.
  Keep ``targets = ["mathlib"]``. The adapter asks pkg-config for compiler
  and linker flags. Discovery and lock checks search the prefix's
  ``lib/pkgconfig``, ``lib64/pkgconfig`` and ``share/pkgconfig`` in order,
  followed by the existing ``PKG_CONFIG_PATH`` and normal system paths.
  For custom directories set ``PKG_CONFIG_PATH`` before sync and keep it
  unchanged for replay. On Linux, external shared libraries also need a
  runtime search path such as ``LD_LIBRARY_PATH="$sdk/lib64" cdev run``.
* **CMake config** — replace ``native`` with ``cmake = "mathlib"`` and use
  ``targets = ["mathlib::mathlib"]``. The adapter configures a CMake
  3.25+ probe with Ninja and reads its File API data. A specified version
  requires an exact config match. Check the actual imported target name.

Git source dependencies
-----------------------

Use a trusted repository path or URL and an explicit ref. The following
example assumes a sibling Git repository tagged ``v0.1.0`` exporting
``mathlib``. Replace the previous dependency when trying it.

.. code-block:: toml

   [dependencies.mathlib]
   git = "../mathlib"
   ref = "v0.1.0"
   targets = ["mathlib"]
   consumers = ["client"]

For a native Git project the key must match the exported package name.
cdev builds and installs the selected revision privately. For a
CMake-only repository the adapter adds its source as a subdirectory and
builds a probe linked to the named target. Only CMake inputs take
``options = ["-DBUILD_TESTING=OFF"]`` style arguments. The workspace
cache in ``.cdev-cpp/cache`` separates revisions, targets, options,
compilers and configurations. Protect this cache like source code.

Conan and vcpkg
---------------

For each ``package`` cdev first asks CMake for an installed config with
the exact version and imported targets. Use ``prefix`` for a search hint.
A generic config cannot verify explicit features or recipe options. Such
requests require a provider. Remaining requests use ``--provider``, then
the workspace's ``packages.provider``, then vcpkg on every platform.
An error stops resolution without trying another manager.

A project with target ``app`` can request fmt with explicit mappings.
Check version availability in your registry first.

.. code-block:: toml

   [packages]
   provider = "vcpkg"

   [dependencies.format]
   package = "fmt"
   version = "11.0.2"
   targets = ["fmt::fmt"]
   consumers = ["app"]
   vcpkg = "fmt"
   conan = "fmt"

Alternatively, starting without that dependency, use the native editor.

.. code-block:: sh

   cdev add format --package fmt --version 11.0.2 --target app \
     --link fmt::fmt --vcpkg fmt --conan fmt
   cdev sync --provider conan
   cdev update format --version 11.1.4
   cdev remove format

The commands can download and build third-party code. Add, update and
remove resolve the proposed manifest before replacing it and updating the
lock. Automatic edits require literal dependency sections. Remove any
hand-written links before removing a dependency. Use ``update KEY --ref REF``
to change a Git ref and ``update`` to refresh resolution. Plain sync reuses
pinned Git commits for matching requests.

The package name is the CMake config name. The port and recipe are
independent identifiers. Use an exact dotted numeric version accepted by
the selected provider. For differing registry versions set ``vcpkg_version``
or ``conan_version`` using ``--vcpkg-version`` or ``--conan-version``.
Those overrides take precedence over the general version until edited. Use repeated ``--feature``
and ``--conan-option key=value`` for ``features`` and ``conan_options``.
Supply equivalent settings for both when migrating. A switch affecting
existing external packages requires confirmation and applies to the whole
workspace. An unsuccessful switch leaves the original manifest and lock
in place. Provider downloads and caches may remain.

The separate native, Git, CMake and pkg-config entries above
can coexist with managed packages. Use ``--native``, ``--git``, ``--cmake``
or ``--pkg-config`` instead of ``--package``. Use ``--prefix`` for an
installation and ``--ref`` for Git.

Tools and limits
----------------

Use trusted projects, catalogs and registries. CMake configuration and
provider commands can execute code. Place vcpkg or Conan 2 on PATH or supply
a trusted versioned archive in the user catalog described above.
Use the key ``vcpkg`` or ``conan``, a version reported by the tool and
its executable path inside the archive. Include the full runnable tool
distribution. Managed installations require confirmation and SHA-256
verification. System requests use a separate approval flow below.

* vcpkg uses a generated manifest with version overrides, requested features,
  a Linux triplet and a compiler chainload file. Set ``packages.baseline``
  to a 40-character registry commit or use a vcpkg Git checkout with
  ``VCPKG_ROOT`` set. Ensure registry history is available.
* Conan uses generated requirements, CMakeDeps, the JSON graph and a native
  lockfile. The default profile assumes Linux GCC or Clang with libstdc++11.
  Set ``packages.conan_profile`` to a project-relative profile compatible
  with the selected compiler for a specific environment.
* Generated files live under ``.cdev-cpp/packages``. Matching build directories
  share this local cache. Different compiler identities, profiles and
  configurations have separate keys. The lock records provider identity,
  dependency edges, revisions and available artifact metadata. Local paths
  and system library assumptions can tie a resolution to a specific host.
* Resolution uses CMake, Ninja and SHA-256 utilities. External packages with
  custom cross or ABI flags are unsupported.

The Linux audit exercised both real managers with local packages,
including locked consumers, transitive dependencies and switching
providers in both directions. Replay retained provider caches. See
:doc:`limits` before relying on a new environment or registry.

Static Git libraries
--------------------

For example, a trusted repository installs headers under ``include``
and a static archive named ``libanswer.a`` under ``lib``. Link the
local target ``client`` to the resulting dependency as follows.

.. code-block:: toml

   [dependencies.math]
   git = "../answer"
   ref = "v1.0.0"
   adapter = "meson"
   library = "answer"
   targets = ["answer::answer"]
   consumers = ["client"]

Omit ``library`` when the archive stem matches the dependency key.
Use ``--adapter`` and ``--library`` with ``add`` for the same settings.
A native manifest takes priority. Otherwise detection checks CMakeLists.txt,
meson.build, configure or configure.ac/in, and GNUmakefile, makefile or
Makefile. If multiple systems match, choose ``cmake``, ``meson``,
``autotools`` or ``make`` explicitly. A missing tool or build failure stops
the operation. No other build system is attempted.

Meson uses a separate build directory with wrap downloads disabled.
Autotools runs a shipped configure script out of tree, or runs
``autoreconf -fi`` first when only source metadata is present. Plain Make
runs in a private checkout and must honor ``CXX``, ``AR``, ``CXXFLAGS``,
``LDFLAGS`` and ``PREFIX`` or ``prefix``. Both Make paths need an
``install`` target and support staged ``DESTDIR``. Use projects that
respect the supplied paths. **Build scripts run as your user.** The
private prefix is not a sandbox. The three archive adapters accept one
static archive and optional headers, without symlinks, transitive link
discovery or custom build options. Run ``cdev build --locked`` and
then run or test the client explicitly.

The lock records the selected adapter, resolved Git commit and cache key.
Compiler identity, host profile flags, configuration, environment flags
and requested adapter participate in the cache. To adopt the new metadata
for older Git and registry entries, run an unlocked sync and review the
lock diff before enforcing locked mode.

System package plans and approval
---------------------------------

Map a package to distribution names you have reviewed. For example,
with a repository providing fmt 10.1.1, use the following declaration.
Check the versions available on your own system.

.. code-block:: toml

   [dependencies.format]
   package = "fmt"
   version = "10.1.1"
   targets = ["fmt::fmt"]
   vcpkg = "fmt"
   conan = "fmt"
   apt = "libfmt-dev"
   dnf = "fmt-devel"
   pacman = "fmt"

Add mappings with the corresponding ``--apt``, ``--dnf`` or ``--pacman``
option on ``add``. System providers are explicit one-time requests. Keep
``packages.provider`` set to your single external manager. A failed external
resolution can suggest a compatible mapped candidate without changing the
manifest or running the install command.

.. code-block:: sh

   cdev sync --provider apt --plan

The plan probes installed targets and checks package metadata without
writing the lock. Linux uses apt-cache policy, dnf cache-only repoquery or
pacman -Si. The candidate must match the requested numeric version after
allowing a distribution epoch and a dash or plus suffix. System packages
cannot verify features or Conan options. The experimental ``brew`` mapping
requires macOS and ``winget`` requires Windows. Neither platform has been
verified. WinGet accepts a single ID at a time.

Only if you intend to modify the host, request
``cdev sync --provider apt --install-system``. Review the displayed
command and type exactly ``install apt`` at the prompt for this invocation.
The plan displays the candidate versions. cdev queries them again after
approval and stops if they changed. The host manager controls the final
transaction. Substitute the selected provider in both places. Blank input, EOF and
``yes`` cancel. No sudo or automatic confirmation is added. Normal host
permissions and package manager prompts still apply. Locked mode excludes
both system actions. Installation failures and incompatible imported targets
leave the project manifest and lock unchanged. Host package manager changes
cannot be rolled back by cdev. Successful discovery records an installed
source, host platform, mappings, version, usage and available file hashes.

Registry receipts also cover the compiler, target and configuration, Conan
package files when reported by the graph, and vcpkg installed files excluding
regenerated vcpkg.spdx.json reports. Keep provider caches and local project
paths available when replaying a host-specific lock.

Offline replay
--------------

First run ``cdev sync`` for the desired configuration and toolchain.
Then use ``cdev build --offline``. The same flag works with sync,
configure and lint. It requires locked inputs and disables acquisition
of missing dependencies and managed compilers. Keep installed packages,
local sources, receipts and the matching toolchain available. This is
a resolver policy. A missing Git checkout fails offline without a
clone. Locked Git revisions must be full 40- or 64-digit hexadecimal
object IDs. Trusted CMake files and build commands still run
with the host's network permissions.

Resolve conflicting versions of the same package before syncing.
Changes to search paths such as CPATH, LIBRARY_PATH, CMAKE_PREFIX_PATH
or PKG_CONFIG_LIBDIR and SDKROOT can invalidate replay. Restore the recorded environment or
review a fresh sync. A failed registry transaction restores the prior
project lock and staged package state. External provider caches and
approved system changes may persist.
