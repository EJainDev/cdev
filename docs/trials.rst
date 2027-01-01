SerialXML and AnnoTest
======================

Two libraries put the converter to a practical test. Could an existing
CMake project keep its test identities, then deliver a module SDK that
someone else could compile without the producer's build directory?

These earlier Linux x86-64 trials used the **EJainDev/cdev C++ manager**.
They have not been repeated for the C/C++ candidate.
Each began with a clean CMake-only tree and one trusted evaluated
conversion. No hand edits were made to the generated manifests.

.. list-table::
   :header-rows: 1

   * - Project
     - Configuration
     - Passing tests matched by name
     - Exported interfaces
   * - SerialXML
     - Debug
     - 121 of 121
     - 16
   * - AnnoTest
     - Release
     - 559 of 559
     - 33

The source comparison found all 133 SerialXML files and 246 AnnoTest
files byte-identical to their original archives. All 16 SerialXML
example and benchmark runs and 24 AnnoTest benchmark runs succeeded.
These were execution checks, not performance comparisons.

Testing the handoff
-------------------

The trial moved producer artifacts aside. Independent native and CMake
clients used both the installed SDKs and the extracted packages. They
compiled the exported interface sources afresh without relying on the
producer's binary module interfaces.

What to reproduce
-----------------

See :doc:`migration` for dependency selections and conversion commands.
These runs used local FetchContent sources, installed dependencies and
a compatible reflection toolchain. AnnoTest explicitly enabled the
diagnostic adapter for negative compilation tests. Its integration tests
still require Python. The snapshot captures one configured graph per
project. Repeat the comparison if configuration or test registration changes.

The source revisions were SerialXML
``3af6d47b328e2ff451244852b191a56762109a18`` and AnnoTest
``bda99af7cf36e556cb8481523eb0855fea0b35b8``. The checkout's PROGRESS.md
records the local evidence under ``outputs/native09/trial.v1dD5DMJ``.
