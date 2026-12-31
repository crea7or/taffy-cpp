# Changelog

## v0.0.1

First source release for C++20 application developers.

- Flexbox, Block and Grid layout with logical floating-point coordinates.
- Tree editing, typed leaf contexts and synchronous content measurement.
- Cached layouts with ancestor invalidation and reuse of positioned roots.
- Reusable Grid sizing buffers, incremental row updates for regular tables and reuse of independently positioned subtrees.
- Offline replay of reference layout cases and retained-tree mutations.
- Optional CMake FetchContent download of gpui-cpp v0.0.1 for reference fixtures and native layout comparisons.
- Optional retained GPUIC adapter with per-edge spacing, auto margins, positioning, visibility, height constraints, aspect ratios, scrollbars and grid end lines. Layout runs entirely through taffy-cpp.
- Span-based intrinsic Grid sizing in batches, as described in CSS Grid 12.5.
- Self-alignment of absolutely positioned boxes between two insets.
- Shrink-to-fit sizing for Block and fractional Grid containers.
- Dense Grid placement reuses search positions for repeated item spans.
- Width-only sizing queries reduce repeated measurement in nested grids.
- Single-row updates for regular tables at any depth in the tree.
- Batch reparenting and efficient removal from either end of a child list.
- On-demand storage for intrinsic sizing and absolute positioning.
- Fractional Grid tracks handle unbounded limits without raising a floating-point invalid operation.
- Aspect ratios of `content-box` flex items exclude padding and border, matching browsers rather than Rust Taffy 0.17.0.
- Flex items with aspect ratios follow browsers for wrapped lines, automatic minimums, columns without a width and limits on the other axis.
- Axis access on `Point`, as on `Size`.
- Widths of nested grids no longer depend on which queries earlier edits left in the cache.
- The GPUIC adapter reuses unchanged frames under a device scale and keeps calculated weighted rows between frames.
- CMake installation, a standalone package consumer and four examples.

See [scope and limits](README.md#scope-and-limits) before adopting this release.
Public signatures, binary layout and computed results may change between early releases.
Rebuild clients against the matching headers and library.
