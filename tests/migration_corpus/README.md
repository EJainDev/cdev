# CMake migration regression corpus

**CMake baselines and native migrations.** The original standalone run covered 10 configurations, 13 program probes and 22 passing CTest tests. The checked-in adapter additionally compares real cdev migrations against these baselines. This opt-in corpus is separate from the existing migration matrix.

## Prepare upstream inputs once

From this directory run `python3 fetch.py` with Git and network access. It fetches the two releases listed below, verifies their commits and checks each exported archive against the original SHA-256 in run.py. The ignored upstream directory is local only. The original exports used Git 2.56.1 with default archive settings. Git compression or archive format changes can affect the digest. Reproduce the original toolchain before investigating a mismatch. For synthetic-only offline use, skip this step and select cases with `--case`.

## Run offline

Use Linux with Python 3.12+, CMake and CTest 3.21+ (tested with 3.31.6), GNU Make, cc and c++ with C++17 support. Use CMake 3.x for compatibility with the pinned upstream projects. The temporary filesystem must allow execution and symbolic links. The runner sets umask 022 and uses Unix Makefiles, Release, four build jobs, C locale and UTC. It allows 180 seconds per command. It runs trusted code in temporary directories, without OS sandboxing. Use an isolated container with no credentials or network for untrusted adapters.

```sh
python3 run.py check
python3 run.py check --case io --case install
python3 test_harness.py
```

The first command rebuilds all ten configurations. Each OK line ends with the passing test count. See baseline.json for argument vectors, both streams, status, passing test names and installed inventory. Test names are compared as sorted lists. Test console logs and timings are excluded. Probes have fixed, valid UTF-8 expectations, compared without whitespace or newline normalization. A failed command, unexpected status or stream, invalid UTF-8, absent artifact, test failure or timeout fails the run. The runner continues with other cases and exits nonzero on any failure. Only use `python3 run.py record` to deliberately replace the baseline after reviewing fixture changes. Review the resulting diff. The harness self-tests use synthetic adapter stubs and deliberate faults.

| Case | Coverage | Observations |
|---|---|---|
| io | C program, argument with a space, error path | greeting and status 7 with stderr |
| static | C++ static library and consumer | 42 |
| graph | shared C library, alias, interface include path and definitions, private isolation, two targets | 27 and 42 |
| default, loud | configure_file, Boolean and string cache entries | quiet. and two words! |
| mixed | build-time generated header, dependencies, C object library, C++17 consumer | 45 |
| install | CTest output regex, WILL_FAIL, staged binary and data | 2 tests, payload, status 2 |
| reject | valid configure-time process producing code for cmake_language(EVAL) | dynamic under CMake, proposed explicit refusal under migration |
| json | cJSON static library and independent C consumer | 19 upstream tests, JSON 42 |
| xml | TinyXML-2 static library and independent C++ consumer | 1 upstream test, XML 42 |

## Run the real cdev adapter

Set CDEV to the absolute path of a built cdev executable. Run from this directory:

```sh
CDEV=/absolute/path/to/cdev python3 run.py compare --adapter "$(pwd)/cdev_adapter.py" \
  --case io --case static --case graph --case default --case loud \
  --case install --case xml --case reject
```

The adapter explicitly chooses evaluated migration and native build/test/install. It uses an in-source relative build directory as cdev requires, with symlinks exposing the actual native binaries and archives at the harness paths. It compares test discovery against actual passing names. The reject case instead explicitly selects literal conversion and maps only the specific unsupported execute_process diagnostic to exit 42.

The eight cases above passed with CMake 4.5.1. The two outstanding **positive** cases fail rather than being mapped to rejection or silently built with CMake:

* mixed: custom generator requires absolute file dependencies and a literal output argument; the fixture also links an object library, which has no supported native representation.
* json: with CMake 4 the adapter passes CMAKE_POLICY_VERSION_MINIMUM=3.5 (without editing the pinned source). Migration then refuses the upstream explicit add_dependencies on the custom check target.

Running the adapter without case selection intentionally reports those two remaining failures. The initial CMake observations are unchanged.

## Implementing another migration adapter

1. Review the [migration guide](../../docs/migration.rst) and select the importer mode explicitly. Use a fresh disposable copy per configuration. The proposed rejection case targets the literal importer. Evaluated migration may resolve dynamic code successfully. Review this distinction before gating on the rejection case.
2. Write a trusted executable adapter for the real migration, build, test and install commands. Run `python3 run.py compare --adapter /absolute/path/to/adapter`, optionally with repeatable `--case`. The adapter receives one argument, the absolute path to request.json. Its working directory is a new temporary directory containing that file and an untouched source copy. Parse JSON and pass argv arrays, preserving spaces. The following example abbreviates absolute paths.

   ```json
   {"case":"loud","source":"/tmp/example/source","build":"/tmp/example/build","stage":"/tmp/example/stage","cache":{"LOUD":"ON","LABEL":"two words"},"configuration":"Release"}
   ```

3. Apply the indicated configuration and cache values. Invoke the actual migrator on source, then build the converted project from scratch. Fail on any unexpected error. Do not silently fall back to the original CMake build. Preserve the source headers for the two independent consumer probes. Expose runnable programs directly under build using the names in baseline.json and provide build/libcjson.a or build/libtinyxml2.a for upstream cases. Preserve runtime library resolution. The harness compiles @probe itself. For install, perform a real staged install under stage with bin/reader and share/demo/data.txt. The harness compares relative paths, modes, data digest and staged execution, excluding binary hashes.
4. Discover and run converted tests with their working directories and expected-failure semantics. On success write tests.json in the working directory as a JSON array of actual passing names (empty array for no tests), then exit 0. Never copy the expected list. Fail on skipped or failed tests. Keep any needed diagnostic logs outside the temporary directory, which is deleted after each case.
5. Review the proposed rejection policy before using it as a release gate. For an explicitly unsupported dynamic evaluation, verify the actual reason and map only that outcome to adapter exit 42 with a nonempty stderr diagnostic. Never map crashes, generic failures or missing tools to 42. Do not clean up damage before the check. A supported conversion requires revising the case policy explicitly. The rejection check compares the entire source tree before and after, including untracked sentinels, modes, symlink targets and empty directories, and requires absent build and stage paths. It does not detect transient changes, timestamps, ownership, external writes or changes elsewhere in the working directory.

## Upstream provenance

After fetching, the upstream directory contains unmodified Git source exports with license files. Both were shallow cloned from the listed tags and exported with `git archive --format=tar.gz HEAD`. The harness checks archive SHA-256 before extraction. To verify the embedded commit use `gzip -dc upstream/cJSON.tar.gz | git get-tar-commit-id` or the equivalent for tinyxml2.

* [DaveGamble/cJSON v1.7.18](https://github.com/DaveGamble/cJSON/tree/acc76239bee01d8e9c858ae2cab296704e52d916) at `acc76239bee01d8e9c858ae2cab296704e52d916`
* [leethomason/tinyxml2 10.0.0](https://github.com/leethomason/tinyxml2/tree/321ea883b7190d4e85cae5512a12e5eaa8f8731f) at `321ea883b7190d4e85cae5512a12e5eaa8f8731f`
