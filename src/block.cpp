#include "internal.hpp"

namespace taffy::detail {
Result Engine::block(NodeId id, const Box& b) {
  auto& n = node(id);
  auto& s = b.style;
  Result out;
  const bool independent = s.align_content != Align::Normal || isolated(s);
  bool top = b.input.collapse_top && !independent && b.offset.height == 0;
  bool bottom =
      b.input.collapse_bottom && !independent && !b.preferred.height && b.padding.bottom == 0 && b.border.bottom == 0;
  float intrinsic = 0;
  if (!b.inner.width) {
    // Shrink to fit. A parent that wants this box to fill passes a known width.
    for (auto child : n.children) {
      const Style& cs = node(child).style;
      if (!in_flow(cs))
        continue;
      const float margins = sum(edges(cs.margin, b.inner.width), false);
      Input q{{}, b.inner, b.available};
      q.space.width = reduce(q.space.width, margins);
      q.size_only = q.width_only = true;
      intrinsic = std::max(intrinsic, layout(child, q).size.width + margins);
    }
  }
  out.size.width = b.outer(false, intrinsic);
  if (b.input.width_only)
    return out;
  const float width = b.content(false, out.size.width);
  Dimensions parent{width, b.input.definite_height ? b.inner.height : Opt{}};
  float cursor = b.offset.height;
  Margin pending;
  bool through = true;
  for (auto child : n.children) {
    auto& c = node(child);
    auto& cs = c.style;
    if (cs.display == Display::None)
      continue;
    if (cs.position == Position::Absolute) {
      if (b.input.pass == Pass::Final)
        // Margins that still collapse with this box move the box itself.
        c.placement().local = Anchor{
            {b.offset.width, cursor + (top ? 0 : pending.total())}, {width, 0}, cs.justify_self.value_or(Align::Start)};
      continue;
    }
    Input q{{}, parent, b.available, b.input.pass, false, true, true};
    q.size_only = b.input.size_only;
    Box cb(c, q);
    float room = width - sum(cb.margin, false);
    q.space.width = AS::definite(std::max(0.f, room));
    q.space.height = reduce(q.space.height, sum(cb.margin, true));
    auto justify = cs.justify_self.value_or(s.justify_items);
    if (!cb.preferred.width && cs.size.width.is_auto() && (justify == Align::Normal || justify == Align::Stretch))
      q.known.width = cb.bound(false, room);
    auto measured = layout(child, q);
    pending.add(cb.margin.top);
    pending.add(measured.top);
    if (top)
      out.top.add(pending);
    float y = cursor + (top ? 0 : pending.total());
    const float free = room - measured.size.width;
    const float x = b.offset.width + cb.margin.left +
                    (auto_margins(cs, false) ? auto_offset(cs, false, free) : offset(justify, free));
    if (b.input.pass == Pass::Final)
      place(child, {x, y}, parent);
    if (!out.baseline && (measured.baseline || scrolls(cs.overflow.y)))
      out.baseline = y + measured.ascent();
    if (!measured.through) {
      cursor = y + measured.size.height;
      top = false;
      through = false;
      pending = {};
    }
    pending.add(measured.bottom);
    pending.add(cb.margin.bottom);
  }
  if (top)
    out.top.add(pending);
  if (bottom && cursor - b.offset.height + b.inset.height >= b.minimum.height)
    out.bottom = pending;
  if (!bottom && !top)
    cursor += pending.total();
  out.size.height = b.outer(true, cursor - b.offset.height);
  auto alignment = s.align_content == Align::SpaceBetween ? Align::Start : s.align_content;
  float shift =
      distribute(alignment, std::max(0.f, out.size.height - b.inset.height - (cursor - b.offset.height)), 1).start;
  if (shift != 0) {
    if (out.baseline)
      *out.baseline += shift;
    if (b.input.pass == Pass::Final)
      for (auto child : n.children) {
        auto& c = node(child);
        if (in_flow(c.style))
          c.layout.location.y += shift;
      }
  }
  out.through = through && out.size.height == 0 && !independent && b.minimum.height == 0;
  return out;
}
}  // namespace taffy::detail
