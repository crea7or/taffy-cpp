#include <algorithm>
#include <filesystem>
#include <fstream>
#include <span>
#include <taffy/taffy.hpp>

#include "check.hpp"
using namespace taffy;

int main(int argc, char** argv) {
  TestRunner run;
  const std::span args(argv, static_cast<std::size_t>(argc));
  if (argc != 2)
    return 2;
  auto dir = std::filesystem::path(args[1]);
  run("GPUIC 30 layout cases", [&] {
    std::ifstream in(dir / "layout.txt");
    int mode = 0, count = 0;
    float w = 0;
    while (in >> mode >> w) {
      TaffyTree t;
      Style p;
      p.size.width = px(w);
      if (mode == 5)
        p.display = Display::Block;
      if (mode == 2)
        p.flex_wrap = FlexWrap::Wrap;
      auto root = t.new_leaf(p);
      for (int i = 1; i <= 3; ++i) {
        Style s;
        s.size = {mode == 1 ? percent(.25f) : px(40), px(10)};
        s.flex_grow = mode == 0 ? static_cast<float>(i) : 0;
        s.flex_shrink = mode == 4 ? 0.f : 1.f;
        s.min_size.width = px(mode == 3 ? 30.f : 0.f);
        t.add_child(root, t.new_leaf(s));
      }
      t.compute_layout(root);
      for (auto id : t.children(root)) {
        float x = 0, y = 0, width = 0;
        check(bool(in >> x >> y >> width), "fixture truncated");
        auto l = t.layout(id);
        near(l.location.x, x);
        near(l.location.y, y);
        near(l.size.width, width);
      }
      ++count;
    }
    check(count == 30, "rows");
  });
  run("GPUIC 36 nested layouts", [&] {
    TaffyTree t;
    Style p;
    p.display = Display::Grid;
    p.align_items = Align::Start;  // GPUIC grid cells opt into vertical stretch.
    p.padding = Rect<Length>::all(px(4));
    p.grid_template_columns = repeat(2, minmax(px(0), fr(1)));
    Style cell;
    cell.size.height = px(20);
    auto second = t.new_leaf(cell);
    Style badge;
    badge.size = {px(16), px(10)};
    auto icon = t.new_leaf(badge);
    Style label;
    label.flex_grow = 1;
    label.flex_basis = px(0);
    label.min_size.width = px(0);
    auto text = t.new_leaf(label);
    auto row = t.new_with_children({}, {icon, text});
    Style b;
    b.display = Display::Block;
    auto block = t.new_with_children(b, {row});
    auto root = t.new_with_children(p, {block, second});
    std::ifstream in(dir / "nested.txt");
    int count = 0;
    float width = 0, chars = 0, scale = 0;
    while (in >> width >> chars >> scale) {
      p.size.width = px(width);
      t.set_style(root, p);
      t.mark_dirty(text);
      t.compute_layout_with_measure(root, {}, [&](NodeId id, const MeasureInput& q, auto*) {
        if (id != text)
          return Measurement{};
        float w = q.available_space.width.pixels().value_or(chars * 8 * scale);
        float lines = std::ceil(chars / std::max(1.f, std::floor(w / (8 * scale))));
        return Measurement{{w, 12 * scale * lines}, 9 * scale};
      });
      for (auto id : {root, block, row, icon, text, second}) {
        auto l = t.layout(id);
        for (float actual : {l.location.x, l.location.y, l.size.width, l.size.height}) {
          float expected = 0;
          check(bool(in >> expected), "truncated");
          near(actual, expected);
        }
      }
      ++count;
    }
    check(count == 36, "rows");
  });
  return run.failures != 0;
}
