#pragma once
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <limits>
#include <taffy/taffy.hpp>

namespace taffy::detail {
using Opt = std::optional<float>;
using Extent = Size<float>;
using Edges = Rect<float>;
using AS = AvailableSpace;
constexpr float infinity = std::numeric_limits<float>::infinity();
constexpr bool horizontal = false, vertical = true;
constexpr bool scrolls(Overflow o) {
  return o == Overflow::Hidden || o == Overflow::Scroll;
}
// Takes part in its parent's layout.
constexpr bool in_flow(const Style& s) {
  return s.display != Display::None && s.position != Position::Absolute;
}
// Margins of an isolated box never collapse with those of its children.
constexpr bool isolated(const Style& s) {
  return scrolls(s.overflow.x) || scrolls(s.overflow.y) || s.position == Position::Absolute;
}
constexpr bool auto_margins(const Style& s, bool v) {
  return s.margin.start(v).is_auto() || s.margin.end(v).is_auto();
}
// Offset of a box whose auto margins share the positive free space.
constexpr float auto_offset(const Style& s, bool v, float free) {
  return s.margin.start(v).is_auto() ? std::max(0.f, free) / (s.margin.end(v).is_auto() ? 2.f : 1.f) : 0;
}
// An item aligned this way fills its line or grid area.
constexpr bool stretches(Align align, const Style& s, bool v) {
  return align == Align::Stretch && s.size.axis(v).is_auto() && !auto_margins(s, v);
}
// Total of the gaps between adjacent boxes or tracks.
template <class Count>
constexpr float gaps(float gap, Count count) {
  return count ? gap * static_cast<float>(count - 1) : 0;
}
constexpr float sum(const Edges& r, bool v) {
  return r.start(v) + r.end(v);
}
constexpr Opt resolve(Length l, Opt basis) {
  if (l.unit == Unit::Length)
    return l.value;
  if (l.unit == Unit::Percent && basis)
    return l.value * *basis;
  return {};
}
constexpr float value(Length l, Opt basis) {
  return l.unit == Unit::Length ? l.value : l.unit == Unit::Percent && basis ? l.value * *basis : 0;
}
inline bool finite(float x) {
  return std::isfinite(x);
}
inline Edges edges(const Rect<Length>& r, Opt width) {
  return {value(r.left, width), value(r.right, width), value(r.top, width), value(r.bottom, width)};
}
constexpr AS reduce(AS a, float delta) {
  return a.pixels() ? AS::definite(std::max(0.f, a.value - delta)) : a;
}
constexpr float clamp(float x, float lo, float hi) {
  return std::max(lo, std::min(x, hi));
}
struct Input {
  Dimensions known{}, parent{};
  Space space{};
  Pass pass = Pass::Probe;
  bool content_only : 1 = false;
  bool collapse_top : 1 = false;
  bool collapse_bottom : 1 = false;
  // A used flex height can still be indefinite for descendant percentages.
  bool definite_height : 1 = true;
  // Intrinsic probes that consume only dimensions can omit baseline placement.
  bool size_only : 1 = false;
  // The caller reads the width alone. The reported height is meaningless.
  bool width_only : 1 = false;
  bool operator==(const Input&) const = default;
  // A result computed for more outputs also answers a narrower query.
  bool answers(const Input& q) const {
    return known == q.known && parent == q.parent && space == q.space && content_only == q.content_only &&
           collapse_top == q.collapse_top && collapse_bottom == q.collapse_bottom &&
           definite_height == q.definite_height && size_only <= q.size_only && width_only <= q.width_only;
  }
};
struct Margin {
  float positive = 0, negative = 0;
  void add(float m) {
    positive = std::max(positive, m);
    negative = std::min(negative, m);
  }
  void add(Margin m) {
    add(m.positive);
    add(m.negative);
  }
  float total() const { return positive + negative; }
};
struct Result {
  Extent size{};
  Opt baseline{};
  Margin top{}, bottom{};
  bool through = false;
  // A later pass changed the width, which a width-only query would not see.
  bool width_revised = false;
  // Without a baseline, boxes align at the bottom edge.
  float ascent() const { return baseline.value_or(size.height); }
};
struct Entry {
  Input input{};
  Result output{};
  Entry() = default;
  Entry(const Input& in, const Result& out) : input(in), output(out) {}
  // Answers must not depend on which queries an earlier edit left in the cache.
  bool answers(const Input& q) const { return input.answers(q) && (!q.width_only || !output.width_revised); }
};
struct Anchor {
  Point<float> origin{};
  Extent area{};
  Align x = Align::Start, y = Align::Start;
};
// Child IDs in order. Removal closes the gap from the nearer end, so clearing a
// list one child at a time from either end takes linear time in total.
class ChildList {
  std::vector<NodeId> ids_;
  // Vacated slots before the first child. Always fewer than the live children.
  std::size_t head_ = 0;

 public:
  [[nodiscard]] auto begin() const noexcept { return ids_.begin() + static_cast<std::ptrdiff_t>(head_); }
  [[nodiscard]] auto end() const noexcept { return ids_.end(); }
  [[nodiscard]] std::size_t size() const noexcept { return ids_.size() - head_; }
  [[nodiscard]] bool empty() const noexcept { return size() == 0; }
  [[nodiscard]] NodeId operator[](std::size_t i) const { return ids_[head_ + i]; }
  [[nodiscard]] NodeId front() const { return ids_[head_]; }
  void assign(std::vector<NodeId>&& ids) noexcept {
    ids_ = std::move(ids);
    head_ = 0;
  }
  void insert(std::size_t index, NodeId id) { ids_.insert(begin() + static_cast<std::ptrdiff_t>(index), id); }
  void erase(NodeId id);
  template <class Predicate>
  void erase_if(Predicate remove) {
    ids_.erase(std::remove_if(ids_.begin() + static_cast<std::ptrdiff_t>(head_), ids_.end(), remove), ids_.end());
    trim();
  }

 private:
  void trim() {
    if (head_ >= size()) {
      ids_.erase(ids_.begin(), begin());
      head_ = 0;
    }
  }
};
// Rows of a regular table after its last final layout. Dropped by any edit that is
// not confined to the cells of one row.
struct Table {
  Input input;
  std::vector<float> heights;
  std::optional<std::uint32_t> changed_row;
};
// Only absolutely positioned children need these two coordinate systems.
struct Anchors {
  Anchor local{};
  std::optional<Anchor> grid;
};
struct Node {
  Style style;
  ChildList children;
  std::optional<NodeId> parent;
  Layout layout{};
  std::optional<Entry> final;
  std::vector<Entry> probes;
  std::uint64_t probe_epoch = 0;
  // Every pass asks in the same order, so the next hit usually follows the last one.
  std::size_t next_probe = 0;
  std::unique_ptr<Anchors> anchors;
  Anchors& placement() {
    if (!anchors)
      anchors = std::make_unique<Anchors>();
    return *anchors;
  }
  std::unique_ptr<Table> table;
  bool visible = true;
  bool listed = false;
  bool simple_box : 1 = false;
  bool plain_with_min : 1 = false;
  // Some box length is a percentage, so the parent size affects the result.
  bool percentages : 1 = true;
  // Zero margin, border and padding, and no scrollbar or aspect ratio.
  bool bare : 1 = false;
  // Zero while dirty or if an absolute descendant needs an outside containing block.
  std::uint8_t positioned_depth = 0;
  void assign_style(Style&& value);
  void invalidate() {
    positioned_depth = 0;
    final.reset();
    probes.clear();
    next_probe = 0;
    probe_epoch = 0;
  }
};
struct Slot {
  std::optional<Node> node;
  std::uint32_t generation = 1;
  std::optional<std::uint32_t> next;
};
struct FlexItem {
  NodeId id;
  const Style* style = nullptr;
  Edges margin{};
  Align alignment = Align::Stretch;
  float base = 0, floor = 0, lower = 0, upper = infinity, hypothetical = 0, target = 0;
  float cross = 0, ascent = 0, violation = 0;
  Opt preferred_cross;
  // Width from the content of a column item whose width and ratio leave it open.
  Opt content_width;
  // Padding and border outside a content-box size.
  Extent adjustment{};
  float min_cross = 0, max_cross = infinity;
  bool stretch = false, frozen = false, definite_height = true;
};
struct FlexLine {
  std::size_t begin = 0, count = 0;
  float intrinsic = 0, used = 0, cross = 0;
  // Extents around the shared baseline. Negative margins can make either negative.
  float ascent = -infinity, descent = -infinity;
};
struct FlexScratch {
  std::vector<FlexItem> items;
  std::vector<FlexLine> lines;
};
struct GridScratch;
struct GridPool {
  GridPool();
  ~GridPool();
  GridPool(const GridPool&) = delete;
  GridPool& operator=(const GridPool&) = delete;
  GridPool(GridPool&&) = delete;
  GridPool& operator=(GridPool&&) = delete;
  std::vector<std::unique_ptr<GridScratch>> levels;
};
struct Store {
  struct PositionedRoot {
    NodeId id;
    Space space;
  };
  std::optional<PositionedRoot> positioned;
  std::vector<FlexScratch> flex_scratch;
  GridPool grid_scratch;
  std::uint64_t owner;
  std::vector<Slot> slots;
  std::optional<std::uint32_t> free;
  std::size_t count = 0;
  bool busy = false;
  std::uint64_t epoch = 0;
  Store();
  bool valid(NodeId id) const noexcept {
    return owner == id.owner_ && id.slot_ < slots.size() && slots[id.slot_].generation == id.generation_ &&
           slots[id.slot_].node.has_value();
  }
  // The root is checked at the API boundary. While layout is running,
  // structural mutations are forbidden and every child ID stays valid.
  Node& layout_node(NodeId id) noexcept {
    assert(valid(id));
    return *slots[id.slot_].node;
  }
  Node& get(NodeId id) {
    if (!valid(id))
      throw std::out_of_range("invalid, foreign or expired node");
    return *slots[id.slot_].node;
  }
  // For destructors. Every marked ID was valid when it was marked.
  void unlist(NodeId id) noexcept {
    if (valid(id))
      slots[id.slot_].node->listed = false;
  }
  NodeId add(Style style);
  void erase(NodeId id);
  void invalidate(NodeId id);
};
// Outer size along v that an aspect ratio gives for the outer size along the other
// axis. The ratio excludes the adjustment, the padding and border of a content box.
constexpr float ratio_size(float ratio, const Extent& adjustment, bool v, float other) {
  const float length = other - adjustment.axis(!v);
  return (v ? length / ratio : length * ratio) + adjustment.axis(v);
}
struct Box {
  const Style& style;
  Input input;
  Edges padding, border, margin;
  Extent pb{}, inset{}, offset{}, scrollbar{}, minimum{}, maximum{}, adjustment{};
  Dimensions preferred{}, inner{};
  Space available{};
  Opt ratio{};
  Box(const Style&, Input, bool simple = false, bool bare = false);
  Box(const Node& n, Input in) : Box(n.style, in, n.simple_box, n.bare) {}
  float bound(bool v, float x) const { return clamp(x, minimum.axis(v), maximum.axis(v)); }
  float outer(bool v, float content) const { return bound(v, preferred.axis(v).value_or(content + inset.axis(v))); }
  float content(bool v, float outer) const { return std::max(0.f, outer - inset.axis(v)); }
  float from_ratio(bool v, float other) const { return ratio_size(*ratio, adjustment, v, other); }
  float gap(bool v) const { return value(style.gap.axis(v), inner.axis(v)); }
};
struct Distribution {
  float start = 0, between = 0;
};
Distribution distribute(Align align, float free, std::size_t count, bool reverse = false);
Align physical(Align align, bool reverse);
// Offset of a single box in its free space.
inline float offset(Align align, float free, bool reverse = false) {
  const bool start = align == Align::Start ||
                     (!reverse && (align == Align::Stretch || align == Align::Normal || align == Align::FlexStart));
  return start ? 0 : distribute(align, free, 1, reverse).start;
}
struct Engine {
  static constexpr std::size_t max_depth = max_layout_depth;
  Store& store;
  Measure& measure;
  std::size_t depth = 0;
  Node& node(NodeId id) noexcept { return store.layout_node(id); }
  void run(NodeId root, Space space);
  Result layout(NodeId id, Input input);
  Result leaf(NodeId id, const Box& box);
  Result plain_leaf(NodeId id, const Input& input);
  Result flex(NodeId id, const Box& box);
  Result block(NodeId id, const Box& box);
  Result grid(NodeId id, const Box& box);
  void hide(NodeId id);
  void place(NodeId id, Point<float> position, Dimensions parent);
  void position_children(NodeId id, NodeId containing, Point<float> relative);
  void absolute(NodeId id, Extent area, Point<float> origin, const Anchor& anchor);
};
}  // namespace taffy::detail
