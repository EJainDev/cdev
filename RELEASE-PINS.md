# Test SDK pins

Build a private AnnoTest 1.0.0 SDK from the exact source revisions below
with the same compiler and runtime as cdev. Use clean Git archives.
The [AnnoTest release](https://github.com/EJainDev/AnnoTest/releases/tag/v1.0.0)
uses commit `bda99af7cf36e556cb8481523eb0855fea0b35b8`. Its dependencies are
StructuralTuple `7ad88be28ceece1d6d41da72754c6cf2c969fd6d` and
SerialXML `3af6d47b328e2ff451244852b191a56762109a18`.

Set `AnnoTest_DIR` to the directory holding the resulting AnnoTestConfig.cmake.
A prebuilt SDK from a different GCC runtime can be ABI-incompatible.
The CLI-only build with `BUILD_TESTING=OFF` does not require this SDK.

## GCC development container and CI

On Linux x86-64 with Docker BuildKit, run these commands from the checkout.
The CLI target includes the documentation tools. The development target adds
the SDK and integration tools. Clang is used only by test fixtures.

```sh
for target in cli development; do
  docker build --target "$target" -t "cdev:$target" .devcontainer || exit 1
  docker run --rm --network none -v "$PWD:/workspaces/cdev:ro" \
    "cdev:$target" bash .github/verify.sh "$target" || exit 1
done
```

The Dev Containers configuration selects the development target. Inside it,
run `bash .github/verify.sh development` from the checkout. The image pins GCC
16.2.0 by digest, checks the CMake 4.4.3 installer by SHA-256 and builds the
three exact Git revisions above. Debian support packages follow trixie updates.
