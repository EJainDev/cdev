How a build works
=================

The C++26 CLI selects a workflow in the project directory. Its language
standard is independent of the one your project requests. The starter in
:doc:`start` builds C++23 code.

.. code-block:: text

   cdev.toml       → workspace and targets → Ninja or GNU Make → outputs
   CMakeLists.txt  → CMake configuration   → chosen generator  → outputs

Native path
-----------

#. **Describe.** The manifest declares a project and optionally workspace
   members, targets, tests and dependencies. ``cdev validate`` checks the
   model. ``cdev graph`` displays targets and their relationships.
#. **Resolve.** The compiler, configuration and profile affect dependency
   identity. ``cdev sync`` records resolutions. See :doc:`providers` for
   what the lock protects and what still needs a cache.
#. **Build.** Ninja or GNU Make schedules the compiler, archiver and linker.
   Native builds do not require a generated CMake project. Dependencies
   and test adapters can still invoke other build systems.
#. **Exercise.** Build before running or testing. Use ``cdev test --list``
   to inspect test selection. Keep configuration, profile and build
   directory consistent across commands.
#. **Distribute.** Test the installed prefix separately from the build
   tree. For module SDKs, consumers compile exported interface sources
   with their own compatible toolchain. See :doc:`trials`.

CMake path
----------

An existing CMake project keeps its configuration, generator and install
rules. CTest and CPack handle tests and packaging. Where both descriptions
exist, select CMake with ``--cmake`` and use a separate build directory.

:doc:`migration` describes a one-time conversion. Editing CMake rules
after conversion does not update the native manifest.

Trust boundary
--------------

Read manifests and scripts before building. Pinning inputs and requesting
offline resolution do not sandbox code. Compiler wrappers, dependency
recipes, generators and tests can run with your permissions.
