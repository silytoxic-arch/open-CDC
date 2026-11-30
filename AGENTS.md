# OpenCDC Analyzer development

## Scope and architecture

OpenCDC analyzes FPGA clock-domain crossings in Verilog, SystemVerilog, VHDL, and mixed-language projects. Preserve the C++20 and CMake build, a headless CLI, and a separate Qt6 desktop application.

| Directory | Responsibility |
|---|---|
| `src/frontend` | HDL input, slang adapter, native VHDL elaboration, mixed-language linking, vendor primitive and IP interfaces |
| `src/ir`, `src/graph` | Shared word-level Design IR, flattened instance identities, and signal dependencies |
| `src/constraints`, `src/clock` | Resolve timing constraints and infer clock domains and relationships |
| `src/cdc`, `src/rules` | Trace crossings, recognize synchronizer structures, apply CDC-001 through CDC-010 and waivers |
| `src/engine` | Project import and configuration, shared analysis pipeline, strict acceptance, JSON/HTML/CSV reports |
| `src/cli`, `src/gui` | CLI automation and Qt6 presentation of the shared analysis result |

Keep Qt out of the analysis libraries and CLI. See [architecture](docs/architecture.md), [development plan](docs/development-plan.md), and [commercial readiness](docs/commercial-readiness.md) for scope and priorities.

## Changes and verification

- Check Git status and preserve in-progress work. Use a development branch and focused commits. Use PRs for review and cross-platform CI. Merge reviewed changes after the applicable checks pass.
- Reduce observed defects to small fixtures. Test the intended behavior, a negative case, and relevant boundaries. Explain semantic changes to CDC paths, domains, rules, or waivers. Preserve existing project and report formats. Update the documented acceptance policy version when its criteria change.
- Treat structural recognition, verified necessary conditions, and unverified protocol or timing assumptions as separate facts. Keep unresolved or unsupported behavior visible. Check that strict acceptance fails on known coverage gaps and invalid waivers.
- Derive vendor models from documented interfaces and pinned real project inputs. Record the upstream commit, license, part, top, configuration and original constraints. Bound protected IP models to observable, verified interfaces.
- Record commands, actual results, versions and limitations in the stage report. Run affected tests and full CTest. For changes to frontends, IR, clocks, CDC rules or vendor models, run affected real-engineering corpora and explain differences. Use failures, unsupported features and unverified platforms to delimit coverage.

## Build and test

```sh
cmake --preset macos-ci -DOPENCDC_BUILD_GUI=OFF
cmake --build --preset macos-ci-release --parallel 3
ctest --preset macos-ci-release --output-on-failure --no-tests=error

cmake --preset linux-gcc-ci -DOPENCDC_BUILD_GUI=OFF
cmake --build --preset linux-gcc-ci-release --parallel 3
ctest --preset linux-gcc-ci-release --output-on-failure --no-tests=error
```

On Windows, configure with `windows-msvc-ci`, then build and test with `windows-msvc-ci-debug` and `windows-msvc-ci-release`. Use the actual executable directory for `tools/ci/sv-corpus.sh`, `tools/ci/vhdl-corpus.sh`, `tools/ci/intel-rx-corpus.sh`, and `tools/ci/nes-repro.sh`. The [release checklist](docs/release-checklist.md) records packaging and reproducibility evidence.

## Distribution and data

Preserve Git history and customer data. Keep credentials, private designs and machine-specific settings out of commits. Product licensing, disclosure of customer inputs, and formal commercial releases require explicit authorization. Commercial claims require independent evidence that matches the claimed scope.
