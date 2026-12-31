#include "adapter.hpp"

#include <filesystem>
#include <fstream>
#include <limits>
#include <span>

#include "check.hpp"
using namespace gpui;
using Adapter = gpui::detail::TaffyAdapter;
int main(int argc, char** argv) {
  TestRunner run;
  const std::span args(argv, static_cast<std::size_t>(argc));
  if (argc != 2)
    return 2;
  auto dir = std::filesystem::path(args[1]);
  run("plain grid cells refresh after edits and restore overwritten bounds", [] {
    Layout grid;
    grid.display = Display::grid;
    grid.columns = 2;
    grid.children.resize(4);
    for (auto& cell : grid.children)
      cell.style.height = 20;
    Adapter adapter;
    auto& cell = grid.children[3];
    adapter.compute(grid, 300);
    cell.bounds = {};
    adapter.compute(grid, 300);
    near(cell.bounds.x, 150);
    near(cell.bounds.y, 20);
    near(cell.bounds.w, 150);
    cell.style.width = 42;
    grid.justifyItems = Align::start;
    adapter.compute(grid, 300);
    near(cell.bounds.w, 42);
    cell.style.width = 0;
    cell.measure = [](float) {
      return Metrics{35, 12};
    };
    adapter.compute(grid, 240);
    near(cell.ascent, 12);
    near(grid.bounds.h, 55);
    cell.measure = {};
    cell.display = Display::row;
    cell.children.emplace_back().style = {40, 20};
    cell.reverse = true;
    cell.clipChildren = true;
    adapter.compute(grid, 240);
    cell = Layout{};
    cell.style.height = 28;
    adapter.compute(grid, 240);
    near(grid.bounds.h, 48);
    cell.columns = 0;
    rejects<std::invalid_argument>([&] {
      adapter.compute(grid, 240);
    });
    cell.columns = 1;
    adapter.compute(grid, 240);
    near(grid.bounds.h, 48);
  });
  run("reject invalid viewports, placements and excessive nesting", [] {
    Adapter adapter;
    Layout root;
    auto nan = std::numeric_limits<float>::quiet_NaN();
    for (float bad : {-1.f, nan, std::numeric_limits<float>::infinity()}) {
      rejects<std::invalid_argument>([&] {
        adapter.compute(root, bad);
      });
      rejects<std::invalid_argument>([&] {
        adapter.compute(root, 100, bad);
      });
    }
    rejects<std::invalid_argument>([&] {
      adapter.compute(root, 100, 0.f);
    });
    root.display = Display::grid;
    root.columns = 65536;
    rejects<std::out_of_range>([&] {
      adapter.compute(root, 100);
    });
    root.columns = 1;
    root.children.emplace_back().gridRow = 32767;
    rejects<std::out_of_range>([&] {
      adapter.compute(root, 100);
    });
    root = Layout{};
    Layout* p = &root;
    for (int i = 0; i < 128; ++i) {
      p->display = Display::column;
      p = &p->children.emplace_back();
    }
    rejects<std::length_error>([&] {
      adapter.compute(root, 100);
    });
    Layout empty;
    adapter.compute(empty, 100);
    rejects<std::length_error>([&] {
      adapter.compute(root, 100);
    });
  });
  run("refresh text metrics once at a stable width and reflow on resize", [] {
    Adapter adapter;
    Layout root;
    root.display = Display::block;
    auto& label = root.children.emplace_back();
    int calls = 0;
    float baseline = 7, height = 12;
    label.measure = [&](float width) {
      ++calls;
      return Metrics{width < 100 ? 2 * height : height, baseline};
    };
    adapter.compute(root, 140);
    near(root.bounds.h, 12);
    calls = 0;
    adapter.compute(root, 140);
    check(calls == 1, "one validation at the cached width");
    baseline = 9;
    adapter.compute(root, 140);
    near(label.ascent, 9);
    height = 16;
    adapter.compute(root, 140);
    near(root.bounds.h, 16);
    adapter.compute(root, 80);
    near(root.bounds.h, 32);
    adapter.compute(root, 140);
    near(root.bounds.h, 16);
    label.measure = [](float) {
      return Metrics{18, 11};
    };
    adapter.compute(root, 140);
    near(root.bounds.h, 18);
    near(label.ascent, 11);
  });
  run("retained slots track edits, removal, and callback changes", [] {
    Adapter adapter;
    Layout row;
    row.display = Display::row;
    row.children.resize(2);
    row.children[0].style = {30, 10};
    row.children[1].style = {20, 12};
    adapter.compute(row, 100);
    row.children[0].bounds = {};
    adapter.compute(row, 100);
    near(row.children[0].bounds.w, 30);
    row.children[0].style.height = 18;
    row.children[0].style.width = 40;
    adapter.compute(row, 100);
    near(row.bounds.h, 18);
    near(row.children[1].bounds.x, 40);
    row.children.resize(1);
    adapter.compute(row, 100);
    row.children.resize(4);
    row.children[1].style = {15, 8};
    float height = 32;
    row.children[1].measure = [&](float) {
      return Metrics{height, 5};
    };
    adapter.compute(row, 100);
    near(row.bounds.h, 32);
    height = 26;
    adapter.compute(row, 100);
    near(row.bounds.h, 26);
    row.children[1].measure = {};
    adapter.compute(row, 100);
    near(row.children[1].bounds.h, 8);
    row.children[1].padding = 2;
    adapter.compute(row, 100);
    near(row.children[1].bounds.h, 12);
    row.children[1].padding = 0;
    row.children[1].style.grow = 1;
    adapter.compute(row, 100);
    near(row.children[1].bounds.w, 60);
    near(row.children[1].bounds.h, 8);
  });
  run("adapter recovers after reentrant measurement", [] {
    Adapter adapter;
    Layout leaf;
    leaf.measure = [&](float) {
      adapter.compute(leaf, 90);
      return Metrics{};
    };
    rejects<std::logic_error>([&] {
      adapter.compute(leaf, 100);
    });
    leaf.measure = {};
    leaf.style.height = 10;
    adapter.compute(leaf, 100);
    near(leaf.bounds.h, 10);
  });
  run("sibling intrinsic grids resolve before their nested grids", [] {
    Layout outer;
    outer.display = Display::column;
    outer.align = Align::stretch;
    outer.children.resize(2);
    for (auto& grid : outer.children) {
      grid.display = Display::grid;
      grid.columns = 2;
      grid.children.resize(2);
      grid.children[0].minContent = [] {
        return 40.f;
      };
      auto& nested = grid.children[1];
      nested.display = Display::grid;
      nested.columns = 2;
      nested.children.resize(2);
      nested.children[0].minContent = [] {
        return 20.f;
      };
    }
    Adapter adapter;
    for (float width : {200.f, 240.f, 200.f}) {
      adapter.compute(outer, width);
      for (const auto& grid : outer.children) {
        const auto& nested = grid.children[1];
        near(nested.bounds.w, (width - 40) / 2);
        near(nested.children[0].bounds.w, (nested.bounds.w + 20) / 2);
      }
    }
  });
  run("wrapped rows distribute extra height before child alignment", [] {
    Layout row;
    row.display = Display::row;
    row.wrap = true;
    row.gap = 4;
    row.padding = 2;
    row.minimumHeight = 88;
    row.children.resize(2);
    for (auto& child : row.children)
      child.style = {30, 10};
    Adapter engine;
    auto lines = [&](Align content, float first, float second, float height) {
      row.alignContent = content;
      engine.compute(row, 44);
      check(row.children[0].bounds == Rect{2, first, 30, height}, "first line");
      check(row.children[1].bounds == Rect{2, second, 30, height}, "second line");
    };
    lines(Align::start, 2, 16, 10);
    lines(Align::center, 32, 46, 10);
    lines(Align::end, 62, 76, 10);
    lines(Align::spaceBetween, 2, 76, 10);
    lines(Align::spaceAround, 17, 61, 10);
    lines(Align::spaceEvenly, 22, 56, 10);
    row.align = Align::stretch;
    lines(Align::stretch, 2, 46, 40);
    row.children[0].selfAlign = Align::center;
    row.children[1].selfAlign = Align::end;
    lines(Align::stretch, 17, 76, 10);
  });
  run("intrinsic minimum follows auto placement and updates", [] {
    Layout grid;
    grid.display = Display::grid;
    grid.columns = 2;
    grid.children.resize(2);
    auto& first = grid.children[0];
    auto& second = grid.children[1];
    float minimum = 60;
    first.minContent = [&] {
      return minimum;
    };
    Adapter engine;
    engine.compute(grid, 100);
    near(first.bounds.w, 80);
    near(second.bounds.w, 20);
    second.gridColumn = 0;
    second.gridRow = 0;
    minimum = 40;
    engine.compute(grid, 100);
    near(first.bounds.x, 30);
    near(first.bounds.w, 70);
    near(second.bounds.w, 30);
    minimum = -1;
    rejects<std::invalid_argument>([&] {
      engine.compute(grid, 100);
    });
  });
  run("reject invalid host measurements and constraints", [] {
    Adapter engine;
    Layout leaf;
    auto invalid = [&] {
      engine.compute(leaf, 100);
    };
    const auto nan = std::numeric_limits<float>::quiet_NaN();
    for (auto metrics : {Metrics{10, 12}, Metrics{10, -1}, Metrics{10, nan}, Metrics{-1, 0}, Metrics{nan, 0}}) {
      leaf.measure = [metrics](float) {
        return metrics;
      };
      rejects<std::invalid_argument>(invalid);
    }
    leaf.measure = {};
    for (auto value : {-1.f, nan}) {
      for (auto* field : {&leaf.padding, &leaf.gap, &leaf.minimumHeight}) {
        *field = value;
        rejects<std::invalid_argument>(invalid);
        *field = 0;
      }
      leaf.viewportHeight = value;
      rejects<std::invalid_argument>(invalid);
      leaf.viewportHeight.reset();
    }
    leaf.viewportHeight = 10.f;
    leaf.scrollTop = nan;
    rejects<std::invalid_argument>(invalid);
    leaf = {};
    leaf.columns = 0;
    rejects<std::invalid_argument>(invalid);
    leaf.columns = 1;
    leaf.children.resize(1);
    rejects<std::logic_error>(invalid);
    leaf.display = Display::grid;
    auto& item = leaf.children.front();
    item.span = 0;
    rejects<std::invalid_argument>(invalid);
    item.span = 1;
    item.rowSpan = 0;
    rejects<std::invalid_argument>(invalid);
  });
  run("GPUIC 30 layouts through host adapter", [&] {
    std::ifstream in(dir / "layout.txt");
    int mode = 0, count = 0;
    float width = 0;
    Adapter engine;
    while (in >> mode >> width) {
      Layout layout;
      layout.display = mode == 5 ? Display::block : Display::row;
      layout.wrap = mode == 2;
      layout.children.resize(3);
      float weight = 1;
      for (auto& child : layout.children) {
        child.style.width = mode == 1 ? .25f : 40.f;
        child.style.percent = mode == 1;
        child.style.height = 10;
        child.style.grow = mode == 0 ? weight++ : 0;
        child.style.shrink = mode == 4 ? 0.f : 1.f;
        child.style.minWidth = mode == 3 ? 30.f : 0.f;
      }
      engine.compute(layout, width);
      for (auto& child : layout.children) {
        float x = 0, y = 0, w = 0;
        check(bool(in >> x >> y >> w), "truncated layout");
        near(child.bounds.x, x);
        near(child.bounds.y, y);
        near(child.bounds.w, w);
      }
      ++count;
    }
    check(count == 30, "rows");
  });
  run("GPUIC 36 nested layouts through retained host adapter", [&] {
    std::ifstream in(dir / "nested.txt");
    Adapter engine;
    Layout grid;
    grid.display = Display::grid;
    grid.columns = 2;
    grid.padding = 4;
    grid.children.resize(2);
    auto& block = grid.children.front();
    block.display = Display::block;
    block.children.resize(1);
    auto& row = block.children.front();
    row.display = Display::row;
    row.children.resize(2);
    row.children[0].style = {16, 10};
    row.children[1].style.grow = 1;
    grid.children[1].style.height = 20;
    float width = 0, chars = 0, scale = 0;
    int count = 0;
    while (in >> width >> chars >> scale) {
      row.children[1].measure = [=](float w) {
        float lines = std::ceil(chars / std::max(1.f, std::floor(w / (8 * scale))));
        return Metrics{12 * scale * lines, 9 * scale};
      };
      engine.compute(grid, width);
      for (auto* item : {&grid, &block, &row, &row.children[0], &row.children[1], &grid.children[1]}) {
        auto box = item->bounds;
        for (float actual : {box.x, box.y, box.w, box.h}) {
          float expected = 0;
          check(bool(in >> expected), "truncated nested fixture");
          near(actual, expected);
        }
      }
      ++count;
    }
    check(count == 36, "rows");
  });
  run("padded viewport and overflow", [] {
    Layout l;
    l.display = Display::block;
    l.padding = 5;
    l.gap = 4;
    l.viewportHeight = 60.f;
    l.scrollTop = 100;
    l.children.resize(2);
    for (auto& child : l.children)
      child.style.height = 30;
    Adapter engine;
    engine.compute(l, 100);
    near(l.contentHeight, 74);
    near(l.scrollTop, 14);
    l.children.pop_back();
    engine.compute(l, 100);
    near(l.contentHeight, 60);
    near(l.scrollTop, 0);
  });
  run("responsive weighted grid", [] {
    Layout root;
    root.padding = 10;
    root.gap = 5;
    root.query = [](float width) {
      return width < 400 ? Arrangement{Display::block} : Arrangement{Display::grid, {{50, 0}, {0, 1}, {0, 2}}};
    };
    root.children.resize(5);
    for (auto& c : root.children)
      c.style.height = 20;
    auto& head = root.children[0];
    head.span = 3;
    auto& left = root.children[1];
    left.rowSpan = 2;
    left.stretch = true;
    auto& right = root.children[2];
    right.span = 2;
    auto& tail = root.children[4];
    Adapter engine;
    engine.compute(root, 440);
    near(head.bounds.w, 420);
    near(left.bounds.h, 45);
    near(right.bounds.x, 65);
    near(right.bounds.w, 365);
    near(tail.bounds.x, 190);
    near(tail.bounds.w, 240);
    right.style.width = .75f;
    right.style.percent = true;
    right.style.maxWidth = 200;
    engine.compute(root, 400);
    near(right.bounds.w, 200);
    near(right.bounds.y, 60);
    near(root.bounds.h, 140);
    engine.compute(root, 440);
    near(left.bounds.h, 45);
    near(right.bounds.w, 200);
    right.span = 0;
    rejects<std::invalid_argument>([&] {
      engine.compute(root, 440);
    });
  });
  run("weighted surplus and capped columns", [] {
    Layout g;
    g.display = Display::grid;
    g.children.resize(3);
    g.tracks = {{20, 1, 50}, {10, 2}, {0, 0, 100, .25f}};
    Adapter adapter;
    adapter.compute(g, 240);
    near(g.children[0].bounds.w, 50);
    near(g.children[1].bounds.w, 130);
    near(g.children[2].bounds.w, 60);
    adapter.compute(g, 80);
    near(g.children[0].bounds.w, 30);
    near(g.children[1].bounds.w, 30);
    near(g.children[2].bounds.w, 20);
    g.tracks[1].weight = -1;
    rejects<std::invalid_argument>([&] {
      adapter.compute(g, 200);
    });
  });
  run("dense placement", [] {
    Layout g;
    g.display = Display::grid;
    g.columns = 3;
    g.dense = true;
    g.minimumHeight = 100;
    g.alignContent = Align::spaceBetween;
    g.children.resize(5);
    for (auto& c : g.children)
      c.style = {20, 20};
    auto& fixed = g.children[3];
    fixed.gridRow = 0;
    fixed.gridColumn = 1;
    fixed.rowSpan = 2;
    fixed.stretch = true;
    g.children[0].span = 2;
    g.children[1].justifySelf = Align::end;
    g.children[4].absolute = Rect{4, 7, 33, 12};
    Adapter engine;
    engine.compute(g, 300);
    near(fixed.bounds.x, 100);
    near(fixed.bounds.h, 50);
    near(g.children[1].bounds.x, 80);
    near(g.children[0].bounds.y, 80);
    near(g.children[4].bounds.y, 7);
    fixed.gridColumn = 4;
    rejects<std::out_of_range>([&] {
      engine.compute(g, 300);
    });
  });
  run("intrinsic templates", [] {
    Layout g;
    g.display = Display::grid;
    g.children.resize(2);
    auto& first = g.children.front();
    first.minContent = []() {
      return 80.f;
    };
    first.maxContent = []() {
      return 90.f;
    };
    Adapter engine;
    for (auto [minimum, w] : {std::pair{GridMinimum::zero, 50.f},
                              std::pair{GridMinimum::minContent, 80.f},
                              std::pair{GridMinimum::maxContent, 90.f}}) {
      g.columnTemplate = GridTemplate{2, minimum};
      engine.compute(g, 100);
      near(g.children[1].bounds.x, w);
    }
  });
  run("pixel snapping, measurement reuse and eviction", [] {
    near(Adapter::stroke(1, 1.5f), 1);
    int calls = 0;
    float width = 0;
    Layout l;
    l.measure = [&](float w) {
      ++calls;
      width = w;
      return Metrics{12, 9};
    };
    Adapter engine;
    engine.compute(l, 30, 1.2f, 1);
    near(width, 30);
    near(l.bounds.w, 30);
    engine.compute(l, 30, 1.2f, 1);
    check(calls == 1, "cached measurement");
    engine.compute(l, 30, 1.5f, 1);
    check(calls == 2, "DPI invalidation");
    engine.compute(l, 30, 1.5f, 2);
    check(calls == 3, "key invalidation");
    Layout grid;
    grid.display = Display::grid;
    grid.columns = 2;
    grid.children.resize(2);
    engine.compute(grid, 101, 1.5f);
    near(grid.children[0].bounds.w, grid.children[1].bounds.x);
  });
  run("capped rows use intrinsic height and respect the cap", [] {
    Layout grid;
    grid.display = Display::grid;
    grid.rowTracks = {{5, 0, 40}, {10, 0}};
    grid.children.resize(2);
    grid.children.front().style.height = 18;
    grid.children.back().style.height = 25;
    Adapter engine;
    engine.compute(grid, 100);
    near(grid.children[1].bounds.y, 18);
    near(grid.bounds.h, 43);
    grid.children.front().style.height = 65;
    engine.compute(grid, 100);
    near(grid.children[1].bounds.y, 40);
    grid.rowTracks.front().maximum = 3;
    rejects<std::invalid_argument>([&] {
      engine.compute(grid, 100);
    });
  });
  run("host span clipping and explicit bounds", [] {
    Layout grid;
    grid.display = Display::grid;
    grid.columns = 2;
    grid.children.resize(2);
    auto& first = grid.children.front();
    first.span = 3;
    first.style.height = 16;
    Adapter engine;
    engine.compute(grid, 120);
    near(first.bounds.w, 120);
    near(grid.children.back().bounds.y, 16);
    first.gridColumn = 1;
    rejects<std::out_of_range>([&] {
      engine.compute(grid, 120);
    });
    first.gridColumn = 0;
    first.rowSpan = 4097;
    rejects<std::invalid_argument>([&] {
      engine.compute(grid, 120);
    });
  });
  run("repeated grid rows stretch in a minimum-height container", [] {
    Layout grid;
    grid.display = Display::grid;
    grid.rowTemplate = GridTemplate{2, GridMinimum::zero};
    grid.minimumHeight = 110;
    grid.gap = 10;
    grid.align = Align::stretch;
    grid.children.resize(2);
    Adapter engine;
    engine.compute(grid, 150);
    near(grid.children[0].bounds.h, 50);
    near(grid.children[1].bounds.y, 60);
    near(grid.children[1].bounds.h, 50);
  });
  run("retained values survive object replacement and changed topology", [] {
    Layout root;
    root.display = Display::column;
    root.align = Align::stretch;
    root.children.resize(2);
    for (auto& row : root.children) {
      row.display = Display::row;
      row.children.resize(2);
      for (auto& leaf : row.children)
        leaf.style = {25, 18};
    }
    Adapter adapter;
    auto compare = [&](float width) {
      auto fresh = root;
      Adapter{}.compute(fresh, width);
      adapter.compute(root, width);
      auto equal = [&](auto& self, const Layout& a, const Layout& b) -> void {
        near(a.bounds.x, b.bounds.x);
        near(a.bounds.y, b.bounds.y);
        near(a.bounds.w, b.bounds.w);
        near(a.bounds.h, b.bounds.h);
        near(a.ascent, b.ascent);
        near(a.contentHeight, b.contentHeight);
        for (std::size_t i = 0; i < a.children.size(); ++i)
          self(self, a.children[i], b.children[i]);
      };
      equal(equal, root, fresh);
    };
    compare(200);
    auto replacement = root;
    replacement.children[1].children[0].bounds = {};
    replacement.children[1].ascent = -1;
    replacement.contentHeight = -1;
    root = std::move(replacement);
    compare(200);
    compare(140);
    root.children[1].children[0].style.height = 38;
    compare(140);
    root.children[0].children[0].style.height = 51;
    root.children[1].padding = 4;
    compare(140);
    auto& row = root.children[0];
    row.children.push_back(root.children[1].children.back());
    root.children[1].children.pop_back();
    compare(140);
    row.reverse = true;
    row.padding = 5;
    compare(140);
    row.children.front().style.grow = 1;
    compare(140);
    row.children.front().absolute = Rect{3, 4, 22, 12};
    compare(140);
    row.children.front().absolute.reset();
    compare(140);
    row.children.front().columns = 0;
    rejects<std::invalid_argument>([&] {
      adapter.compute(root, 140);
    });
    row.children.front().columns = 1;
    compare(140);
  });
  run("replay rechecks callbacks and clears snapshots on failure", [] {
    Adapter adapter;
    Layout l;
    l.display = Display::column;
    l.align = Align::stretch;
    l.children.resize(1);
    auto& leaf = l.children.front();
    leaf.measure = [](float) {
      return Metrics{20, 8};
    };
    adapter.compute(l, 120);
    leaf.measure = [](float) {
      return Metrics{20, 11};
    };
    adapter.compute(l, 120);
    near(leaf.ascent, 11);
    leaf.measure = [](float) {
      return Metrics{36, 11};
    };
    adapter.compute(l, 120);
    near(l.bounds.h, 36);
    leaf.measure = [](float) {
      return Metrics{-1, 0};
    };
    rejects<std::invalid_argument>([&] {
      adapter.compute(l, 120);
    });
    leaf.measure = {};
    leaf.style.height = 12;
    adapter.compute(l, 120);
    near(l.bounds.h, 12);
  });
  run("grid height changes update intrinsic sizing and clean replay", [] {
    Adapter adapter;
    Layout grid;
    grid.display = Display::grid;
    grid.children.resize(2);
    for (float h : {10.f, 24.f, 0.f, 33.f, 33.f}) {
      grid.children[0].style.height = h;
      grid.children[1].style.height = 20;
      adapter.compute(grid, 120);
      near(grid.children[1].bounds.y, h);
      near(grid.bounds.h, h + 20);
    }
  });
  run("prepared tracks and device changes invalidate replay", [] {
    Adapter adapter;
    Layout grid;
    grid.display = Display::grid;
    grid.minimumHeight = 100;
    grid.rowTracks = {{20, 0}, {20, 1}};
    grid.children.resize(2);
    for (auto& c : grid.children)
      c.style.height = 10;
    adapter.compute(grid, 101);
    adapter.compute(grid, 101);
    near(grid.children[1].bounds.y, 20);
    grid.rowTracks.front().minimum = 35;
    adapter.compute(grid, 101);
    near(grid.children[1].bounds.y, 35);
    adapter.compute(grid, 101, 1.5f);
    adapter.compute(grid, 101);
    near(grid.children[1].bounds.y, 35);
    grid.rowTracks.front().weight = -1;
    rejects<std::invalid_argument>([&] {
      adapter.compute(grid, 101);
    });
  });
  return run.failures != 0;
}
