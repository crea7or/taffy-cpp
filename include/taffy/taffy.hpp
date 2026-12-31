#pragma once
#include <concepts>
#include <functional>
#include <initializer_list>
#include <memory>
#include <span>
#include <taffy/style.hpp>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace taffy {
namespace detail {
struct Store;
}
class NodeId {
  friend struct detail::Store;
  std::uint64_t owner_ = 0;
  std::uint32_t slot_ = 0, generation_ = 0;
  NodeId(std::uint64_t owner, std::uint32_t slot, std::uint32_t generation)
      : owner_(owner), slot_(slot), generation_(generation) {}

 public:
  NodeId() = default;
  // For dense side tables owned by one tree. Removal can recycle this index.
  [[nodiscard]] std::uint32_t storage_index() const noexcept { return slot_; }
  bool operator==(const NodeId&) const = default;
  struct Hash {
    std::size_t operator()(NodeId id) const noexcept {
      return std::hash<std::uint64_t>{}((std::uint64_t{id.generation_} << 32) | id.slot_);
    }
  };
};
// Unrounded border box. Absolute positions use the containing block as origin.
struct Layout {
  std::uint32_t order = 0;
  Point<float> location{};
  Size<float> size{}, content_size{}, scrollbar_size{};
  Rect<float> padding{}, border{}, margin{};
  std::optional<float> first_baseline;
  // Zero-based starts including implicit tracks for in-flow grid items.
  std::uint32_t grid_row = 0, grid_column = 0;
  bool operator==(const Layout&) const = default;
};
enum class Pass { Probe, Final };
struct MeasureInput {
  Dimensions known_dimensions;
  Space available_space;
  Pass pass = Pass::Probe;
};
// Content dimensions and optional first baseline, before border and padding.
struct Measurement {
  Size<float> size{};
  std::optional<float> first_baseline{};
};

namespace detail {
// Synchronous borrowing keeps the algorithms independent of the context type.
struct Measure {
  Measure() = default;
  Measure(const Measure&) = delete;
  Measure& operator=(const Measure&) = delete;
  Measure(Measure&&) = delete;
  Measure& operator=(Measure&&) = delete;
  virtual Measurement operator()(NodeId, const MeasureInput&) = 0;

 protected:
  ~Measure() = default;
};
class Tree {
 public:
  Tree();
  ~Tree();
  Tree(const Tree&) = delete;
  Tree& operator=(const Tree&) = delete;
  Tree(Tree&&) = delete;
  Tree& operator=(Tree&&) = delete;
  void reserve(std::size_t capacity);
  void clear();
  NodeId new_leaf(Style style = {});
  NodeId new_with_children(Style style, std::span<const NodeId> children);
  NodeId new_with_children(Style style, std::initializer_list<NodeId> children) {
    return new_with_children(std::move(style), std::span<const NodeId>(children));
  }
  void remove(NodeId id);
  void detach(NodeId child);
  void set_children(NodeId parent, std::span<const NodeId> children);
  void set_children(NodeId parent, std::initializer_list<NodeId> children) {
    set_children(parent, std::span<const NodeId>(children));
  }
  void add_child(NodeId parent, NodeId child);
  void insert_child(NodeId parent, std::size_t index, NodeId child);
  NodeId remove_child(NodeId parent, std::size_t index);
  NodeId replace_child(NodeId parent, std::size_t index, NodeId child);
  [[nodiscard]] bool contains(NodeId id) const noexcept;
  [[nodiscard]] std::size_t size() const noexcept;
  [[nodiscard]] std::optional<NodeId> parent(NodeId id) const;
  [[nodiscard]] std::span<const NodeId> children(NodeId id) const;
  [[nodiscard]] const Style& style(NodeId id) const;
  void set_style(NodeId id, Style style);
  void mark_dirty(NodeId id);
  [[nodiscard]] bool dirty(NodeId id) const;
  [[nodiscard]] const Layout& layout(NodeId id) const;

 protected:
  void compute(NodeId id, Space space, Measure& measure);
  void check_mutable() const;

 private:
  std::unique_ptr<Store> store_;
};
}  // namespace detail

// Owns its contexts and copies child sequences. Reacquire borrowed views after edits,
// reserve() or a new layout. An ID survives reallocation but not removal or clear().
template <class Context = std::monostate>
class TaffyTree final : private detail::Tree {
  using Base = detail::Tree;
  // Indexed by storage slot. Separate allocations keep context pointers stable.
  std::vector<std::unique_ptr<Context>> contexts_;
  Context* find_context(NodeId id) const noexcept {
    const std::size_t slot = id.storage_index();
    return slot < contexts_.size() ? contexts_[slot].get() : nullptr;
  }
  void store_context(NodeId id, Context&& value) {
    const std::size_t slot = id.storage_index();
    if (slot >= contexts_.size())
      contexts_.resize(slot + 1);
    contexts_[slot] = std::make_unique<Context>(std::move(value));
  }
  void drop_context(NodeId id) noexcept {
    if (id.storage_index() < contexts_.size())
      contexts_[id.storage_index()].reset();
  }

 public:
  using Base::add_child;
  using Base::children;
  using Base::contains;
  using Base::detach;
  using Base::dirty;
  using Base::insert_child;
  using Base::layout;
  using Base::mark_dirty;
  using Base::new_leaf;
  using Base::new_with_children;
  using Base::parent;
  using Base::remove_child;
  using Base::replace_child;
  using Base::reserve;
  using Base::set_children;
  using Base::set_style;
  using Base::size;
  using Base::style;
  NodeId new_leaf_with_context(Style style, Context context) {
    auto id = new_leaf(std::move(style));
    try {
      store_context(id, std::move(context));
    } catch (...) {
      Base::remove(id);
      throw;
    }
    return id;
  }
  void set_context(NodeId id, Context value) {
    mark_dirty(id);
    if (auto* old = find_context(id))
      *old = std::move(value);
    else
      store_context(id, std::move(value));
  }
  void clear_context(NodeId id) {
    mark_dirty(id);
    drop_context(id);
  }
  [[nodiscard]] const Context* context(NodeId id) const {
    (void)style(id);
    return find_context(id);
  }
  void clear() {
    Base::clear();
    contexts_.clear();
  }
  void remove(NodeId id) {
    Base::remove(id);
    drop_context(id);
  }
  void compute_layout(NodeId root, Space space = {}) {
    compute_layout_with_measure(root, space, [](NodeId, const MeasureInput&, Context*) {
      return Measurement{};
    });
  }
  // Calls fn synchronously. The context pointer can be null. External changes to
  // measurement data or policy require mark_dirty() on the affected leaves.
  template <class Fn>
    requires std::is_invocable_r_v<Measurement, Fn&, NodeId, const MeasureInput&, Context*>
  void compute_layout_with_measure(NodeId root, Space space, Fn&& fn) {
    struct Callback final : detail::Measure {
      TaffyTree& tree;
      Fn& f;
      Callback(TaffyTree& t, Fn& func) : tree(t), f(func) {}
      Measurement operator()(NodeId id, const MeasureInput& input) override {
        return std::invoke(f, id, input, tree.find_context(id));
      }
    } callback{*this, fn};
    compute(root, space, callback);
  }
};
}  // namespace taffy
