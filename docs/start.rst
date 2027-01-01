Install and start
=================

Choose one installation method
------------------------------

Use this checkout or **EJainDev-cdev-1.0.0-rc.4-Linux.tar.gz**.
The source archive is **EJainDev-cdev-1.0.0-rc.4-source.tar.gz**.
Use Bash and stop if a command fails. Unrelated AWS and coding-agent
tools also use the command name. Choose a fresh prefix for each install.
The packaged executable requires a host loader with libjson-c.so.5,
libgcc_s.so.1, libc.so.6, libm.so.6 and libstdc++.so.6. Check for
GLIBC_2.38, GLIBCXX_3.4.35 and CXXABI_1.3.15 symbol versions. If the
host runtime is older, build locally with compatible tools. See
THIRD-PARTY.md in the checkout or under share/doc/cdev.

**From source.** Start at the checkout root. If using the source tarball,
set ``archive`` to its absolute path and verify the sidecar against a trusted
digest first. It contains files at the archive root, so unpack it into
an empty directory without stripping a path component.

.. code-block:: sh

   (cd "$(dirname "$archive")" && sha256sum -c "$(basename "$archive").sha256") || exit 1
   source_dir=$(mktemp -d)
   tar -xzf "$archive" -C "$source_dir"
   cd "$source_dir"

Build with a C++26 compiler, CMake 4.4
or 4.5, Ninja and json-c development files. Adjust the compiler path.

.. code-block:: sh

   work=$(mktemp -d)
   cmake -S . -B "$work/cli" -G Ninja -DCMAKE_BUILD_TYPE=Release \
     -DCMAKE_CXX_COMPILER=g++-16 -DBUILD_TESTING=OFF
   cmake --build "$work/cli" --target cdev -j1
   cmake --install "$work/cli" --prefix "$work/tools"

**From the Linux binary archive.** Verify its trusted checksum first.
Set ``archive`` to the absolute path of the **Linux** tarball. Compare the
sidecar digest with a separately trusted copy. Strip the single enclosing
directory when extracting into a fresh private prefix.

.. code-block:: sh

   work=$(mktemp -d)
   (cd "$(dirname "$archive")" && sha256sum -c "$(basename "$archive").sha256") || exit 1
   mkdir "$work/tools"
   tar -xzf "$archive" --strip-components=1 -C "$work/tools"

**Check the result.** In a Bash session, check the absolute path first.
Both versions must read ``EJainDev/cdev C/C++ project manager 1.0.0-rc.4``.
Stop on any mismatch. Keep this shell open for the tutorial.

.. code-block:: sh

   "$work/tools/bin/cdev" --version
   export PATH="$work/tools/bin:$PATH"
   hash -r
   test "$(command -v cdev)" = "$work/tools/bin/cdev" || exit 1
   cdev --version
   cdev --tools

Build your first application
----------------------------

Use an installed C++23 GCC, binutils, Ninja, tar and gzip. This example
needs neither CMake nor Python. Without an explicit compiler, a fresh
native configuration can prompt to download :ref:`managed-tools`.

.. code-block:: sh

   cd "$work"
   export CXX=g++
   cdev -d . -p hello init --native --cpp 23
   cd hello
   cdev validate
   cdev build
   cdev run
   cdev test
   cdev install --prefix "$PWD/stage"
   stage/bin/hello
   cdev package

The starter exits successfully without printing. Look for ``smoke passed 0``
and ``build/native/Release/hello-0.1.0-Linux.tar.gz``. Edit ``src/main.cpp``
and run ``cdev build`` again before running or testing. The install
prefix and the package are separate outputs.

The generated manifest relies on source discovery and an implicit executable.

.. code-block:: toml

   [project]
   name = "hello"
   version = "0.1.0"
   standard = 23

   [tests.smoke]
   target = "hello"

See :doc:`native` to add libraries, generators and tests.

Build and test cdev with AnnoTest
---------------------------------

Return to the source root and use the build prerequisites above.
Put the compiler runtime on the loader search path.

For the full Linux test build use GCC 16+ with reflection and standard
library modules. Set ``AnnoTest_DIR`` to the directory containing the
matching AnnoTest 1.0.0 SDK's ``AnnoTestConfig.cmake``. The suite also
uses Python 3.12+, GCC with C23 support, Git, Meson, GoogleTest, GNU Make 4.3+, ccache, clang-format,
clang-tidy, Clang with matching clang-scan-deps, llvm-ar, readelf and
pkg-config.

.. code-block:: sh

   export CMAKE_BUILD_PARALLEL_LEVEL=1 CDEV_TEST_JOBS=1
   export CPP_INIT_CXX="$(command -v g++-16)"
   cmake -S . -B out -G Ninja -DCMAKE_BUILD_TYPE=Release \
     -DCMAKE_CXX_COMPILER="$CPP_INIT_CXX" -DAnnoTest_DIR="$AnnoTest_DIR"
   cmake --build out
   CXX=g++ ctest --test-dir out -j1 --output-on-failure
   cmake --install out --prefix "$PWD/stage"
   "$PWD/stage/bin/cdev" --version
   export PATH="$PWD/stage/bin:$PATH"
   hash -r
   test "$(command -v cdev)" = "$PWD/stage/bin/cdev" || exit 1
   cdev --version
   (cd out && cpack -G TGZ)

The verified Linux build uses AnnoTest v1.0.0 from published commit
bda99af7cf36e556cb8481523eb0855fea0b35b8. Build the SDK and CLI with the
same compiler and libstdc++ runtime. The local release check reuses a matching
private SDK built from the pinned Git archives.
