Moving from cpp-init
====================

.. warning::

   Use the verified :doc:`start` binary in a copy. Keep the old CLI
   and working tree for rollback. Never run both tools concurrently.
   ``cdev migrate`` converts CMake projects. Do not use it to rename an
   existing native manifest.

Before switching
----------------

#. Record the working compiler, profiles, dependency lock, target graph
   and passing test names. Keep the old CLI and a complete working copy.
#. Make an independent copy including workspace members, local dependency
   sources and any ``cpp-init-migration/`` assets. Avoid shared writable
   caches or install prefixes during comparison.
#. Check for conflicting old and new files in each directory. Stop if
   both exist, or if a path is a symlink. Compare the contents manually.

Trial in the copy
-----------------

A lone ``cpp-init.toml`` or ``cpp-init.lock`` stays in place. First try
the commands below without renaming anything. To switch names, move each
manifest to ``cdev.toml`` and the workspace lock to ``cdev.lock`` in the
copy, with both tools stopped. Preserve all explicit migration asset
paths. Update scripts and CI. Repeat the checks in a fresh build tree.
The local provider directory changes from ``.cpp-init`` to ``.cdev-cpp``
with the lock name. Retain old inputs until you have verified replay.

The default managed tool directory is now ``EJainDev/cdev-cpp`` under
``$XDG_DATA_HOME`` or ``~/.local/share``. To use an existing trusted
catalog, set ``CDEV_HOME`` to its absolute directory. ``CPP_INIT_HOME``
remains a fallback. Conflicting overrides fail on managed tool access.
If the old default data directory contains ``catalog.json`` or
``selected-gcc``, choose a directory explicitly. No private catalog is
automatically imported. To keep using the old selection, for example,
point ``CDEV_HOME`` at ``~/.local/share/cpp-init`` using the expanded
absolute path (adjust for XDG settings).

New native SDKs write ``lib/cdev`` metadata. A lone ``lib/cpp-init``
record is readable. Install into a fresh prefix to keep each generation
separate. Reconfigure older build directories before using a different
executor. Legacy CMake edit blocks retain their checksums and spelling.
Mixing both marker styles in one editable project is rejected.

The locked example assumes an existing matching lock entry.

.. code-block:: sh

   cdev validate
   cdev graph
   cdev build --locked --build-dir build/upgrade
   cdev test --list --build-dir build/upgrade
   cdev test --build-dir build/upgrade

For a dependency-free project without a lock, omit ``--locked``.
If locked replay fails, investigate the changed inputs before any new
sync. Compare test identities, installed consumers and package contents.
Keep the original checkout intact until those checks pass. To roll back,
return to that checkout with its original CLI and toolchain.
