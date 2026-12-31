#include <atomic>

#include "internal.hpp"
namespace taffy::detail {
namespace {
std::uint64_t next_owner() {
  static std::atomic<std::uint64_t> serial{1};
  return serial.fetch_add(1, std::memory_order_relaxed);
}
void validate(const Style& s) {
  auto valid = [](float x) {
    return std::isfinite(x) && x >= 0;
  };
  if (!valid(s.flex_grow) || !valid(s.flex_shrink) || !valid(s.scrollbar_width) ||
      (s.aspect_ratio && (!valid(*s.aspect_ratio) || *s.aspect_ratio == 0)))
    throw std::invalid_argument("invalid style scalar");
  auto length = [](Length l, bool negative = false, bool track = false, bool basis = false) {
    if ((!basis && l.unit == Unit::Content) || !std::isfinite(l.value) || (!negative && l.value < 0) ||
        (!track && (l.unit == Unit::Fraction || l.unit == Unit::FitLength || l.unit == Unit::FitPercent)))
      throw std::invalid_argument("invalid length");
  };
  for (auto r : {s.margin, s.inset})
    for (auto l : {r.left, r.right, r.top, r.bottom})
      length(l, true);
  for (auto r : {s.border, s.padding})
    for (auto l : {r.left, r.right, r.top, r.bottom})
      length(l);
  for (auto pair : {s.size, s.min_size, s.max_size, s.gap}) {
    length(pair.width);
    length(pair.height);
  }
  length(s.flex_basis, false, false, true);
  auto check_track = [&](Track t) {
    length(t.min);
    length(t.max, false, true);
  };
  check_track(s.grid_auto_columns);
  check_track(s.grid_auto_rows);
  for (const auto* tracks : {&s.grid_template_columns, &s.grid_template_rows})
    for (auto t : *tracks)
      check_track(t);
  for (auto p : {s.grid_column.start, s.grid_column.end, s.grid_row.start, s.grid_row.end}) {
    if (p.kind == GridPlacement::Kind::Line)
      (void)line(p.value);
    if (p.kind == GridPlacement::Kind::Span)
      (void)span(p.value);
  }
}
}  // namespace
void ChildList::erase(NodeId id) {
  // Search from both ends at once. Lists are usually taken apart in order.
  for (std::size_t low = head_, high = ids_.size(); low < high; ++low) {
    --high;
    if (ids_[low] != id && ids_[high] != id)
      continue;
    const auto at = ids_.begin() + static_cast<std::ptrdiff_t>(ids_[low] == id ? low : high);
    const auto first = ids_.begin() + static_cast<std::ptrdiff_t>(head_);
    if (at - first < ids_.end() - at - 1) {
      std::move_backward(first, at, at + 1);
      ++head_;
    } else
      ids_.erase(at);
    trim();
    return;
  }
}
void Node::assign_style(Style&& value) {
  // Classify once per style change, not on every sizing probe.
  constexpr auto zero = Rect<Length>::all(px(0));
  auto plain = [](Length l) {
    return l.is_auto() || l.unit == Unit::Length;
  };
  auto floor = [](Length l) {
    return l.is_auto() || l == px(0);
  };
  bare = value.margin == zero && value.border == zero && value.padding == zero && !value.aspect_ratio &&
         value.scrollbar_width == 0;
  plain_with_min = bare && value.max_size.width.is_auto() && value.max_size.height.is_auto() &&
                   plain(value.min_size.width) && plain(value.min_size.height) && plain(value.size.width) &&
                   plain(value.size.height);
  simple_box = plain_with_min && floor(value.min_size.width) && floor(value.min_size.height);
  percentages = false;
  for (const auto& r : {value.margin, value.border, value.padding})
    for (auto l : {r.left, r.right, r.top, r.bottom})
      percentages |= l.unit == Unit::Percent;
  for (const auto& d : {value.size, value.min_size, value.max_size})
    percentages |= d.width.unit == Unit::Percent || d.height.unit == Unit::Percent;
  style = std::move(value);
}
Store::Store() : owner(next_owner()) {}
NodeId Store::add(Style style) {
  validate(style);
  std::uint32_t index{};
  if (free) {
    index = *free;
    free = slots[index].next;
  } else {
    if (slots.size() >= std::numeric_limits<std::uint32_t>::max())
      throw std::length_error("node limit");
    index = static_cast<std::uint32_t>(slots.size());
    slots.emplace_back();
  }
  auto& slot = slots[index];
  slot.node.emplace().assign_style(std::move(style));
  ++count;
  return {owner, index, slot.generation};
}
void Store::erase(NodeId id) {
  auto& slot = slots[id.slot_];
  slot.node.reset();
  --count;
  if (++slot.generation != 0) {
    slot.next = free;
    free = id.slot_;
  }
}
void Store::invalidate(NodeId id) {
  // Only direct edits in one row can reuse the previous table's track sizes.
  // Reordering or reparenting invalidates the grid itself.
  auto& edited = get(id);
  edited.table.reset();
  if (edited.parent)
    if (auto& table = get(*edited.parent).table) {
      const auto row = edited.layout.grid_row;
      if (table->changed_row.value_or(row) != row)
        table.reset();
      else
        table->changed_row = row;
    }
  for (auto cur = std::optional{id}; cur;) {
    auto& n = get(*cur);
    // An earlier edit already cleared the rest of this path. Reparenting
    // invalidates both parents explicitly. Probe-only entries still count.
    if (!n.final && n.probes.empty())
      break;
    n.invalidate();
    cur = n.parent;
  }
}
Tree::Tree() : store_(std::make_unique<Store>()) {}
Tree::~Tree() = default;
void Tree::check_mutable() const {
  if (store_->busy)
    throw std::logic_error("tree is being laid out");
}
void Tree::reserve(std::size_t n) {
  check_mutable();
  store_->slots.reserve(n);
}
void Tree::clear() {
  check_mutable();
  store_->positioned.reset();
  store_->slots.clear();
  store_->count = 0;
  store_->free.reset();
  store_->owner = next_owner();
}
NodeId Tree::new_leaf(Style style) {
  check_mutable();
  return store_->add(std::move(style));
}
NodeId Tree::new_with_children(Style style, std::span<const NodeId> ids) {
  std::vector<NodeId> copy(ids.begin(), ids.end());
  auto id = new_leaf(std::move(style));
  try {
    set_children(id, copy);
  } catch (...) {
    store_->erase(id);
    throw;
  }
  return id;
}
bool Tree::contains(NodeId id) const noexcept {
  return store_->valid(id);
}
std::size_t Tree::size() const noexcept {
  return store_->count;
}
std::optional<NodeId> Tree::parent(NodeId id) const {
  return store_->get(id).parent;
}
std::span<const NodeId> Tree::children(NodeId id) const {
  return store_->get(id).children;
}
const Style& Tree::style(NodeId id) const {
  return store_->get(id).style;
}
void Tree::set_style(NodeId id, Style style) {
  check_mutable();
  auto& n = store_->get(id);
  if (n.style == style)
    return;
  validate(style);
  n.assign_style(std::move(style));
  store_->invalidate(id);
}
void Tree::mark_dirty(NodeId id) {
  check_mutable();
  store_->invalidate(id);
}
bool Tree::dirty(NodeId id) const {
  return !store_->get(id).final;
}
const Layout& Tree::layout(NodeId id) const {
  check_mutable();
  auto& n = store_->get(id);
  if (!n.final)
    throw std::logic_error("compute layout before reading results");
  return n.layout;
}
void Tree::detach(NodeId id) {
  check_mutable();
  auto& n = store_->get(id);
  if (!n.parent)
    return;
  auto old = *n.parent;
  store_->get(old).children.erase(id);
  n.parent.reset();
  n.invalidate();
  store_->invalidate(old);
}
void Tree::set_children(NodeId id, std::span<const NodeId> ids) {
  check_mutable();
  auto& n = store_->get(id);
  if (std::ranges::equal(n.children, ids))
    return;
  // Validate the entire change before releasing any old relationship.
  std::vector<NodeId> next(ids.begin(), ids.end());
  // The tree is exclusively borrowed here. Restore marks even on invalid edits.
  struct Marks {
    Store& store;
    std::span<const NodeId> ids;
    std::size_t count = 0;
    Marks(Store& s, std::span<const NodeId> list) : store(s), ids(list) {}
    Marks(const Marks&) = delete;
    Marks& operator=(const Marks&) = delete;
    Marks(Marks&&) = delete;
    Marks& operator=(Marks&&) = delete;
    ~Marks() {
      for (auto child : ids.first(count))
        store.unlist(child);
    }
  } marks(*store_, next);
  for (auto child : next) {
    auto& c = store_->get(child);
    if (c.listed)
      throw std::invalid_argument("duplicate child");
    c.listed = true;
    ++marks.count;
  }
  for (auto ancestor = std::optional{id}; ancestor; ancestor = parent(*ancestor))
    if (store_->get(*ancestor).listed)
      throw std::invalid_argument("tree cycle");
  for (auto child : n.children)
    if (!store_->get(child).listed) {
      auto& c = store_->get(child);
      c.parent.reset();
      c.invalidate();
    }
  for (auto child : next) {
    auto& c = store_->get(child);
    if (c.parent == id)
      continue;
    if (c.parent) {
      // Release every child that moves from this parent in one pass.
      const auto old = *c.parent;
      store_->get(old).children.erase_if([&](NodeId sibling) {
        auto& s = store_->get(sibling);
        if (s.listed)
          s.parent.reset();
        return s.listed;
      });
      store_->invalidate(old);
    }
    c.parent = id;
    c.invalidate();
  }
  n.children.assign(std::move(next));
  store_->invalidate(id);
}
void Tree::add_child(NodeId id, NodeId child) {
  insert_child(id, children(id).size(), child);
}
void Tree::insert_child(NodeId id, std::size_t index, NodeId child) {
  check_mutable();
  auto& n = store_->get(id);
  if (index > n.children.size())
    throw std::out_of_range("child index");
  if (parent(child) == id)
    throw std::invalid_argument("duplicate child");
  for (auto p = std::optional{id}; p; p = parent(*p))
    if (*p == child)
      throw std::invalid_argument("tree cycle");
  n.children.insert(index, child);
  detach(child);
  auto& c = store_->get(child);
  c.parent = id;
  c.invalidate();
  store_->invalidate(id);
}
NodeId Tree::remove_child(NodeId id, std::size_t index) {
  const auto& list = store_->get(id).children;
  if (index >= list.size())
    throw std::out_of_range("child index");
  const auto child = list[index];
  detach(child);
  return child;
}
NodeId Tree::replace_child(NodeId id, std::size_t index, NodeId child) {
  const auto& list = store_->get(id).children;
  std::vector<NodeId> next(list.begin(), list.end());
  auto old = std::exchange(next.at(index), child);
  set_children(id, next);
  return old;
}
void Tree::remove(NodeId id) {
  check_mutable();
  auto& n = store_->get(id);
  detach(id);
  for (auto child : n.children) {
    auto& c = store_->get(child);
    c.parent.reset();
    c.invalidate();
  }
  store_->erase(id);
}
void Tree::compute(NodeId root, Space space, Measure& measure) {
  check_mutable();
  const auto& node = store_->get(root);
  for (auto a : {space.width, space.height})
    if (!std::isfinite(a.value))
      throw std::invalid_argument("invalid space");
  // A final size may come from layout as a child. Only the last completed
  // root pass also guarantees the offsets and containing blocks still match.
  const auto& last = store_->positioned;
  if (node.final && last && last->id == root && last->space == space)
    return;
  struct Guard {
    bool& busy;
    explicit Guard(bool& b) : busy(b) { busy = true; }
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
    Guard(Guard&&) = delete;
    Guard& operator=(Guard&&) = delete;
    ~Guard() { busy = false; }
  } guard(store_->busy);
  ++store_->epoch;
  if (auto p = parent(root))
    store_->invalidate(*p);
  try {
    if (last && (last->id != root || last->space != space))
      store_->positioned.reset();
    Engine engine{*store_, measure};
    engine.run(root, space);
    store_->positioned = Store::PositionedRoot{root, space};
  } catch (...) {
    store_->positioned.reset();
    for (auto& s : store_->slots)
      if (s.node) {
        s.node->invalidate();
        s.node->table.reset();
      }
    throw;
  }
}
}  // namespace taffy::detail
