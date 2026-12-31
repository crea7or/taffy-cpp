#include <map>

#include "internal.hpp"

namespace taffy::detail {
namespace {
constexpr int limit = 1 << 20;
struct Range {
  std::optional<int> start;
  int span = 1;
  int end() const { return *start + span; }
};
std::optional<int> grid_line(GridPlacement p, int count) {
  if (p.kind != GridPlacement::Kind::Line)
    return {};
  return std::clamp(p.value > 0 ? p.value - 1 : count + 1 + p.value, -max_grid_tracks, max_grid_tracks);
}
Range resolve_range(GridRange r, int count) {
  auto a = grid_line(r.start, count), b = grid_line(r.end, count);
  if (a && b) {
    int start = std::min({*a, *b, max_grid_tracks - 1});
    return {start, std::clamp(std::abs(*b - *a), 1, max_grid_tracks)};
  }
  int span = r.start.kind == GridPlacement::Kind::Span ? r.start.value
             : r.end.kind == GridPlacement::Kind::Span ? r.end.value
                                                       : 1;
  span = std::min(max_grid_tracks, span);
  if (b) {
    a = std::max(-max_grid_tracks, *b - span);
    span = std::max(1, *b - *a);
  }
  if (a) {
    *a = std::min(*a, max_grid_tracks - 1);
    span = std::min(span, max_grid_tracks - *a);
  }
  return {a, span};
}
struct GridItem {
  NodeId id;
  Size<Range> cell;
  // Nodes do not move during layout.
  Node* node = nullptr;
  Size<Align> align{};
  // Stretched to the grid area unless a limit applies.
  Size<bool> fills{};
  float baseline = 0;
  // Min-content width from the first column pass, if the item sizes a column.
  Opt min_width{};
  bool shares_baseline = false;
};
struct Interval {
  int start, end;
};
// Occupied intervals per row (per column for column flow). Store no empty cells.
struct Occupancy {
  std::map<int, std::vector<Interval>> occupied;
  int collision(int x, int y, int w, int h) const {
    int next = x;
    for (auto it = occupied.lower_bound(y); it != occupied.end() && it->first < y + h; ++it) {
      const auto& row = it->second;
      auto range = std::lower_bound(row.begin(), row.end(), x, [](Interval i, int p) {
        return i.end <= p;
      });
      if (range != row.end() && range->start < x + w)
        next = std::max(next, range->end);
    }
    return next;
  }
  void occupy(Range x, Range y) {
    if (x.end() > limit || y.end() > limit)
      throw std::length_error("implicit grid limit");
    for (int r = *y.start; r < y.end(); ++r) {
      auto& row = occupied[r];
      Interval add{*x.start, x.end()};
      auto first = std::lower_bound(row.begin(), row.end(), add.start, [](Interval i, int p) {
        return i.end < p;
      });
      auto last = first;
      while (last != row.end() && last->start <= add.end) {
        add.start = std::min(add.start, last->start);
        add.end = std::max(add.end, last->end);
        ++last;
      }
      row.insert(row.erase(first, last), add);
    }
  }
};
struct Axis {
  int first = 0, last = 0;
  float gap = 0;
  std::vector<float> sizes, positions;
  void include(Range r) {
    if (r.start) {
      first = std::min(first, *r.start);
      last = std::max(last, r.end());
    }
  }
  std::size_t index(int line) const { return static_cast<std::size_t>(line - first); }
  // The tracks an item covers.
  template <class T>
  std::span<T> covered(std::span<T> tracks, Range r) const {
    return tracks.subspan(index(*r.start), static_cast<std::size_t>(r.span));
  }
  float width(Range r) const {
    if (r.span == 1)
      return sizes[index(*r.start)];
    float size = gaps(gap, r.span);
    for (float track : covered(std::span{sizes}, r))
      size += track;
    return size;
  }
  float total() const {
    float result = gaps(gap, sizes.size());
    for (auto size : sizes)
      result += size;
    return result;
  }
};
void placement(std::vector<GridItem>& items, Size<Axis>& axes, bool column, bool dense) {
  auto& x = axes.axis(column);
  auto& y = axes.axis(!column);
  // A regular auto-flow grid has no holes, even in dense mode.
  if (!items.empty() && std::ranges::all_of(items, [](const GridItem& i) {
        return !i.cell.width.start && !i.cell.height.start && i.cell.width.span == 1 && i.cell.height.span == 1;
      })) {
    x.last = std::max(1, x.last);
    int col = 0, row = 0;
    for (auto& item : items) {
      if (row >= limit)
        throw std::length_error("implicit grid limit");
      item.cell.axis(column).start = col;
      item.cell.axis(!column).start = row;
      if (++col == x.last) {
        col = 0;
        ++row;
      }
    }
    y.last = std::max(y.last, row + (col != 0));
    return;
  }
  Occupancy used;
  int max_span = 1;
  for (auto& item : items) {
    auto& col = item.cell.axis(column);
    auto& row = item.cell.axis(!column);
    x.include(col);
    y.include(row);
    max_span = std::max(max_span, col.span);
    if (col.start && row.start)
      used.occupy(col, row);
  }
  // First place items locked to the major track, allowing new minor tracks.
  std::map<int, int> cursors;
  for (auto& item : items) {
    auto& col = item.cell.axis(column);
    auto& row = item.cell.axis(!column);
    if (col.start || !row.start)
      continue;
    int at = !dense && cursors.contains(*row.start) ? cursors.at(*row.start) : x.first;
    for (;;) {
      int next = used.collision(at, *row.start, col.span, row.span);
      if (next == at)
        break;
      at = next;
    }
    col.start = at;
    cursors[*row.start] = col.end();
    used.occupy(col, row);
    x.include(col);
  }
  if (!items.empty())
    x.last = std::max(x.last, x.first + max_span);
  int cx = x.first, cy = y.first;
  // Cells only fill up, so a dense search can resume where the last item with the
  // same shape and column was placed. Everything before that is still too small.
  struct Cursor {
    int column, row;
  };
  std::map<std::array<int, 3>, Cursor> resume;
  for (auto& item : items) {
    auto& col = item.cell.axis(column);
    auto& row = item.cell.axis(!column);
    if (row.start)
      continue;
    Cursor* cursor = nullptr;
    if (dense) {
      const std::array shape{col.start.value_or(limit), col.span, row.span};
      cursor = &resume.try_emplace(shape, Cursor{x.first, y.first}).first->second;
      cx = cursor->column;
      cy = cursor->row;
    }
    if (col.start) {
      if (*col.start < cx)
        ++cy;
      cx = *col.start;
      while (used.collision(cx, cy, col.span, row.span) != cx)
        ++cy;
    } else {
      for (;;) {
        if (cx + col.span > x.last) {
          cx = x.first;
          ++cy;
        }
        int next = used.collision(cx, cy, col.span, row.span);
        if (next == cx)
          break;
        cx = next;
      }
      col.start = cx;
    }
    row.start = cy;
    used.occupy(col, row);
    y.include(row);
    if (cursor)
      *cursor = {*col.start, cy};
    cx = col.end();
  }
}
struct Sizing {
  Track track;
  float growth = 0, cap = infinity, fraction = 0, fit_limit = infinity;
  // Extra space from one spanning item, and the largest one in its batch.
  float incurred = 0, planned = 0;
  bool intrinsic = true, can_grow = false, frozen = false;
  // Without a finite growth limit, growth only records the size so far.
  bool limited = false, growable = false;
};
struct Contribution {
  // Min-content and max-content contributions, and the margin included in both.
  float minimum = 0, maximum = 0, margin = 0;
  // The smallest outer size the item can have. Set for spanning items.
  float automatic = 0;
};
// The minimum contribution of an item. The cap is the sum of fixed track maxima.
float automatic_minimum(const Node& child, const Input& q, bool v, const Contribution& c, float cap, bool collapse) {
  const auto& cs = child.style;
  const Box box(child, q);
  if (box.preferred.axis(v))
    return *box.preferred.axis(v) + c.margin;
  if (cs.size.axis(v).unit == Unit::MaxContent)
    return c.maximum;
  if (cs.size.axis(v).unit == Unit::MinContent)
    return c.minimum;
  if (!cs.min_size.axis(v).is_auto() || collapse || scrolls(cs.overflow.axis(v)))
    return box.minimum.axis(v) + c.margin;
  return std::max(box.pb.axis(v) + c.margin, std::min(cap, c.minimum));
}
// Items in a single track, and items that cross a flexible track.
void apply_contribution(
    Axis& a, std::span<Sizing> tracks, Range r, bool v, const Node& child, const Input& q, Contribution contribution) {
  const auto min_contrib = contribution.minimum;
  const auto max_contrib = contribution.maximum;
  // Intrinsic minimums are distributed before max-content growth.
  // A span crossing a flexible track grows only flexible tracks.
  float fixed = gaps(a.gap, r.span), cap = fixed, weight = 0, eligible_weight = 0, reserved = 0;
  int min_growth = 0, eligible = 0, flexible = 0, maximums = 0, growing = 0;
  bool flex = false, auto_min = true;
  for (int j = *r.start; j < r.end(); ++j) {
    auto k = a.index(j);
    auto& t = tracks[k];
    cap += t.cap;
    if (t.track.max.unit == Unit::Fraction) {
      flex = true;
      weight += t.fraction;
      if (t.intrinsic) {
        ++flexible;
        eligible_weight += t.fraction;
      } else
        reserved += a.sizes[k];
    } else
      fixed += a.sizes[k];
    if (t.intrinsic) {
      ++eligible;
      auto_min &= t.track.min.is_auto() || t.track.min.unit == Unit::Percent;
      maximums += t.track.min.unit == Unit::MaxContent;
    }
    min_growth += t.track.max.unit == Unit::MinContent;
    // A fit-content track already at its single-item limit cannot
    // absorb a later spanning item's extra max-content contribution.
    const bool frozen = r.span > 1 && finite(t.fit_limit) && t.growth > 0 && t.growth == a.sizes[k];
    t.can_grow = !finite(t.cap) && t.track.max.unit != Unit::MinContent && !frozen;
    growing += t.can_grow;
  }
  float lower = min_contrib;
  if (auto_min || (flex && r.span > 1))
    lower = automatic_minimum(child, q, v, contribution, cap, flex && r.span > 1);
  float current = a.width(r);
  for (int j = *r.start; j < r.end(); ++j) {
    auto k = a.index(j);
    auto& t = tracks[k];
    if (flex) {
      if (t.track.max.unit != Unit::Fraction)
        continue;
      if (t.intrinsic && flexible) {
        float share = eligible_weight > 0 ? t.fraction / eligible_weight : 1.f / static_cast<float>(flexible);
        a.sizes[k] = std::max(a.sizes[k], (lower - fixed - reserved) * share);
      }
      if (t.fraction > 0) {
        float extra = (max_contrib - fixed) / std::max(1.f, weight);
        if (weight < 1 && r.span > 1 && lower >= max_contrib)
          extra = 0;
        t.growth = std::max(t.growth, extra);
      }
    } else if (t.intrinsic && eligible) {
      a.sizes[k] += std::max(0.f, lower - current);
    }
  }
  if (flex)
    return;
  float remaining = std::max(0.f, max_contrib - a.width(r));
  float growth = gaps(a.gap, r.span);
  for (int j = *r.start; j < r.end(); ++j) {
    auto k = a.index(j);
    auto& t = tracks[k];
    if (t.track.min.unit == Unit::MaxContent && maximums)
      a.sizes[k] += remaining / static_cast<float>(maximums);
    t.growth = std::max(t.growth, a.sizes[k]);
    growth += t.growth;
  }
  for (auto& t : a.covered(tracks, r)) {
    if (t.track.max.unit == Unit::MinContent && min_growth && !growing)
      t.growth += std::max(0.f, min_contrib - growth) / static_cast<float>(min_growth);
    if (t.can_grow && growing)
      t.growth += std::max(0.f, max_contrib - growth) / static_cast<float>(growing);
  }
}
struct SpanningItem {
  Range range;
  Contribution contribution;
  bool scrolls = false;
};
// Grid 12.5, step 3. Items with the same span share one batch, so their order does
// not matter. None of them crosses a flexible track.
void span_contributions(Axis& a, std::span<Sizing> all, std::span<const SpanningItem> batch) {
  enum class Phase { Minimum, MinContent, MaxContent, GrowthMin, GrowthMax };
  auto content = [](Unit u) {
    return u == Unit::MinContent || u == Unit::MaxContent;
  };
  auto affected = [&](const Sizing& t, Phase phase) {
    switch (phase) {
      case Phase::Minimum:
        return t.intrinsic;
      case Phase::MinContent:
        return content(t.track.min.unit);
      case Phase::MaxContent:
        return t.track.min.unit == Unit::MaxContent;
      case Phase::GrowthMin:
        return !finite(t.cap);
      case Phase::GrowthMax:
        return !finite(t.cap) && t.track.max.unit != Unit::MinContent;
    }
    return false;
  };
  for (auto phase : {Phase::Minimum, Phase::MinContent, Phase::MaxContent, Phase::GrowthMin, Phase::GrowthMax}) {
    const bool growth = phase == Phase::GrowthMin || phase == Phase::GrowthMax;
    for (const auto& item : batch) {
      const auto tracks = a.covered(all, item.range);
      const auto sizes = a.covered(std::span<const float>(a.sizes), item.range);
      const auto count = tracks.size();
      if (std::ranges::none_of(tracks, [&](const Sizing& t) {
            return affected(t, phase);
          }))
        continue;
      const auto& c = item.contribution;
      float space = phase == Phase::Minimum                                   ? c.automatic
                    : phase == Phase::MinContent || phase == Phase::GrowthMin ? c.minimum
                                                                              : c.maximum;
      space -= gaps(a.gap, count);
      auto current = [&](std::size_t k) {
        return growth && tracks[k].limited ? tracks[k].growth : sizes[k];
      };
      for (std::size_t k = 0; k < count; ++k)
        space -= current(k);
      // Each pass exhausts the space or freezes at least one track.
      auto spread = [&](auto eligible, auto ceiling) {
        for (std::size_t pass = 0; space > 0 && pass <= count; ++pass) {
          float step = infinity;
          std::size_t open = 0;
          auto room = [&](std::size_t k) {
            return affected(tracks[k], phase) && eligible(tracks[k])
                       ? ceiling(tracks[k]) - current(k) - tracks[k].incurred
                       : 0.f;
          };
          for (std::size_t k = 0; k < count; ++k)
            if (const float r = room(k); r > 0) {
              step = std::min(step, r);
              ++open;
            }
          if (open == 0)
            return;
          const float even = space / static_cast<float>(open);
          const bool last = even <= step;
          step = std::min(step, even);
          for (std::size_t k = 0; k < count; ++k)
            if (room(k) > 0) {
              tracks[k].incurred += step;
              space -= step;
            }
          if (last) {
            space = 0;
            return;
          }
        }
      };
      auto fit = [](const Sizing& t) {
        return t.fit_limit;
      };
      auto any = [](const Sizing&) {
        return true;
      };
      if (growth) {
        spread(
            [](const Sizing& t) {
              return !t.limited || t.growable;
            },
            fit);
        spread(any, fit);
      } else {
        spread(any, [&](const Sizing& t) {
          return t.limited ? std::min(t.growth, item.scrolls ? t.fit_limit : infinity) : infinity;
        });
        // Beyond the limits, prefer tracks whose maximum follows the content.
        auto flexible_maximum = [&](const Sizing& t) {
          return phase == Phase::MaxContent ? t.track.max.unit == Unit::MaxContent || finite(t.fit_limit)
                                            : !finite(t.cap);
        };
        const bool preferred = std::ranges::any_of(tracks, [&](const Sizing& t) {
          return affected(t, phase) && flexible_maximum(t);
        });
        spread(
            [&](const Sizing& t) {
              return !preferred || flexible_maximum(t);
            },
            fit);
      }
      for (auto& t : tracks)
        t.planned = std::max(t.planned, std::exchange(t.incurred, 0.f));
    }
    for (std::size_t k = 0; k < all.size(); ++k) {
      auto& t = all[k];
      const float increase = std::exchange(t.planned, 0.f);
      if (growth) {
        t.growable = phase == Phase::GrowthMin && !t.limited && increase > 0;
        if (increase > 0) {
          t.growth = (t.limited ? t.growth : a.sizes[k]) + increase;
          t.limited = true;
        }
      } else
        a.sizes[k] += increase;
      if (t.limited)
        t.growth = std::max(t.growth, a.sizes[k]);
    }
  }
}
void share(std::span<float> sizes, std::span<const Sizing> tracks, float space, bool stretch) {
  for (std::size_t pass = 0; space > 0 && pass < tracks.size(); ++pass) {
    float count = 0;
    auto limit_for = [&](const Sizing& t) {
      if (t.track.max.unit == Unit::Fraction)
        return 0.f;
      return stretch ? (t.track.max.is_auto() ? infinity : 0) : std::min(t.growth, t.cap);
    };
    for (std::size_t k = 0; k < sizes.size(); ++k)
      if (sizes[k] < limit_for(tracks[k]))
        ++count;
    if (count == 0)
      return;
    float portion = space / count;
    bool capped = false;
    for (std::size_t k = 0; k < sizes.size(); ++k) {
      float room = limit_for(tracks[k]) - sizes[k];
      if (room <= 0)
        continue;
      float add = std::min(portion, room);
      sizes[k] += add;
      space -= add;
      capped |= add < portion;
    }
    if (!capped)
      break;
  }
}
// Shrink-to-fit grids pass fit to stop growth at the largest max-content fraction.
void fractions(Axis& a, std::vector<Sizing>& tracks, Opt room, bool minimum, bool fit) {
  float unit = 0;
  if (room) {
    float left = *room - gaps(a.gap, tracks.size());
    float weight = 0;
    for (std::size_t k = 0; k < tracks.size(); ++k) {
      weight += tracks[k].fraction;
      if (tracks[k].fraction == 0)
        left -= a.sizes[k];
    }
    // A flexible track whose base exceeds its share is treated as fixed.
    for (;;) {
      unit = left / std::max(1.f, weight);
      bool changed = false;
      for (std::size_t k = 0; k < tracks.size(); ++k) {
        float f = tracks[k].fraction;
        if (f > 0 && !tracks[k].frozen && a.sizes[k] > unit * f) {
          left -= a.sizes[k];
          weight -= f;
          tracks[k].frozen = true;
          changed = true;
        }
      }
      if (!changed)
        break;
    }
  }
  if (fit || (!room && !minimum)) {
    float content = 0;
    for (std::size_t k = 0; k < tracks.size(); ++k)
      if (tracks[k].track.max.unit == Unit::Fraction)
        content = std::max({content, tracks[k].growth, a.sizes[k] / std::max(1.f, tracks[k].fraction)});
    unit = room ? std::min(unit, content) : content;
  }
  for (std::size_t k = 0; k < tracks.size(); ++k)
    a.sizes[k] = std::max(a.sizes[k], unit * tracks[k].fraction);
}
Align alignment(const Style& s, const Style& child, bool v) {
  Align a = v ? child.align_self.value_or(s.align_items) : child.justify_self.value_or(s.justify_items);
  if (a == Align::Normal)
    return child.aspect_ratio && (v || !child.size.height.is_auto()) ? Align::Start : Align::Stretch;
  return a;
}
bool stretch(const Style& s, const Style& child, bool v) {
  return stretches(alignment(s, child, v), child, v);
}
bool automatic_cell(GridRange range) {
  return range.start == GridPlacement{} && (range.end == GridPlacement{} || range.end == span(1));
}
bool table_cell(const Node& cell, const Style& grid) {
  const auto& s = cell.style;
  const auto y = alignment(grid, s, true);
  return cell.simple_box && cell.children.empty() && in_flow(s) &&
         (s.position == Position::Static || s.inset == Rect<Length>{}) && s.size.width.is_auto() &&
         s.size.height.unit == Unit::Length && alignment(grid, s, false) == Align::Stretch &&
         (y == Align::Start || y == Align::FlexStart || y == Align::Stretch) && automatic_cell(s.grid_row) &&
         automatic_cell(s.grid_column);
}
}  // namespace
struct GridScratch {
  Size<Axis> axes;
  std::vector<GridItem> items;
  std::vector<GridItem*> order;
  std::vector<Sizing> tracks;
  std::vector<float> row_heights;
};
GridPool::GridPool() = default;
GridPool::~GridPool() = default;

Result Engine::grid(NodeId id, const Box& b) {
  auto& n = node(id);
  auto& s = b.style;
  if (b.input.size_only && b.preferred.width && (b.input.width_only || b.preferred.height))
    return {{*b.preferred.width, b.preferred.height.value_or(0)}};
  const int cols = static_cast<int>(std::min<std::size_t>(max_grid_tracks, s.grid_template_columns.size())),
            rows = static_cast<int>(std::min<std::size_t>(max_grid_tracks, s.grid_template_rows.size()));
  // Recursive layout can grow the pool. The pointees stay at stable addresses.
  auto& levels = store.grid_scratch.levels;
  if (levels.size() < depth)
    levels.resize(depth);
  auto& slot = levels[depth - 1];
  if (!slot)
    slot = std::make_unique<GridScratch>();
  auto& scratch = *slot;
  auto& axes = scratch.axes;
  axes.width.first = axes.height.first = 0;
  axes.width.last = cols;
  axes.height.last = rows;
  // The first column pass treats empty row sizes as "not known yet". Sizes left
  // by another grid at this depth describe different tracks.
  axes.width.sizes.clear();
  axes.height.sizes.clear();
  auto& items = scratch.items;
  items.clear();
  // In a regular table the row and column follow from the child index.
  // Definite columns cannot depend on item contributions.
  const auto count = static_cast<std::size_t>(cols);
  // Cached heights hold for any width. Only the edited row can be out of date.
  auto& heights = n.table ? n.table->heights : scratch.row_heights;
  const auto changed = n.table ? n.table->changed_row : std::nullopt;
  constexpr std::size_t min_table_cells = 32;
  bool regular = (b.input.pass == Pass::Final || b.input.size_only) && count && rows == 0 &&
                 s.grid_auto_rows == Track{} && s.grid_auto_flow == GridFlow::Row && b.inner.width &&
                 n.children.size() >= min_table_cells && std::ranges::all_of(s.grid_template_columns, [&](Track t) {
                   return resolve(t.min, b.inner.width) &&
                          (resolve(t.max, b.inner.width) || (t.max.unit == Unit::Fraction && t.max.value > 0));
                 });
  if (regular) {
    const auto lines = 1 + (n.children.size() - 1) / count;
    if (lines > limit)
      throw std::length_error("implicit grid limit");
    if (!n.table)
      heights.resize(lines);
    const std::size_t first = n.table ? changed.value_or(0) : 0;
    const std::size_t stop = !n.table ? lines : changed ? first + 1 : 0;
    for (std::size_t row = first; row < stop; ++row) {
      float height = 0;
      const auto end = std::min((row + 1) * count, n.children.size());
      for (auto j = row * count; j < end; ++j) {
        const auto& cell = node(n.children[j]);
        if (!table_cell(cell, s)) {
          regular = false;
          break;
        }
        height = std::max(height, cell.style.size.height.value);
      }
      if (!regular)
        break;
      heights[row] = height;
    }
    if (regular)
      axes.height.last = static_cast<int>(lines);
  }
  bool may_have_anchors = false;
  if (!regular) {
    // A probe leaves the cells alone, so the cached rows stay usable.
    if (b.input.pass == Pass::Final)
      n.table.reset();
    items.reserve(n.children.size());
    for (auto child : n.children) {
      auto& entry = node(child);
      auto& c = entry.style;
      may_have_anchors |=
          c.position == Position::Absolute || (c.position == Position::Static && !entry.children.empty());
      if (!in_flow(c))
        continue;
      auto& item =
          items.emplace_back(GridItem{child, {resolve_range(c.grid_column, cols), resolve_range(c.grid_row, rows)}});
      item.node = &entry;
      for (bool v : {horizontal, vertical}) {
        item.align.axis(v) = alignment(s, c, v);
        item.fills.axis(v) = stretch(s, c, v);
      }
    }
    placement(items,
              axes,
              s.grid_auto_flow == GridFlow::Column || s.grid_auto_flow == GridFlow::ColumnDense,
              s.grid_auto_flow == GridFlow::RowDense || s.grid_auto_flow == GridFlow::ColumnDense);
  }
  Result result;
  bool width_depends_on_height = false;
  // Constrains the opposite axis to the grid area once its tracks have sizes.
  auto area_query = [&](const GridItem& item, bool v) {
    Input q{};
    const auto& child = *item.node;
    auto& other = axes.axis(!v);
    if (!other.sizes.empty()) {
      float length = other.width(item.cell.axis(!v));
      q.parent.axis(!v) = length;
      const auto margin = child.simple_box ? Edges{} : edges(child.style.margin, q.parent.width);
      float available = std::max(0.f, length - sum(margin, !v));
      q.space.axis(!v) = AS::definite(available);
      if (item.fills.axis(!v))
        q.known.axis(!v) = child.simple_box ? available : Box(child, q).bound(!v, available);
    }
    return q;
  };
  auto size_axis = [&](bool v, Opt room, bool rerun) {
    auto& a = axes.axis(v);
    auto& defs = v ? s.grid_template_rows : s.grid_template_columns;
    auto implicit = v ? s.grid_auto_rows : s.grid_auto_columns;
    Align content = v ? s.align_content : s.justify_content;
    a.gap = value(s.gap.axis(v), room);
    a.sizes.assign(a.index(a.last), 0);
    auto& tracks = scratch.tracks;
    tracks.assign(a.sizes.size(), Sizing{});
    bool percentages = s.gap.axis(v).unit == Unit::Percent;
    for (int j = a.first; j < a.last; ++j) {
      auto k = a.index(j);
      Track t = j >= 0 && j < static_cast<int>(defs.size()) ? defs[static_cast<std::size_t>(j)] : implicit;
      auto& z = tracks[k];
      z.track = t;
      if (t.max.unit == Unit::FitLength)
        z.fit_limit = t.max.value;
      if (t.max.unit == Unit::FitPercent) {
        percentages = true;
        if (room)
          z.fit_limit = t.max.value * *room;
      }
      auto low = resolve(t.min, room), high = resolve(t.max, room);
      z.intrinsic = !low;
      a.sizes[k] = low.value_or(0);
      z.cap = std::max(a.sizes[k], high.value_or(infinity));
      z.growth = high ? z.cap : a.sizes[k];
      z.limited = high.has_value();
      if (t.max.unit == Unit::Fraction)
        z.fraction = t.max.value;
      percentages |= t.min.unit == Unit::Percent || t.max.unit == Unit::Percent;
    }
    auto& order = scratch.order;
    order.clear();
    auto crosses_flex = [&](Range r) {
      return std::ranges::any_of(a.covered(std::span{tracks}, r), [](const Sizing& t) {
        return t.track.max.unit == Unit::Fraction;
      });
    };
    // Definite columns with a fixed minimum and a positive flexible
    // maximum need no item contributions when the grid has a width.
    const bool skip_columns = !v && room && std::ranges::all_of(tracks, [](const Sizing& t) {
      return !t.intrinsic && (finite(t.cap) || t.fraction > 0);
    });
    if (regular && v) {
      for (std::size_t k = 0; k < heights.size(); ++k)
        tracks[k].growth = a.sizes[k] = heights[k];
    } else if (!skip_columns) {
      const bool auto_rows = v && defs.empty() && implicit == Track{};
      for (auto& item : items) {
        auto r = item.cell.axis(v);
        // These single-row items precede spans in the contribution order.
        // Their definite height sets both the row base and its growth limit.
        if (auto_rows && r.span == 1) {
          const auto& entry = *item.node;
          const auto& cs = entry.style;
          if (entry.simple_box && cs.size.height.unit == Unit::Length && item.align.height != Align::Baseline) {
            auto k = a.index(*r.start);
            a.sizes[k] = std::max(a.sizes[k], cs.size.height.value);
            tracks[k].growth = std::max(tracks[k].growth, a.sizes[k]);
            continue;
          }
        }
        bool needed = false;
        for (const auto& t : a.covered(std::span{tracks}, r))
          needed |= t.intrinsic || (!finite(t.cap) && (!room || t.fraction == 0));
        if (needed || (v && item.align.height == Align::Baseline)) {
          if (order.empty())
            order.reserve(items.size());
          order.push_back(&item);
        }
      }
    }
    if (!v && !order.empty())
      width_depends_on_height = true;
    auto earlier = [&](auto* x, auto* y) {
      auto rx = x->cell.axis(v), ry = y->cell.axis(v);
      return std::pair{crosses_flex(rx), rx.span} < std::pair{crosses_flex(ry), ry.span};
    };
    if (!std::is_sorted(order.begin(), order.end(), earlier))
      std::stable_sort(order.begin(), order.end(), earlier);
    std::vector<float> ascents, descents;
    // Items are grouped by span, with items that cross a flexible track last.
    std::vector<SpanningItem> batch;
    bool spans = false;
    auto flush = [&] {
      if (batch.empty())
        return;
      if (!std::exchange(spans, true))
        for (auto& t : tracks)
          t.limited |= t.growth > 0;
      span_contributions(a, tracks, batch);
      batch.clear();
    };
    auto contribute = [&](Range r, const Node& child, const Input& q, Contribution c) {
      if (r.span == 1 || crosses_flex(r)) {
        flush();
        apply_contribution(a, tracks, r, v, child, q, c);
        return;
      }
      if (!batch.empty() && batch.back().range.span != r.span)
        flush();
      float cap = gaps(a.gap, r.span);
      for (const auto& t : a.covered(std::span{tracks}, r))
        cap += t.cap;
      c.automatic = automatic_minimum(child, q, v, c, cap, false);
      batch.push_back({r, c, scrolls(child.style.overflow.axis(v))});
    };
    for (auto* item : order) {
      const auto& child = *item->node;
      const auto& cs = child.style;
      auto r = item->cell.axis(v);
      Input q = area_query(*item, v);
      const auto margin = child.simple_box ? Edges{} : edges(cs.margin, q.parent.width);
      // A definite block size cannot depend on min/max-content space.
      if (v && cs.size.height.unit == Unit::Length && !cs.aspect_ratio && item->align.height != Align::Baseline) {
        float height = child.simple_box ? cs.size.height.value : *Box(child, q).preferred.height;
        height += sum(margin, true);
        contribute(r, child, q, {height, height, sum(margin, true)});
        continue;
      }
      // For an auto row with an explicit item minimum, apply_contribution
      // gets the lower bound from the box and only needs max-content.
      const bool baseline = v && item->align.height == Align::Baseline;
      // A percentage height that depends on the row cannot also size it.
      bool cyclic = false;
      if (baseline && cs.size.height.unit == Unit::Percent)
        for (const auto& t : a.covered(std::span{tracks}, r))
          cyclic |= t.intrinsic || !finite(t.cap);
      const bool needs_min = !v || baseline || r.span != 1 || tracks[a.index(*r.start)].track != Track{} ||
                             cs.min_size.height.is_auto() || !cs.size.height.is_auto();
      q.size_only = true;
      q.width_only = !v;
      float minimum_size = 0;
      if (needs_min) {
        q.space.axis(v) = AS::min_content();
        minimum_size = layout(item->id, q).size.axis(v);
        if (!v)
          item->min_width = minimum_size;
      }
      q.size_only = !baseline;
      q.space.axis(v) = AS::max_content();
      auto large = layout(item->id, q);
      float shim = 0;
      float min_contrib = minimum_size + sum(margin, v);
      float max_contrib = large.size.axis(v) + sum(margin, v);
      if (v)
        item->shares_baseline = baseline && !cyclic && !auto_margins(cs, true);
      if (v && item->shares_baseline) {
        if (ascents.empty()) {
          ascents.resize(a.sizes.size(), -infinity);
          descents.resize(a.sizes.size(), -infinity);
        }
        auto k = a.index(*r.start);
        item->baseline = large.ascent();
        ascents[k] = std::max(ascents[k], item->baseline + margin.top);
        descents[k] = std::max(descents[k], large.size.height - item->baseline + margin.bottom);
        shim = ascents[k] - item->baseline - margin.top;
        min_contrib = std::max(min_contrib, ascents[k] + descents[k]);
        max_contrib = std::max(max_contrib, min_contrib);
      }
      contribute(r, child, q, {min_contrib, max_contrib, sum(margin, v) + shim});
    }
    flush();
    for (std::size_t k = 0; k < tracks.size(); ++k) {
      auto& t = tracks[k];
      if (spans && t.track.max.unit != Unit::Fraction)
        t.growth = t.limited ? std::max(t.growth, a.sizes[k]) : a.sizes[k];
      t.growth = std::min(t.growth, t.fit_limit);
    }
    bool minimum = !v && b.available.axis(v).kind == AS::Kind::MinContent;
    auto budget = (room || v) ? room : b.available.axis(v).pixels();
    if (budget)
      share(a.sizes, tracks, *budget - a.total(), false);
    else if (!minimum)
      for (std::size_t k = 0; k < tracks.size(); ++k)
        if (tracks[k].track.max.unit != Unit::Fraction)
          a.sizes[k] = std::max(a.sizes[k], tracks[k].growth);
    fractions(a, tracks, budget, minimum, budget && !room);
    if (!rerun)
      result.size.axis(v) = b.outer(v, a.total());
    float length = b.content(v, result.size.axis(v));
    // Flexible tracks take space from a minimum size before auto tracks stretch.
    const bool refit =
        !room && std::abs(length - a.total()) > .0001f && std::ranges::any_of(tracks, [](const Sizing& t) {
          return t.fraction > 0;
        });
    if (content == Align::Stretch || content == Align::Normal)
      share(a.sizes, tracks, length - a.total(), true);
    auto d = distribute(content, length - a.total(), a.sizes.size());
    a.gap += d.between;
    float cursor = b.offset.axis(v) + d.start;
    a.positions.clear();
    a.positions.reserve(a.sizes.size() + 1);
    for (float x : a.sizes) {
      a.positions.push_back(cursor);
      cursor += x + a.gap;
    }
    a.positions.push_back(cursor - (a.sizes.empty() ? 0 : a.gap));
    if (v && !ascents.empty())
      for (auto& item : items)
        item.baseline = ascents[a.index(*item.cell.height.start)];
    constexpr float refit_tolerance = .0001f;
    return !room && (percentages || refit || std::abs(length - a.total()) > refit_tolerance);
  };
  auto resolve_axis = [&](bool v) {
    if (size_axis(v, b.inner.axis(v), false))
      size_axis(v, b.content(v, result.size.axis(v)), true);
  };
  resolve_axis(false);
  if (b.input.width_only)
    return result;
  resolve_axis(true);
  // A definite row can change intrinsic widths (e.g. wrapped vertical text).
  if (width_depends_on_height)
    width_depends_on_height = std::ranges::any_of(items, [&](const GridItem& item) {
      if (!item.min_width)
        return false;
      Input q = area_query(item, false);
      q.size_only = q.width_only = true;
      q.space.width = AS::min_content();
      return layout(item.id, q).size.width != *item.min_width;
    });
  if (width_depends_on_height) {
    auto previous = axes.width.sizes;
    const float first_width = result.size.width;
    resolve_axis(false);
    result.width_revised = result.size.width != first_width;
    if (axes.width.sizes != previous)
      resolve_axis(true);
  }
  if (b.input.size_only)
    return result;
  if (regular) {
    // A changed row can move later rows. Only reuse their sizes when row
    // tracks cannot stretch and the width is unchanged.
    const bool reusable = !b.inner.height && s.gap.height.unit != Unit::Percent &&
                          (s.align_content == Align::Start || s.align_content == Align::FlexStart);
    const bool partial = changed && n.table->input == b.input;
    for (std::size_t row = partial ? *changed : 0; row < heights.size(); ++row) {
      const auto end = std::min((row + 1) * count, n.children.size());
      const float y = axes.height.positions[row];
      for (auto j = row * count; j < end; ++j) {
        auto child = n.children[j];
        auto& out = node(child).layout;
        if (partial && row != *changed) {
          out.location.y = y;
          continue;
        }
        const auto col = j - row * count;
        const float w = axes.width.sizes[col];
        Input q{{w, {}}, {}, {AS::definite(w), AS::definite(axes.height.sizes[row])}, Pass::Final};
        layout(child, q);
        out.location = {axes.width.positions[col], y};
        out.grid_column = static_cast<std::uint32_t>(col);
        out.grid_row = static_cast<std::uint32_t>(row);
      }
    }
    const auto& first = node(n.children.front()).layout;
    result.baseline = first.location.y + first.first_baseline.value_or(first.size.height);
    if (!reusable)
      n.table.reset();
    else if (n.table) {
      n.table->input = b.input;
      n.table->changed_row.reset();
    } else
      n.table = std::make_unique<Table>(Table{b.input, heights, {}});
    return result;
  }
  int first_row = limit;
  for (auto& item : items) {
    auto& entry = *item.node;
    auto& cs = entry.style;
    Input q{};
    q.pass = b.input.pass;
    for (bool v : {horizontal, vertical})
      q.parent.axis(v) = axes.axis(v).width(item.cell.axis(v));
    Edges margin{};
    if (entry.plain_with_min) {
      for (bool v : {horizontal, vertical}) {
        float room = *q.parent.axis(v);
        q.space.axis(v) = AS::definite(room);
        if (item.fills.axis(v))
          q.known.axis(v) = std::max(room, value(cs.min_size.axis(v), {}));
      }
    } else {
      Box cb(entry, q);
      margin = cb.margin;
      for (bool v : {horizontal, vertical}) {
        float room = std::max(0.f, *q.parent.axis(v) - sum(margin, v));
        q.space.axis(v) = AS::definite(room);
        if (item.fills.axis(v))
          q.known.axis(v) = cb.bound(v, room);
      }
    }
    auto child = layout(item.id, q);
    Point<float> pos;
    for (bool v : {horizontal, vertical}) {
      auto& a = axes.axis(v);
      float free = *q.parent.axis(v) - child.size.axis(v) - sum(margin, v);
      float adjust = offset(item.align.axis(v), free);
      if (auto_margins(cs, v))
        adjust = auto_offset(cs, v, free);
      else if (v && item.shares_baseline)
        adjust = item.baseline - child.ascent() - margin.top;
      pos.axis(v) = a.positions[a.index(*item.cell.axis(v).start)] + margin.start(v) + adjust;
    }
    if (b.input.pass == Pass::Final) {
      place(item.id, pos, q.parent);
      entry.layout.grid_column = static_cast<std::uint32_t>(axes.width.index(*item.cell.width.start));
      entry.layout.grid_row = static_cast<std::uint32_t>(axes.height.index(*item.cell.height.start));
    }
    if (*item.cell.height.start < first_row) {
      first_row = *item.cell.height.start;
      result.baseline = pos.y + child.ascent();
    }
  }
  if (b.input.pass == Pass::Final && may_have_anchors) {
    // Static wrappers do not establish a containing block for positioned descendants.
    bool containing = s.position != Position::Static || depth == 1;
    std::vector<NodeId> pending(n.children.begin(), n.children.end());
    while (!pending.empty()) {
      auto child = pending.back();
      pending.pop_back();
      auto& c = node(child);
      auto& cs = c.style;
      if (cs.display == Display::None)
        continue;
      if (containing && cs.position == Position::Static)
        pending.insert(pending.end(), c.children.begin(), c.children.end());
      if (cs.position != Position::Absolute)
        continue;
      Anchor anchor{};
      anchor.x = alignment(s, cs, false);
      anchor.y = alignment(s, cs, true);
      for (bool v : {horizontal, vertical}) {
        auto r = v ? cs.grid_row : cs.grid_column;
        auto& a = axes.axis(v);
        auto start = grid_line(r.start, v ? rows : cols), end = grid_line(r.end, v ? rows : cols);
        if (start && r.end.kind == GridPlacement::Kind::Span)
          end = *start + r.end.value;
        if (end && r.start.kind == GridPlacement::Kind::Span)
          start = *end - r.start.value;
        // Reversed lines swap, and an empty range spans one track.
        if (start && end && *start >= *end) {
          if (*start == *end)
            end = *start + 1;
          else
            std::swap(start, end);
        }
        float lo = b.border.start(v), hi = result.size.axis(v) - b.border.end(v) - b.scrollbar.axis(v);
        if (start && *start >= a.first && *start <= a.last)
          lo = a.positions[a.index(*start)];
        if (end && *end >= a.first && *end <= a.last)
          hi = a.positions[a.index(*end)] - (*end != a.last && *end != a.first ? a.gap : 0);
        if (!containing) {
          lo = b.offset.axis(v);
          hi = lo + result.size.axis(v) - b.inset.axis(v);
        }
        anchor.origin.axis(v) = lo;
        anchor.area.axis(v) = std::max(0.f, hi - lo);
      }
      if (containing)
        c.placement().grid = anchor;
      else
        c.placement().local = anchor;
    }
  }
  return result;
}
}  // namespace taffy::detail
