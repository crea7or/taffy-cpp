#include <algorithm>
#include <array>
#include <cfenv>
#include <cmath>
#include <limits>
#include <taffy/taffy.hpp>

#include "../src/internal.hpp"
#include "check.hpp"
using namespace taffy;
using AS = AvailableSpace;
Style box(float w, float h) {
  Style s;
  s.size = {px(w), px(h)};
  return s;
}
int main() {
  TestRunner run;
  run("unbounded fractional tracks preserve the invalid-operation flag", [] {
    TaffyTree tree;
    Style grid;
    grid.display = Display::Grid;
    grid.size.width = px(100);
    grid.grid_template_columns = {minmax(px(0), fr(1))};
    auto child = tree.new_leaf();
    auto root = tree.new_with_children(grid, {child});
#ifdef FE_INVALID
    std::feclearexcept(FE_INVALID);
#endif
    tree.compute_layout(root);
#ifdef FE_INVALID
    check(!std::fetestexcept(FE_INVALID), "unbounded track raised FE_INVALID");
#endif
    check(tree.layout(child).size.width == 100, "fractional track width");
  });
  // Ten logical pixels per character, wrapped per word.
  auto words = [](int count, int each) {
    return [=](NodeId, const MeasureInput& q, auto*) {
      const float word = static_cast<float>(each) * 10;
      const float all = word * static_cast<float>(count);
      const float room = q.known_dimensions.width.value_or(
          q.available_space.width.kind == AS::Kind::MinContent ? word : q.available_space.width.pixels().value_or(all));
      const float width = std::max(word, std::min(all, room));
      const float per_line = std::floor(width / word);
      return Measurement{{width, 10 * std::ceil(static_cast<float>(count) / per_line)}, 8.f};
    };
  };
  run("sibling grids do not share row sizes", [] {
    TaffyTree tree;
    Style grid;
    grid.display = Display::Grid;
    auto first = tree.new_with_children(grid, {tree.new_leaf(box(10, 25))});
    std::vector<NodeId> cells;
    for (int i = 0; i < 300; ++i)
      cells.push_back(tree.new_leaf());
    auto second = tree.new_with_children(grid, cells);
    Style column;
    column.flex_direction = FlexDirection::Column;
    auto root = tree.new_with_children(column, {first, second});
    std::optional<MeasureInput> probe;
    tree.compute_layout_with_measure(root, {}, [&](NodeId id, const MeasureInput& q, auto*) {
      if (id == cells[0] && !probe)
        probe = q;
      return Measurement{{10, 5}, {}};
    });
    check(probe && !probe->known_dimensions.height, "the first column pass saw another grid's rows");
    near(tree.layout(second).size.height, 1500);
  });
  run("absolute anchors follow a container that stops being a grid", [] {
    for (const bool nested : {false, true}) {
      auto overlay = box(10, 10);
      overlay.position = Position::Absolute;
      overlay.grid_column.start = line(2);
      overlay.inset.left = px(3);
      auto grid = box(200, 100);
      grid.display = Display::Grid;
      grid.position = Position::Relative;
      // The wrapper gets the same size from every container, so it stays cached.
      grid.grid_template_columns = {track(px(200))};
      grid.grid_template_rows = {track(px(100))};
      TaffyTree tree;
      auto leaf = tree.new_leaf(overlay);
      Style wrapper;
      wrapper.flex_grow = 1;
      auto parent = nested ? tree.new_with_children(wrapper, {leaf}) : leaf;
      auto root = tree.new_with_children(grid, {parent});
      tree.compute_layout(root);
      near(tree.layout(leaf).location.x, 203);
      for (auto display : {Display::Flex, Display::Block, Display::Grid}) {
        grid.display = display;
        tree.set_style(root, grid);
        tree.compute_layout(root);
        near(tree.layout(leaf).location.x, display == Display::Grid ? 203.f : 3.f);
      }
    }
  });
  run("absolute boxes shrink to nested block content", [] {
    TaffyTree tree;
    Style block;
    block.display = Display::Block;
    auto popup = block;
    popup.position = Position::Absolute;
    auto inner = block;
    inner.margin.left = px(6);
    auto content = tree.new_with_children(inner, {tree.new_leaf(box(109, 20))});
    auto menu = tree.new_with_children(popup, {content});
    block.size.width = px(300);
    auto root = tree.new_with_children(block, {menu});
    tree.compute_layout(root);
    near(tree.layout(menu).size.width, 115);
    near(tree.layout(content).size.width, 109);
  });
  run("absolute self alignment works between two insets", [] {
    TaffyTree tree;
    auto overlay = box(20, 10);
    overlay.position = Position::Absolute;
    overlay.inset = {px(10), px(30), px(4), px(6)};
    overlay.justify_self = Align::Center;
    overlay.align_self = Align::End;
    auto leaf = tree.new_leaf(overlay);
    auto root = tree.new_with_children(box(200, 100), {leaf});
    tree.compute_layout(root);
    near(tree.layout(leaf).location.x, 80);
    near(tree.layout(leaf).location.y, 84);
  });
  run("absolute grid lines can be given in reverse", [] {
    TaffyTree tree;
    auto grid = box(90, 30);
    grid.display = Display::Grid;
    grid.grid_template_columns = repeat(3, track(px(30)));
    Style overlay;
    overlay.position = Position::Absolute;
    overlay.inset = Rect<Length>::all(px(0));
    overlay.grid_column = {line(4), line(2)};
    auto leaf = tree.new_leaf(overlay);
    auto root = tree.new_with_children(grid, {leaf});
    tree.compute_layout(root);
    near(tree.layout(leaf).location.x, 30);
    near(tree.layout(leaf).size.width, 60);
  });
  run("static position inside a wrapper is not the grid corner", [] {
    TaffyTree tree;
    Style grid, wrapper, overlay = box(5, 5);
    grid.display = Display::Grid;
    wrapper.display = Display::Block;
    overlay.position = Position::Absolute;
    auto leaf = tree.new_leaf(overlay);
    auto root = tree.new_with_children(grid, {tree.new_with_children(wrapper, {tree.new_leaf(box(40, 24)), leaf})});
    tree.compute_layout(root);
    near(tree.layout(leaf).location.y, 24);
  });
  run("flex base size ignores the item's own minimum", [] {
    TaffyTree tree;
    Style wide, narrow;
    wide.size.width = narrow.size.width = px(74);
    wide.flex_grow = narrow.flex_grow = 1;
    wide.min_size.width = px(101);
    auto a = tree.new_leaf(wide), b = tree.new_leaf(narrow);
    auto root = tree.new_with_children(box(324, 10), {a, b});
    tree.compute_layout(root);
    near(tree.layout(a).size.width, 162);
    near(tree.layout(b).size.width, 162);
  });
  run("wrap-reverse rows share a baseline", [&] {
    TaffyTree tree;
    Style row;
    row.flex_wrap = FlexWrap::WrapReverse;
    row.align_items = Align::Baseline;
    auto low = box(10, 4);
    auto a = tree.new_leaf(low), b = tree.new_leaf();
    auto root = tree.new_with_children(row, {a, b});
    tree.compute_layout_with_measure(root, {}, [&](NodeId id, const MeasureInput&, auto*) {
      return id == a ? Measurement{} : Measurement{{20, 10}, 8.f};
    });
    // The empty box has no baseline of its own and uses its bottom edge.
    near(tree.layout(a).location.y, 4);
    near(tree.layout(b).location.y, 0);
  });
  run("grid baselines use measured text in fixed-height items", [&] {
    TaffyTree tree;
    Style grid;
    grid.display = Display::Grid;
    grid.align_items = Align::Baseline;
    Style item;
    item.size.height = px(107);
    auto leaf = tree.new_leaf(item);
    auto root = tree.new_with_children(grid, {leaf});
    tree.compute_layout_with_measure(root, {}, words(1, 4));
    near(tree.layout(leaf).location.y, 0);
    near(tree.layout(root).size.height, 107);
  });
  run("grid rows measure stretched items within their maximum width", [&] {
    TaffyTree tree;
    Style grid;
    grid.display = Display::Grid;
    grid.size.width = px(300);
    Style item;
    item.max_size.width = px(49);
    auto leaf = tree.new_leaf(item);
    auto root = tree.new_with_children(grid, {leaf});
    tree.compute_layout_with_measure(root, {}, words(3, 4));
    near(tree.layout(leaf).size.height, 30);
    near(tree.layout(root).size.height, 30);
  });
  run("shrink-to-fit grids do not stretch fractions", [] {
    TaffyTree tree;
    Style grid;
    grid.display = Display::Grid;
    grid.justify_self = Align::End;
    grid.grid_template_columns = {track(px(30)), track(fr(1))};
    auto inner = tree.new_with_children(grid, {tree.new_leaf(), tree.new_leaf(box(24, 5))});
    Style outer;
    outer.display = Display::Grid;
    outer.size.width = px(229);
    auto root = tree.new_with_children(outer, {inner});
    tree.compute_layout(root);
    near(tree.layout(inner).size.width, 54);
    near(tree.layout(inner).location.x, 175);
  });
  run("fractions fill a minimum height before auto rows stretch", [] {
    TaffyTree tree;
    Style grid;
    grid.display = Display::Grid;
    grid.min_size.height = px(114);
    grid.grid_template_rows = {minmax(px(4), fr(1)), track({})};
    auto leaf = tree.new_leaf();
    auto root = tree.new_with_children(grid, {leaf});
    tree.compute_layout(root);
    near(tree.layout(leaf).size.height, 114);
  });
  run("spanning items fill tracks up to their limits first", [&] {
    TaffyTree tree;
    Style grid;
    grid.display = Display::Grid;
    grid.size.width = px(290);
    Style wide, text;
    wide.size.width = px(95);
    wide.grid_column.start = span(2);
    text.min_size.width = px(37);
    auto a = tree.new_leaf(wide), b = tree.new_leaf(text);
    auto root = tree.new_with_children(grid, {a, b});
    tree.compute_layout_with_measure(root, {}, words(1, 4));
    // Bases 40 and 55. The free 195 is shared evenly.
    near(tree.layout(b).size.width, 137.5f);
  });
  run("dense placement resumes without skipping holes", [] {
    TaffyTree tree;
    Style grid;
    grid.display = Display::Grid;
    grid.grid_auto_flow = GridFlow::RowDense;
    grid.grid_template_columns = repeat(3, track(px(10)));
    auto cell = [&](int width, int column) {
      Style s;
      s.grid_column.end = span(width);
      if (column)
        s.grid_column.start = line(column);
      return tree.new_leaf(s);
    };
    // 0 0 2    The two-wide items leave the last column to smaller ones,
    // 1 1 3    including those placed after a search that ended further down.
    // 4 5 6
    std::vector<NodeId> ids{cell(2, 0), cell(2, 0), cell(1, 0), cell(1, 3), cell(1, 1), cell(1, 0), cell(1, 0)};
    auto root = tree.new_with_children(grid, ids);
    tree.compute_layout(root);
    const std::array<std::array<unsigned, 2>, 7> expected{{{0, 0}, {1, 0}, {0, 2}, {1, 2}, {2, 0}, {2, 1}, {2, 2}}};
    for (std::size_t i = 0; i < ids.size(); ++i) {
      const auto& l = tree.layout(ids[i]);
      check(l.grid_row == expected.at(i)[0] && l.grid_column == expected.at(i)[1], "dense cell " + std::to_string(i));
    }
  });
  run("regular grid edits agree with fresh general placement", [] {
    TaffyTree tree;
    Style grid;
    grid.display = Display::Grid;
    grid.size.width = percent(1);
    grid.align_content = Align::Start;
    grid.grid_template_columns = repeat(5, minmax(px(0), fr(1)));
    grid.gap = {px(3), px(7)};
    grid.padding = Rect<Length>::all(px(4));
    std::vector<NodeId> ids;
    for (int i = 0; i < 53; ++i) {
      Style cell;
      cell.size.height = px(20 + static_cast<float>(i % 3));
      ids.push_back(tree.new_leaf(cell));
    }
    auto root = tree.new_with_children(grid, ids);
    auto measure = [](NodeId, const MeasureInput& q, auto*) {
      return Measurement{{q.available_space.width.pixels().value_or(0) + 5, 36}, 9.f};
    };
    auto verify = [&](float width) {
      const Space space{AS::definite(width), AS::max_content()};
      tree.compute_layout_with_measure(root, space, measure);
      TaffyTree fresh;
      auto control = tree.style(root);
      // Dense placement gives the same cells for a hole-free row flow.
      control.grid_auto_flow = GridFlow::RowDense;
      auto other = fresh.new_leaf(control);
      for (auto id : tree.children(root))
        fresh.add_child(other, fresh.new_leaf(tree.style(id)));
      fresh.compute_layout_with_measure(other, space, measure);
      check(tree.layout(root) == fresh.layout(other), "grid box or overflow");
      std::size_t i = 0;
      for (auto id : tree.children(root))
        check(tree.layout(id) == fresh.layout(fresh.children(other)[i++]), "cell");
    };
    auto height = [&](int index, float h) {
      auto s = tree.style(ids[index]);
      s.size.height = px(h);
      tree.set_style(ids[index], s);
    };
    verify(521);
    height(27, 83);
    verify(521);
    height(27, 14);
    height(28, 33);
    verify(521);
    height(0, 50);
    height(52, 97);
    verify(521);
    height(52, 17);
    verify(380);
    std::swap(ids[3], ids[46]);
    tree.set_children(root, ids);
    verify(380);
    auto cell = tree.style(ids[16]);
    cell.margin.top = px(9);
    tree.set_style(ids[16], cell);
    verify(380);
    cell.margin.top = px(0);
    tree.set_style(ids[16], cell);
    verify(380);
    tree.mark_dirty(ids[14]);
    rejects<std::runtime_error>([&] {
      tree.compute_layout_with_measure(
          root, {AS::definite(380), AS::max_content()}, [&](NodeId id, const MeasureInput&, auto*) {
            if (id == ids[14])
              throw std::runtime_error("measurement failed");
            return Measurement{};
          });
    });
    verify(380);
    tree.compute_layout(ids[14]);
    verify(380);
    grid.gap.height = percent(.01f);
    tree.set_style(root, grid);
    verify(380);
    height(42, 100);
    verify(380);
    grid.gap.height = px(4);
    tree.set_style(root, grid);
    verify(380);
    auto hidden = tree.style(ids[4]);
    hidden.display = Display::None;
    tree.set_style(ids[4], hidden);
    verify(380);
    tree.remove_child(root, 10);
    verify(380);
  });
  run("grid stretch honors minimums and measured overflow", [] {
    TaffyTree tree;
    auto grid = box(100, 60);
    grid.display = Display::Grid;
    grid.grid_template_columns = {track(px(100))};
    grid.grid_template_rows = {track(px(60))};
    Style style;
    style.min_size = {px(110), px(70)};
    auto child = tree.new_leaf(style);
    auto root = tree.new_with_children(grid, {child});
    for (const float min : {70.f, 15.f, 80.f}) {
      style.min_size.height = px(min);
      tree.set_style(child, style);
      tree.compute_layout_with_measure(root, {}, [&](NodeId, const MeasureInput& q, auto*) {
        if (q.pass == Pass::Final) {
          near(q.available_space.width.value, 110);
          near(q.available_space.height.value, std::max(60.f, min));
        }
        return Measurement{{125, 105}, 14.f};
      });
      near(tree.layout(child).size.width, 110);
      near(tree.layout(child).size.height, std::max(60.f, min));
      near(tree.layout(child).first_baseline.value(), 14);
      near(tree.layout(root).content_size.height, 105);
    }
  });
  run("cached static wrappers keep external absolute positioning live", [] {
    TaffyTree tree;
    auto abs = box(20, 10);
    abs.position = Position::Absolute;
    abs.inset.right = px(7);
    auto overlay = tree.new_leaf(abs);
    auto wrapper = tree.new_with_children(box(50, 30), {overlay});
    auto panel = tree.new_with_children(box(80, 60), {wrapper});
    auto root = tree.new_with_children(box(200, 80), {panel});
    for (float width : {200.f, 260.f, 150.f}) {
      tree.set_style(root, box(width, 80));
      tree.compute_layout(root);
      near(tree.layout(overlay).location.x, width - 27);
      near(tree.layout(wrapper).content_size.width, width - 7);
    }
  });
  run("positioned root reuse respects both constraints and descendant edits", [] {
    TaffyTree tree;
    Style outer;
    outer.size = {percent(1), percent(1)};
    auto overlay = box(20, 10);
    overlay.position = Position::Absolute;
    overlay.inset.right = px(8);
    overlay.inset.bottom = px(3);
    const auto child = tree.new_leaf(overlay);
    const auto root = tree.new_with_children(outer, {child});
    auto verify = [&](float width, float height, float right) {
      for (int pass = 0; pass < 2; ++pass) {
        tree.compute_layout(root, {AS::definite(width), AS::definite(height)});
        near(tree.layout(child).location.x, width - right - 20);
        near(tree.layout(child).location.y, height - 13);
      }
    };
    verify(200, 100, 8);
    verify(150, 100, 8);
    verify(150, 120, 8);
    overlay.inset.right = px(13);
    tree.set_style(child, overlay);
    verify(150, 120, 13);
  });
  run("switching roots restores child offsets and order", [] {
    TaffyTree tree;
    auto column = box(200, 100);
    column.display = Display::Block;
    const auto first = tree.new_leaf(box(20, 10));
    const auto second = tree.new_leaf(box(80, 40));
    const auto root = tree.new_with_children(column, {first, second});
    for (int pass = 0; pass < 2; ++pass) {
      tree.compute_layout(root);
      near(tree.layout(second).location.y, 10);
      check(tree.layout(second).order == 1, "child order");
      tree.compute_layout(second);
      tree.compute_layout(second);
      near(tree.layout(second).location.y, 0);
      check(tree.layout(second).order == 0 && tree.dirty(root), "subtree root");
    }
  });
  run("a cached size probe alone still invalidates its ancestors", [] {
    // Exercise the intermediate cache state before final placement.
    detail::Store store;
    const auto root = store.add({});
    const auto leaf = store.add({});
    store.get(root).children.insert(0, leaf);
    store.get(leaf).parent = root;
    store.get(leaf).probes.emplace_back();
    store.get(root).probes.emplace_back();
    store.invalidate(leaf);
    check(store.get(leaf).probes.empty() && store.get(root).probes.empty(),
          "probe-only cache interrupted dirty propagation");
  });
  run("shared ancestors stop repeated edits without skipping dirty siblings", [] {
    TaffyTree tree;
    Style column;
    column.display = Display::Block;
    column.size.width = px(100);
    auto a = tree.new_leaf(box(20, 10));
    auto b = tree.new_leaf(box(20, 12));
    auto c = tree.new_leaf(box(20, 14));
    auto left = tree.new_with_children(column, {a, b});
    auto right = tree.new_with_children(column, {c});
    auto root = tree.new_with_children(column, {left, right});
    tree.compute_layout(root);
    near(tree.layout(root).size.height, 36);

    tree.mark_dirty(a);
    tree.mark_dirty(a);
    tree.set_style(a, box(20, 15));
    tree.set_style(b, box(20, 18));
    check(tree.dirty(root) && tree.dirty(left) && tree.dirty(a) && tree.dirty(b),
          "all changed paths must be invalidated");
    check(!tree.dirty(right) && !tree.dirty(c), "untouched branch lost its cache");
    tree.compute_layout(left);
    near(tree.layout(left).size.height, 33);
    check(tree.dirty(root), "subtree computation cleaned its parent");
    tree.set_style(b, box(20, 21));
    tree.set_style(c, box(20, 17));
    tree.compute_layout(root);
    near(tree.layout(root).size.height, 53);
    near(tree.layout(right).location.y, 36);

    tree.mark_dirty(b);
    tree.add_child(right, b);
    tree.mark_dirty(b);
    check(tree.dirty(left) && tree.dirty(right), "move missed one parent");
    tree.compute_layout(root);
    near(tree.layout(left).size.height, 15);
    near(tree.layout(right).size.height, 38);
    near(tree.layout(b).location.y, 17);
  });
  run("repeated dirty marks survive hidden layout and measurement failure", [] {
    TaffyTree tree;
    Style block;
    block.display = Display::Block;
    block.size.width = px(100);
    auto leaf = tree.new_leaf();
    auto branch = tree.new_with_children(block, {leaf});
    auto root = tree.new_with_children(block, {branch});
    auto compute = [&](float height) {
      tree.compute_layout_with_measure(root, {}, [&](auto, auto, auto*) {
        if (height < 0)
          throw std::runtime_error("measurement failed");
        return Measurement{{20, height}, {}};
      });
    };
    compute(12);
    Style hidden = block;
    hidden.display = Display::None;
    tree.set_style(branch, hidden);
    compute(12);
    near(tree.layout(leaf).size.height, 0);
    tree.mark_dirty(leaf);
    tree.mark_dirty(leaf);
    tree.set_style(branch, block);
    rejects<std::runtime_error>([&] {
      compute(-1);
    });
    tree.mark_dirty(leaf);
    compute(24);
    near(tree.layout(root).size.height, 24);
    tree.mark_dirty(leaf);
    compute(32);
    near(tree.layout(root).size.height, 32);
  });
  run("fixed leaf resizing preserves measured overflow and baseline", [] {
    TaffyTree tree;
    auto leaf = tree.new_leaf(box(50, 24));
    for (float width : {50.f, 120.f, 32.f}) {
      tree.set_style(leaf, box(width, 24));
      tree.compute_layout_with_measure(leaf, {}, [&](auto, const MeasureInput& input, auto*) {
        check(input.pass == Pass::Final, "unexpected leaf probe");
        near(input.available_space.width.value, width);
        return Measurement{{85, 42}, 17.f};
      });
      const auto& l = tree.layout(leaf);
      near(l.size.width, width);
      near(l.size.height, 24);
      near(l.content_size.width, std::max(width, 85.f));
      near(l.content_size.height, 42);
      near(l.first_baseline.value(), 17);
    }
  });
  run("invalid dimensions and tracks leave the last layout usable", [] {
    TaffyTree tree;
    auto root = tree.new_leaf(box(40, 15));
    tree.compute_layout(root);
    auto nan = std::numeric_limits<float>::quiet_NaN();
    for (auto width : {px(-1), px(nan), fr(1), content_basis, fit_content(px(4)).max, fit_content(percent(.2f)).max}) {
      auto bad = box(12, 8);
      bad.size.width = width;
      rejects<std::invalid_argument>([&] {
        tree.set_style(root, bad);
      });
    }
    rejects<std::invalid_argument>([] {
      (void)fit_content(fr(1));
    });
    for (int count : {0, 65536})
      rejects<std::invalid_argument>([&] {
        (void)repeat(count, track(px(10)));
      });
    rejects<std::invalid_argument>([&] {
      tree.compute_layout(root, {AS::definite(nan), {}});
    });
    near(tree.layout(root).size.width, 40);
  });
  run("rejected edits preserve ownership and subtree layout invalidates its parent", [] {
    TaffyTree tree;
    auto leaf = tree.new_leaf(box(25, 10));
    auto root = tree.new_with_children({}, {leaf});
    tree.compute_layout(root);
    rejects<std::out_of_range>([&] {
      tree.insert_child(root, 2, leaf);
    });
    rejects<std::invalid_argument>([&] {
      tree.insert_child(root, 0, leaf);
    });
    rejects<std::invalid_argument>([&] {
      tree.set_children(leaf, {root});
    });
    rejects<std::invalid_argument>([&] {
      (void)tree.new_with_children({}, {leaf, leaf});
    });
    check(tree.size() == 2 && tree.parent(leaf) == root, "rollback after failed edits");
    near(tree.layout(root).size.height, 10);
    tree.compute_layout(leaf);
    check(tree.dirty(root) && !tree.dirty(leaf), "subtree layout dirties ancestors");
    tree.compute_layout(root);
    near(tree.layout(root).size.width, 25);
  });
  run("a throwing context move rolls back node creation", [] {
    struct Context {
      Context() = default;
      ~Context() = default;
      Context(const Context&) = delete;
      Context& operator=(const Context&) = delete;
      Context(Context&&) noexcept(false) { throw std::runtime_error("context move"); }
      Context& operator=(Context&&) = delete;
    };
    TaffyTree<Context> tree;
    rejects<std::runtime_error>([&] {
      (void)tree.new_leaf_with_context({}, Context{});
    });
    check(tree.size() == 0, "failed context left a node");
    auto leaf = tree.new_leaf(box(10, 8));
    tree.compute_layout(leaf);
    near(tree.layout(leaf).size.height, 8);
  });
  run("resizing after simple and constrained style changes", [] {
    TaffyTree tree;
    auto child = tree.new_leaf(box(40, 12));
    auto parent = box(240, 80);
    parent.display = Display::Block;
    auto root = tree.new_leaf(parent);
    tree.add_child(root, child);
    auto resize = [&](float width, float expected) {
      parent.size.width = px(width);
      tree.set_style(root, parent);
      tree.compute_layout(root);
      near(tree.layout(child).size.width, expected);
    };
    resize(240, 40);
    auto constrained = box(40, 12);
    constrained.size.width = percent(.5f);
    constrained.min_size.width = px(60);
    constrained.max_size.width = px(100);
    tree.set_style(child, constrained);
    resize(240, 100);
    resize(150, 75);
    resize(90, 60);
    tree.set_style(child, box(40, 12));
    resize(240, 40);
  });
  run("regular auto flow follows the major axis including partial lines", [] {
    for (auto flow : {GridFlow::Row, GridFlow::RowDense, GridFlow::Column, GridFlow::ColumnDense}) {
      TaffyTree tree;
      Style grid;
      grid.display = Display::Grid;
      grid.grid_auto_flow = flow;
      grid.grid_template_columns = repeat(2, track(px(20)));
      grid.grid_template_rows = repeat(2, track(px(10)));
      grid.grid_auto_columns = track(px(20));
      grid.grid_auto_rows = track(px(10));
      auto root = tree.new_leaf(grid);
      for (int i = 0; i < 5; ++i)
        tree.add_child(root, tree.new_leaf());
      tree.compute_layout(root);
      const bool column = flow == GridFlow::Column || flow == GridFlow::ColumnDense;
      unsigned i = 0;
      for (auto id : tree.children(root)) {
        const auto& l = tree.layout(id);
        const auto x = column ? i / 2 : i % 2;
        const auto y = column ? i % 2 : i / 2;
        check(l.grid_column == x && l.grid_row == y, "auto placement");
        near(l.location.x, 20.f * static_cast<float>(x));
        near(l.location.y, 10.f * static_cast<float>(y));
        ++i;
      }
    }
  });
  run("single line content alignment is opt-in and never wraps", [] {
    TaffyTree tree;
    Style row = box(100, 40);
    row.align_content = Align::Center;
    row.align_items = Align::Stretch;
    Style item;
    item.size.width = px(70);
    item.min_size.height = px(10);
    auto a = tree.new_leaf(item);
    auto b = tree.new_leaf(item);
    auto root = tree.new_with_children(row, {a, b});
    tree.compute_layout(root);
    near(tree.layout(a).size.height, 40);
    row.flex_wrap = FlexWrap::NoWrapAlignContent;
    tree.set_style(root, row);
    tree.compute_layout(root);
    near(tree.layout(a).size.height, 10);
    near(tree.layout(a).location.y, 15);
    near(tree.layout(b).location.y, 15);
    near(tree.layout(b).location.x, 50);
  });
  run("resolved grid columns follow actual placement after edits", [] {
    TaffyTree tree;
    Style grid = box(100, 40);
    grid.display = Display::Grid;
    grid.grid_template_columns = repeat(2, track(px(50)));
    Style fixed;
    fixed.grid_row = {line(1), span(1)};
    fixed.grid_column = {line(1), span(1)};
    auto flow = tree.new_leaf();
    auto reserved = tree.new_leaf(fixed);
    auto root = tree.new_with_children(grid, {flow, reserved});
    tree.compute_layout(root);
    check(tree.layout(flow).grid_column == 1, "reserved first column");
    fixed.grid_column = {line(2), span(1)};
    tree.set_style(reserved, fixed);
    tree.compute_layout(root);
    check(tree.layout(flow).grid_column == 0 && tree.layout(reserved).grid_column == 1, "updated column positions");
  });
  run("defaults and constraints", [] {
    Style s;
    check(s.display == Display::Flex && s.position == Position::Static && s.flex_shrink == 1 && s.size.width.is_auto(),
          "defaults");
    check(percent(0) != px(0) && px(0) != Length{}, "units");
    TaffyTree t;
    s.size.width = percent(.5f);
    s.aspect_ratio = 2.f;
    s.min_size.width = px(60);
    s.max_size.width = px(40);
    auto leaf = t.new_leaf(s);
    t.compute_layout(leaf, {AS::definite(100), {}});
    near(t.layout(leaf).size.width, 60);
    near(t.layout(leaf).size.height, 30);
    s.aspect_ratio = 0.f;
    rejects<std::invalid_argument>([&] {
      t.set_style(leaf, s);
    });
    rejects<std::invalid_argument>([] {
      (void)line(0);
    });
    rejects<std::invalid_argument>([] {
      (void)span(-1);
    });
  });
  run("stable IDs and transactional edits", [] {
    TaffyTree t, other;
    auto a = t.new_leaf(), b = t.new_leaf(), p = t.new_with_children({}, {a, b});
    auto root = t.new_with_children({}, {p});
    auto foreign = other.new_leaf();
    t.reserve(512);
    rejects<std::out_of_range>([&] {
      t.set_children(p, {foreign});
    });
    rejects<std::invalid_argument>([&] {
      t.set_children(p, {a, a});
    });
    rejects<std::invalid_argument>([&] {
      t.add_child(a, root);
    });
    rejects<std::out_of_range>([&] {
      t.remove_child(p, 9);
    });
    check(t.parent(a) == p && t.children(p)[1] == b, "failed edit changed links");
    t.set_children(root, {a, p});
    check(t.parent(a) == root && t.children(p).size() == 1, "move");
    t.set_children(root, t.children(root).subspan(1));
    check(!t.parent(a), "span alias");
    t.insert_child(root, 0, a);
    check(t.replace_child(root, 0, b) == a && !t.parent(a) && t.children(p).empty(), "replace");
    t.remove(root);
    check(!t.parent(p) && t.size() == 3 && !t.contains(root), "remove");
    auto reused = t.new_leaf();
    check(reused != root, "stale ID");
    t.clear();
    (void)t.new_leaf();
    check(!t.contains(a) && !t.contains(reused), "clear");
  });
  run("move-only context lifetime", [] {
    TaffyTree<std::unique_ptr<int>> t;
    auto id = t.new_leaf_with_context({}, std::make_unique<int>(14));
    t.compute_layout_with_measure(id, {}, [](NodeId, const MeasureInput&, auto* p) {
      return Measurement{{static_cast<float>(**p), 10}};
    });
    near(t.layout(id).size.width, 14);
    t.clear_context(id);
    check(!t.context(id) && t.dirty(id), "context cleared");
  });
  run("probe, reflow, baseline and cache", [] {
    TaffyTree<int> t;
    Style s;
    s.padding.top = px(4);
    s.border.top = px(2);
    s.min_size.width = px(0);
    s.flex_grow = 1;
    auto leaf = t.new_leaf_with_context(s, 90);
    auto root = t.new_with_children(Style{}, {leaf});
    int final = 0, probe = 0;
    float last = 0;
    auto measure = [&](NodeId id, const MeasureInput& input, int* text) {
      check(id == leaf && text, "wrong leaf");
      float width = input.available_space.width.pixels().value_or(static_cast<float>(*text));
      if (input.pass == Pass::Final) {
        ++final;
        last = width;
      } else
        ++probe;
      return Measurement{{width, width < static_cast<float>(*text) ? 20.f : 10.f}, 8.f};
    };
    auto resize = [&](float w) {
      Style parent;
      parent.size.width = px(w);
      t.set_style(root, parent);
      t.compute_layout_with_measure(root, {}, measure);
    };
    resize(120);
    near(t.layout(leaf).size.height, 16);
    near(*t.layout(leaf).first_baseline, 14);
    resize(60);
    near(t.layout(leaf).size.height, 26);
    near(last, 60);
    check(probe > 0 && final == 2, "pass counts");
    int old = probe;
    resize(60);
    check(old == probe && final == 2, "warm cache");
    t.set_context(leaf, 20);
    check(t.dirty(root), "propagation");
    resize(60);
    near(t.layout(leaf).size.height, 16);
    t.mark_dirty(leaf);
    resize(60);
    check(final == 4, "external invalidation");
    rejects<std::runtime_error>([&] {
      near(*t.layout(leaf).first_baseline, 15);
    });
  });
  run("reentrant mutation and exception recovery", [] {
    TaffyTree t;
    auto id = t.new_leaf();
    rejects<std::logic_error>([&] {
      t.compute_layout_with_measure(id, {}, [&](auto, auto, auto*) {
        t.clear();
        return Measurement{};
      });
    });
    rejects<std::logic_error>([&] {
      (void)t.layout(id);
    });
    rejects<std::logic_error>([&] {
      t.compute_layout_with_measure(id, {}, [&](auto, auto, auto*) {
        t.compute_layout(id);
        return Measurement{};
      });
    });
    rejects<std::invalid_argument>([&] {
      t.compute_layout_with_measure(id, {}, [](auto, auto, auto*) {
        return Measurement{{NAN, 2}};
      });
    });
    t.compute_layout(id);
    near(t.layout(id).size.width, 0);
  });
  run("list constraints and scrollbar", [] {
    TaffyTree t;
    Style s;
    s.overflow.y = Overflow::Scroll;
    s.scrollbar_width = 12;
    s.padding.top = percent(.1f);
    auto id = t.new_leaf(s);
    auto measure = [](NodeId, const MeasureInput& i, auto*) {
      return Measurement{{i.available_space.width.pixels().value_or(20),
                          std::min(120.f, i.available_space.height.pixels().value_or(120))}};
    };
    t.compute_layout_with_measure(id, {AS::definite(100), AS::definite(72)}, measure);
    auto l = t.layout(id);
    near(l.padding.top, 10);
    near(l.size.width, 100);
    near(l.size.height, 72);
    near(l.scrollbar_size.width, 12);
    t.compute_layout_with_measure(id, {AS::definite(100), AS::max_content()}, measure);
    near(t.layout(id).size.height, 130);
    s.overflow.x = Overflow::Scroll;
    s.scrollbar_width = 0;
    t.set_style(id, s);
    t.compute_layout(id);
    near(t.layout(id).scrollbar_size.height, 0);
  });
  run("clip keeps automatic minimum", [] {
    TaffyTree t;
    auto leaf = t.new_leaf();
    auto root = t.new_with_children(box(20, 10), {leaf});
    for (auto o : {Overflow::Clip, Overflow::Hidden, Overflow::Visible, Overflow::Scroll}) {
      Style s;
      s.overflow.x = o;
      t.set_style(leaf, s);
      t.compute_layout_with_measure(root, {}, [](auto, auto, auto*) {
        return Measurement{{60, 10}};
      });
      near(t.layout(leaf).size.width, (o == Overflow::Clip || o == Overflow::Visible) ? 60.f : 20.f);
    }
  });
  run("absolute descendant and visibility", [] {
    TaffyTree t;
    auto s = box(10, 7);
    s.position = Position::Absolute;
    s.inset.right = px(8);
    s.inset.top = percent(.25f);
    auto a = t.new_leaf(s);
    auto mid = t.new_with_children(box(50, 45), {a});
    auto r = box(120, 100);
    r.position = Position::Relative;
    r.border.left = px(2);
    auto root = t.new_with_children(r, {mid});
    t.compute_layout(root);
    near(t.layout(a).location.x, 102);
    near(t.layout(a).location.y, 25);
    Style hidden;
    hidden.display = Display::None;
    t.set_style(mid, hidden);
    t.compute_layout(root);
    near(t.layout(a).size.width, 0);
    t.set_style(mid, box(50, 45));
    t.compute_layout(root);
    near(t.layout(a).size.width, 10);
    t.detach(mid);
    t.compute_layout(mid);
    near(t.layout(a).location.x, 32);
  });
  run("flex freeze, fractional grow and gaps", [] {
    TaffyTree t;
    auto s = box(10, 10);
    s.flex_grow = .25f;
    auto a = t.new_leaf(s), b = t.new_leaf(s);
    auto p = box(110, 20);
    p.gap.width = px(10);
    auto root = t.new_with_children(p, {a, b});
    t.compute_layout(root);
    near(t.layout(a).size.width, 30);
    near(t.layout(b).location.x, 40);
    s.flex_grow = 1;
    t.set_style(b, s);
    s.max_size.width = px(25);
    t.set_style(a, s);
    t.compute_layout(root);
    near(t.layout(a).size.width, 25);
    near(t.layout(b).size.width, 75);
    p.flex_direction = FlexDirection::RowReverse;
    t.set_style(root, p);
    t.compute_layout(root);
    near(t.layout(a).location.x, 85);
  });
  run("block positive and negative margin collapse", [] {
    TaffyTree t;
    auto s = box(50, 12);
    s.display = Display::Block;
    s.margin.bottom = px(9);
    auto a = t.new_leaf(s);
    s.margin.bottom = px(0);
    s.margin.top = px(-3);
    auto b = t.new_leaf(s);
    Style p;
    p.display = Display::Block;
    auto root = t.new_with_children(p, {a, b});
    t.compute_layout(root, {AS::definite(80), {}});
    near(t.layout(b).location.y, 18);
    near(t.layout(root).size.height, 30);
  });
  run("grid negative lines and fractional tracks", [] {
    TaffyTree t;
    Style s;
    s.grid_column = {line(1), line(-1)};
    auto full = t.new_leaf(s);
    s.grid_column = {line(-2), line(-1)};
    auto last = t.new_leaf(s);
    auto p = box(100, 80);
    p.display = Display::Grid;
    p.grid_template_columns = {track(fr(1)), track(fr(3))};
    p.grid_template_rows = repeat(2, track(fr(1)));
    auto root = t.new_with_children(p, {full, last});
    t.compute_layout(root);
    near(t.layout(full).size.width, 100);
    near(t.layout(last).location.x, 25);
    near(t.layout(last).location.y, 40);
  });
  run("nested intrinsic measurement stays bounded", [] {
    for (auto display : {Display::Flex, Display::Grid}) {
      TaffyTree tree;
      Style style;
      style.display = display;
      auto leaf = tree.new_leaf();
      auto root = leaf;
      for (int i = 0; i < 15; ++i)
        root = tree.new_with_children(style, {root});
      style.size.width = px(50);
      root = tree.new_with_children(style, {root});
      int calls = 0;
      auto measure = [&](NodeId, const MeasureInput& q, auto*) {
        check(++calls <= 80, "repeated probe eviction");
        auto a = q.available_space.width;
        auto w = a.kind == AS::Kind::MinContent ? 20.f : a.pixels().value_or(80.f);
        return Measurement{{w, w >= 80 ? 10.f : w >= 40 ? 20.f : 40.f}, 8.f};
      };
      for (int run = 0; run < 2; ++run) {
        tree.mark_dirty(leaf);
        tree.compute_layout_with_measure(root, {}, measure);
        near(tree.layout(leaf).size.width, 50);
        near(tree.layout(leaf).size.height, 20);
        auto old = calls;
        tree.compute_layout_with_measure(root, {}, measure);
        check(calls == old, "cache missed unchanged frame");
      }
    }
  });
  run("reparent invalidates both paths and agrees with a fresh tree", [] {
    TaffyTree tree;
    auto child = tree.new_leaf(box(44, 21));
    auto a = tree.new_with_children({}, {child});
    auto b = tree.new_leaf();
    auto root = tree.new_with_children({}, {a, b});
    tree.compute_layout(root);
    tree.add_child(b, child);
    check(tree.dirty(a) && tree.dirty(b) && tree.dirty(root), "incomplete propagation");
    tree.compute_layout(root);
    TaffyTree fresh;
    auto moved = fresh.new_leaf(box(44, 21));
    auto left = fresh.new_leaf();
    auto right = fresh.new_with_children({}, {moved});
    auto rebuilt = fresh.new_with_children({}, {left, right});
    fresh.compute_layout(rebuilt);
    check(tree.layout(root) == fresh.layout(rebuilt) && tree.layout(a) == fresh.layout(left) &&
              tree.layout(b) == fresh.layout(right) && tree.layout(child) == fresh.layout(moved),
          "retained result differs");
  });
  run("extreme signed grid lines and spans", [] {
    rejects<std::invalid_argument>([] {
      (void)line(32768);
    });
    rejects<std::invalid_argument>([] {
      (void)span(65536);
    });
    TaffyTree tree;
    Style p = box(100, 20);
    p.display = Display::Grid;
    p.grid_auto_columns = track(px(1));
    Style item;
    item.grid_column = {line(-32768), span(65535)};
    auto child = tree.new_leaf(item);
    auto root = tree.new_with_children(p, {child});
    tree.compute_layout(root);
    near(tree.layout(child).size.width, 10000);
  });
  run("a cached subtree obeys the same visible depth limit as a fresh one", [] {
    for (auto mode : {Display::Block, Display::Flex, Display::Grid}) {
      TaffyTree tree;
      auto style = box(80, 80);
      style.display = mode;
      if (mode == Display::Grid) {
        style.grid_template_columns = {track(px(80))};
        style.grid_template_rows = {track(px(80))};
      }
      auto leaf = tree.new_leaf(style);
      auto root = leaf;
      for (std::size_t i = 1; i < 128; ++i)
        root = tree.new_with_children(style, {root});
      tree.compute_layout(root);
      near(tree.layout(root).size.width, 80);
      auto wrapper = tree.new_with_children(style, {root});
      rejects<std::length_error>([&] {
        tree.compute_layout(wrapper);
      });
      rejects<std::length_error>([&] {
        tree.compute_layout(wrapper);
      });
      tree.detach(root);
      tree.compute_layout(root);
      near(tree.layout(leaf).size.height, 80);
    }
  });
  run("nested grids measure each leaf a bounded number of times", [] {
    // Every ancestor offers a different row height. None of them may reach the leaves.
    auto measured = [](int depth) {
      Style grid;
      grid.display = Display::Grid;
      grid.padding = Rect<Length>::all(px(1));
      TaffyTree<int> tree;
      auto root = tree.new_leaf_with_context({}, 5);
      for (int i = 0; i < depth; ++i)
        root = tree.new_with_children(grid, {tree.new_leaf_with_context({}, 5), root});
      int calls = 0;
      tree.compute_layout_with_measure(
          root,
          {AvailableSpace::definite(800), AvailableSpace::max_content()},
          [&](NodeId, const MeasureInput& in, const int* count) {
            ++calls;
            if (!count)
              return Measurement{};
            // Five words that wrap, so narrow passes offer taller rows.
            const auto space = in.available_space.width;
            const float natural =
                space.kind == AS::Kind::MinContent ? 10.f : std::min(50.f, space.pixels().value_or(50));
            const float width = std::max(10.f, in.known_dimensions.width.value_or(natural));
            return Measurement{{width, std::ceil(5 / std::floor(width / 10)) * 10}, {}};
          });
      return calls;
    };
    const int shallow = measured(20), deep = measured(40);
    check(deep <= 2 * shallow + 10, "measure calls grow faster than depth");
  });
  run("a percentage added later still sees the parent size", [] {
    TaffyTree tree;
    auto child = tree.new_leaf(box(10, 10));
    Style middle;
    middle.display = Display::Block;
    auto wrapper = tree.new_with_children(middle, {child});
    auto root = tree.new_with_children(box(200, 100), {wrapper});
    tree.compute_layout(root);
    near(tree.layout(wrapper).size.width, 10);
    for (float share : {.5f, .25f}) {
      middle.size.width = percent(share);
      tree.set_style(wrapper, middle);
      for (float width : {200.f, 400.f}) {
        tree.set_style(root, box(width, 100));
        tree.compute_layout(root);
        near(tree.layout(wrapper).size.width, width * share);
      }
    }
  });
  run("child lists keep their order through mixed edits", [] {
    TaffyTree tree;
    std::array<NodeId, 3> parents{tree.new_leaf(), tree.new_leaf(), tree.new_leaf()};
    std::array<std::vector<NodeId>, 3> expected;
    std::uint32_t state = 1;
    auto random = [&](std::size_t bound) {
      state = state * 1664525u + 1013904223u;
      return static_cast<std::size_t>(state >> 8) % bound;
    };
    for (int step = 0; step < 6000; ++step) {
      const auto p = random(3);
      auto& list = expected.at(p);
      const auto size = static_cast<std::ptrdiff_t>(list.size());
      const auto at = static_cast<std::ptrdiff_t>(random(list.size() + 1));
      // Long runs of one kind of edit empty the lists from each end.
      switch (step / 40 % 5 == 4 ? random(5) : static_cast<std::size_t>(step / 40 % 5)) {
        case 0:
          list.insert(list.begin() + at, tree.new_leaf());
          tree.insert_child(parents.at(p), static_cast<std::size_t>(at), list[static_cast<std::size_t>(at)]);
          break;
        case 1:
          if (size) {
            tree.remove(list.front());
            list.erase(list.begin());
          }
          break;
        case 2:
          list.push_back(tree.new_leaf());
          tree.add_child(parents.at(p), list.back());
          break;
        case 3:
          if (at < size) {
            check(tree.remove_child(parents.at(p), static_cast<std::size_t>(at)) == list[static_cast<std::size_t>(at)],
                  "removed child");
            list.erase(list.begin() + at);
          }
          break;
        default: {
          // Take every second child of the other lists in one call.
          for (std::size_t other = 0; other < 3; ++other) {
            if (other == p)
              continue;
            std::vector<NodeId> kept;
            for (std::size_t i = 0; i < expected.at(other).size(); ++i)
              (i % 2 ? list : kept).push_back(expected.at(other)[i]);
            expected.at(other) = kept;
          }
          tree.set_children(parents.at(p), list);
        }
      }
      for (std::size_t i = 0; i < 3; ++i) {
        check(std::ranges::equal(tree.children(parents.at(i)), expected.at(i)), "child order");
        for (auto child : expected.at(i))
          if (tree.parent(child) != parents.at(i))
            check(false, "child parent");
      }
    }
  });
  run("moving children in bulk updates both parents", [] {
    TaffyTree tree;
    std::vector<NodeId> ids;
    for (int i = 0; i < 6; ++i)
      ids.push_back(tree.new_leaf(box(10, 10)));
    auto from = tree.new_with_children({}, ids);
    auto to = tree.new_leaf();
    auto root = tree.new_with_children({}, {from, to});
    tree.compute_layout(root);
    near(tree.layout(from).size.width, 60);
    tree.set_children(to, {ids[4], ids[0], ids[2]});
    check(tree.dirty(from) && tree.dirty(to) && tree.dirty(root), "stale parent");
    tree.compute_layout(root);
    near(tree.layout(from).size.width, 30);
    near(tree.layout(to).size.width, 30);
    near(tree.layout(ids[0]).location.x, 10);
    near(tree.layout(ids[3]).location.x, 10);
    // A rejected edit must leave the old relationships alone.
    rejects<std::invalid_argument>([&] {
      tree.set_children(to, {ids[1], ids[3], ids[1]});
    });
    check(tree.parent(ids[1]) == from && tree.children(to).size() == 3, "failed move");
  });
  run("a nested table stays correct through single-row and larger edits", [] {
    for (auto mode : {Display::Block, Display::Flex}) {
      TaffyTree tree;
      Style table;
      table.display = Display::Grid;
      table.align_content = Align::Start;
      table.size.width = px(400);
      table.grid_template_columns = repeat(4, minmax(px(0), fr(1)));
      std::vector<NodeId> cells;
      for (int i = 0; i < 40; ++i) {
        Style cell;
        cell.size.height = px(10);
        cells.push_back(tree.new_leaf(cell));
      }
      auto grid = tree.new_with_children(table, cells);
      auto sibling = tree.new_leaf(box(10, 10));
      Style outer;
      outer.display = mode;
      outer.flex_direction = FlexDirection::Column;
      auto root = tree.new_with_children(outer, {grid, sibling});
      std::vector<NodeId> measured;
      auto compute = [&] {
        measured.clear();
        tree.compute_layout_with_measure(
            root, {AS::definite(400), AS::max_content()}, [&](NodeId id, const MeasureInput&, auto*) {
              measured.push_back(id);
              return Measurement{};
            });
      };
      compute();
      near(tree.layout(sibling).location.y, 100);
      Style tall;
      tall.size.height = px(25);
      tree.set_style(cells[9], tall);
      compute();
      check(std::ranges::all_of(measured,
                                [&](NodeId id) {
                                  return std::ranges::find(cells, id) - cells.begin() >= 8 &&
                                         std::ranges::find(cells, id) - cells.begin() < 12;
                                }),
            "clean rows were measured again");
      near(tree.layout(cells[8]).location.y, 20);
      near(tree.layout(cells[12]).location.y, 45);
      near(tree.layout(sibling).location.y, 115);
      // Two edited rows, a hidden table and a new cell all need more than one row.
      tree.set_style(cells[0], tall);
      tree.set_style(cells[39], tall);
      compute();
      near(tree.layout(cells[4]).location.y, 25);
      near(tree.layout(sibling).location.y, 145);
      table.display = Display::None;
      tree.set_style(grid, table);
      compute();
      near(tree.layout(sibling).location.y, 0);
      table.display = Display::Grid;
      tree.set_style(grid, table);
      tree.insert_child(grid, 0, tree.new_leaf(tall));
      compute();
      near(tree.layout(cells[3]).location.y, 25);
      near(tree.layout(cells[3]).location.x, 0);
    }
  });
  run("contexts keep their address and do not outlive their node", [] {
    TaffyTree<int> tree;
    auto first = tree.new_leaf_with_context({}, 7);
    const int* address = tree.context(first);
    for (int i = 0; i < 500; ++i)
      tree.new_leaf_with_context({}, i);
    check(tree.context(first) == address && *address == 7, "context moved");
    tree.set_context(first, 8);
    check(tree.context(first) == address && *address == 8, "context replaced");
    tree.remove(first);
    auto reused = tree.new_leaf();
    check(reused.storage_index() == first.storage_index() && !tree.context(reused),
          "context inherited by a recycled slot");
    tree.set_context(reused, 9);
    tree.clear_context(reused);
    check(!tree.context(reused), "context cleared");
    tree.clear();
    check(!tree.context(tree.new_leaf()), "context survived clear");
  });
  // Expected sizes come from Microsoft Edge 159. Rust Taffy 0.17.0 differs.
  run("aspect ratios of content-box flex items exclude padding and border", [] {
    struct Case {
      FlexDirection direction = FlexDirection::Row;
      Align align = Align::Stretch;
      float grow = 0;
      Size<float> expected;
    };
    for (const auto& c : {Case{FlexDirection::Row, Align::Stretch, 0, {198, 100}},
                          Case{FlexDirection::Column, Align::Stretch, 0, {100, 51}},
                          Case{FlexDirection::Column, Align::FlexStart, 1, {398, 200}}}) {
      TaffyTree tree;
      Style item;
      item.box_sizing = BoxSizing::ContentBox;
      item.aspect_ratio = 2.f;
      item.padding = {px(5), px(15), px(3), px(7)};
      item.border = Rect<Length>::all(px(1));
      item.flex_grow = c.grow;
      item.flex_shrink = 0;
      auto child = tree.new_leaf(item);
      auto flex = c.direction == FlexDirection::Row ? box(200, 100) : box(100, 200);
      flex.flex_direction = c.direction;
      flex.align_items = c.align;
      auto root = tree.new_with_children(flex, {child});
      tree.compute_layout(root);
      near(tree.layout(child).size.width, c.expected.width);
      near(tree.layout(child).size.height, c.expected.height);
    }
  });
  // Expected sizes come from Microsoft Edge 159. Each item holds a 50 by 20 box.
  run("aspect ratios of flex items follow definite cross sizes, content and limits", [] {
    struct Case {
      const char* name = "";
      FlexDirection direction = FlexDirection::Row;
      FlexWrap wrap = FlexWrap::NoWrap;
      float ratio = 1;
      Dimensions container;
      void (*edit)(Style&) = nullptr;
      Size<float> expected;
    };
    constexpr auto row = FlexDirection::Row, column = FlexDirection::Column;
    constexpr auto one = FlexWrap::NoWrap, many = FlexWrap::Wrap;
    const auto none = [](Style&) {};
    for (const auto& c : {
             Case{
                 "stretching into a wrapped line is not definite", row, many, 2.f, {200.f, 100.f}, none, {50.f, 100.f}},
             Case{"a basis does not shrink below the ratio size",
                  row,
                  one,
                  2.f,
                  {200.f, 100.f},
                  [](Style& s) {
                    s.flex_basis = px(30);
                  },
                  {200.f, 100.f}},
             Case{"a column without a width follows its content",
                  column,
                  one,
                  2.f,
                  {{}, 200.f},
                  [](Style& s) {
                    s.flex_grow = 1;
                  },
                  {50.f, 200.f}},
             Case{"a wrapped column item takes its height from its content",
                  column,
                  many,
                  0.5f,
                  {100.f, 200.f},
                  none,
                  {100.f, 100.f}},
             Case{"content exceeds a width that only follows from the ratio",
                  row,
                  one,
                  0.5f,
                  {200.f, 100.f},
                  [](Style& s) {
                    s.size.height = px(80);
                  },
                  {50.f, 80.f}},
             Case{"a minimum width leaves an explicit height alone",
                  row,
                  one,
                  0.5f,
                  {200.f, 100.f},
                  [](Style& s) {
                    s.size.height = px(80);
                    s.min_size.width = px(60);
                  },
                  {60.f, 80.f}},
             Case{"a maximum height does not limit a growing width",
                  row,
                  one,
                  2.f,
                  {200.f, 100.f},
                  [](Style& s) {
                    s.flex_grow = 1;
                    s.max_size.height = px(45);
                  },
                  {200.f, 45.f}},
             Case{"a maximum width limits content height through the ratio",
                  column,
                  many,
                  0.5f,
                  {100.f, {}},
                  [](Style& s) {
                    s.max_size.width = px(45);
                  },
                  {45.f, 90.f}},
         }) {
      TaffyTree tree;
      Style item;
      item.display = Display::Block;
      item.aspect_ratio = c.ratio;
      c.edit(item);
      auto child = tree.new_with_children(item, {tree.new_leaf(box(50, 20))});
      Style flex;
      flex.flex_direction = c.direction;
      flex.flex_wrap = c.wrap;
      for (bool v : {false, true})
        if (auto size = c.container.axis(v))
          flex.size.axis(v) = px(*size);
      auto root = tree.new_with_children(flex, {child});
      tree.compute_layout(root);
      const auto& size = tree.layout(child).size;
      check(std::abs(size.width - c.expected.width) < .001f && std::abs(size.height - c.expected.height) < .001f,
            std::string(c.name) + ": " + std::to_string(size.width) + " by " + std::to_string(size.height));
    }
  });
  run("a revised width does not answer width-only queries", [] {
    detail::Input narrow;
    narrow.size_only = narrow.width_only = true;
    detail::Result result;
    check(detail::Entry({}, result).answers(narrow), "a complete result covers the width");
    result.width_revised = true;
    check(!detail::Entry({}, result).answers(narrow), "the cached width depends on edit history");
    check(detail::Entry({}, result).answers({}), "the same query still hits");
  });
  run("excessive nesting fails cleanly and recovers", [] {
    TaffyTree tree;
    auto leaf = tree.new_leaf(box(10, 10));
    auto root = leaf;
    for (int i = 0; i < 130; ++i)
      root = tree.new_with_children({}, {root});
    rejects<std::length_error>([&] {
      tree.compute_layout(root);
    });
    tree.detach(leaf);
    tree.compute_layout(leaf);
    near(tree.layout(leaf).size.height, 10);
  });
  return run.failures != 0;
}
