#pragma once
// Private to the host. This file is not installed with taffy-cpp.
#include <gpui/layout.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <ranges>
#include <taffy/taffy.hpp>

namespace gpui::detail {
class TaffyAdapter {
  using Id = taffy::NodeId;
  using Input = taffy::MeasureInput;
  using AS = taffy::AvailableSpace;
  using A = taffy::Align;
  taffy::TaffyTree<> tree_;
  static constexpr auto no_text = std::numeric_limits<std::uint32_t>::max();
  // The host's limit on rows covered by one grid item.
  static constexpr unsigned max_row_span = 4096;
  // Style values that track resolution overwrites. Keeping both versions lets the
  // next frame recognize unchanged nodes, or undo the resolution of changed ones.
  struct CellValues {
    std::optional<A> align_self;
    taffy::Length top, height, minimum_height;
    bool operator==(const CellValues&) const = default;
    static CellValues read(const taffy::Style& s) {
      return {s.align_self, s.inset.top, s.size.height, s.min_size.height};
    }
    void write(taffy::Style& s) const {
      s.align_self = align_self;
      s.inset.top = top;
      s.size.height = height;
      s.min_size.height = minimum_height;
    }
  };
  struct GridValues {
    std::vector<taffy::Track> rows, columns;
    A align_content = A::Normal;
    taffy::Length gap, minimum_height;
    bool operator==(const GridValues&) const = default;
    static GridValues read(const taffy::Style& s) {
      return {s.grid_template_rows, s.grid_template_columns, s.align_content, s.gap.height, s.min_size.height};
    }
    void write(taffy::Style& s) const {
      s.grid_template_rows = rows;
      s.grid_template_columns = columns;
      s.align_content = align_content;
      s.gap.height = gap;
      s.min_size.height = minimum_height;
    }
  };
  // Host values that resolution reads and the translated style does not preserve.
  struct CellInputs {
    std::optional<Align> self_align;
    bool stretch = false, fixed = false, intrinsic = false;
    float margin = 0, minimum_height = 0;
    bool operator==(const CellInputs&) const = default;
    static CellInputs read(const Layout& l) {
      return {l.selfAlign,
              l.stretch,
              l.fixedHeight.has_value(),
              l.measure && l.maxContent,
              l.margin.top + l.margin.bottom,
              l.minimumHeight};
    }
  };
  struct GridInputs {
    std::vector<Track> rows, columns;
    std::optional<std::pair<unsigned, GridMinimum>> row_template;
    std::optional<float> fixed_height, aspect_ratio, viewport;
    Edges insets{};
    float gap_x = 0, gap_y = 0, minimum_height = 0, maximum_height = 0, scrollbar = 0;
    Align align = Align::start, align_content = Align::start;
    bool operator==(const GridInputs&) const = default;
  };
  template <class Values, class Inputs>
  struct Resolved {
    Values before, after;
    Inputs inputs;
    bool active = false;
    // The grid's final width, and the content height of a scrolling grid.
    float width = 0, content_height = -1;
  };
  using ResolvedCell = Resolved<CellValues, CellInputs>;
  using ResolvedGrid = Resolved<GridValues, GridInputs>;
  struct Slot {
    Id id;
    float height = 0;
    Display display = Display::leaf;
    bool callbacks = false;
    bool fixed_rows = false;
    bool auto_width = false;
    std::optional<Display> simple_parent;
    std::uint32_t text = no_text;
    std::unique_ptr<ResolvedCell> cell;
    std::unique_ptr<ResolvedGrid> grid;
  };
  std::vector<Slot> slots_;
  // GPUIC text callbacks depend on logical width alone. Keep one result per
  // measured leaf, never the callback or its host object.
  struct TextSample {
    Id id;
    float width = -1;
    Metrics metrics{};
    bool multiple_widths = false;
  };
  std::vector<TextSample> text_;
  std::optional<std::uint64_t> revision_;
  float scale_ = 1;
  bool device_ = false;

  static float snap(float d) { return std::copysign(std::ceil(std::abs(d) - .5f), d); }
  float length(float logical) const { return device_ ? snap(logical * scale_) : logical; }
  float edge(float raw) const { return device_ ? snap(raw) / scale_ : raw; }
  float limit(float d) const {
    if (!device_)
      return d;
    float x = d / scale_, next = std::nextafter(x, std::numeric_limits<float>::infinity());
    return next * scale_ == d ? next : x;
  }
  float measured(float d) const {
    if (!device_)
      return d;
    float scaled = std::max(0.f, d) * scale_, floor = std::floor(scaled);
    return floor / scale_ == d ? floor : std::ceil(scaled);
  }
  static A align(Align a) {
    switch (a) {
      case Align::start:
        return A::FlexStart;
      case Align::end:
        return A::FlexEnd;
      case Align::stretch:
        return A::Stretch;
      case Align::center:
        return A::Center;
      case Align::spaceBetween:
        return A::SpaceBetween;
      case Align::spaceAround:
        return A::SpaceAround;
      case Align::spaceEvenly:
        return A::SpaceEvenly;
    }
    throw std::invalid_argument("alignment");
  }
  static float minimum_content(const Layout& item) {
    const float width = item.minContent();
    if (!std::isfinite(width) || width < 0)
      throw std::invalid_argument("invalid minimum content width");
    return width;
  }
  // Both axes share surplus above the content and authored minimums.
  // Finite maxima freeze tracks and release their excess for another pass.
  static void distribute(std::span<const Track> tracks, std::span<float> sizes, float inner, float gap) {
    float remaining = inner - gap * static_cast<float>(tracks.size() - 1);
    for (std::size_t i = 0; i < tracks.size(); ++i) {
      const auto& t = tracks[i];
      if (!std::isfinite(t.minimum) || t.minimum < 0 || !(t.maximum >= t.minimum) || !std::isfinite(t.weight) ||
          t.weight < 0 || !std::isfinite(t.percent) || t.percent < 0)
        throw std::invalid_argument("invalid GPUIC track");
      sizes[i] = std::clamp(std::max(sizes[i], t.percent * inner), t.minimum, t.maximum);
      remaining -= sizes[i];
    }
    while (remaining > 0) {
      float weight = 0;
      for (std::size_t i = 0; i < sizes.size(); ++i)
        if (sizes[i] < tracks[i].maximum)
          weight += tracks[i].weight;
      if (weight == 0)
        break;
      bool capped = false;
      auto unit = remaining / weight;
      for (std::size_t i = 0; i < sizes.size(); ++i) {
        const auto& t = tracks[i];
        if (sizes[i] >= t.maximum || t.weight == 0)
          continue;
        float delta = std::min(t.maximum - sizes[i], unit * t.weight);
        sizes[i] += delta;
        remaining -= delta;
        capped |= sizes[i] >= t.maximum;
      }
      if (!capped)
        break;
    }
  }
  static bool in_flow(const Layout& l) { return !l.hidden && !l.absolute && !l.positioned; }
  static float gap_x(const Layout& l) { return l.horizontalGap.value_or(l.gap); }
  static float gap_y(const Layout& l) { return l.verticalGap.value_or(l.gap); }
  static float inner_width(const Layout& l, float width) {
    const auto pad = l.insets();
    return std::max(0.f, width - pad.left - pad.right - (l.viewportHeight ? l.scrollbarWidth : 0.f));
  }
  static float height_floor(const Layout& l, float width) {
    const auto h = l.fixedHeight.value_or(l.aspectRatio ? width / *l.aspectRatio : 0.f);
    return std::max(l.minimumHeight, std::min(l.maximumHeight, h));
  }
  // The compact snapshot only describes the original, uniform box model.
  static bool basic_box(const Layout& l) {
    return !l.paddingEdges && l.margin == Edges{} && !l.horizontalGap && !l.verticalGap &&
           l.maximumHeight == std::numeric_limits<float>::infinity() && !l.clipX && !l.clipY && !l.hidden &&
           !l.selfBaseline && l.scrollbarWidth == 0 && !l.columnEnd && !l.rowEnd && !l.fullRowSpan &&
           !l.fullColumnSpan && !l.positioned && !l.explicitWidth && !l.offsets.top && !l.offsets.right &&
           !l.offsets.left && !l.offsets.bottom && !l.fixedHeight && !l.aspectRatio && !l.autoMargins.horizontal() &&
           !l.autoMargins.vertical() && !l.query && !l.minContent && !l.maxContent && !l.absolute &&
           !l.viewportHeight && !l.clipChildren && !l.stretch && !l.selfAlign && !l.justifySelf && !l.gridColumn &&
           !l.gridRow && l.span == 1 && l.rowSpan == 1 && l.style.minWidth == 0 &&
           l.style.maxWidth == std::numeric_limits<float>::infinity();
  }
  struct Placement {
    std::optional<unsigned> start;
    unsigned count;
  };
  static Placement placement(
      std::optional<unsigned> start, std::optional<unsigned> end, unsigned count, bool full, std::size_t extent) {
    if (end) {
      if (!start)
        start = *end >= count ? *end - count : 0u;
      if (*end <= *start)
        throw std::invalid_argument("grid end precedes start");
      count = *end - *start;
    }
    if (full)
      return {0u, static_cast<unsigned>(extent)};
    if (!count)
      throw std::invalid_argument("zero grid span");
    return {start, count};
  }
  static Placement row_range(const Layout& l, const Layout* grid) {
    const auto rows =
        grid ? (grid->rowTemplate ? grid->rowTemplate->repeat : std::max<std::size_t>(1, grid->rowTracks.size())) : 1;
    auto r = placement(l.gridRow, l.rowEnd, l.rowSpan, l.fullRowSpan, rows);
    if (r.count > max_row_span)
      throw std::invalid_argument("invalid row span");
    return r;
  }
  static Placement column_range(const Layout& l, std::size_t columns) {
    auto c = placement(l.gridColumn, l.columnEnd, l.span, l.fullColumnSpan, columns);
    c.count = static_cast<unsigned>(std::min<std::size_t>(c.count, columns));
    if (c.start && *c.start > columns - c.count)
      throw std::out_of_range("grid column");
    return c;
  }
  static void validate_box(const Layout& l) {
    const auto pad = l.insets();
    for (float v :
         {pad.top, pad.right, pad.bottom, pad.left, gap_x(l), gap_y(l), l.scrollbarWidth, l.fixedHeight.value_or(0)})
      if (!std::isfinite(v) || v < 0)
        throw std::invalid_argument("invalid layout edge or dimension");
    if (!(l.maximumHeight >= 0) || (l.aspectRatio && (!std::isfinite(*l.aspectRatio) || *l.aspectRatio <= 0)))
      throw std::invalid_argument("invalid height constraint");
    for (float v : {l.margin.top,
                    l.margin.bottom,
                    l.margin.left,
                    l.margin.right,
                    l.offsets.top.value_or(0),
                    l.offsets.bottom.value_or(0),
                    l.offsets.left.value_or(0),
                    l.offsets.right.value_or(0)})
      if (!std::isfinite(v))
        throw std::invalid_argument("invalid margin or offset");
  }
  std::vector<taffy::Track> fixed_tracks(std::span<const float> sizes) const {
    std::vector<taffy::Track> result;
    result.reserve(sizes.size());
    for (float size : sizes)
      result.push_back(taffy::track(taffy::px(size * scale_)));
    return result;
  }
  std::vector<taffy::Track> columns(const Layout& l, const Arrangement& mode, float inner) const {
    using namespace taffy;
    if (auto spec = l.columnTemplate) {
      if (spec->repeat > trackLimits::maxRepeat)
        throw std::invalid_argument("repeat");
      auto low = spec->minimum == GridMinimum::minContent ? min_content : px(0);
      auto high = spec->minimum == GridMinimum::maxContent ? max_content : fr(1);
      return repeat(spec->repeat, minmax(low, high));
    }
    if (mode.tracks.empty()) {
      if (l.columns > taffy::detail::max_grid_count)
        throw std::out_of_range("grid columns");
      return repeat(static_cast<int>(l.columns), minmax(px(0), fr(1)));
    }
    std::vector<float> widths(mode.tracks.size());
    distribute(mode.tracks, widths, inner, gap_x(l));
    return fixed_tracks(widths);
  }
  taffy::Style translate(const Layout& l,
                         const Arrangement& mode,
                         Display parent,
                         float inner,
                         std::size_t column_count,
                         const Layout* weighted_parent) const {
    using namespace taffy;
    taffy::Style s;
    s.position = Position::Relative;
    s.display = mode.display == Display::grid                                       ? taffy::Display::Grid
                : (mode.display == Display::row || mode.display == Display::column) ? taffy::Display::Flex
                                                                                    : taffy::Display::Block;
    const auto pad = l.insets();
    auto& t = l.style;
    if (t.width != 0 || l.explicitWidth)
      s.size.width = t.percent ? percent(t.width) : px(length(t.width));
    // GPUIC leaf heights describe content. Taffy adds padding to measured heights.
    if (t.height != 0 && mode.display != Display::leaf)
      s.size.height = px(length(t.height));
    // Fixed grid contributions must be available during intrinsic track sizing.
    if (parent == Display::grid && mode.display == Display::leaf && !l.measure && t.height != 0)
      s.size.height = px(length(t.height) + length(pad.top) + length(pad.bottom));
    if (l.viewportHeight) {
      s.scrollbar_width = length(l.scrollbarWidth);
      s.size.height = px(length(*l.viewportHeight));
      s.overflow.y = Overflow::Scroll;
    }
    if (l.clipChildren || l.clipX)
      s.overflow.x = Overflow::Clip;
    if (l.clipY && !l.viewportHeight)
      s.overflow.y = Overflow::Clip;
    if (!l.viewportHeight) {
      if (std::isfinite(l.maximumHeight))
        s.max_size.height = px(length(l.maximumHeight));
      if (l.fixedHeight)
        s.size.height = px(length(*l.fixedHeight));
      else if (l.aspectRatio) {
        s.aspect_ratio = l.aspectRatio;
        s.size.height = {};
      }
    }
    s.min_size = {px(length(t.minWidth)), px(length(l.minimumHeight))};
    if (std::isfinite(t.maxWidth))
      s.max_size.width = px(length(t.maxWidth));
    s.padding = {px(length(pad.left)), px(length(pad.right)), px(length(pad.top)), px(length(pad.bottom))};
    s.gap = {px(length(gap_x(l))), px(length(gap_y(l)))};
    auto margin = [&](float n, bool automatic) {
      return automatic ? Length{} : px(length(n));
    };
    if (in_flow(l)) {
      const auto& m = l.margin;
      const auto& a = l.autoMargins;
      s.margin = {margin(m.left, a.left), margin(m.right, a.right), margin(m.top, a.top), margin(m.bottom, a.bottom)};
    }
    auto inset = [&](std::optional<float> n) {
      return n ? px(length(*n)) : Length{};
    };
    const auto& o = l.offsets;
    s.inset = {inset(o.left), inset(o.right), inset(o.top), inset(o.bottom)};
    s.flex_grow = t.grow;
    s.flex_shrink = t.shrink;
    if (parent == Display::row && in_flow(l)) {
      s.flex_basis = t.width == 0 ? px(0) : s.size.width;
      if (l.minContent) {
        auto floor = minimum_content(l);
        s.min_size.width = px(length(std::min(t.maxWidth, std::max(t.minWidth, floor))));
      }
    }
    if (mode.display == Display::column)
      s.flex_direction = l.reverse ? FlexDirection::ColumnReverse : FlexDirection::Column;
    else if (l.reverse)
      s.flex_direction = FlexDirection::RowReverse;
    s.flex_wrap = l.reverseWrap ? FlexWrap::WrapReverse : l.wrap ? FlexWrap::Wrap : FlexWrap::NoWrap;
    if (mode.display == Display::row && !l.wrap && !l.reverseWrap)
      s.flex_wrap = FlexWrap::NoWrapAlignContent;
    s.align_items = l.baseline ? A::Baseline : align(l.align);
    s.align_content = align(l.alignContent);
    s.justify_content = align(l.justify);
    s.justify_items = align(l.justifyItems);
    if (l.selfAlign)
      s.align_self = align(*l.selfAlign);
    if (l.justifySelf)
      s.justify_self = align(*l.justifySelf);
    // GPUIC fills the column for an unspecified width even with start alignment.
    if (parent == Display::column && in_flow(l) && !l.explicitWidth && t.width == 0)
      s.align_self = A::Stretch;
    if (l.selfBaseline && parent == Display::row)
      s.align_self = A::Baseline;
    if (l.stretch && !l.fixedHeight) {
      s.align_self = A::Stretch;
      s.size.height = {};
      s.min_size.height = px(length(std::max(l.minimumHeight, t.height)));
    }

    if (mode.display == Display::grid) {
      s.grid_template_columns = columns(l, mode, inner);
      // The intrinsic pass discovers actual row starts and natural heights.
      if (l.viewportHeight && (l.rowTemplate || !l.rowTracks.empty()))
        s.min_size.height = px(0);
      s.grid_auto_flow = l.dense ? GridFlow::RowDense : GridFlow::Row;
    }
    if (parent == Display::grid && in_flow(l)) {
      auto placement = [](std::optional<unsigned> index, unsigned count) {
        if (index.value_or(0) >= taffy::detail::max_grid_line || count > taffy::detail::max_grid_count)
          throw std::out_of_range("grid placement");
        return GridRange{index ? line(static_cast<int>(*index) + 1) : GridPlacement{},
                         taffy::span(static_cast<int>(count))};
      };
      auto col = column_range(l, column_count);
      auto row = row_range(l, weighted_parent);
      s.grid_column = placement(col.start, col.count);
      s.grid_row = placement(row.start, row.count);
    }
    if (l.positioned && !l.absolute) {
      s.position = Position::Absolute;
      if (!l.explicitWidth) {
        s.size.width = {};
        s.inset.left = px(length(o.left.value_or(0)));
        s.inset.right = px(length(o.right.value_or(0)));
      } else if (!o.left && !o.right)
        s.inset.left = px(0);
      if (!o.top && !o.bottom)
        s.inset.top = px(0);
      if (!l.fixedHeight && o.top && o.bottom)
        s.size.height = {};
    }
    if (l.absolute) {
      s.inset = {};
      auto box = *l.absolute;
      s.position = Position::Absolute;
      s.inset.left = px(length(box.x));
      s.inset.top = px(length(box.y));
      s.size.width = px(length(box.w));
      if (box.h != 0)
        s.size.height = px(length(box.h));
    }
    if (l.hidden)
      s.display = taffy::Display::None;
    return s;
  }
  struct Frame {
    std::uint32_t text_count = 0;
    std::vector<Layout*> nodes;
    std::vector<Id> children;
    bool dirty = false;
    bool rescale = false;
    bool responsive = false;
    // Every grid with weighted rows or intrinsic columns, in preorder.
    struct Grid {
      Id id;
      std::optional<std::size_t> row_level, column_level;
      GridInputs inputs;
      // A stretched nested grid needs its original row floors for final sizing.
      std::vector<float> floors;
      float natural_height = 0;
      // Callbacks that the tree does not track can return new values.
      bool recheck = false;
      bool queued = false;
    };
    std::vector<Grid> grids;
    std::vector<std::vector<Id>> levels;
    std::vector<float> row_heights, natural_rows;
    std::size_t next_row = 0;
    std::vector<std::vector<Id>> intrinsic_grids;
  };
  Frame buffers_;
  // A frame borrows host pointers only for the duration of compute().
  bool computing_ = false;
  // Plain, unmeasured leaves only depend on these style values and parent
  // mode. Check against the stored style instead of duplicating it per slot.
  static bool plain_leaf(const Layout& l) {
    return basic_box(l) && l.display == Display::leaf && l.children.empty() && !l.measure && l.padding == 0 &&
           l.minimumHeight == 0 && l.gap == 0;
  }
  static bool default_width(const Layout& l) { return l.style.width == 0 && l.style.grow == 0 && l.style.shrink == 1; }
  static std::size_t count_nodes(const Layout& root, unsigned depth = 0) {
    if (depth >= taffy::detail::max_layout_depth)
      throw std::length_error("layout nesting limit");
    std::size_t count = 1;
    for (const auto& child : root.children)
      count += count_nodes(child, depth + 1);
    return count;
  }
  // Record floors in preorder, then distribute them during sync once each
  // parent has assigned a height. Only regular grids with width-independent
  // children qualify. Use indices across recursion because the buffer can grow.
  static bool collect_rows(Frame& frame, const Layout& grid, std::size_t cols, unsigned depth) {
    const auto count = grid.rowTracks.size();
    if (depth >= taffy::detail::max_layout_depth || grid.aspectRatio || grid.fixedHeight || grid.rowTemplate ||
        grid.viewportHeight || grid.children.empty() || grid.alignContent != Align::start || !cols ||
        cols > taffy::detail::max_grid_tracks || !count || count > taffy::detail::max_grid_tracks ||
        grid.children.size() > cols * count)
      return false;
    auto& floors = frame.row_heights;
    const auto start = floors.size();
    floors.resize(start + count);
    std::size_t i = 0;
    for (const auto& child : grid.children) {
      float height = child.style.height;
      if (child.display == Display::grid) {
        const auto first = floors.size();
        if (grid.align != Align::stretch || grid.baseline || !cacheable(child) || child.measure || height != 0 ||
            !collect_rows(frame, child, child.columns, depth + 1))
          return false;
        // Preserve the floors for final sizing. The parent needs only the
        // child's natural height, including gaps and any unused minimum.
        auto& rows = frame.natural_rows;
        const auto source = std::span{floors}.subspan(first, child.rowTracks.size());
        rows.assign(source.begin(), source.end());
        const float padding = 2 * child.padding;
        distribute(child.rowTracks, rows, child.minimumHeight - padding, child.gap);
        height = child.gap * static_cast<float>(rows.size() - 1);
        for (float row : rows)
          height += row;
        height = std::max(child.minimumHeight, height + padding);
      } else if (!plain_leaf(child) || !std::isfinite(height) || height < 0) {
        return false;
      }
      auto& h = floors[start + i++ / cols];
      h = std::max(h, height);
    }
    return true;
  }
  bool prepare_rows(
      Frame& frame, const Layout& grid, taffy::Style& style, unsigned depth, std::optional<float> assigned) const {
    if (!assigned) {
      frame.row_heights.clear();
      frame.next_row = 0;
      if (device_ || !collect_rows(frame, grid, style.grid_template_columns.size(), depth))
        return false;
    }
    auto heights = std::span{frame.row_heights}.subspan(frame.next_row, grid.rowTracks.size());
    frame.next_row += heights.size();
    const float height = std::max(grid.minimumHeight, assigned.value_or(0));
    distribute(grid.rowTracks, heights, height - grid.insets().top - grid.insets().bottom, gap_y(grid));
    style.grid_template_rows = fixed_tracks(heights);
    style.align_content = A::Start;
    if (assigned)
      style.min_size.height = taffy::px(0);
    return true;
  }
  float row_minimum(const Layout& grid, const Layout& child, Id id) const {
    if (auto spec = grid.rowTemplate) {
      if (spec->minimum == GridMinimum::zero && grid.minimumHeight > 0)
        return 0;
      if (spec->minimum == GridMinimum::maxContent && child.measure && child.maxContent) {
        float w = child.maxContent();
        if (!std::isfinite(w) || w < 0)
          throw std::invalid_argument("intrinsic width");
        float h = child.measure(w).height;
        if (!std::isfinite(h) || h < 0)
          throw std::invalid_argument("row measurement");
        return std::max(child.minimumHeight,
                        (measured(h) + length(child.insets().top) + length(child.insets().bottom)) / scale_);
      }
    }
    return tree_.layout(id).size.height / scale_;
  }
  template <class State, class Values, class Inputs>
  static void retain(std::unique_ptr<State>& state, Values before, Values after, Inputs inputs) {
    if (!state)
      state = std::make_unique<State>();
    // Columns resolve before rows. Keep the values from before both.
    if (!std::exchange(state->active, true))
      state->before = std::move(before);
    state->after = std::move(after);
    state->inputs = std::move(inputs);
    state->content_height = -1;
  }
  // Put resolved values into a translated style if the values they replace match.
  template <class State>
  bool reapply(State* state, bool resolvable, taffy::Style& style) {
    if (!state || !state->active)
      return true;
    state->active = resolvable && state->before == decltype(state->before)::read(style);
    if (state->active)
      state->after.write(style);
    return state->active;
  }
  // Return a node to its translated style. A nested grid is also a cell.
  void undo(Slot& slot, bool grid) {
    const bool cell = slot.cell && slot.cell->active;
    grid = grid && slot.grid && slot.grid->active;
    if (!cell && !grid)
      return;
    auto style = tree_.style(slot.id);
    if (cell) {
      slot.cell->before.write(style);
      slot.cell->active = false;
    }
    if (grid) {
      slot.grid->before.write(style);
      slot.grid->active = false;
    }
    tree_.set_style(slot.id, std::move(style));
  }
  // Queue grids whose subtree, settings or width changed since their tracks were
  // resolved. Marking one dirty also reaches the grids around it, so go backwards.
  // Resolved columns set the grid's own content width and would hide a change
  // around it, so they are kept only while the whole tree is unchanged.
  bool queue_changed(Frame& frame, Id root, bool check_width) {
    bool found = false;
    auto queue = [&](Frame::Grid& g) {
      found = g.queued = true;
      auto& slot = slots_[g.id.storage_index()];
      undo(slot, true);
      for (auto child : tree_.children(g.id))
        undo(slots_[child.storage_index()], false);
      tree_.mark_dirty(g.id);
      auto add = [&](auto& levels, std::optional<std::size_t> level) {
        if (!level)
          return;
        if (levels.size() <= *level)
          levels.resize(*level + 1);
        levels[*level].push_back(g.id);
      };
      add(frame.levels, g.row_level);
      add(frame.intrinsic_grids, g.column_level);
    };
    for (auto& g : std::views::reverse(frame.grids)) {
      if (g.queued)
        continue;
      const auto* state = slots_[g.id.storage_index()].grid.get();
      if (!state || !state->active || g.recheck || tree_.dirty(g.id) || state->inputs != g.inputs ||
          (check_width && state->width != tree_.layout(g.id).size.width))
        queue(g);
    }
    if (found || tree_.dirty(root)) {
      for (auto& g : std::views::reverse(frame.grids)) {
        if (!g.queued && (g.column_level || g.row_level.value_or(0) > 0 || tree_.dirty(g.id)))
          queue(g);
      }
    }
    return found;
  }
  static GridInputs grid_inputs(const Layout& l, std::vector<Track> columns) {
    GridInputs in;
    in.rows = l.rowTracks;
    in.columns = std::move(columns);
    if (l.rowTemplate)
      in.row_template = {l.rowTemplate->repeat, l.rowTemplate->minimum};
    in.fixed_height = l.fixedHeight;
    in.aspect_ratio = l.aspectRatio;
    in.viewport = l.viewportHeight;
    in.insets = l.insets();
    in.gap_x = gap_x(l);
    in.gap_y = gap_y(l);
    in.minimum_height = l.minimumHeight;
    in.maximum_height = l.maximumHeight;
    in.scrollbar = l.scrollbarWidth;
    in.align = l.align;
    in.align_content = l.alignContent;
    return in;
  }
  // Use Taffy's actual placement, including spans, dense flow and occupied cells.
  void resolve_columns(Frame& frame, Id id, const GridInputs& inputs) {
    auto tracks = inputs.columns;
    const auto& grid = *frame.nodes[id.storage_index()];
    const float inner = inner_width(grid, tree_.layout(id).size.width / scale_);
    std::vector<float> widths(tracks.size());
    for (auto& track : tracks) {
      track.minimum = std::clamp(track.percent * inner, track.minimum, track.maximum);
      track.percent = 0;
    }
    // Establish minimums without allocating surplus until every item contributes.
    distribute(tracks, widths, 0, 0);
    for (auto child : tree_.children(id)) {
      const auto& item = *frame.nodes[child.storage_index()];
      if (!item.minContent || !in_flow(item))
        continue;
      const auto start = tree_.layout(child).grid_column;
      const auto count = column_range(item, tracks.size()).count;
      if (!count || start > tracks.size() - count)
        throw std::out_of_range("grid span");
      distribute(std::span{tracks}.subspan(start, count),
                 std::span{widths}.subspan(start, count),
                 minimum_content(item),
                 gap_x(grid));
    }
    distribute(tracks, widths, inner, gap_x(grid));
    auto style = tree_.style(id);
    auto before = GridValues::read(style);
    style.grid_template_columns = fixed_tracks(widths);
    retain(slots_[id.storage_index()].grid, std::move(before), GridValues::read(style), inputs);
    tree_.set_style(id, std::move(style));
  }
  void resolve_rows(Frame& frame, Frame::Grid& entry, std::optional<float> final_height = {}) {
    const auto id = entry.id;
    const auto& inputs = entry.inputs;
    const auto index = id.storage_index();
    const auto& grid = *frame.nodes[index];
    auto rows = grid.rowTemplate ? grid.rowTemplate->expand() : grid.rowTracks;
    auto children = tree_.children(id);
    auto heights = std::move(entry.floors);
    float gap = length(gap_y(grid)) / scale_;
    const auto pad = grid.insets();
    const float padding = (length(pad.top) + length(pad.bottom)) / scale_;
    const float room =
        final_height.value_or(length(height_floor(grid, tree_.layout(id).size.width / scale_)) / scale_) - padding;
    if (!final_height) {
      heights.resize(rows.size());
      // Non-spanning items establish the floors before spanning deficits
      // are shared in source order, including any intervening gaps.
      for (bool spanning : {false, true}) {
        for (auto child : children) {
          auto& l = *frame.nodes[child.storage_index()];
          if (!in_flow(l))
            continue;
          const auto span = row_range(l, &grid).count;
          if ((span > 1) != spanning)
            continue;
          std::size_t start = tree_.layout(child).grid_row;
          if (start + span > heights.size())
            heights.resize(start + span);
          auto range = std::span{heights}.subspan(start, span);
          float missing =
              row_minimum(grid, l, child) + l.margin.top + l.margin.bottom - gap * static_cast<float>(span - 1);
          for (float h : range)
            missing -= h;
          if (missing > 0)
            for (float& h : range)
              h += missing / static_cast<float>(range.size());
        }
      }
      if (entry.row_level.value_or(0) > 0 && !grid.viewportHeight && !children.empty())
        entry.floors = heights;
    }
    rows.resize(heights.size());
    distribute(rows, heights, room, gap);
    float total = gap * static_cast<float>(rows.size() - 1);
    for (float h : heights)
      total += h;
    if (grid.alignContent == Align::stretch && total < room)
      for (float& h : heights)
        h += (room - total) / static_cast<float>(heights.size());
    auto style = tree_.style(id);
    auto before = GridValues::read(style);
    style.grid_template_rows = fixed_tracks(heights);
    float offset = 0;
    // Recompute spacing from the translated gap, never the previous distribution.
    if (final_height)
      style.gap.height = slots_[index].grid->before.gap;
    style.align_content = A::Start;
    if (total < room) {
      float extra = room - total;
      float count = static_cast<float>(rows.size());
      float between = 0;
      switch (grid.alignContent) {
        case Align::center:
          offset = extra / 2;
          break;
        case Align::end:
          offset = extra;
          break;
        case Align::spaceBetween:
          if (count > 1)
            between = extra / (count - 1);
          break;
        case Align::spaceAround:
          between = extra / count;
          offset = between / 2;
          break;
        case Align::spaceEvenly:
          between = extra / (count + 1);
          offset = between;
          break;
        default:
          break;
      }
      style.gap.height = taffy::px((gap + between) * scale_);
    }
    const float content = std::max(room, total) + padding;
    if (!grid.viewportHeight && children.empty())
      style.min_size.height = taffy::px(content * scale_);
    auto& state = slots_[index].grid;
    retain(state, std::move(before), GridValues::read(style), inputs);
    if (grid.viewportHeight)
      state->content_height = content;
    tree_.set_style(id, std::move(style));
    for (auto child : children) {
      const auto& l = *frame.nodes[child.storage_index()];
      if (!in_flow(l))
        continue;
      auto cs = tree_.style(child);
      if (final_height)
        slots_[child.storage_index()].cell->before.write(cs);
      const auto translated = CellValues::read(cs);
      auto a = l.stretch ? Align::stretch : l.selfAlign.value_or(grid.align);
      cs.align_self = align(a);
      if (offset > 0)
        cs.inset.top = taffy::px(offset * scale_ + length(l.offsets.top.value_or(-l.offsets.bottom.value_or(0))));
      if (a == Align::stretch && !l.fixedHeight) {
        cs.size.height = {};
        cs.min_size.height = taffy::px(0);
      }
      retain(slots_[child.storage_index()].cell, translated, CellValues::read(cs), CellInputs::read(l));
      tree_.set_style(child, std::move(cs));
    }
  }
  Id sync(Frame& frame,
          Layout& l,
          float width,
          Display parent,
          float gap = 0,
          std::size_t column_count = 0,
          std::size_t level = 0,
          const Layout* weighted_parent = nullptr,
          std::size_t intrinsic_level = 0,
          unsigned depth = 0,
          bool fixed_rows = false,
          std::optional<float> assigned = {}) {
    if (depth >= taffy::detail::max_layout_depth)
      throw std::length_error("layout nesting limit");
    if (!l.columns || !std::isfinite(l.minimumHeight) || l.minimumHeight < 0 || !std::isfinite(l.padding) ||
        l.padding < 0 || !std::isfinite(l.gap) || l.gap < 0)
      throw std::invalid_argument("layout dimensions");
    if (l.viewportHeight && (!std::isfinite(*l.viewportHeight) || *l.viewportHeight < 0 || !std::isfinite(l.scrollTop)))
      throw std::invalid_argument("scroll viewport");
    validate_box(l);
    auto index = frame.nodes.size();
    frame.nodes.push_back(&l);
    const bool simple =
        index && (!weighted_parent || (fixed_rows && l.style.width == 0)) && gap == 0 && !device_ && plain_leaf(l);
    if (simple && index < slots_.size() && slots_[index].simple_parent == parent &&
        slots_[index].fixed_rows == fixed_rows && slots_[index].height == l.style.height) {
      const auto& stored = tree_.style(slots_[index].id);
      const auto& t = l.style;
      auto w = t.width == 0 ? taffy::Length{} : t.percent ? taffy::percent(t.width) : taffy::px(t.width);
      if (stored.size.width == w && stored.flex_grow == t.grow && stored.flex_shrink == t.shrink &&
          (!fixed_rows || stored.align_self == align(weighted_parent->align)))
        return slots_[index].id;
    }
    float inner = inner_width(l, width);
    auto mode = l.hidden ? Arrangement{Display::leaf, {}} : l.query ? l.query(inner) : Arrangement{l.display, l.tracks};
    if (!l.hidden && mode.display == Display::leaf && std::ranges::any_of(l.children, in_flow))
      throw std::logic_error("leaf has children");
    frame.responsive |= static_cast<bool>(l.query) || (index != 0 && !mode.tracks.empty());
    auto s = translate(l, mode, parent, inner, column_count, weighted_parent);
    // Native blocks add adjacent margins. A single grid column keeps them
    // independent without changing CSS margin collapse in the core.
    const bool stack = mode.display == Display::block && std::ranges::any_of(l.children, [](const auto& child) {
                         return in_flow(child) && (child.margin.top || child.margin.bottom);
                       });
    if (stack) {
      s.display = taffy::Display::Grid;
      s.grid_template_columns = {taffy::minmax(taffy::px(0), taffy::fr(1))};
    }
    const bool weighted = mode.display == Display::grid && (l.rowTemplate || !l.rowTracks.empty());
    const bool prepared = weighted && (!weighted_parent || assigned) && prepare_rows(frame, l, s, depth, assigned);
    if (weighted_parent && in_flow(l)) {
      s.align_self = fixed_rows ? align(weighted_parent->align) : A::Start;
      if (!l.explicitWidth &&
          (l.justifySelf.value_or(weighted_parent->justifyItems) == Align::stretch || l.style.width == 0)) {
        s.size.width = {};
        s.justify_self = A::Stretch;
      }
      // GPUIC's leaf height describes content. The host adds padding afterwards.
      if (mode.display == Display::leaf && !l.viewportHeight && !l.fixedHeight && !l.aspectRatio) {
        s.size.height = {};
        s.min_size.height = taffy::px(length(l.minimumHeight));
      }
    }
    if (gap > 0)
      s.margin.top = taffy::px(length(gap + l.margin.top));
    if (index == 0) {
      s.size.width = taffy::px(length(width));
      s.inset = {};
      s.margin = taffy::Rect<taffy::Length>::all(taffy::px(0));
    }
    const bool intrinsic =
        mode.display == Display::grid && !l.columnTemplate && std::ranges::any_of(l.children, [](const Layout& c) {
          return in_flow(c) && c.minContent;
        });
    const bool resolve_grid = intrinsic || (weighted && !prepared);
    // Only remove from the tail, in reverse preorder. The tree recycles
    // slots in LIFO order so the storage index also indexes frame.nodes.
    const bool fresh = index == slots_.size();
    if (fresh) {
      slots_.emplace_back();
      auto id = tree_.new_leaf(std::move(s));
      if (id.storage_index() != index)
        throw std::logic_error("unexpected adapter slot");
      slots_.back().id = id;
    } else {
      auto& old = slots_[index];
      const bool resolve_cell = weighted_parent && !fixed_rows && in_flow(l) &&
                                (!old.cell || !old.cell->active || old.cell->inputs == CellInputs::read(l));
      const bool same_grid = reapply(old.grid.get(), resolve_grid, s);
      const bool same_cell = reapply(old.cell.get(), resolve_cell, s);
      tree_.set_style(old.id, std::move(s));
      if (!same_grid || !same_cell)
        tree_.mark_dirty(old.id);
    }
    auto& slot = slots_[index];
    Id id = slot.id;
    const bool callbacks = l.measure || l.minContent || l.maxContent;
    auto text = no_text;
    if (!l.hidden && l.measure && !l.minContent && !l.maxContent && l.children.empty()) {
      text = frame.text_count++;
      if (text == text_.size())
        text_.emplace_back();
      if (slot.text != text || text_[text].id != id || frame.rescale) {
        text_[text] = {id};
        if (!fresh)
          tree_.mark_dirty(id);
      }
    }
    if (!fresh) {
      // Height is measurement data for a leaf, even if its style is auto.
      if (l.children.empty() &&
          (frame.rescale || slot.height != l.style.height || slot.display != l.display || slot.callbacks != callbacks ||
           slot.text != text || (callbacks && text == no_text && frame.dirty)))
        tree_.mark_dirty(id);
    }
    slot = {id,
            l.style.height,
            l.display,
            callbacks,
            fixed_rows,
            default_width(l),
            simple ? std::optional{parent} : std::nullopt,
            text,
            std::move(slot.cell),
            std::move(slot.grid)};
    if (resolve_grid) {
      if (intrinsic && mode.tracks.empty())
        mode.tracks.resize(l.columns);
      auto& grid = frame.grids.emplace_back();
      grid.id = id;
      if (intrinsic)
        grid.column_level = intrinsic_level++;
      if (weighted && !prepared)
        grid.row_level = level++;
      grid.inputs = grid_inputs(l, intrinsic ? std::move(mode.tracks) : std::vector<Track>{});
      grid.recheck = frame.dirty && (intrinsic || (l.rowTemplate && l.rowTemplate->minimum == GridMinimum::maxContent));
    }
    if (l.hidden || l.children.empty()) {
      if (!fresh && !tree_.children(id).empty())
        tree_.set_children(id, {});
      return id;
    }
    const auto start = frame.children.size();
    if (start == 0)
      frame.children.reserve(l.children.size());
    const auto columns = tree_.style(id).grid_template_columns.size();
    bool first = true;
    for (auto& child : l.children) {
      // Common table cells only need a height comparison. Keep the hot
      // path in this loop so it never fetches a full style per cell.
      const auto next = frame.nodes.size();
      if (mode.display == Display::grid && !weighted && !device_ && next < slots_.size()) {
        const auto& old = slots_[next];
        if (old.simple_parent == Display::grid && !old.fixed_rows && old.auto_width &&
            old.height == child.style.height && child.columns && depth + 1 < taffy::detail::max_layout_depth &&
            default_width(child) && plain_leaf(child)) {
          frame.nodes.push_back(&child);
          frame.children.push_back(old.id);
          continue;
        }
      }
      std::optional<float> child_height;
      if (prepared && child.display == Display::grid) {
        const auto row = (frame.children.size() - start) / columns;
        child_height = tree_.style(id).grid_template_rows[row].min.value;
      }
      frame.children.push_back(sync(frame,
                                    child,
                                    child.bounds.w > 0 ? child.bounds.w : inner,
                                    mode.display,
                                    mode.display == Display::block && !stack && !first && in_flow(child) ? gap_y(l) : 0,
                                    columns,
                                    level,
                                    weighted ? &l : nullptr,
                                    intrinsic_level,
                                    depth + 1,
                                    prepared,
                                    child_height));
      if (in_flow(child))
        first = false;
    }
    tree_.set_children(id, std::span{frame.children}.subspan(start));
    frame.children.resize(start);
    return id;
  }
  static Metrics read_text(const Layout& l, float width) {
    auto m = l.measure(width);
    if (!std::isfinite(m.height) || m.height < 0 || !std::isfinite(m.baseline) || m.baseline < 0 ||
        m.baseline > m.height)
      throw std::invalid_argument("invalid leaf measurement");
    return m;
  }
  void refresh_text(const Frame& frame, bool unchanged_tree) {
    for (auto& sample : text_) {
      if (sample.width < 0)
        continue;
      // Without a revision, verify the metrics every frame. A single
      // width cannot validate a previous multi-width intrinsic pass.
      if (unchanged_tree && !sample.multiple_widths) {
        auto m = read_text(*frame.nodes[sample.id.storage_index()], sample.width);
        if (m.height == sample.metrics.height && m.baseline == sample.metrics.baseline)
          continue;
        sample.metrics = m;
      } else {
        sample.width = -1;
        sample.multiple_widths = false;
      }
      tree_.mark_dirty(sample.id);
    }
  }
  taffy::Measurement measure(Id id, const Layout& l, const Input& in) {
    auto width = in.available_space.width;
    float w = 0;
    if (width.pixels())
      w = limit(width.value);
    else if (width.kind == AS::Kind::MaxContent && l.maxContent)
      w = l.maxContent();
    else if (l.minContent)
      w = l.minContent();
    else if (l.measure)
      w = width.kind == AS::Kind::MaxContent ? std::numeric_limits<float>::max() : 0;
    if (!l.measure) {
      auto h = length(l.style.height);
      return {{width.pixels() ? 0.f : measured(w), h},
              l.display == Display::leaf ? std::optional<float>{h} : std::nullopt};
    }
    w = std::max(0.f, w);
    Metrics m{};
    if (auto index = slots_[id.storage_index()].text; index != no_text) {
      auto& sample = text_[index];
      if (sample.width != w) {
        sample.multiple_widths |= sample.width >= 0;
        sample.metrics = read_text(l, w);
        sample.width = w;
      }
      m = sample.metrics;
    } else {
      m = read_text(l, w);
    }
    return {{width.pixels() || (!l.minContent && !l.maxContent) ? 0.f : measured(w), measured(m.height)},
            length(m.baseline)};
  }
  void write(Frame& frame, Id id, float x, float y) {
    auto& l = *frame.nodes.at(id.storage_index());
    if (l.hidden) {
      l.bounds = {};
      l.ascent = 0;
      l.contentHeight = 0;
      return;
    }
    auto& result = tree_.layout(id);
    auto left = x + result.location.x, top = y + result.location.y;
    l.bounds = {edge(left) - edge(x),
                edge(top) - edge(y),
                edge(left + result.size.width) - edge(left),
                edge(top + result.size.height) - edge(top)};
    l.ascent = edge(top + result.first_baseline.value_or(result.size.height)) - edge(top);
    // GPUIC retains the content baseline when a height constraint clips the box.
    if (l.display == Display::leaf && !l.measure && !l.query)
      l.ascent = edge(top + length(l.insets().top) + length(l.style.height)) - edge(top);
    l.contentHeight = result.content_size.height / scale_;
    if (const auto& grid = slots_[id.storage_index()].grid;
        l.viewportHeight && grid && grid->active && grid->content_height >= 0)
      l.contentHeight = grid->content_height;
    if (l.viewportHeight)
      l.scrollTop = std::clamp(l.scrollTop, 0.f, std::max(0.f, l.contentHeight - l.bounds.h));
    // GPUIC retains the first in-flow child's ascent even after stretching.
    if (!l.children.empty()) {
      for (auto child : tree_.children(id))
        write(frame, child, left, top);
      auto first = std::ranges::find_if(l.children, [](const auto& child) {
        return in_flow(child);
      });
      if (first != l.children.end())
        l.ascent = first->bounds.y + first->ascent;
      else if (l.display != Display::leaf)
        l.ascent = l.bounds.h;
    }
    if (l.viewportHeight)
      l.ascent = std::min(l.ascent, l.bounds.h);
  }

  // The host may replace every object between frames. Keep values in preorder,
  // never addresses or callbacks. Child counts make this a topology check too.
  struct CachedNode {
    float width, height, grow, shrink;
    bool percent, measured, container;
    Rect bounds;
    float ascent, content;
  };
  struct Container {
    std::size_t count;
    Display display;
    unsigned columns;
    std::size_t row_count;
    float gap, padding, minimum;
    Align align, justify, items, content;
    bool wrap, reverse, reverse_wrap, baseline, dense;
    bool operator==(const Container&) const = default;
  };
  std::vector<CachedNode> cached_;
  std::vector<Container> containers_;
  std::vector<Track> rows_;
  float cached_width_ = 0;
  float resolved_width_ = -1;

  static Container container(const Layout& l) {
    return {l.children.size(),
            l.display,
            l.columns,
            l.rowTracks.size(),
            l.gap,
            l.padding,
            l.minimumHeight,
            l.align,
            l.justify,
            l.justifyItems,
            l.alignContent,
            l.wrap,
            l.reverse,
            l.reverseWrap,
            l.baseline,
            l.dense};
  }
  // Only cache width-independent translations. Responsive, intrinsic,
  // scrolling and explicitly placed items use the general synchronizer.
  static bool cacheable(const Layout& l) {
    return basic_box(l) && l.columns && !l.columnTemplate && !l.rowTemplate && l.tracks.empty();
  }
  static bool simple_cell(const Layout& l) {
    return l.display == Display::leaf && l.children.empty() && l.padding == 0 && l.gap == 0 && l.minimumHeight == 0 &&
           l.rowTracks.empty();
  }
  void remember(const Frame& frame, float width) {
    cached_.clear();
    containers_.clear();
    rows_.clear();
    if (frame.responsive)
      return;
    cached_.reserve(frame.nodes.size());
    for (const auto* node : frame.nodes) {
      const auto& l = *node;
      if (!cacheable(l) || (l.display == Display::leaf ? !simple_cell(l) : l.children.empty() || l.measure)) {
        cached_.clear();
        return;
      }
      if (l.display != Display::leaf)
        containers_.push_back(container(l));
      if (!l.rowTracks.empty())
        rows_.insert(rows_.end(), l.rowTracks.begin(), l.rowTracks.end());
      const auto& t = l.style;
      cached_.push_back({t.width,
                         t.height,
                         t.grow,
                         t.shrink,
                         t.percent,
                         bool(l.measure),
                         l.display != Display::leaf,
                         l.bounds,
                         l.ascent,
                         l.contentHeight});
    }

    cached_width_ = width;
  }
  bool matches(Frame& frame, Layout& l, std::size_t& branch, std::span<const Track>& rows, Display parent) {
    const auto index = frame.nodes.size();
    if (index >= cached_.size() || !cacheable(l))
      return false;
    auto& c = cached_[index];
    const auto& t = l.style;
    if (c.width != t.width || c.grow != t.grow || c.shrink != t.shrink || c.percent != t.percent ||
        c.measured != bool(l.measure))
      return false;
    // For ordinary leaves height is measurement data. Grid cells also
    // supply an explicit height during intrinsic sizing. A weighted row
    // instead needs the general pass to rebuild the parent's tracks.
    if (c.height != t.height) {
      if (!index || c.container || c.measured || !simple_cell(l) || !rows_.empty() || !std::isfinite(t.height) ||
          t.height < 0)
        return false;
      auto& slot = slots_[index];
      if (parent == Display::grid) {
        auto style = tree_.style(slot.id);
        style.size.height = t.height == 0 ? taffy::Length{} : taffy::px(length(t.height));
        tree_.set_style(slot.id, std::move(style));
      }
      tree_.mark_dirty(slot.id);
      slot.height = c.height = t.height;
    }
    frame.nodes.push_back(&l);
    if (l.display == Display::leaf)
      return simple_cell(l) && !c.container;
    if (!c.container || containers_[branch++] != container(l))
      return false;
    if (!l.rowTracks.empty()) {
      if (!std::ranges::equal(rows.first(l.rowTracks.size()), l.rowTracks, [](const Track& a, const Track& b) {
            return a.minimum == b.minimum && a.weight == b.weight && a.maximum == b.maximum && a.percent == b.percent;
          }))
        return false;
      rows = rows.subspan(l.rowTracks.size());
    }
    if (l.measure)
      return false;
    for (auto& child : l.children)
      if (!matches(frame, child, branch, rows, l.display))
        return false;
    return true;
  }
  bool reuse(Frame& frame, Layout& root, float width, bool verify_text) {
    if (cached_.empty() || frame.rescale)
      return false;
    std::size_t branch = 0;
    std::span<const Track> rows{rows_};
    if (!matches(frame, root, branch, rows, Display::block))
      return false;
    auto id = slots_.front().id;
    // The general pass can depend on measured widths at any nesting level.
    const bool resolved = !frame.grids.empty();
    if (resolved && width != cached_width_)
      return false;
    if (width != cached_width_) {
      auto style = tree_.style(id);
      style.size.width = taffy::px(length(width));
      tree_.set_style(id, std::move(style));
    }
    if (frame.dirty)
      refresh_text(frame, verify_text && !tree_.dirty(id));
    if (resolved && tree_.dirty(id))
      return false;
    if (tree_.dirty(id)) {
      compute_tree(frame, id);
      write(frame, id, 0, 0);
      cached_width_ = resolved_width_ = width;
      for (std::size_t i = 0; i < cached_.size(); ++i) {
        const auto& l = *frame.nodes[i];
        auto& c = cached_[i];
        c.bounds = l.bounds;
        c.ascent = l.ascent;
        c.content = l.contentHeight;
      }
    } else {
      for (std::size_t i = 0; i < cached_.size(); ++i) {
        auto& l = *frame.nodes[i];
        const auto& c = cached_[i];
        l.bounds = c.bounds;
        l.ascent = c.ascent;
        l.contentHeight = c.content;
      }
    }
    return true;
  }
  void compute_tree(Frame& frame, Id id) {
    if (!tree_.dirty(id))
      return;
    tree_.compute_layout_with_measure(id, {}, [&](Id leaf, const Input& in, auto*) {
      return measure(leaf, *frame.nodes.at(leaf.storage_index()), in);
    });
  }

 public:
  static float stroke(float logical, float scale) { return logical == 0 ? 0 : std::max(1.f, snap(logical * scale)); }
  // Without a revision, conservatively invalidate measured leaves on each frame.
  // Pass a scale only for device-pixel layout. Reference fixtures stay unrounded.
  void compute(Layout& root, float width, std::optional<float> scale = {}, std::optional<std::uint64_t> revision = {}) {
    if (!std::isfinite(width) || width < 0 || !(scale.value_or(1) > 0) || !std::isfinite(scale.value_or(1)))
      throw std::invalid_argument("layout viewport");
    if (computing_)
      throw std::logic_error("recursive adapter compute");
    buffers_.rescale = scale_ != scale.value_or(1) || device_ != scale.has_value();
    bool dirty = !revision || revision != revision_;
    scale_ = scale.value_or(1);
    device_ = scale.has_value();
    revision_.reset();
    computing_ = true;
    auto& frame = buffers_;
    struct Reset {
      TaffyAdapter& adapter;
      bool complete = false;
      explicit Reset(TaffyAdapter& owner) : adapter(owner) {}
      Reset(const Reset&) = delete;
      Reset& operator=(const Reset&) = delete;
      Reset(Reset&&) = delete;
      Reset& operator=(Reset&&) = delete;
      ~Reset() {
        if (!complete) {
          adapter.cached_.clear();
          adapter.tree_.clear();
          adapter.slots_.clear();
          adapter.text_.clear();
        }
        adapter.buffers_.nodes.clear();
        adapter.buffers_.children.clear();
        adapter.computing_ = false;
      }
    } reset{*this};
    if (slots_.empty()) {
      auto count = count_nodes(root);
      tree_.reserve(count);
      slots_.reserve(count);
      frame.nodes.reserve(count);
    }
    frame.responsive = false;
    frame.dirty = dirty;
    if (reuse(frame, root, width, !revision)) {
      revision_ = revision;
      reset.complete = true;
      return;
    }
    // A new width or scale changes nearly every resolved grid. Undo them together
    // rather than laying out the old tracks first.
    if (frame.rescale || width != resolved_width_)
      for (auto& slot : slots_)
        undo(slot, true);
    resolved_width_ = width;
    for (int pass = 0; pass < 2; ++pass) {
      frame.text_count = 0;
      frame.nodes.clear();
      frame.grids.clear();
      frame.levels.clear();
      frame.intrinsic_grids.clear();
      auto id = sync(frame, root, width, Display::block);
      while (frame.nodes.size() < slots_.size()) {
        tree_.remove(slots_.back().id);
        slots_.pop_back();
      }
      text_.resize(frame.text_count);
      if (frame.dirty)
        refresh_text(frame, !revision && !tree_.dirty(id));
      queue_changed(frame, id, false);
      compute_tree(frame, id);
      while (queue_changed(frame, id, true))
        compute_tree(frame, id);
      auto entry = [&](Id grid) -> Frame::Grid& {
        return *std::ranges::lower_bound(frame.grids, grid.storage_index(), {}, [](const Frame::Grid& g) {
          return g.id.storage_index();
        });
      };
      for (const auto& level : frame.intrinsic_grids) {
        for (auto grid : level)
          resolve_columns(frame, grid, entry(grid).inputs);
        compute_tree(frame, id);
      }
      // Resolve nested grids before their parents. Sibling grids share a pass.
      for (auto it = frame.levels.rbegin(); it != frame.levels.rend(); ++it) {
        for (auto grid : *it)
          resolve_rows(frame, entry(grid));
        compute_tree(frame, id);
        for (auto grid : *it)
          entry(grid).natural_height = tree_.layout(grid).size.height;
      }
      // The parent allocates space using natural sizes. Reflow stretched
      // descendants parent first, without counting their allocated space as minima.
      for (std::size_t level = 1; level < frame.levels.size(); ++level) {
        bool changed = false;
        for (auto grid : frame.levels[level]) {
          auto& nested = entry(grid);
          const float height = tree_.layout(grid).size.height;
          if (!nested.floors.empty() && height != nested.natural_height) {
            resolve_rows(frame, nested, height / scale_);
            changed = true;
          }
        }
        if (changed)
          compute_tree(frame, id);
      }
      for (const auto& g : frame.grids)
        slots_[g.id.storage_index()].grid->width = tree_.layout(g.id).size.width;
      write(frame, id, 0, 0);
      if (!frame.responsive)
        break;
      frame.rescale = false;
      frame.dirty = false;
    }
    remember(frame, width);
    revision_ = revision;
    reset.complete = true;
  }
};
}  // namespace gpui::detail
