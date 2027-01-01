#!/usr/bin/env bash
set -euo pipefail
case "${1:-}" in
    cli) options=(-DBUILD_TESTING=OFF) ;;
    development) options=(-DBUILD_TESTING=ON -DAnnoTest_DIR="${AnnoTest_DIR:?}") ;;
    *) echo 'Usage: bash .github/verify.sh cli|development' >&2; exit 2 ;;
esac
export PYTHONDONTWRITEBYTECODE=1 CMAKE_BUILD_PARALLEL_LEVEL=1 CDEV_TEST_JOBS=1
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
if [[ $1 == cli ]]; then
    sphinx-build -W -j 1 -b html docs "$work/html"
    test -s "$work/html/index.html"
fi
cmake -S . -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_COMPILER="${CPP_INIT_CXX:?}" "${options[@]}"
cmake --build "$work/build"
if [[ $1 == development ]]; then
    CXX=g++ ctest --test-dir "$work/build" -j1 --no-tests=error --output-on-failure
fi
cmake --install "$work/build" --prefix "$work/stage"
if cmake --install "$work/build" --prefix "$work/stage" >"$work/reinstall.log" 2>&1; then
    echo 'Unexpected overwrite' >&2
    exit 1
fi
grep -F 'Refusing to overwrite' "$work/reinstall.log"
cpack --config "$work/build/CPackConfig.cmake" -G TGZ -B "$work"
mkdir "$work/package"
tar -xzf "$work/EJainDev-cdev-1.0.0-rc.4-Linux.tar.gz" -C "$work/package" --strip-components=1
for prefix in "$work/stage" "$work/package"; do
    cmp LICENSE "$prefix/share/doc/cdev/LICENSE"
    cmp THIRD-PARTY.md "$prefix/share/doc/cdev/THIRD-PARTY.md"
    test "$("$prefix/bin/cdev" --version)" = 'EJainDev/cdev C/C++ project manager 1.0.0-rc.4'
done
export PATH="$work/package/bin:$PATH" CXX=g++
cd "$work"
cdev -d . -p hello init --native --cpp 23
cd hello
cdev validate
cdev build
cdev run
cdev test
cdev install --prefix "$PWD/stage"
stage/bin/hello
cdev package
test -s build/native/Release/hello-0.1.0-Linux.tar.gz
