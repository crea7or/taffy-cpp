/*
Selected tests adapted from Taffy v0.17.0 tests/hand_written.

MIT License

Copyright (c) 2018 Visly Inc.
Copyright (c) 2026 Taffy Authors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/
#include <taffy/taffy.hpp>

#include "check.hpp"

using namespace taffy;
namespace {
Measurement fixed(NodeId, const MeasureInput&, Measurement* metrics) {
  return metrics ? *metrics : Measurement{};
}

void flex_baseline() {
  TaffyTree<Measurement> tree;
  auto first = tree.new_leaf_with_context({}, {{50, 50}, 40.f});
  auto second = tree.new_leaf_with_context({}, {{30, 30}, 20.f});
  Style row;
  row.size = {px(200), px(100)};
  row.align_items = Align::Baseline;
  auto root = tree.new_with_children(row, {first, second});
  tree.compute_layout_with_measure(root, {}, fixed);
  near(tree.layout(first).location.y, 0);
  near(tree.layout(second).location.y, 20);
  // Also verify the baseline is measured from the content origin.
  Style inset;
  inset.padding.top = px(3);
  inset.border.top = px(2);
  tree.set_style(second, inset);
  tree.compute_layout_with_measure(root, {}, fixed);
  near(tree.layout(second).location.y, 15);
  near(tree.layout(second).first_baseline.value(), 25);
  row.align_items = Align::Start;
  tree.set_style(root, row);
  tree.compute_layout_with_measure(root, {}, fixed);
  near(tree.layout(first).location.y, 0);
  near(tree.layout(second).location.y, 0);
}

void block_baseline(Overflow overflow, Measurement metrics, float y) {
  TaffyTree<Measurement> tree;
  Style child;
  child.display = Display::Block;
  child.size = {px(30), px(30)};
  child.overflow = {overflow, overflow};
  NodeId leaf;
  if (metrics.first_baseline) {
    Style content;
    content.display = Display::Block;
    auto text = tree.new_leaf_with_context(content, metrics);
    leaf = tree.new_with_children(child, {text});
  } else
    leaf = tree.new_leaf_with_context(child, metrics);
  Style wrapper;
  wrapper.display = Display::Block;
  wrapper.padding.bottom = px(20);
  wrapper.size.width = px(40);
  auto first = tree.new_with_children(wrapper, {leaf});
  auto second = tree.new_leaf_with_context({}, {{40, 80}, 10.f});
  Style row;
  row.align_items = Align::Baseline;
  row.size = {px(200), px(120)};
  auto root = tree.new_with_children(row, {first, second});
  tree.compute_layout_with_measure(root, {}, fixed);
  near(tree.layout(first).location.y, 0);
  near(tree.layout(second).location.y, y);
}

void oversized_margins(Display mode) {
  TaffyTree tree;
  Style child;
  child.margin.left = px(30);
  child.margin.right = px(10);
  auto leaf = tree.new_leaf(child);
  Style container;
  container.display = mode;
  container.flex_direction = FlexDirection::Column;
  container.size.width = px(20);
  container.grid_template_columns = {track(px(20))};
  auto root = tree.new_with_children(container, {leaf});
  tree.compute_layout_with_measure(root, {}, [](NodeId, const MeasureInput& input, auto*) {
    for (bool vertical : {false, true}) {
      check(input.known_dimensions.axis(vertical).value_or(0) >= 0, "negative known size");
      check(input.available_space.axis(vertical).pixels().value_or(0) >= 0, "negative available space");
    }
    return Measurement{};
  });
  near(tree.layout(leaf).size.width, 0);
}

void min_max_overrides() {
  TaffyTree tree;
  Style s;
  s.size = {px(50), px(50)};
  auto leaf = tree.new_leaf();
  auto verify = [&](Length low, Length high, float expected) {
    s.min_size = {low, low};
    s.max_size = {high, high};
    tree.set_style(leaf, s);
    auto limit = AvailableSpace::definite(100);
    tree.compute_layout(leaf, {limit, limit});
    near(tree.layout(leaf).size.width, expected);
    near(tree.layout(leaf).size.height, expected);
  };
  verify(px(100), px(10), 100);
  verify({}, px(10), 10);
  verify(px(100), {}, 100);
}

void cached_flex_chain() {
  TaffyTree tree;
  auto leaf = tree.new_leaf();
  auto root = leaf;
  for (int i = 0; i < 101; ++i)
    root = tree.new_with_children({}, {root});
  int calls = 0;
  auto measure = [&](NodeId, const MeasureInput&, auto*) {
    check(++calls <= 32, "excessive leaf measurement");
    return Measurement{{50, 50}};
  };
  tree.compute_layout_with_measure(root, {}, measure);
  near(tree.layout(root).size.width, 50);
  near(tree.layout(root).size.height, 50);
  int cold = calls;
  tree.compute_layout_with_measure(root, {}, measure);
  check(cold == calls, "repeated measurement on warm cache");
}
}  // namespace
int main() {
  TestRunner run;
  run("baseline.rs flex", flex_baseline);
  run("baseline.rs scroll container synthesis", [] {
    block_baseline(Overflow::Hidden, {{30, 30}}, 20);
  });
  run("baseline.rs no synthesis", [] {
    block_baseline(Overflow::Visible, {{30, 30}}, 40);
  });
  run("baseline.rs scroll container clamp", [] {
    block_baseline(Overflow::Hidden, {{30, 60}, 48.f}, 20);
  });
  run("negative_available_space.rs block", [] {
    oversized_margins(Display::Block);
  });
  run("negative_available_space.rs flex", [] {
    oversized_margins(Display::Flex);
  });
  run("negative_available_space.rs grid", [] {
    oversized_margins(Display::Grid);
  });
  run("min_max_overrides.rs", min_max_overrides);
  run("caching.rs deep flex tree", cached_flex_chain);
  run("relayout.rs hide and restore root with descendants", [] {
    TaffyTree tree;
    Style box;
    box.size = {px(800), px(100)};
    auto leaf = tree.new_leaf(box);
    auto parent = tree.new_with_children(box, {leaf});
    auto root = tree.new_with_children({}, {parent});
    for (auto display : {Display::Flex, Display::None, Display::Flex}) {
      Style style;
      style.display = display;
      tree.set_style(root, style);
      tree.compute_layout(root);
      for (auto id : {leaf, parent}) {
        near(tree.layout(id).size.width, display == Display::None ? 0.f : 800.f);
        near(tree.layout(id).size.height, display == Display::None ? 0.f : 100.f);
      }
    }
  });
  // tests/hand_written/grid_percentage_rerun.rs
  run("fit-content percentage reruns with definite available width", [] {
    for (auto width : {AvailableSpace::max_content(), AvailableSpace::definite(200)}) {
      TaffyTree tree;
      Style grid;
      grid.display = Display::Grid;
      grid.grid_template_columns = {fit_content(percent(.5f))};
      grid.grid_template_rows = {track(px(40))};
      auto item = tree.new_leaf();
      auto root = tree.new_with_children(grid, {item});
      tree.compute_layout_with_measure(root, {width, {}}, [](NodeId, const MeasureInput& in, auto*) {
        auto a = in.available_space.width;
        return Measurement{{a.kind == AvailableSpace::Kind::MinContent ? 20.f : a.pixels().value_or(60.f), 10}};
      });
      near(tree.layout(root).size.width, 60);
      near(tree.layout(item).size.width, 30);
    }
  });
  run("percentage rows resolve against initial shrink-wrapped height", [] {
    for (auto height : {AvailableSpace::max_content(), AvailableSpace::definite(500)}) {
      TaffyTree tree;
      Style grid;
      grid.display = Display::Grid;
      grid.grid_template_columns = {Track{}};
      grid.grid_template_rows = {Track{}, track(percent(.2f)), Track{}};
      auto make = [&](float h) {
        Style s;
        s.size = {px(20), px(h)};
        return tree.new_leaf(s);
      };
      auto a = make(20), b = make(60), c = make(20);
      auto root = tree.new_with_children(grid, {a, b, c});
      tree.compute_layout(root, {AvailableSpace::definite(200), height});
      near(tree.layout(root).size.height, 100);
      near(tree.layout(b).location.y, 40);
      near(tree.layout(c).location.y, 60);
    }
  });
  return run.failures != 0;
}
