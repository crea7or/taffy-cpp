# GPUIC integration

GPUIC is the host library released as [gpui-cpp](https://github.com/crea7or/gpui-cpp/tree/v0.0.1). CMake can fetch it for integration tests.

The [adapter](../integration/gpuic/adapter.hpp) is a private, source-only integration. It is excluded from the installed library. The host must supply compatible GPUIC headers and link taffy-cpp. The adapter never calls GPUIC's native layout engine.

Keep one `gpui::detail::TaffyAdapter` for each independent root. A copy of a host root should start with an empty adapter. A move can transfer the adapter. The caller owns the layout tree and any measurement callbacks.

```cpp
#include "adapter.hpp"

struct ViewLayout {
    gpui::detail::TaffyAdapter adapter;

    gpui::Scene update(gpui::Layout& root, float width, float height) {
        adapter.compute(root, width);
        return root.compose_bounds(width, height);
    }
};
```

The adapter writes parent-relative bounds, ascent and content height to the current objects. It reads the host tree in preorder and retains values and node IDs across frames. Host pointers are borrowed only during the synchronous call. Do not edit the hierarchy or reenter the adapter from a callback.

## Measurements and reuse

Width-only measurements must be consistent for a given logical width within a frame. By default the adapter checks single-width samples again and invalidates changed heights or baselines. A stable fourth argument to `compute(root, width, scale, revision)` lets the host reuse measurements across frames. Increment the revision whenever content, measurement policy or font metrics change. Pass `std::nullopt` for logical coordinates or a positive scale for device snapping.

For eligible trees, a compact snapshot checks child counts, styles and track values and restores overwritten geometry. Checking mutable host fields is linear in the number of nodes. Ordinary leaf height edits update the retained tree directly. Device scaling uses the same snapshot. Scrolling, explicit placement, intrinsic tracks and responsive queries use general synchronization. Queries have at most two layout passes.

The adapter keeps the row sizes it calculates for weighted grids. It redistributes them when the grid's content, settings or width change, which takes one more layout for each nesting level. Intrinsic columns also set their grid's content width, so they are kept only while the whole tree is unchanged, and are calculated again each frame unless the host supplies a revision.

## Scope

The adapter handles per-edge padding, margins and auto margins, independent horizontal and vertical gaps, explicit zero widths, fixed and maximum heights, aspect ratios, individual baselines and relative offsets. Hidden children take no space. Positioned children use insets relative to the parent. Scroll viewports reserve the supplied scrollbar width.

GPUIC grid lines start at zero. End lines are exclusive. Explicit starts, ends and full-axis spans participate in weighted row distribution. The adapter uses resolved placement to distribute space above content minima and can prepare regular auto-placed grids before layout.

GPUIC still owns painting, axis clipping, debug borders, prepaint order and child prepaint notifications. Keep those paths and `Layout::intrinsic` in the host. Invalid layout inputs propagate as exceptions. The integration is left-to-right and assumes the tested GPUIC field definitions. Recheck the comparison suite when updating the host.

## Composing a scene

gpui-cpp v0.0.1 provides `Layout::compose_bounds`. Call it after
`adapter.compute` to compose a scene using the resolved bounds, ascent and
content height. Keep the root as an lvalue to reuse its elements on later
frames. Calling `Layout::compose` would run the native layout engine again
and replace the adapter's results.

The host can keep its existing `Layout` type and native implementation.
Add the adapter directory to the application's private include path and
link the CMake targets `taffy-cpp` and `gpui::gpui`.

## Independent comparison

The adapter preserves GPUIC’s ordinary center and end alignment. The standalone library also offers `Align::SafeCenter` and `Align::SafeEnd` for callers that want overflowing items aligned to the start edge.

| Suite | Requirements | Coverage |
| --- | --- | --- |
| `gpuic_fixtures` | gpui-cpp fixtures | 30 row and block cases and 36 nested layouts from the GPUIC reference suite |
| `adapter` | GPUIC headers | The same 66 cases through GPUIC types, plus responsive layout, weighted tracks, dense placement, viewport overflow and scale changes |
| `weighted_rows` | GPUIC headers and sources | Direct comparisons for weighted tracks, grid spans, nested grids, margins, insets, aspect ratios, visibility, baselines, scrolling and retained updates |

Follow the [test configuration](../README.md#test) with `-DTAFFY_FETCH_GPUI=ON` to fetch the v0.0.1 tag into the build tree. The option defaults to OFF and only applies when tests are enabled. CMake skips the host project and its dependencies. If the tag is recreated, use a fresh build directory to avoid stale sources. A local `-DGPUIC_ROOT=/path/to/gpui-cpp` takes precedence. Clear it with `-UGPUIC_ROOT` to resume fetching. The tests read headers and build the native row oracle from source. They do not install an adapter into GPUIC.

See [fixture provenance and host inputs](PROVENANCE.md#gpuic-and-gpui) for the tested versions. The [standalone benchmarks](../README.md#benchmarks) exclude the adapter’s synchronization and geometry writeback costs.

## Retained adapter performance

Each cell shows **native GPUIC / retained adapter**. Both paths update the same host layout and write bounds back to it. Times include the adapter's work to detect changes and synchronize the two trees. The heap column includes the retained benchmark state at a fixed width.

| Layout | Unchanged (µs) | Resize (µs) | One leaf changed (µs) | Heap (KiB) |
| --- | ---: | ---: | ---: | ---: |
| Wrapping toolbar | 1.69 / 0.43 | 1.69 / 3.63 | 1.63 / 3.52 | 24.4 / 44.6 |
| Settings form | 7.57 / 2.46 | 7.69 / 20.61 | 7.92 / 9.45 | 112.8 / 202.0 |
| Inbox with measured text | 18.93 / 6.86 | 19.75 / 73.46 | 19.33 / 17.81 | 262.9 / 472.3 |
| Nested cards | 12.98 / 4.04 | 12.94 / 48.82 | 13.19 / 17.92 | 163.9 / 292.6 |
| Eight-column table | 100.65 / 18.12 | 94.55 / 141.11 | 101.26 / 45.53 | 1,365.8 / 2,052.4 |
| Weighted grid | 2.42 / 0.30 | 2.43 / 3.89 | 2.41 / 5.32 | 16.8 / 29.9 |

The retained adapter saved time on all six unchanged layouts. Native GPUIC was faster on every resize and used less heap. For single-leaf edits, the adapter saved time on the inbox and table. Applications that resize frequently should measure their own trees before switching.

These measurements used the same [workloads and timing method](../README.md#how-to-interpret-the-results) as the standalone comparison. The GPUIC paths include weighted row distribution. Rendering and tree construction are excluded. All layouts use logical coordinates. The figures predate snapshots for scaled frames and retained weighted rows.
