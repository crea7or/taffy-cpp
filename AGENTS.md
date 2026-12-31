# Developing taffy-cpp

## Project goals

taffy-cpp is a standalone C++20 static library for application UI layout. The CMake
target and package are `taffy-cpp`. The C++ namespace is `taffy`. Keep the core
small, portable and dependent only on the C++ standard library. The default
build must work offline without gpui-cpp, Rust, Python or code generation.

- Prioritize Flexbox, Block, Grid, measured content and incremental tree updates.
  Keep RTL out of scope for now. Reverse flex directions and wrapping are supported.
- Leave text shaping, rendering, clipping, scrolling and pixel snapping to the host.
  Keep framework-specific behavior in the optional adapter.
- Use [README.md](README.md) for the public contract, examples, scope and direct
  benchmarks. Consult [docs/GPUIC.md](docs/GPUIC.md) for integration and
  [docs/PROVENANCE.md](docs/PROVENANCE.md) for reference data and exclusions.

## Code and ownership

Follow the C++ Core Guidelines. Prefer value types, RAII, explicit ownership,
checked public inputs and standard exceptions. Keep implementation details out
of the public API. Use the supplied `.clang-format` and `.clang-tidy` on project
sources and headers. Review diagnostics individually. Preserve intentional
borrowing, readable numeric test data and tests of throwing operations.
Do not silence entire checks or apply automated fixes to third-party code.
Repository builds treat compiler warnings as errors. Fix diagnostics in project
code and keep the policy private to our targets so it does not affect consumers
or the external gpui-cpp comparison engine.

| Area | Responsibility |
| --- | --- |
| [Public headers](include/taffy) | Styles, geometry, node IDs, tree API and typed contexts |
| [Tree](src/tree.cpp) | Validation, lifecycle, structural edits, invalidation and root reuse |
| [Shared internals](src/internal.hpp) and [layout](src/layout.cpp) | Constraints, measurement, caches, offsets and absolute positioning |
| [Flex](src/flex.cpp), [Block](src/block.cpp), [Grid](src/grid.cpp) | Layout algorithms and specialized fast paths |
| [Adapter](integration/gpuic/adapter.hpp) | Retained host synchronization and geometry writeback |

## Invariants to preserve

- A tree owns its nodes and contexts. Validate the complete `NodeId`, including
  owner and generation. Storage indices can be reused. Reacquire borrowed views
  after edits, reservation or layout. Synchronize access to each tree externally.
- Validate structural changes before detaching children. Reject duplicates and
  cycles. Reparenting invalidates both ancestor paths. Stop repeated invalidation
  at an already cleared ancestor only when its probe cache is empty too.
- Only a successful layout of the same clean root with identical available
  space may skip descendant positioning entirely. A cached child size alone
  cannot establish correct offsets. Test root switches, static wrappers, hidden
  children and absolute descendants whose containing block is outside a subtree.
- Measurement callbacks are synchronous and may run multiple times or be skipped.
  Distinguish intrinsic probes from final measurements. A width-only result
  cannot answer a height or baseline query. Retain probes needed by the current
  computation. Reject reentrant edits and clear invalid cached state on failure.
  Call `mark_dirty` when external content, fonts or measurement policy change.
- Preserve unrounded logical coordinates. Use `std::isfinite` for unbounded
  track limits. Subtracting infinity from itself raises `FE_INVALID`.
  Keep the 128-level nesting guard and documented grid bounds consistent.

## Build and test

Use CMake 3.20 or newer, C++20 and exceptions. Compile with **one job**.
Wait for competing compilation to finish before running tests or benchmarks.
For implementation work, finish the code, add regression tests, run the suite,
fix discrepancies and rerun affected checks. Run commands from the project root.

The full suite below uses Git and CMake FetchContent to download [gpui-cpp v0.0.1](https://github.com/crea7or/gpui-cpp/tree/v0.0.1).
For offline integration tests, replace `-DTAFFY_FETCH_GPUI=ON` with `-DGPUIC_ROOT=/path/to/gpui-cpp`.
For standalone tests, omit both options in a fresh build directory.

```sh
cmake -S . -B build/check -DTAFFY_FETCH_GPUI=ON -DCMAKE_BUILD_TYPE=Release -DTAFFY_BUILD_TESTS=ON -DTAFFY_BUILD_EXAMPLES=ON
cmake --build build/check --config Release --parallel 1
ctest --test-dir build/check -C Release --parallel 1 --output-on-failure --no-tests=error
```

- Clear an old checkout override
  with `-UGPUIC_ROOT`. At v0.0.1, expect eight standalone checks including four
  examples, or eleven with `gpuic_fixtures`, `adapter` and `weighted_rows`.
- Cover fixes with focused cases in [tests](tests). Compare retained edits and
  warm calls with fresh computations. Check geometry, baselines, content extents,
  invalid inputs, callback failures and cache invalidation as applicable.
- Rust Taffy 0.17.0 is the differential reference. The v0.0.1 suite replays
  3,050 cases and 120 retained-tree snapshots. Compare unrounded fields within
  0.001 logical pixels. Inspect [excluded cases](tests/fixtures/excluded.tsv)
  when extending support. Follow the provenance guide to regenerate fixtures.
  Never regenerate expectations just to make failures pass.
- For release checks, test Windows and Linux, including Linux ASan and UBSan.
  Deep instrumented tests may need a larger stack. Verify both source inclusion
  and a relocated installation with [the consumer](tests/consumer). Follow the
  [CI workflow](.github/workflows/ci.yml) for the exact commands. Distinguish
  local checks from hosted CI and full host application tests.

## GPUIC integration

GPUIC is released as gpui-cpp. Treat the fetched sources and any external host
checkout as read-only. Keep changes here. Use an isolated disposable host copy
for experiments that require replacing the host engine. Read fixtures from the
test checkout and retain its license. Do not vendor copies or install the adapter
as part of the core library.

Keep one adapter per independent root across frames. Invalidate measurements
when the host revision changes. Preserve weighted rows, caps, spans, gaps,
visibility, responsive updates and viewport behavior. Compare against the native
engine in tests. Do not reintroduce a native fallback into the adapter.

## Performance work

- Protect constant-time clean root hits, width-only nested grid probes,
  incremental regular-table rows, bulk child moves and on-demand storage.
  Check general layouts alongside specialized cases.
- Use matching retained trees for toolbar, settings, measured inbox, nested cards,
  large tables and weighted grids. Measure unchanged, rotating widths and one-leaf
  edits separately. Verify every node's geometry before timing.
- Follow the README benchmark method. Rotate execution order, warm up, use
  repeated batches and median results, and discard runs interrupted by builds.
  Measure retained heap and per-update allocations separately from timing.
  Separate direct C++ versus Rust from native GPUIC versus the retained adapter.
- Favor repeatable gains around 10% or more. Report regressions and memory costs.
  Profile nested-card edits and adapter resize synchronization before adding
  complexity. Stop when the measured benefit no longer justifies the change.

## Release hygiene

Keep public documentation portable. Keep build products, local results, internal
notes and plans in ignored directories. Preserve unrelated work and review both
staged and unstaged changes. Keep the version consistent across CMake, README,
changelog and the consumer's exact package request. Preserve the project MIT
license and attribution on adapted tests. Verify the installed license.

Use source checkout and CMake installation. Do not add ZIP packaging or release
archives. Commit, tag, push or publish only when explicitly requested.
