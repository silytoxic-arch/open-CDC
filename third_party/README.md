# Third-party components

The default analysis build pins its dependencies in `cmake/Dependencies.cmake`
and the slang build. Qt is installed separately. `patches/` holds OpenCDC's fixes
to the fetched sources, and `licenses/` holds the notice for the thread pool
embedded in slang.

| Component | Version | License | Used by | How it is obtained |
|---|---|---|---|---|
| [slang](https://github.com/MikePopoloski/slang) | v12.0 | MIT | `opencdc_frontend` (Verilog/SV preprocess, parse, elaborate) | FetchContent (git tag) |
| ├─ [fmt](https://github.com/fmtlib/fmt) | 12.2.0 (pinned by slang) | MIT | slang | fetched by slang |
| ├─ boost (unordered, regex subsets) | 1.91 (pinned by slang) | BSL-1.0 | slang | bundled / fetched by slang |
| ├─ [toml++](https://github.com/marzer/tomlplusplus) | v3.4.0 (pinned by slang) | MIT | slang | fetched by slang |
| ├─ [BS thread pool](https://github.com/bshoshany/thread-pool/tree/v5.1.0) | 5.1.0 | MIT | slang with threading enabled | header included by slang |
| ├─ [expected-lite](https://github.com/martinmoene/expected-lite) | 0.9.0 | BSL-1.0 | slang portability | header included by slang |
| [nlohmann/json](https://github.com/nlohmann/json) | v3.12.0 | MIT | `opencdc_engine` (project files, JSON result) | FetchContent (release tarball, SHA-256 pinned) |
| [CLI11](https://github.com/CLIUtils/CLI11) | v2.5.0 | BSD-3-Clause | `opencdc` CLI | FetchContent (git tag) |
| [Catch2](https://github.com/catchorg/Catch2) | v3.16.0 | BSL-1.0 | unit tests only | FetchContent (git tag) |
| [Qt](https://www.qt.io/) | ≥ 6.5 (CI: 6.8.3) | LGPL-3.0 (open source edition) | `opencdc-gui` only | installed separately, found with `find_package(Qt6)` |

## Patches

`third_party/patches/<dependency>-NNNN-*.patch` are OpenCDC's fixes to a
dependency, applied by `cmake/ApplyPatches.cmake` right after the sources are
fetched or located through `FETCHCONTENT_SOURCE_DIR_<NAME>`. Patch paths are
relative to the dependency directory, including when an extracted archive sits
inside another Git checkout. Applying is idempotent. A patch that no longer
applies stops configuration.

| Patch | Fixes |
|---|---|
| `slang-0001-implicit-parameter-type-from-defparam.patch` | An implicitly typed parameter without a default value whose value is set by a `defparam` (`parameter [9:0] P;`, `parameter P;`, `parameter signed P;`) got the error type, so every reference to it evaluated as invalid without a diagnostic (registers that depend on it were lost). It now takes the declared range and signing, or else the type of the value (IEEE 1800-2017 6.20.2). Found in MiSTer-devel/NES_MiSTer. |
| `slang-0002-preserve-packed-array-types.patch` | Backports the upstream type changes that preserve declared bounds on signed packed element selects, resolve signedness through typedefs, and distinguish signed arrays from arrays of signed elements. [Bounds](https://github.com/MikePopoloski/slang/commit/a8449ecd31a74e3ea0aed09a11136a44f54abb1f) · [Typedef selects](https://github.com/MikePopoloski/slang/commit/dd27c56b63becc9ca52fc94722915c8a763b29c2) · [Array signedness](https://github.com/MikePopoloski/slang/commit/6e096aa65e5b00f1943822f3b8cfd308e6b9457e) · [Type matching](https://github.com/MikePopoloski/slang/commit/4222e8f30cad030ae67d8f9070e9765510ab0192) |

## Licensing notes

* The installed `licenses/` directory includes the terms from OpenCDC's
  fetched analysis dependencies and the BS thread pool notice when threading
  is enabled. The thread pool text is from the [v5.1.0 upstream license](https://github.com/bshoshany/thread-pool/blob/v5.1.0/LICENSE.txt).
  OpenCDC does not ship its test-only Catch2 dependency.
* Qt is linked dynamically and only by the GUI. Review the licensing,
  notices, corresponding source and library replacement requirements for the
  actual Qt runtime and plugins before distributing a GUI build. See the
  [Qt distribution obligations](https://www.qt.io/development/open-source-lgpl-obligations).
* No GPL-licensed component is linked into OpenCDC. Any future VHDL frontend
  must keep this property (see docs/architecture.md §2.3).
* The analysis libraries (`opencdc_core`, `opencdc_frontend`, `opencdc_engine`)
  and the CLI are checked at configure time to not depend on Qt
  (`cmake/NoQtInCore.cmake`).

## Building offline

Use a checkout of the pinned revision or extract the corresponding source
archive. Set each `FETCHCONTENT_SOURCE_DIR_<NAME>` to the directory containing
that dependency's source. For example:

```
cmake --preset windows-msvc -DFETCHCONTENT_SOURCE_DIR_SLANG=D:/mirror/slang ^
      -DFETCHCONTENT_SOURCE_DIR_CLI11=D:/mirror/CLI11 ...
```
