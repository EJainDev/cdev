Verification and limits
=======================

Local candidate scope
---------------------

The release checks use a Linux x86-64 host. Cross-target checks only
exercise the portions of each toolchain described here.

.. list-table::
   :header-rows: 1
   :widths: 19 44 37

   * - Environment
     - Evidence on Linux x86-64
     - Remaining limits
   * - Linux host
     - C++26 manager, native Ninja and GNU Make, installed and packaged
       consumers. See the local release log for case counts.
     - No other Linux distribution or architecture tested here.
   * - Dependencies
     - Local Conan and vcpkg packages, compiled consumers, offline
       replay, provider switching and failure cases.
     - No live registry service or system installation tested.
   * - macOS target
     - Clang produced an arm64 Mach-O object. Generated Darwin
       library commands were inspected.
     - No Apple SDK link, native execution, Homebrew or provider run.
   * - Windows target
     - Clang produced x86-64 COFF. Cross execution and unsupported
       DLL builds are rejected.
     - No Windows host, MSVC, MinGW runtime or WinGet verification.
       The manager still depends on POSIX APIs.

Use explicit Conan profiles outside Linux. Match the target triplet
and toolchain for vcpkg. Cross-object checks do not exercise platform
linkers, loaders or native process execution.

RC4 migration checks
--------------------

The Linux release run passed 47 named cases in one CTest suite.
One case runs the offline migration matrix against CMake references built
with Ninja. It covers 16 configurations across 15 projects, including
six literal imports and ten evaluated imports.

* Ninja and GNU Make each built 18 executable/configuration pairs.
  Two inputs per pair gave 72 comparisons of stdout, stderr and exit status.
* Four installed SDK consumer comparisons checked exported targets.
* Six unsupported projects had to report the expected diagnostic and
  leave the original tree unchanged.

These checks cover selected configurations. Compare your own tests and
installed consumers before switching. See :doc:`migration` for the procedure.

Earlier releases
----------------

The rc.3 suite contains 46 cases, including four C and mixed cases and
four regression cases for relocation, static linking, validation and test
discovery. It checks both migration modes, lock replay,
ambiguous project names and rollback after a late SDK copy error.
Rollback cannot guarantee atomic visibility or recovery after a crash.
The following coverage numbers are historical.

On **Linux x86-64**, v0.8.0 passed all 34 earlier cases plus
``adapters`` and ``system_providers``. The instrumented CLI covered
4,166 of 4,364 source lines (95.46%) and 12,696 of 17,183 nonthrow
branches (73.89%). Separate checks used real offline Conan and vcpkg
fixtures and a read-only apt query. No system packages were installed.

Meson, GNU Make and a configure-script fixture built static libraries
for native consumers. Autoconf regeneration remains unverified.
dnf and pacman used test doubles. Linux refusal checks leave macOS,
Windows, Homebrew and WinGet unverified. The evaluated importer has Linux x86-64
evidence on the local v0.9 candidate. Fresh CMake-only SerialXML
and AnnoTest trees matched 121 and 559 audited test identities and
results, respectively. Installed and unpacked module sources worked
in native and CMake clients after relocation. These checks used one
configuration per project, local dependency inputs and an explicit
AnnoTest diagnostic adapter. See :doc:`migration` for the commands.
The v0.7 results below are historical. See :doc:`providers` for trust and approval requirements.

The earlier v0.7.0 verification covered **Linux x86-64**. It supports controlled local
migration trials. Check each project's behavior independently using
:doc:`migration`.

* The clean Release and instrumented runs each passed 34 of 34 cases
  in one AnnoTest suite. GCC measured 3,944 of 4,143 lines (95.20%)
  and 11,858 of 16,051 nonthrow branches (73.88%) under src. The
  instrumented executable ran with the release test driver. Unit-only
  code in the driver, subsequent focused assertions, real migrations
  and archive checks are outside those figures. Untested paths include
  parts of MSVC generation and provider failures.
* SerialXML passed 121 cases and AnnoTest passed 559 with the exact
  baseline names. Native and CMake clients compiled the installed module
  sources from both relocated installations and unpacked archives.
  The AnnoTest starter registered and passed three cases on each path.
  These trials used curated manifests and the GCC toolchain below.
* The extracted CLI completed a native build without Python or CMake
  on PATH. Both Ninja and GNU Make were exercised. Real sccache remains
  unverified. Its launcher test used a stand-in.
* The CLI and AnnoTest SDK used the same experimental GCC 17
  toolchain. In the earlier audit, managed GCC 16.2.0 built and ran C++26
  ``import std;`` with its own runtime. Clang evidence covers named
  modules only.

Previous v0.6.0 provider evidence retained for context.

* First-use HTTPS acquisition was exercised for GCC, Conan and vcpkg.
  Conan and vcpkg matched upstream release hashes. The Compiler Explorer
  GCC archive was checked against the S3 multipart ETag before pinning
  SHA-256. No separate signed vendor checksum was verified. Refreshing
  these pins requires manual review.
* Real offline Conan and vcpkg consumers linked and ran with local recipes
  and ports. Replay retained provider caches. Switching in both directions
  and rollback on a version conflict were tested. Public registry resolution,
  empty-cache replay, custom triplets and cross-profile ABI compatibility
  remain unverified.

Windows and macOS are experimental and unverified. Automatic acquisition
of MSVC on Windows and Clang on macOS is unimplemented. Experimental
cl.exe command generation assumes Ninja, a configured Microsoft SDK,
POSIX-compatible paths and English include output. Its scope is basic
executables and static libraries. No actual MSVC build was verified.

Local documentation
-------------------

From the source root with Sphinx installed, run the same strictness
configured in ``.readthedocs.yaml``.

.. code-block:: sh

   sphinx-build -W --keep-going -b html docs outputs/docs-html

Open ``outputs/docs-html/index.html``. The local build does not publish
the documentation. See RELEASE.md for
the local checks and verify the archive against its SHA-256 sidecar.
