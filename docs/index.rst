cdev for C and C++ projects
===========================

.. image:: _static/banner.svg
   :alt: cdev — three targets converge into a C++ package
   :width: 100%

Build a program, run its tests and give someone else a working package.
Choose a native manifest for a new project or keep your CMake workflow.
Compare both on a copy before deciding to migrate.

.. note::

   **EJainDev/cdev 1.0.0-rc.4** is a Linux x86-64 candidate.
   Check the executable identity in :doc:`start` before using it.

Where should I start?
---------------------

* **My first program.** :doc:`start` takes you from an isolated installation
  to a passing smoke test and a tarball.
* **I maintain a library.** :doc:`native` covers targets, modules and SDK
  exports. :doc:`providers` shows how another project consumes them.
* **I use CMake.** :doc:`cmake` keeps your presets. :doc:`migration` explains
  what conversion captures and when to keep the original build.
* **I already use cpp-init.** Read :doc:`upgrade` before changing files.

.. toctree::
   :caption: Getting started
   :maxdepth: 1

   start
   upgrade
   architecture

.. toctree::
   :caption: Building and shipping
   :maxdepth: 1

   commands
   native
   providers
   cmake

.. toctree::
   :caption: Migration and evidence
   :maxdepth: 1

   migration
   trials
   limits
