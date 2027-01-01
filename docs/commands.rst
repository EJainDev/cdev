Command reference
=================

Run ``cdev [-d PARENT] [-p PROJECT] COMMAND [OPTIONS]`` from a project
or name its parent and directory. Use ``--help`` for the synopsis,
``--version`` for the CLI release and ``--tools`` for tool discovery.
``version`` without dashes reads the project version.

A project with ``cdev.toml`` uses the native workflow. Use ``--cmake``
to operate on retained CMake files. The :doc:`cmake` reference covers
presets, CMake cache arguments, source edits, dependency edits, target
visibility, modules, generators and recovery.

Create and inspect
------------------

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Command
     - Effect
   * - ``init --native --c [--lib] [--std 11|17|23]``
     - Create a C executable or static library. Default C17. For mixed projects see :doc:`native`.
   * - ``init --native [--lib] [--cpp N]``
     - Create an executable with a smoke test or a static library in an empty directory. Standards 17, 20, 23, 26. Default 26.
   * - ``init [--lib] [--cpp N] [-c] [--no-install]``
     - Generate CMake files. Default C++23. See :doc:`cmake` for C and policy settings.
   * - ``migrate [--trust-cmake] [--config NAME] [-DKEY=VALUE] [--fetch NAME=DIR] [--snapshot] [--test-adapter]``
     - Evaluate trusted scripts after confirmation. CI needs explicit trust. See :doc:`migration` for the security boundary and snapshot limits.
   * - ``migrate --literal [--no-tests] [--option NAME=ON|OFF] [--cmake-version 4.3|4.4]``
     - Convert supported literal CMake input. See :doc:`migration` for the limited test exclusion.
   * - ``validate``
     - Read and check the native workspace without compiling.
   * - ``graph [TARGET]``
     - Inspect target kinds and links.
   * - ``version [--set X.Y.Z | --major | --minor | --patch]``
     - Read or edit the project version.

Native build cycle
------------------

Use the same ``--config TYPE``, ``--profile NAME`` and ``--build-dir DIR``
throughout a build cycle. Run, test and clean check the recorded profile
even when you specify a build directory. The default is ``build/native/Release``.
See :ref:`executors` for compiler selection, cache launchers and profiles.

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Command
     - Effect
   * - ``configure [--cc PATH] [--compiler PATH] [--executor ninja|make]``
     - Resolve requirements, generate build files and a compilation database.
   * - ``build [--target NAME] [--jobs N]``
     - Regenerate and build. Repeat the target option for a subset. Default one job.
   * - ``run [--target NAME] [-- ARGS...]``
     - Execute a built program. Select one if ambiguous.
   * - ``test [--list] [--jobs N] [-- ARGS...]``
     - Discover or run tests. Combine ``--filter REGEX``, ``--exclude REGEX`` and ``--label REGEX``. See :ref:`native-tests` for CTest.
   * - ``clean``
     - Invoke the executor's clean rule.
   * - ``install [--prefix DIR]``
     - Stage built artifacts. Default to the build tree's install directory.
   * - ``package``
     - Create a Linux tar.gz under the build directory.

Native dependencies
-------------------

* ``list`` shows declared links, dependency keys and versions.
* ``sync [--provider conan|vcpkg] [--locked]`` resolves requirements.
  Use ``--locked`` with configure or build to require a matching resolution.
  Use ``--offline`` for locked sync, configure, build or lint without acquisition.
* ``sync --provider apt|dnf|pacman|brew|winget --plan`` previews a system request. See :doc:`providers` for approval and platform limits.
* ``add KEY --package NAME --version V --link TARGET --target CONSUMER``
  requests a package. See :doc:`providers` for other sources and options.
* ``update [KEY]`` refreshes resolution. Use ``update KEY --version V``
  or ``update KEY --ref REF`` to change a requirement.
* ``remove KEY`` removes a dependency. Check hand-written links first.

Quality and local tools
-----------------------

* ``format [--check]`` edits files by default. ``lint [--fix]`` reports
  diagnostics by default. Both accept repeated ``--target NAME`` or
  ``--path PATH``. See :ref:`quality`.
* ``toolchain list``, ``toolchain show [--compiler PATH]``,
  ``toolchain show --c [--cc PATH]``,
  ``toolchain install VERSION``, ``toolchain use VERSION|system`` and
  ``toolchain remove VERSION`` manage compiler selection. See :ref:`managed-tools`.
* ``cache stats [ccache|sccache]`` and ``cache reset [ccache|sccache]``
  inspect or zero launcher statistics. Default ccache.
