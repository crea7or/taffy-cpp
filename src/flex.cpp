#include "internal.hpp"

namespace taffy::detail {
namespace {
using Item = FlexItem;
// Freeze only the violations that agree with the sign of the total violation.
// This leaves the opposite set eligible to absorb the remaining free space.
void flex_lengths(std::span<Item> items, bool main, float room) {
  float hypothetical = 0;
  for (auto& i : items) {
    room -= sum(i.margin, main);
    hypothetical += i.hypothetical;
  }
  if (hypothetical == room) {
    for (auto& i : items)
      i.target = i.hypothetical;
    return;
  }
  const bool grow = hypothetical < room;
  auto factor = [grow](const Item& i) {
    return grow ? i.style->flex_grow : i.style->flex_shrink;
  };
  float initial = room;
  for (auto& i : items) {
    i.frozen = factor(i) == 0 || (grow ? i.base > i.hypothetical : i.base < i.hypothetical);
    i.target = i.frozen ? i.hypothetical : i.base;
    initial -= i.target;
  }
  for (std::size_t pass = 0; pass < items.size(); ++pass) {
    float available = room, factors = 0, scaled = 0;
    for (auto& i : items) {
      available -= i.frozen ? i.target : i.base;
      if (!i.frozen) {
        factors += factor(i);
        scaled += factor(i) * std::max(0.f, i.base - i.floor);
      }
    }
    if (factors == 0)
      break;
    if (factors < 1 && std::abs(initial * factors) < std::abs(available))
      available = initial * factors;
    float total = 0;
    for (auto& i : items)
      if (!i.frozen) {
        float share =
            grow ? factor(i) / factors : (scaled > 0 ? factor(i) * std::max(0.f, i.base - i.floor) / scaled : 0);
        float tentative = i.base + share * available;
        i.target = clamp(tentative, i.lower, i.upper);
        i.violation = i.target - tentative;
        total += i.violation;
      }
    if (total == 0)
      break;
    for (auto& i : items)
      if ((total > 0 && i.violation > 0) || (total < 0 && i.violation < 0))
        i.frozen = true;
  }
}
Align item_alignment(const Style& parent, const Style& child) {
  auto a = child.align_self.value_or(parent.align_items);
  return a == Align::Normal ? Align::Stretch : a;
}
}  // namespace
Result Engine::flex(NodeId id, const Box& b) {
  auto& n = node(id);
  auto& s = b.style;
  bool main = s.flex_direction == FlexDirection::Column || s.flex_direction == FlexDirection::ColumnReverse;
  bool cross = !main;
  bool reverse = s.flex_direction == FlexDirection::RowReverse || s.flex_direction == FlexDirection::ColumnReverse;
  const bool flip = s.flex_wrap == FlexWrap::WrapReverse;
  const bool wrap = flip || s.flex_wrap == FlexWrap::Wrap;
  const bool fill_line = s.flex_wrap == FlexWrap::NoWrap;
  auto parent = b.inner;
  if (!b.input.definite_height)
    parent.height.reset();
  float gap = b.gap(main), cross_gap = b.gap(cross);
  auto available = b.available;
  auto limits = available.axis(main);
  float wrap_limit = limits.pixels().value_or(limits.kind == AS::Kind::MinContent ? 0 : infinity);
  if (main && !parent.height)
    wrap_limit = infinity;
  wrap_limit = std::min(wrap_limit, b.content(main, b.maximum.axis(main)));
  // Own the buffers locally across recursive calls, which can grow the pool.
  if (store.flex_scratch.size() < depth)
    store.flex_scratch.resize(depth);
  auto buffers = std::move(store.flex_scratch[depth - 1]);
  auto& items = buffers.items;
  auto& lines = buffers.lines;
  auto finish = [&](Result result) {
    items.clear();
    lines.clear();
    store.flex_scratch[depth - 1] = std::move(buffers);
    return result;
  };
  float largest_contribution = 0;
  items.reserve(n.children.size());
  for (auto child : n.children) {
    const auto& child_node = node(child);
    const auto& cs = child_node.style;
    if (!in_flow(cs))
      continue;
    auto& i = items.emplace_back();
    i.id = child;
    i.style = &cs;
    i.alignment = item_alignment(s, cs);
    // Baselines only align along a row. Columns use the fallback alignment.
    if (main && i.alignment == Align::Baseline)
      i.alignment = Align::FlexStart;
    i.stretch = stretches(i.alignment, cs, cross);
    auto basis = resolve(cs.flex_basis, parent.axis(main));
    Opt preferred_main;
    // Limit on content from the cross axis, converted through the ratio.
    float content_limit = infinity;
    if (child_node.simple_box) {
      preferred_main = resolve(cs.size.axis(main), {});
      i.preferred_cross = resolve(cs.size.axis(cross), {});
    } else if (child_node.plain_with_min) {
      // No edges, maxima, percentages or aspect ratio to resolve.
      i.lower = value(cs.min_size.axis(main), {});
      i.min_cross = value(cs.min_size.axis(cross), {});
      preferred_main = resolve(cs.size.axis(main), {});
      i.preferred_cross = resolve(cs.size.axis(cross), {});
      if (preferred_main)
        *preferred_main = std::max(*preferred_main, i.lower);
      if (i.preferred_cross)
        *i.preferred_cross = std::max(*i.preferred_cross, i.min_cross);
    } else {
      Box cb(child_node, Input{{}, parent, available});
      i.margin = cb.margin;
      i.adjustment = cb.adjustment;
      i.min_cross = cb.minimum.axis(cross);
      i.max_cross = cb.maximum.axis(cross);
      i.preferred_cross = cb.preferred.axis(cross);
      preferred_main = cb.preferred.axis(main);
      i.floor = cb.pb.axis(main);
      i.lower = cb.minimum.axis(main);
      (cs.max_size.axis(main).is_auto() ? content_limit : i.upper) = cb.maximum.axis(main);
      if (basis)
        *basis += cb.adjustment.axis(main);
    }
    if (cs.flex_basis.is_auto()) {
      basis = preferred_main;
      // The base size ignores the item's own limits. They only bound the target.
      if (auto size = resolve(cs.size.axis(main), parent.axis(main)))
        basis = *size + (cs.box_sizing == BoxSizing::ContentBox ? i.floor : 0);
    }
    auto known_cross = i.preferred_cross;
    if (!known_cross && i.stretch && parent.axis(cross))
      known_cross = clamp(*parent.axis(cross) - sum(i.margin, cross), i.min_cross, i.max_cross);
    // A definite cross size sets the main size through the ratio. Stretching into
    // one of several lines is not definite, because the line follows its items.
    Opt transferred;
    if (cs.aspect_ratio && known_cross && (i.preferred_cross || !wrap))
      transferred = ratio_size(*cs.aspect_ratio, i.adjustment, main, *known_cross);
    const bool definite_ratio = transferred.has_value();
    // Browsers let the content of a row item with a definite height exceed it.
    if (definite_ratio && !main)
      content_limit = infinity;
    // Otherwise a column item is as wide as its content, and its height follows.
    if (main && cs.aspect_ratio && !i.preferred_cross && !definite_ratio) {
      Input q{{}, parent, available};
      q.space.width = reduce(q.space.width, sum(i.margin, cross));
      q.content_only = q.size_only = q.width_only = true;
      i.content_width = clamp(layout(child, q).size.width, i.min_cross, i.max_cross);
      transferred = ratio_size(*cs.aspect_ratio, i.adjustment, main, *i.content_width);
    }
    if (i.stretch && cs.max_size.axis(cross).is_auto())
      i.max_cross = infinity;
    auto intrinsic = [&](AS a) {
      Input query{{}, parent, available};
      query.known.axis(cross) = known_cross;
      query.space.axis(cross) = reduce(available.axis(cross), sum(i.margin, cross));
      query.content_only = true;
      query.size_only = true;
      query.width_only = !main;
      if (finite(i.max_cross) && query.space.axis(cross).pixels())
        query.space.axis(cross) = AS::definite(std::min(i.max_cross, query.space.axis(cross).value));
      query.space.axis(main) = a;
      return std::min(content_limit, layout(child, query).size.axis(main));
    };
    i.definite_height = main ? parent.height.has_value() || basis.has_value() || definite_ratio
                             : i.stretch || i.preferred_cross.has_value();
    bool min_basis = cs.flex_basis.unit == Unit::MinContent ||
                     (limits.kind == AS::Kind::MinContent && cs.flex_basis.unit != Unit::MaxContent);
    i.base = std::max(i.floor, basis ? *basis : intrinsic(min_basis ? AS::min_content() : AS::max_content()));
    if (transferred && !basis)
      i.base = clamp(definite_ratio ? *transferred : std::max(i.base, *transferred), i.lower, i.upper);
    if (cs.min_size.axis(main).is_auto() && !scrolls(cs.overflow.axis(main))) {
      // Content can exceed a size that only follows from the ratio.
      float cap = cs.size.axis(main).is_auto() ? i.upper : std::min(i.upper, preferred_main.value_or(infinity));
      if (cap > i.lower)
        i.lower = std::max(i.lower, std::min(cap, std::max(intrinsic(AS::min_content()), transferred.value_or(0))));
    }
    i.hypothetical = clamp(i.base, i.lower, i.upper);
    if (lines.empty() ||
        (wrap && lines.back().count && lines.back().used + gap + i.hypothetical + sum(i.margin, main) > wrap_limit))
      lines.push_back({items.size() - 1});
    auto& line = lines.back();
    if (line.count++)
      line.used += gap;
    float contribution = i.hypothetical;
    float outer_content = contribution;
    if (!main && !b.inner.axis(main) && !cs.flex_basis.is_auto() && basis && !limits.pixels()) {
      auto content = preferred_main;
      if (!content)
        content = intrinsic(min_basis ? AS::min_content() : AS::max_content());
      outer_content = clamp(*content, i.lower, i.upper);
      if ((*content < i.base && cs.flex_shrink > 0) || (*content > i.base && cs.flex_grow > 0))
        contribution = clamp(*content, i.lower, i.upper);
    }
    largest_contribution = std::max(largest_contribution, outer_content + sum(i.margin, main));
    line.intrinsic += contribution + sum(i.margin, main) + (line.count > 1 ? gap : 0);
    line.used += i.hypothetical + sum(i.margin, main);
  }
  // A wrapping container needs room for the largest individual contribution,
  // even when a later negative margin makes the sum smaller.
  float content_main = wrap && !main && !limits.pixels() ? largest_contribution : 0;
  for (const auto& l : lines)
    content_main = std::max(content_main, l.intrinsic);
  if (!main && lines.size() > 1 && limits.pixels() && finite(wrap_limit))
    content_main = std::max(content_main, wrap_limit);
  Result result;
  result.size.axis(main) = b.outer(main, content_main);
  if (b.input.width_only && !main)
    return finish(result);
  if (b.input.size_only && b.preferred.axis(cross)) {
    result.size.axis(cross) = *b.preferred.axis(cross);
    return finish(result);
  }
  float room = b.content(main, result.size.axis(main));
  if (!main || parent.height)
    parent.axis(main) = room;
  gap = value(s.gap.axis(main), room);
  float total_cross = gaps(cross_gap, lines.size());
  // A column without a width sizes itself before its items flex. Their ratios
  // cannot follow from the flexed heights yet, so their content counts instead.
  const bool content_width = main && !parent.width;
  float content_cross = total_cross;
  for (auto& l : lines) {
    auto row = std::span{items}.subspan(l.begin, l.count);
    flex_lengths(row, main, room - gaps(gap, l.count));
    float line_content = 0;
    for (auto& i : row) {
      if (i.stretch && fill_line && parent.axis(cross)) {
        i.cross = clamp(*parent.axis(cross) - sum(i.margin, cross), i.min_cross, i.max_cross);
      } else if (i.preferred_cross && (main || i.alignment != Align::Baseline) && !i.style->aspect_ratio) {
        i.cross = *i.preferred_cross;
      } else {
        Input q{{}, parent, available};
        q.definite_height = i.definite_height;
        q.known.axis(main) = i.target;
        q.space.axis(main) = AS::definite(i.target);
        q.space.axis(cross) = reduce(q.space.axis(cross), sum(i.margin, cross));
        q.known.axis(cross) = i.preferred_cross;
        q.size_only = main || i.alignment != Align::Baseline;
        q.width_only = main;
        auto measured = layout(i.id, q);
        i.cross = measured.size.axis(cross);
        if (main && i.style->aspect_ratio && !i.preferred_cross)
          i.cross = clamp(ratio_size(*i.style->aspect_ratio, i.adjustment, cross, i.target), i.min_cross, i.max_cross);
        i.ascent = measured.baseline.value_or(i.cross);
      }
      if (i.alignment == Align::Baseline && !main && !auto_margins(*i.style, true)) {
        l.ascent = std::max(l.ascent, i.ascent + i.margin.top);
        l.descent = std::max(l.descent, i.cross - i.ascent + i.margin.bottom);
      }
      l.cross = std::max(l.cross, i.cross + sum(i.margin, cross));
      line_content = std::max(line_content, i.content_width.value_or(i.cross) + sum(i.margin, cross));
    }
    l.cross = std::max(l.cross, l.ascent + l.descent);
    total_cross += l.cross;
    content_cross += line_content;
  }
  result.size.axis(cross) = b.outer(cross, content_width ? content_cross : total_cross);
  if (b.input.size_only)
    return finish(result);
  float cross_room = b.content(cross, result.size.axis(cross));
  if (fill_line && !lines.empty()) {
    lines.front().cross = cross_room;
    total_cross = cross_room;
  }
  if (!lines.empty() && (s.align_content == Align::Stretch || s.align_content == Align::Normal) &&
      cross_room > total_cross) {
    float extra = (cross_room - total_cross) / static_cast<float>(lines.size());
    for (auto& l : lines)
      l.cross += extra;
    total_cross = cross_room;
  }
  auto line_dist = distribute(s.align_content, cross_room - total_cross, lines.size(), flip);
  float cross_pos = b.offset.axis(cross) + line_dist.start;
  if (flip)
    std::ranges::reverse(lines);
  for (auto& l : lines) {
    auto row = std::span{items}.subspan(l.begin, l.count);
    float free = room - gaps(gap, row.size());
    int autos = 0;
    for (auto& i : row) {
      free -= i.target + sum(i.margin, main);
      autos += i.style->margin.start(main).is_auto() + i.style->margin.end(main).is_auto();
    }
    float automatic = autos ? std::max(free, 0.f) / static_cast<float>(autos) : 0;
    auto dist = distribute(s.justify_content, automatic > 0 ? 0 : free, row.size(), reverse);
    float at = b.offset.axis(main) + dist.start;
    if (reverse)
      std::ranges::reverse(row);
    for (auto& i : row) {
      auto& cs = *i.style;
      if (i.stretch)
        i.cross = clamp(l.cross - sum(i.margin, cross), i.min_cross, i.max_cross);
      else if (main && !parent.width && cs.size.width.unit == Unit::Percent)
        i.cross = clamp(value(cs.size.width, cross_room), i.min_cross, i.max_cross);
      float extra = l.cross - i.cross - sum(i.margin, cross);
      float shift = 0;
      if (auto_margins(cs, cross))
        shift = auto_offset(cs, cross, extra);
      else if (i.alignment == Align::Baseline && !main)
        // The aligned group as a whole sits at the cross-start edge.
        shift = (flip ? l.cross - l.ascent - l.descent : 0) + l.ascent - i.margin.top - i.ascent;
      else
        shift = offset(i.alignment, extra, flip);
      at += i.margin.start(main) + (cs.margin.start(main).is_auto() ? automatic : 0);
      float across = cross_pos + shift + i.margin.start(cross);
      Point<float> p = main ? Point<float>{across, at} : Point<float>{at, across};
      Input q{{}, parent, available, b.input.pass};
      q.definite_height = i.definite_height;
      q.known.axis(main) = i.target;
      q.known.axis(cross) = i.cross;
      if (main || (i.stretch && parent.height))
        q.parent.axis(cross) = cross_room;
      q.space = {AS::definite(*q.known.width), AS::definite(*q.known.height)};
      auto child = layout(i.id, q);
      if (b.input.pass == Pass::Final)
        place(i.id, p, {main ? cross_room : room, main ? room : cross_room});
      if (!result.baseline)
        result.baseline = p.y + child.ascent();
      at += i.target + i.margin.end(main) + (cs.margin.end(main).is_auto() ? automatic : 0) + gap + dist.between;
    }
    if (!flip && !main && finite(l.ascent) && &l == &lines.front())
      result.baseline = cross_pos + l.ascent;
    cross_pos += l.cross + cross_gap + line_dist.between;
  }
  if (b.input.pass == Pass::Final) {
    for (auto child : n.children) {
      auto& c = node(child);
      if (c.style.position != Position::Absolute || c.style.display == Display::None)
        continue;
      const bool packed = s.justify_content == Align::Normal || s.justify_content == Align::Stretch;
      auto justify = physical(packed ? Align::FlexStart : s.justify_content, reverse);
      // Flex main-axis static positions use the keyword without its safety flag.
      if (justify == Align::SafeEnd)
        justify = Align::End;
      if (justify == Align::SafeCenter)
        justify = Align::Center;
      if (s.justify_content == Align::SpaceBetween)
        justify = physical(Align::FlexStart, reverse);
      auto child_align = item_alignment(s, c.style);
      auto align = physical(child_align == Align::Stretch ? Align::FlexStart : child_align, flip);
      c.placement().local = Anchor{{b.offset.width, b.offset.height},
                                   {b.content(false, result.size.width), b.content(true, result.size.height)},
                                   main ? align : justify,
                                   main ? justify : align};
    }
  }
  return finish(result);
}
}  // namespace taffy::detail
