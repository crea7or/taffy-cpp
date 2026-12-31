# taffy-cpp

**taffy-cpp is a standalone, general-purpose C++20 layout library.** It calculates the position and size of boxes using Flexbox, Grid and Block layout. The static library depends only on the C++ standard library. You can use it with any renderer, UI toolkit or window system, or run it headlessly.

Build a tree of styles, supply a measurement callback for content such as text, then read each node’s position and size. Keep the tree between updates to reuse cached layouts. Your application controls drawing, input, text shaping and scrolling.

**v0.0.1** is the first release. See [scope and limits](#scope-and-limits) for supported features. Rebuild clients when upgrading between early releases.

[Examples](#examples) · [Benchmarks](#benchmarks) · [Scope and limits](#scope-and-limits) · [Test provenance](docs/PROVENANCE.md) · [Optional integration](docs/GPUIC.md) · [Changes](CHANGELOG.md)

## Build and use

Use CMake 3.20 or later and a C++20 toolchain with exceptions enabled. The default build creates one static library and runs no downloads or generators.

```sh
cmake -S . -B build/local -DCMAKE_BUILD_TYPE=Release
cmake --build build/local --config Release
cmake --install build/local --config Release --prefix build/install
```

For a source build, add the taffy-cpp source directory to your project.

```cmake
add_subdirectory(path/to/taffy-cpp)
target_link_libraries(my_app PRIVATE taffy-cpp)
```

For an installed copy, point `CMAKE_PREFIX_PATH` at the install prefix and use the exported target.

```cmake
find_package(taffy-cpp CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE taffy-cpp)
```

The [standalone consumer](tests/consumer/main.cpp) builds a 300 px row. A 24 px icon and an 8 px gap leave 268 px for the growing child.

```cpp
#include <taffy/taffy.hpp>

int main() {
    using namespace taffy;
    TaffyTree<> tree;
    Style row;
    row.size = {px(300), px(40)};
    row.gap.width = px(8);
    Style icon;
    icon.size = {px(24), px(24)};
    Style body;
    body.flex_grow = 1;
    auto a = tree.new_leaf(icon);
    auto b = tree.new_leaf(body);
    auto root = tree.new_with_children(row, {a, b});
    tree.compute_layout(root);
    const auto& bounds = tree.layout(b);
    return bounds.location.x == 32 && bounds.size.width == 268 ? 0 : 1;
}
```

## Examples

| Example | What to try |
| --- | --- |
| [Flexbox](examples/flexbox.cpp) | Reserve an icon and gap, then give the body the remaining width. |
| [Grid](examples/grid.cpp) | Combine a fixed sidebar with a fractional content column. |
| [Measured text](examples/measured_text.cpp) | Supply a typed context and measure wrapped text with a baseline. |
| [Incremental updates](examples/incremental.cpp) | Invalidate a leaf after external metrics change and compute again. |

## Layout contract

* [Style](include/taffy/style.hpp) defaults to Flex, static positioning and border-box sizing. `Length{}` is auto, `px(0)` is explicit zero and `percent(.5f)` is 50%. Supply min-content or max-content constraints independently on each axis. Definite available space constrains layout. Set an explicit size or percentage when a root should fill its viewport.
* [TaffyTree](include/taffy/taffy.hpp) owns styles, ordered children and optional typed contexts. Node IDs belong to one tree. Moving a child invalidates both ancestor paths. Removing a node detaches its immediate children. Reacquire borrowed references and spans after editing, reserving storage or computing. Use one thread per tree at a time.
* Repeating a computation on the same clean root with identical available space reuses the positioned tree in constant time. Each tree remembers one root. Switching roots or changing constraints runs positioning again.
* Read results after a successful computation of the relevant root. Normal locations are parent-relative. Absolute locations are relative to the containing block, which may skip static ancestors. `content_size` is a positive viewport extent including padding. The host owns clipping, scrolling, device snapping, text shaping and painting.
* Use `compute_layout_with_measure(root, space, callback)` for content. The synchronous callback takes `(NodeId, const MeasureInput&, Context*)`. A leaf without context passes a null pointer. Return a `Measurement` with content size and an optional first baseline from the content top. The engine adds padding and border. Probes expose independent known dimensions. Final measurements use the resolved available space and leave known dimensions empty. Keep final text lines separate from probe data.
* Measurements can be cached or skipped. Call `mark_dirty(leaf)` when external content, fonts or measurement policy change. Style and context setters invalidate automatically. Avoid mutating the tree or recursively computing it in a callback. Invalid inputs and reentrant edits throw standard exceptions. If a callback throws, the engine invalidates cached layouts and propagates the exception.

### Ownership and errors

A tree owns its nodes and contexts. It cannot be copied or moved. Use the complete `NodeId` for identity. Removing a node can recycle its storage index. `clear()` expires all IDs. Use `contains(id)` before using an ID whose lifetime is uncertain. A borrowed context pointer is valid only while its context remains alive.

Reading a dirty layout throws `std::logic_error`. Invalid or foreign IDs throw `std::out_of_range`, and invalid styles or cycles throw `std::invalid_argument`. Excessive nesting throws `std::length_error`. The 128-level guard assumes enough thread stack for recursive layout. Use a shallower tree on constrained threads. The caller owns synchronization between threads.

## Scope and limits

Implemented features include flex wrapping and reverse directions, fractional grow and shrink, gaps, alignment, block margin collapse, intrinsic, fractional and capped Grid tracks, fixed repeats, implicit placement, dense packing, signed lines, spans, relative and absolute positioning, hidden trees, aspect ratios, per-axis overflow and scrollbar reservation. Grid lines are one-based and negative lines count from the end. Explicit tracks and individual spans are clamped to 10,000 during placement. The visible tree is limited to 128 levels including the root. Deep trees also need sufficient thread stack.

The implementation covers left-to-right application layouts. RTL, floats, balanced lines, Grid Lanes, named lines and areas, auto-repeat, CSS sizing keywords such as standalone stretch and fit-content, CSS parsing, built-in pixel rounding and the full CSS scrollable overflow rectangle remain outside this version. Intrinsic sizing and Grid algorithms cover the tested inputs. The [exclusion list](tests/fixtures/excluded.tsv) records other unsupported combinations.

Use `fit_content(px(120))` or `fit_content(percent(.5f))` for an intrinsic Grid track with a growth limit. Its automatic minimum can exceed that limit. Use `content_basis` as the flex basis to measure content independently of a specified main size. `Align::SafeCenter` and `Align::SafeEnd` allow overflowing items to fall back to the start edge.

## Benchmarks

This comparison measures **taffy-cpp directly against [Rust Taffy 0.17.0](https://github.com/DioxusLabs/taffy/tree/c74da34971bf2dceb597dedb937e7dbbf83a96dc)**. Both engines retain the same layout structure, apply any change, compute unrounded layout and read the root height. Timings exclude tree construction, UI framework synchronization, rendering and copying all node bounds.

Each cell shows **C++ / Rust**. Lower is better. Unchanged calls are cache hits measured in **nanoseconds**. Resize and edit times are in **microseconds**. Heap figures show live allocation requests after warmup at a fixed width.

| Layout | Nodes | Unchanged (ns) | Resize (µs) | One leaf changed (µs) | Heap (KiB) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Wrapping toolbar | 19 | 19.0 / 40.4 | 1.92 / 2.92 | 2.15 / 2.46 | 16.5 / 25.4 |
| Settings form | 85 | 18.7 / 39.5 | 12.73 / 17.81 | 4.37 / 16.82 | 75.9 / 108.2 |
| Inbox with measured text | 201 | 19.4 / 41.2 | 30.82 / 42.43 | 6.76 / 33.78 | 177.2 / 252.9 |
| Nested cards | 127 | 19.3 / 40.1 | 29.57 / 36.72 | 11.50 / 13.21 | 115.8 / 162.6 |
| Eight-column table | 801 | 19.0 / 39.9 | 82.10 / 285.10 | 11.04 / 240.99 | 810.7 / 1,012.8 |
| Weighted grid | 13 | 19.0 / 40.4 | 2.96 / 3.94 | 3.33 / 4.23 | 11.6 / 18.6 |

Both engines reused clean layouts without allocating. The C++ implementation used less retained heap across these six workloads. Its largest absolute time savings came from resizing the table and editing a single cell. See the measurement details below before extrapolating to other layouts.

### How to interpret the results

- **Workloads.** Resizes cycle through four widths. Edits alternate the height or text length of one leaf. A deterministic wrapping function simulates text measurement. Both engines receive precomputed weighted row sizes, recalculated on edits. A separate check compared every node’s position and size over nine frames per scenario within 0.001 logical pixels.
- **Timing.** Windows x64 Release, one timing thread, 12 warmup frames and 12 rounds with rotating engine order. Each result is the median of the round medians, with nine batches of at least 6 ms per round. Rust calls cross a C ABI boundary, which matters most for very short cache hits. Runs interrupted by detected compiler activity were discarded. Small differences may still reflect system load.
- **Memory.** A separate instrumented run counted requested heap bytes for each retained tree and its benchmark state. The figures exclude shared inputs, allocator overhead, stack space and other process memory. Editing a leaf in the nested cards and weighted grid still made two C++ heap allocations per update in this benchmark.

## Test

The full suite below uses Git and CMake FetchContent to download [gpui-cpp v0.0.1](https://github.com/crea7or/gpui-cpp/tree/v0.0.1).
For offline integration tests, replace `-DTAFFY_FETCH_GPUI=ON` with `-DGPUIC_ROOT=/path/to/gpui-cpp`.
For standalone tests, omit both options in a fresh build directory.

```sh
cmake -S . -B build/check -DTAFFY_FETCH_GPUI=ON -DCMAKE_BUILD_TYPE=Release -DTAFFY_BUILD_TESTS=ON -DTAFFY_BUILD_EXAMPLES=ON
cmake --build build/check --config Release
ctest --test-dir build/check -C Release --output-on-failure
```

The build and test steps run offline. With examples enabled, CTest runs eight standalone checks and three more when gpui-cpp is available. The [consumer project](tests/consumer) checks package discovery and source integration separately.

| Suite | What it checks |
| --- | --- |
| `core` | Tree invariants, invalidation, lifetime, measurement, exceptions, overflow, layout and depth limits |
| `hand_written` | Measured baselines, negative space, min/max precedence, caching and redisplay |
| `reference` | 3,050 reference cases and 12,462 nodes, comparing 15 unrounded fields per node within 0.001 px |
| `mutations` | 120 seeded layout snapshots across 24 retained trees, each checked again on a warm call |
| `gpuic_fixtures` | 30 row and block cases and 36 nested layouts from the optional gpui-cpp checkout |
| `adapter` and `weighted_rows` | Retained updates and comparisons with the native layout engine in gpui-cpp |

See [provenance and fixture generation](docs/PROVENANCE.md) for the exact scope and regeneration commands.

## License

taffy-cpp is distributed under the [MIT License](LICENSE). See [test notices](docs/PROVENANCE.md#test-notices) for the handwritten tests and application fixtures.
