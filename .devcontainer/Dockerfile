FROM gcc:16.2.0-trixie@sha256:5738433af0b366a8cd0108c4e009c92c252d10c1123ac5383fd63133a670d1cf AS cli

RUN test "$(uname -m)" = x86_64 && test "$(g++ -dumpfullversion)" = 16.2.0 \
    && apt-get update && apt-get install -y --no-install-recommends \
       ca-certificates curl git libjson-c-dev ninja-build pkg-config python3-sphinx \
    && rm -rf /var/lib/apt/lists/* \
    && curl -fsSL --retry 3 https://github.com/Kitware/CMake/releases/download/v4.4.3/cmake-4.4.3-linux-x86_64.sh -o /tmp/cmake.sh \
    && echo '6decbd2f268e48ed405c5b40563b0334c903209e61fe4ecad460b00c60b27e79  /tmp/cmake.sh' | sha256sum -c - \
    && bash /tmp/cmake.sh --skip-license --prefix=/usr/local && rm /tmp/cmake.sh \
    && ln -sf /usr/local/bin/g++ /usr/local/bin/g++-16 \
    && useradd --create-home --shell /bin/bash developer

ENV CXX=g++ CPP_INIT_CXX=/usr/local/bin/g++-16 CMAKE_BUILD_PARALLEL_LEVEL=1 CDEV_TEST_JOBS=1
USER developer
WORKDIR /workspaces/cdev

FROM cli AS development
USER root
# Clang is a fixture dependency. GCC builds both the SDK and cdev.
RUN apt-get update && apt-get install -y --no-install-recommends \
    ccache clang clang-format clang-tidy clang-tools libgtest-dev llvm meson \
    && rm -rf /var/lib/apt/lists/*
ENV AnnoTest_DIR=/opt/sdk/lib/cmake/AnnoTest
RUN --mount=type=bind,source=sdk.sh,target=/tmp/sdk.sh bash /tmp/sdk.sh
USER developer
