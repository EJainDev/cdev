CMake projects and editing commands
===================================

Use this workflow to keep CMake in charge of configuration, installation
and packaging. In a converted tree, append ``--cmake`` to select it.
The generated example requires CMake, a build tool, a C++23 compiler
and GoogleTest. For conversion see :doc:`migration`.

Getting started
---------------

Start in a writable directory with no existing hello project.

.. code-block:: sh

   cdev -d . -p hello init
   cd hello
   cdev configure --prefix "$PWD/stage"
   cdev build
   cdev run
   cdev test
   cdev install
   cdev package

Expect ``Hello from hello!``, two passing tests, ``stage/bin/hello`` and a TGZ
in ``build/debug``. Standard CMake works independently of the CLI.

.. code-block:: sh

   cmake --preset release
   cmake --build --preset release
   ctest --test-dir build/release

Project setup
-------------

``cdev [-d PARENT] [-p NAME] COMMAND`` defaults to the current project.
``--directory`` names the parent and ``--project`` the project folder.
Use ``--help`` for usage, ``--tools`` for PATH discovery and ``--version`` for the
CLI version. CMake detects the compiler unless overridden.

``init`` creates src, include, tests, CMakeLists.txt, CMakePresets.json and
cmake/dependencies.cmake. Existing generated paths cause an error.

* ``-l`` or ``--lib`` chooses a library. ``--no-install`` omits install, export
  and packaging. ``-c`` enables C and ``--c-version`` accepts 90, 99, 11, 17 or 23.
* ``--cpp`` or ``--cpp-version`` accepts 14, 17, 20, 23 (default) or 26.
  Older standards use GoogleTest. For 26 use Ninja, the CLI build toolchain
  and ``configure --compiler g++-16 -DAnnoTest_DIR="$AnnoTest_DIR"``.
  ``-DBUILD_TESTING=OFF`` skips generated tests.
* ``--system-min`` and ``--system-max`` override the CMake minimum and policy
  range. Choose versions compatible with the selected standard and presets.

Build and deliver
-----------------

* ``configure`` uses the debug configure preset if visible, otherwise the
  first visible preset. Without presets it uses build/debug and Debug.
  Generated presets prefer Ninja and fall back to Unix Makefiles.
  Select ``--preset NAME``, ``--build-dir DIR``, ``--config TYPE``,
  ``--compiler PATH``, ``--generator NAME``, ``--prefix DIR`` or ``-DKEY=VALUE``.
  Choose a fresh directory for compiler or generator changes.
* Repeat the same preset or build directory for subsequent operations.
  The reader supports direct configure presets in CMakePresets.json and
  CMakeUserPresets.json, single-parent binaryDir inheritance, sourceDir
  and presetName substitutions. Supply an explicit in-project build
  directory for complex binaryDir expressions. Included preset files are
  outside the reader. CMake handles cache variables and environment.
* ``build [--target NAME]`` invokes cmake --build. ``run [--target NAME] [-- ARGS...]``
  uses the File API executable path. With several programs it prefers the
  project directory name. Configure with cdev once to request this data.
  ``test [-- CTEST_ARGS...]`` fails on test failure or zero tests.
* ``clean`` invokes the native clean target after checking the cache source
  and build path. It leaves the tree in place. Native rules may regenerate
  CMake or run custom commands.
* ``install [--prefix PATH]`` honors the configured prefix unless overridden.
  Choose a writable prefix. ``package`` runs CPack in the selected build tree.
  Build before installing or packaging. No privilege escalation or publishing.

An installed library named demo exports ``demo::demo``. Point ``CMAKE_PREFIX_PATH``
at its prefix and use

.. code-block:: cmake

   find_package(demo 0.1.0 EXACT CONFIG REQUIRED)
   target_link_libraries(client PRIVATE demo::demo)

Versions
--------

``version`` reads one unconditional literal ``project(name VERSION X.Y.Z ...)``.
Use ``--set X.Y.Z``, ``--major``, ``--minor`` or ``--patch``. Increments reset
lower components. Generated CPack and package config versions derive from
the project version. Matching literal root CPack version fields and basic
package version file arguments can also be updated. Custom indirect version
logic requires manual review. Reconfigure after changes.

Dependencies
------------

Replace the example URL with a trusted local Git repository. Lookup name,
package version, Git ref and imported target are independent.

.. code-block:: sh

   cdev add SerialXML --min-version 1.0.4 --exact \
     --url file:///path/to/SerialXML --tag v1.0.4.1 \
     --link serial_xml::serial_xml --target hello
   cdev list
   cdev update SerialXML
   cdev remove SerialXML --target hello

* ``add NAME`` uses required find_package. ``--min-version V`` and ``--max-version V``
  bound a range. ``--max-exclusive`` excludes the upper end. ``-e`` or ``--exact``
  requires a minimum without a maximum. Use ``-c`` or ``--components A B`` for
  components. CMake packages implement compatibility.
* With ``--url URL`` the lookup is quiet and only a miss enables FetchContent.
  ``--force-fetch`` skips lookup. ``--tag REF`` (also ``--git-tag``), ``--git-shallow``
  and ``--source-subdir PATH`` configure Git fetching. An omitted tag leaves
  CMake's default in effect. A found package missing the requested target
  fails. Use ``--link LIB`` to override ``NAME::NAME``. Visibility defaults to
  PRIVATE. Choose ``--public`` or ``--interface`` as needed. Pass ``--target NAME``
  to avoid a selection prompt.
* ``list`` shows package declarations and links. ``update [NAME]`` resolves
  remote HEAD to a commit for Git entries even when a local package wins.
  Find-only entries report versions found by reconfiguration. Version bounds
  remain unchanged. No system package installation occurs.
* ``remove NAME [--target NAME]`` removes the selected managed link. The last
  link releases the declaration if no manual consumer is found. Hand edits
  inside marked regions invalidate ownership.

Targets and recovery
--------------------

Create source files before adding them.

.. code-block:: sh

   cdev add-target helper --lib src/helper.cpp
   cdev add-source helper src/extra.cpp
   cdev link hello helper

``add-target NAME [--lib|--executable] FILE...`` defaults to executable.
``link TARGET LIB [--public|--interface]`` defaults to PRIVATE.
``add-source TARGET FILE...`` appends private sources by default. Pass ``--public`` or ``--interface`` for propagation. ``remove-target NAME``
refuses outstanding references and leaves files intact. Use literal paths
relative to the declaring CMake directory.

Edits support unique literal declarations in the root and literal
subdirectories. Aliases, generated or conditional targets and ambiguous
ownership require manual work. The editor cannot model arbitrary CMake,
dynamic includes, generator expressions or indirect references. Use simple
literal names and paths without spaces for managed arguments. Review
custom logic separately. Changed dependencies and targets trigger configure
with the selected preset and cache overrides. On failure the editor restores
changed project files. Downloads, caches and side effects of project code
can remain. Fix the cause and configure again. Build and test separately.

Workspaces and build rules
--------------------------

Run commands at the root. Use ``list`` to locate editable targets. Register
an existing directory containing CMakeLists.txt with ``add-subdir DIR``.
``remove-subdir DIR`` removes only the root registration created by this
tool. It preserves the entire directory and refuses known external references.
Check indirect uses in custom scripts yourself.

For a root executable demo and a child directory engine containing
CMakeLists.txt, engine.cpp and include/, run::

   cdev add-subdir engine
   cdev add-target core --static --in engine engine.cpp
   cdev include-dir core include --public
   cdev define core TRACE=1 --private --when Debug
   cdev compile-option core -Wall
   cdev link demo core
   cdev graph demo
   cdev build --target core --target demo --jobs 1

Choose one of ``--static``, ``--shared``, ``--header-only``, ``--lib``
or ``--executable``. Only header-only targets may omit sources. Paths
are relative to the owning CMakeLists.txt. Include paths apply in the build
tree. Supply installation rules separately. Use ``--interface`` on
header-only targets. ``define``, ``include-dir``, ``compile-option`` and
``link-option`` each accept a target, one literal value, optional
``--private`` (default), ``--public`` or ``--interface`` and optional
``--when CONFIG``. Compile and link flags begin with a dash. Use
``depends TARGET PREREQUISITE`` for ordering between local targets.

``add PACKAGE --range '1...<2' --components core io`` selects a half-open
range. Use ``1...2`` to include the upper endpoint. The provider's version
file must implement range checks. Omit other version options with a range.
``graph [TARGET]`` follows literal unconditional link and ordering edges,
expanding each node once per root. Imported targets are leaves. CMake
resolves generator expressions and effective transitive usage requirements.

``generate TARGET STEP OUTPUT SCRIPT [INPUT ...]`` attaches a CMake script
to an existing compiled target. Use a unique step name and a plain .cpp,
.cc or .cxx file name. The script and inputs must exist in the target's
source tree. The build runs the script with absolute OUTPUT and numbered
INPUT1, INPUT2 etc. paths. For example, with a numeric value in number.txt
and the following emit.cmake next to the target declaration::

   file(READ "${INPUT1}" n)
   file(WRITE "${OUTPUT}" "int value(){return ${n};}")

run::

   cdev generate demo emit value.cpp emit.cmake number.txt
   cdev build --target emit
   cdev build

CMake tracks the script and listed inputs. Outputs live in
cdev-generated under the target's binary directory. Use configuration
independent output and separate trees for concurrent builds.

Modules
-------

Use Ninja with a module-aware compiler and CMake. For the verified
CMake 4.5.1 and GCC setup, start with ``init --cpp 26`` and configure
as above. ``add-module TARGET FILE [--private|--public]`` registers an
existing interface unit in the CXX_MODULES file set. Supply matching
install and export rules for public module sets. ``import-std TARGET``
enables CXX_MODULE_STD for targets with explicit C++23 or C++26 on CMake
4.4 or later. Handwritten projects need the appropriate experimental
CMake opt-in before project(). Compiler and standard library support
must match. Confirm with a real build. The editor never rewrites C++.

Build and test selection
------------------------

Pass ``--toolchain FILE`` at configure time in a new build tree.
Repeat ``--target NAME`` with build. Use ``--jobs N`` with build or test
for positive parallelism. Pass the same ``--config Release`` to each
operation on a multi-config generator. Use ``test --list`` for discovery,
``test --filter REGEX`` for names, ``--label REGEX`` for labels and
``--exclude REGEX`` to skip matching names. For example::

   cdev test --list
   cdev test --filter '^unit' --exclude slow --jobs 2
