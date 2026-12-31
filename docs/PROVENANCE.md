# Test coverage and reference data

## Test notices

[Selected handwritten tests](../tests/hand_written.cpp) carry their MIT notice in the file header. Keep it with the adapted tests. The optional gpui-cpp fixtures remain in their [MIT-licensed repository](https://github.com/crea7or/gpui-cpp/blob/v0.0.1/LICENSE). CMake installs the library, public headers, package configuration and project license. Tests and reference tools are separate from that installation.

## Differential fixtures

The fixture generator uses a separate checkout of [Rust Taffy 0.17.0](https://github.com/DioxusLabs/taffy/tree/c74da34971bf2dceb597dedb937e7dbbf83a96dc). Building the library and replaying the bundled tests require only CMake and a C++20 compiler.

The pinned snapshot has 7,360 XML files including optional Grid Lanes. The exporter classifies each input before running Rust. [The replay data](../tests/fixtures/taffy.txt) contains 3,050 supported-input cases. There are 506 block, 26 block/flex, 28 block/grid, 1,322 flex, 1,088 grid, 22 grid/flex and 58 leaf cases. The [4,310 exclusions](../tests/fixtures/excluded.tsv) list the first unsupported feature for each file, including 3,352 RTL and 476 Grid Lanes files.

All 3,050 cases are field-level comparisons. Each node records unrounded x, y, width, height, four padding edges, four border edges, two scrollbar dimensions and order. The parent index and typed style tokens follow. Each case header supplies the original XML path, viewport constraints and preorder node count. Text tokens encode run lengths for the upstream fixed-width measurement model. The runner rejects missing cases, malformed rows and non-finite comparisons. It accepts a maximum absolute difference of 0.001 px. The Rust engine computes the expected values directly, independent of the browser-rounded expectations in the XML.

Rust's public unrounded layout does not expose first baselines. The handwritten cases check them separately. The replay does not compare margins, detailed track output, full scrollable overflow, pixel rounding or all handwritten Rust tests. Treat the results as coverage of the listed fields and inputs.

## Differences from Rust

Flex items with `content-box` sizing, an aspect ratio and padding or border intentionally differ from Rust Taffy 0.17.0. Rust applies the ratio to the outer size in its flex algorithm. taffy-cpp applies it to the content box, as browsers do. The regression case in [core.cpp](../tests/core.cpp) uses sizes measured in Microsoft Edge 159. For a stretched item with ratio 2, 20 px of horizontal padding, 10 px of vertical padding and a 1 px border in a 200 by 100 row, Edge gives 198 by 100 and Rust gives 200 by 100. The replay data has no such case, so the fixtures are unaffected.

Other rules for flex items with an aspect ratio also follow Edge where Rust differs. Stretching gives a definite cross size only on a single line. A definite cross size bounds the automatic minimum through the ratio. Columns without a width are sized from item content before the items flex. The regression cases in core.cpp record these results. Some combinations of padding with explicit minimum or maximum sizes still differ from Edge.

## Retained updates

[The generator](../tools/reference/randomized.py) uses seed 170 and the same Rust helper to create 24 Flexbox, Block and Grid trees with five snapshots each. The C++ runner edits the same nodes and compares both the updated layout and a repeated call to fresh unrounded Rust results. These 120 snapshots are separate from the XML suite.

## Excluded inputs

The remaining exclusions reflect the lightweight scope in [the documented feature set](../README.md#scope-and-limits).

| Remaining features | Cases | GPUIC assessment |
| --- | ---: | --- |
| Directional layout | 3,352 | No direction field on the host layout. Reverse flex and wrap are tested separately. |
| Grid Lanes | 476 | Outside conventional grid and dense placement. |
| Float and clear | 246 | Outside normal block flow. |
| Sizing keywords | 68 | Explicit CSS stretch and fit-content sizes differ from the host's item alignment and measured content. Host stretch and bounded rows have direct tests. |
| Balance and flex line count | 68 | The host uses wrap and reverse wrap. |
| Containment, flow-root and text alignment | 50 | Host clipping, scrolling and text measurement have separate contracts. |
| Auto-repeat, named lines or placement, cyclic implicit tracks | 50 | The host uses counted templates, numeric placement and explicit track lists. |

The adapter checks also cover oversized automatic spans, explicit placement past the final column, the host's 4,096-row span bound, repeated rows and caps above and below content height. The C++ tree keeps its own signed placement and span semantics. The private adapter handles host limits. The tests do not establish full GPUIC frame lifecycle parity.

## Refreshing the reference data

Only maintainers refreshing fixtures need Git, Python 3.10 or later, and a Rust toolchain with Cargo supporting the pinned release. Run from the project root with a clean checkout at `build/upstream`. Skip the clone if that checkout already exists.

```sh
git clone --depth 1 --branch v0.17.0 https://github.com/DioxusLabs/taffy.git build/upstream
python tools/reference/refresh.py --prepare
cargo fetch --locked --manifest-path build/reference/Cargo.toml
python tools/reference/refresh.py
python tools/reference/randomized.py
```

[refresh.py](../tools/reference/refresh.py) verifies the revision and builds a temporary helper from the upstream XML parser, the upstream test measurement crate and [export.rs](../tools/reference/export.rs). The helper runs offline with the [pinned dependency lockfile](../tools/reference/Cargo.lock) after the initial fetch. Review any classification and result changes, then run CTest. An optional substring after the fixture directory filters a single replay, for example `reference tests/fixtures flex_basis_min_content_row`.

## GPUIC and GPUI

With `TAFFY_FETCH_GPUI=ON` or `GPUIC_ROOT` set, [weighted_rows.cpp](../tests/weighted_rows.cpp) builds GPUIC's own `Layout::compute` from the local checkout. Only this optional test executable compiles GPUIC's layout and UI source files. It compares independently computed bounds and ascents at every node, plus content height and scroll offset for viewports, with an absolute tolerance below 0.001 logical px. Scenarios include unequal weights, sequential caps, gaps, spanning and implicit rows, zero weights, templates, measured text, retained updates, nested grids, empty tracks, and a 96-case fractional distribution matrix. It also checks invalid weights on both paths.

The [private adapter](GPUIC.md) tests use [gpui-cpp v0.0.1](https://github.com/crea7or/gpui-cpp/tree/v0.0.1) by default. The test runners read `layout.txt` and `nested.txt` directly from the checkout’s [fixtures directory](https://github.com/crea7or/gpui-cpp/tree/v0.0.1/tests/fixtures). GPUIC's `reference.json` identifies Taffy 0.16.1 and GPUI revision [b3503fc](https://github.com/zed-industries/gpui/tree/b3503fcd910f715554969a4750b737d0d81e1654). The scale column in nested fixtures changes text metrics. Device snapping is disabled for fixture replay.

The earlier adapter benchmarks used a local checkout with the following inputs. Both fixture files match the release byte for byte.

| Benchmark input | SHA-256 |
| --- | --- |
| `include/gpui/layout.h` | `8557cab839fa780825595e85a8fe09b2659fa7a19829ea7d45594d68dfb36087` |
| `include/gpui/ui.h` | `4891975ab8873eb1543b2eadad43d7a05bc109ea13116e35868dc2c5dd97d8ca` |
| `tests/fixtures/layout.txt` | `e641745d597d2b88b1df9a8f08a38c95c7eca32efabf89f01a8bf1b4976eb226` |
| `tests/fixtures/nested.txt` | `7b14f26160f182f081de217949fb20d528c1edd145f31598bb61917e34052e7d` |
| `src/layout.cpp` | `ca143b92bbfed97409e4a5a294bf3175c8b23bfa347d4e41bfda541c3a8fcb15` |
| `src/ui.cpp` | `a02d493fc6380e8165edd9eaf6e42c12c085b076db20bc5817a312343ef577ff` |

The adapter and weighted-row tests also passed against a later checkout with two changed inputs. The [adapter timings](GPUIC.md#retained-adapter-performance) use the benchmark snapshot above.

| Changed test input | SHA-256 |
| --- | --- |
| `include/gpui/ui.h` | `a9e662e40786903d403babe592b31e72146a24a342d7c52de274576271b3b5e7` |
| `src/ui.cpp` | `e215d8189261a9a7887af5300843d7704cb0e0503aa2e206657770d661a3a8ef` |
