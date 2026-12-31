#include "internal.hpp"

namespace taffy::detail {
namespace {
void simple_constraints(const Style& s, const Input& in, Dimensions& preferred, Space& available) {
  preferred = in.known;
  available = in.space;
  for (bool v : {horizontal, vertical}) {
    auto& size = preferred.axis(v);
    if (!size && !in.content_only && !s.size.axis(v).is_auto())
      size = s.size.axis(v).value;
    if (size) {
      *size = std::max(0.f, *size);
      available.axis(v) = AS::definite(*size);
    } else if (auto space = in.space.axis(v).pixels())
      available.axis(v) = AS::definite(std::max(0.f, *space));
  }
}
bool can_collapse(const Style& s) {
  return s.display == Display::Block && !isolated(s);
}
Measurement checked_measure(Measure& measure, NodeId id, const MeasureInput& query) {
  auto m = measure(id, query);
  if (!finite(m.size.width) || !finite(m.size.height) || m.size.width < 0 || m.size.height < 0 ||
      !finite(m.first_baseline.value_or(0)))
    throw std::invalid_argument("invalid measurement");
  return m;
}
}  // namespace
Box::Box(const Style& s, Input in, bool simple, bool bare)
    : style(s), input(in), ratio(in.content_only ? Opt{} : s.aspect_ratio) {
  if (simple) {
    maximum = {infinity, infinity};
    simple_constraints(s, in, preferred, available);
    inner = preferred;
    return;
  }
  if (!bare) {
    padding = edges(s.padding, in.parent.width);
    border = edges(s.border, in.parent.width);
    margin = edges(s.margin, in.parent.width);
    scrollbar = {s.overflow.y == Overflow::Scroll ? s.scrollbar_width : 0,
                 s.overflow.x == Overflow::Scroll ? s.scrollbar_width : 0};
    offset = {padding.left + border.left, padding.top + border.top};
  }
  for (bool v : {horizontal, vertical}) {
    float floor = sum(padding, v) + sum(border, v);
    pb.axis(v) = floor;
    inset.axis(v) = floor + scrollbar.axis(v);
    float extra = s.box_sizing == BoxSizing::ContentBox ? floor : 0;
    adjustment.axis(v) = extra;
    auto dimension = [&](Length l) -> Opt {
      if (in.content_only)
        return {};
      if (auto d = resolve(l, in.parent.axis(v)))
        return *d + extra;
      return {};
    };
    minimum.axis(v) = std::max(floor, dimension(s.min_size.axis(v)).value_or(0));
    maximum.axis(v) = dimension(s.max_size.axis(v)).value_or(infinity);
    auto known = in.known.axis(v);
    preferred.axis(v) = known ? known : dimension(s.size.axis(v));
    if (auto x = preferred.axis(v))
      preferred.axis(v) = bound(v, *x);
  }
  if (ratio) {
    for (bool v : {horizontal, vertical}) {
      float f = v ? 1.f / *ratio : *ratio;
      if (s.min_size.axis(v).is_auto() && s.size.axis(v).is_auto())
        minimum.axis(v) = std::max(minimum.axis(v), (minimum.axis(!v) - adjustment.axis(!v)) * f + adjustment.axis(v));
      if (!in.known.axis(v) && !(v && s.display == Display::Block && in.known.width) && s.max_size.axis(v).is_auto() &&
          s.size.axis(v).is_auto())
        maximum.axis(v) = std::min(maximum.axis(v), (maximum.axis(!v) - adjustment.axis(!v)) * f + adjustment.axis(v));
    }
    auto& [w, h] = preferred;
    if (w && !h)
      h = bound(true, from_ratio(true, *w));
    else if (h && !w)
      w = bound(false, from_ratio(false, *h));
  }
  for (bool v : {horizontal, vertical}) {
    auto a = in.space.axis(v);
    if (!in.content_only) {
      if (s.size.axis(v).unit == Unit::MinContent)
        a = AS::min_content();
      if (s.size.axis(v).unit == Unit::MaxContent)
        a = AS::max_content();
    }
    if (auto d = preferred.axis(v))
      a = AS::definite(*d);
    if (auto x = a.pixels())
      a = AS::definite(bound(v, *x));
    available.axis(v) = reduce(a, inset.axis(v));
    if (preferred.axis(v))
      inner.axis(v) = available.axis(v).value;
  }
}
Align physical(Align a, bool reverse) {
  if (a == Align::FlexStart)
    return reverse ? Align::End : Align::Start;
  if (a == Align::FlexEnd)
    return reverse ? Align::Start : Align::End;
  return a;
}
Distribution distribute(Align a, float free, std::size_t count, bool reverse) {
  if (count == 0)
    return {};
  if (a == Align::SafeCenter || a == Align::SafeEnd)
    a = free < 0 ? Align::Start : (a == Align::SafeCenter ? Align::Center : Align::End);
  if (a == Align::Normal || a == Align::Stretch)
    a = Align::FlexStart;
  if (free < 0 && (a == Align::SpaceEvenly || a == Align::SpaceAround || a == Align::SpaceBetween))
    a = Align::Start;
  const float n = static_cast<float>(count);
  switch (physical(a, reverse)) {
    case Align::Center:
      return {free / 2, 0};
    case Align::End:
      return {free, 0};
    case Align::SpaceBetween:
      return count > 1 ? Distribution{0, free / (n - 1)} : Distribution{reverse ? free : 0, 0};
    case Align::SpaceAround:
      return {free / (2 * n), free / n};
    case Align::SpaceEvenly:
      return {free / (n + 1), free / (n + 1)};
    default:
      return {};
  }
}
void Engine::hide(NodeId id) {
  std::vector<NodeId> pending{id};
  while (!pending.empty()) {
    auto& n = node(pending.back());
    pending.pop_back();
    n.invalidate();
    n.table.reset();
    n.visible = false;
    n.layout = {};
    n.final = Entry{};
    pending.insert(pending.end(), n.children.begin(), n.children.end());
  }
}
Result Engine::layout(NodeId id, Input input) {
  auto& n = node(id);
  // A leaf without percentage sizing resolves entirely from known dimensions
  // and available space. Its parent can change between intrinsic and final sizing.
  if (!n.percentages)
    input.parent = {};
  if (n.style.display == Display::None) {
    hide(id);
    return {};
  }
  if (!n.visible) {
    n.invalidate();
    n.visible = true;
  }
  if (input.pass == Pass::Final) {
    if (n.final && n.final->input == input)
      return n.final->output;
  } else {
    // A complete result also answers a query that only needs the size.
    const auto count = n.probes.size();
    auto at = n.next_probe;
    for (std::size_t tried = 0; tried < count; ++tried, ++at) {
      if (at >= count)
        at = 0;
      if (n.probes[at].answers(input)) {
        n.next_probe = at + 1;
        return n.probes[at].output;
      }
    }
  }
  ++depth;
  if (depth > max_depth)
    throw std::length_error("layout nesting limit");
  Result result;
  if (input.pass == Pass::Final)
    n.positioned_depth = 0;
  if (n.children.empty() && (n.simple_box || (n.plain_with_min && input.known.width && input.known.height))) {
    result = plain_leaf(id, input);
  } else {
    Box b(n, input);
    if (input.pass == Pass::Final) {
      n.layout = {};
      n.layout.padding = b.padding;
      n.layout.border = b.border;
      n.layout.margin = b.margin;
      n.layout.scrollbar_size = b.scrollbar;
      for (auto child : n.children) {
        auto& c = node(child);
        if (c.style.display == Display::None)
          hide(child);
        else if (c.style.position == Position::Absolute)
          c.placement().local = Anchor{{b.offset.width, b.offset.height}};
      }
    }
    if (n.children.empty())
      result = leaf(id, b);
    else
      switch (n.style.display) {
        case Display::Block:
          result = block(id, b);
          break;
        case Display::Flex:
          result = flex(id, b);
          break;
        case Display::Grid:
          result = grid(id, b);
          break;
        case Display::None:
          break;
      }
  }
  --depth;
  if (!finite(result.size.width) || !finite(result.size.height))
    throw std::overflow_error("non-finite layout");
  if (result.baseline && scrolls(n.style.overflow.y))
    result.baseline = clamp(*result.baseline, 0, result.size.height);
  if (input.pass == Pass::Final) {
    n.layout.size = result.size;
    n.layout.first_baseline = result.baseline;
    n.final.emplace(input, result);
  } else {
    // Never evict a probe from the current computation. Deeply nested flex
    // and grid containers revisit the same constraints from multiple passes.
    // Recycle large working sets on the first miss of a later computation.
    constexpr std::size_t retained_probes = 9;
    if (n.probe_epoch != store.epoch && n.probes.size() >= retained_probes)
      n.probes.clear();
    n.probe_epoch = store.epoch;
    n.probes.emplace_back(input, result);
  }
  return result;
}
// A leaf without edges, percentages or an aspect ratio needs no resolved box. With
// both axes assigned, only the explicit minima can affect it otherwise.
Result Engine::plain_leaf(NodeId id, const Input& input) {
  auto& n = node(id);
  const bool final = input.pass == Pass::Final;
  Dimensions preferred;
  Space available;
  simple_constraints(n.style, input, preferred, available);
  if (!n.simple_box && !input.content_only)
    for (bool v : {horizontal, vertical}) {
      auto& size = *preferred.axis(v);
      size = std::max(size, value(n.style.min_size.axis(v), {}));
      available.axis(v) = AS::definite(size);
    }
  if (input.width_only && preferred.width)
    return {{*preferred.width, 0}};
  const bool collapsible = can_collapse(n.style);
  if (input.size_only && preferred.width && preferred.height && !collapsible)
    return {{*preferred.width, *preferred.height}};
  // Still measure fixed cells in the final pass for overflow and baselines.
  const auto m = checked_measure(measure, id, {final ? Dimensions{} : input.known, available, input.pass});
  Result r;
  r.size = {preferred.width.value_or(m.size.width), preferred.height.value_or(m.size.height)};
  r.baseline = m.first_baseline;
  r.through = r.size.height == 0 && m.size.height == 0 && collapsible;
  if (final) {
    n.layout = {};
    n.layout.content_size = {std::max(r.size.width, m.size.width), std::max(r.size.height, m.size.height)};
  }
  return r;
}
Result Engine::leaf(NodeId id, const Box& b) {
  const auto& s = b.style;
  auto preferred = b.preferred;
  if (b.ratio) {
    for (bool v : {horizontal, vertical})
      if (!b.input.known.axis(v) && !resolve(s.size.axis(v), b.input.parent.axis(v)) &&
          !resolve(s.size.axis(!v), b.input.parent.axis(!v)))
        preferred.axis(v).reset();
  }
  bool collapsible = can_collapse(s) && b.minimum.height == 0;
  if (b.input.width_only && preferred.width)
    return {{*preferred.width, 0}};
  if (b.input.size_only && preferred.width && preferred.height && !collapsible)
    return {{*preferred.width, *preferred.height}};
  MeasureInput query{b.input.pass == Pass::Final ? Dimensions{} : b.input.known, b.available, b.input.pass};
  auto m = checked_measure(measure, id, query);
  Result r;
  r.size.width = b.bound(false, preferred.width.value_or(m.size.width + b.inset.width));
  float height = m.size.height + b.inset.height;
  if (b.ratio)
    height = std::max(height, b.from_ratio(true, r.size.width));
  r.size.height = b.bound(true, preferred.height.value_or(height));
  if (m.first_baseline)
    r.baseline = *m.first_baseline + b.offset.height;
  r.through = collapsible && r.size.height == 0 && m.size.height == 0;
  if (b.input.pass == Pass::Final)
    node(id).layout.content_size = {
        std::max(r.size.width - sum(b.border, false) - b.scrollbar.width, m.size.width + sum(b.padding, false)),
        std::max(r.size.height - sum(b.border, true) - b.scrollbar.height, m.size.height + sum(b.padding, true))};
  return r;
}
void Engine::place(NodeId id, Point<float> p, Dimensions parent) {
  auto& n = node(id);
  if (n.style.position == Position::Relative) {
    const auto& r = n.style.inset;
    p.x += resolve(r.left, parent.width).value_or(-value(r.right, parent.width));
    p.y += resolve(r.top, parent.height).value_or(-value(r.bottom, parent.height));
  }
  n.layout.location = p;
}
void Engine::absolute(NodeId id, Extent area, Point<float> origin, const Anchor& anchor) {
  const auto& s = node(id).style;
  Input in{{}, {area.width, area.height}, {AS::definite(area.width), AS::definite(area.height)}, Pass::Final};
  Box b(s, in);
  // Inset-modified containing block per axis, relative to origin. An auto inset
  // is bounded by the static position, so content cannot extend past the far edge.
  struct Range {
    float low = 0, high = 0;
    float size() const { return high - low; }
  };
  Size<Range> bounds;
  auto self_alignment = [&](bool v) {
    return (v ? s.align_self : s.justify_self).value_or(Align::Normal);
  };
  for (bool v : {horizontal, vertical}) {
    const float length = area.axis(v);
    const auto start = resolve(s.inset.start(v), length), end = resolve(s.inset.end(v), length);
    Range range{start.value_or(0), length - end.value_or(0)};
    if (!start && !end) {
      const float low = anchor.origin.axis(v) - origin.axis(v);
      const float high = low + anchor.area.axis(v);
      switch (v ? anchor.y : anchor.x) {
        case Align::Center:
        case Align::SafeCenter: {
          const float center = (low + high) / 2;
          if (std::abs(center) <= std::abs(length - center))
            range.high = 2 * center;
          else
            range.low = 2 * center - length;
          break;
        }
        case Align::End:
        case Align::FlexEnd:
        case Align::SafeEnd:
          range.high = high;
          break;
        default:
          range.low = low;
          break;
      }
    }
    // Overconstrained insets reduce the weaker one until the block is empty.
    if (range.high < range.low)
      (!start && end ? range.low : range.high) = !start && end ? range.high : range.low;
    bounds.axis(v) = range;
    const float room = std::max(0.f, range.size() - sum(b.margin, v));
    const auto align = self_alignment(v);
    if (start && end && !b.preferred.axis(v) && (align == Align::Normal || align == Align::Stretch))
      in.known.axis(v) = b.bound(v, room);
    in.space.axis(v) = AS::definite(room);
  }
  if (b.ratio) {
    if (in.known.width)
      in.known.height = b.bound(true, b.from_ratio(true, *in.known.width));
    else if (in.known.height)
      in.known.width = b.bound(false, b.from_ratio(false, *in.known.height));
  }
  auto result = layout(id, in);
  Point<float> p;
  for (bool v : {horizontal, vertical}) {
    const float length = area.axis(v);
    const auto range = bounds.axis(v);
    const bool start = !s.inset.start(v).is_auto(), end = !s.inset.end(v).is_auto();
    const float occupied = result.size.axis(v) + sum(b.margin, v);
    const float base = origin.axis(v);
    const float free = range.size() - occupied;
    float pos = base + range.low;
    if (start && end) {
      const bool auto_start = s.margin.start(v).is_auto(), auto_end = s.margin.end(v).is_auto();
      if (auto_start && auto_end)
        pos += v ? free / 2 : std::max(0.f, free) / 2;
      else if (auto_start)
        pos += free;
      else if (!auto_end) {
        const auto align = self_alignment(v);
        const float aligned = range.low + distribute(physical(align, false), free, 1).start;
        // Overflowing content stays inside the containing block if it can.
        const float far = std::max(range.high, length) - occupied;
        pos = base + (free >= 0 || align == Align::Normal ? aligned
                                                          : std::max(std::min(aligned, far), std::min(range.low, 0.f)));
      }
    } else if (end)
      pos += free;
    else if (!start) {
      const float start_edge = anchor.origin.axis(v);
      const float span = anchor.area.axis(v);
      auto align = v ? anchor.y : anchor.x;
      // With two auto insets the safe fallback is relative to the
      // inset-modified containing block, possibly outside a static wrapper.
      if (align == Align::SafeCenter) {
        const float center = start_edge + span / 2;
        const float radius = std::max(0.f, std::min(center - base, base + length - center));
        pos = center - std::min(occupied / 2, radius);
      } else if (align == Align::SafeEnd)
        pos = std::max(base, start_edge + span - occupied);
      else
        pos = start_edge + distribute(align, span - occupied, 1).start;
    }
    p.axis(v) = pos + b.margin.start(v);
  }
  node(id).layout.location = p;
}
// Resolve absolute children against the nearest positioned ancestor. The stored
// location remains relative to that containing block, even across static nodes.
void Engine::position_children(NodeId id, NodeId containing, Point<float> relative) {
  if (++depth > max_depth)
    throw std::length_error("layout nesting limit");
  auto& n = node(id);
  if (n.children.empty() || n.positioned_depth == depth) {
    --depth;
    return;
  }
  // A cached subtree may have skipped recursive sizing. Positioning calls
  // this function only for containers, so count visible leaf children too.
  if (depth == max_depth && std::ranges::any_of(n.children, [&](NodeId child) {
        return node(child).style.display != Display::None;
      }))
    throw std::length_error("layout nesting limit");
  auto& l = n.layout;
  bool independent = true;
  l.content_size = {};
  const auto& cb = node(containing).layout;
  const bool grid = n.style.display == Display::Grid;
  const bool in_grid = node(containing).style.display == Display::Grid;
  std::uint32_t order = 0;
  std::optional<std::uint32_t> positioned;
  for (auto child : n.children) {
    auto& c = node(child);
    if (n.style.display == Display::Block && c.style.display == Display::None)
      continue;
    const bool after_grid = grid && !in_flow(c.style);
    if (after_grid && !positioned) {
      // Most grids consist entirely of in-flow cells.
      positioned = static_cast<std::uint32_t>(std::ranges::count_if(n.children, [&](NodeId item) {
        return in_flow(node(item).style);
      }));
    }
    auto index = after_grid ? (*positioned)++ : order++;
    if (c.style.display == Display::None)
      continue;
    if (c.style.position == Position::Absolute) {
      independent = false;
      // The containing block and the static position can come from different
      // ancestors. Only a direct child of the grid is aligned in its area.
      const auto& anchors = c.placement();
      auto fixed = anchors.local;
      fixed.origin.x += relative.x;
      fixed.origin.y += relative.y;
      if (in_grid && anchors.grid)
        absolute(child, anchors.grid->area, anchors.grid->origin, id == containing ? *anchors.grid : fixed);
      else {
        Extent area{std::max(0.f, cb.size.width - sum(cb.border, false) - cb.scrollbar_size.width),
                    std::max(0.f, cb.size.height - sum(cb.border, true) - cb.scrollbar_size.height)};
        absolute(child, area, {cb.border.left, cb.border.top}, fixed);
      }
    }
    c.layout.order = index;
    // A cached child can come from a time when this node was a grid.
    if (!grid)
      c.layout.grid_row = c.layout.grid_column = 0;
    if (!c.children.empty()) {
      if (c.style.position == Position::Static)
        position_children(child, containing, {relative.x + c.layout.location.x, relative.y + c.layout.location.y});
      else
        position_children(child, child, {});
      if (c.style.position == Position::Static && !c.positioned_depth)
        independent = false;
    }
    // Both extents are final as soon as the child subtree is positioned.
    const auto& box = c.layout;
    for (bool v : {horizontal, vertical}) {
      auto& size = l.content_size.axis(v);
      float far = box.size.axis(v);
      if (c.style.overflow.axis(v) == Overflow::Visible)
        far = std::max(far, box.content_size.axis(v) + box.border.start(v));
      size = std::max(size, box.location.axis(v) + far - l.border.start(v));
    }
  }
  for (bool v : {horizontal, vertical}) {
    auto& size = l.content_size.axis(v);
    size += l.padding.end(v);
    size = std::max(size, l.size.axis(v) - sum(l.border, v) - l.scrollbar_size.axis(v));
  }
  n.positioned_depth = independent ? static_cast<std::uint8_t>(depth) : 0;
  --depth;
}
void Engine::run(NodeId root, Space space) {
  auto& n = node(root);
  if (n.style.display == Display::None) {
    hide(root);
    return;
  }
  // A static grid contains absolute descendants only while it is the root. Its
  // cached result can predate that, with areas owned by an outer grid.
  if (!store.positioned && n.style.display == Display::Grid && n.style.position == Position::Static)
    n.final.reset();
  Dimensions parent{space.width.pixels(), space.height.pixels()};
  if (n.style.position == Position::Absolute && parent.width && parent.height)
    absolute(root, {*parent.width, *parent.height}, {}, {});
  else {
    Input in{{}, parent, space, Pass::Final};
    Box box(n, in);
    for (bool v : {horizontal, vertical})
      in.space.axis(v) = reduce(in.space.axis(v), sum(box.margin, v));
    if (n.style.display == Display::Block && !box.preferred.width && n.style.size.width.is_auto())
      in.known.width = in.space.width.pixels();
    layout(root, in);
    place(root, {box.margin.left, box.margin.top}, parent);
  }
  n.layout.order = 0;
  n.layout.grid_row = 0;
  n.layout.grid_column = 0;
  position_children(root, root, {});
}
}  // namespace taffy::detail
