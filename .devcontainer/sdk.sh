#!/usr/bin/env bash
set -euo pipefail
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
cd "$root"
fetch() {
    git init -q "$1"
    git -C "$1" fetch --quiet --depth=1 "https://github.com/EJainDev/$1.git" "$2"
    test "$(git -C "$1" rev-parse FETCH_HEAD)" = "$2"
    git -C "$1" archive "$2" | tar -xf - -C "$1"
    rm -rf "$1/.git"
}
fetch AnnoTest bda99af7cf36e556cb8481523eb0855fea0b35b8
fetch StructuralTuple 7ad88be28ceece1d6d41da72754c6cf2c969fd6d
fetch SerialXML 3af6d47b328e2ff451244852b191a56762109a18

cmake -S AnnoTest -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_COMPILER="$CPP_INIT_CXX" -DBUILD_EXAMPLES=OFF \
    -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
    -DFETCHCONTENT_SOURCE_DIR_STRUCTURAL_TUPLE="$root/StructuralTuple" \
    -DFETCHCONTENT_SOURCE_DIR_SERIAL_XML="$root/SerialXML" \
    -DCMAKE_INSTALL_PREFIX=/opt/sdk -DCMAKE_INSTALL_LIBDIR=lib
cmake --build build --target install
test -s "$AnnoTest_DIR/AnnoTestConfig.cmake"
