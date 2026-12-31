// Compile GPUIC's own layout implementation as the oracle for this optional test.
#include <functional>

#include "adapter.hpp"
#include "check.hpp"
using namespace gpui;
namespace {
using Engine = gpui::detail::TaffyAdapter;
Layout sample() {
  Layout g;
  g.display = Display::grid;
  g.minimumHeight = 240;
  g.padding = 8;
  g.gap = 4;
  g.align = Align::stretch;
  g.rowTracks = {{10, 1}, {20, 3}, {5, 0}};
  g.children.resize(3);
  g.children[0].style.height = 30;
  g.children[1].style.height = 10;
  g.children[2].style.height = 15;
  return g;
}
void compare(const Layout& a, const Layout& b, std::string path) {
  auto field = [&](float actual, float expected, const char* label) {
    check(std::abs(actual - expected) < .001f,
          path + " " + label + " GPUIC=" + std::to_string(expected) + " adapter=" + std::to_string(actual));
  };
  field(a.bounds.x, b.bounds.x, "x");
  field(a.bounds.y, b.bounds.y, "y");
  field(a.bounds.w, b.bounds.w, "width");
  field(a.bounds.h, b.bounds.h, "height");
  field(a.ascent, b.ascent, "ascent");
  if (a.viewportHeight) {
    field(a.contentHeight, b.contentHeight, "content height");
    field(a.scrollTop, b.scrollTop, "scroll");
  }
  check(a.children.size() == b.children.size(), "children");
  for (std::size_t i = 0; i < a.children.size(); ++i)
    compare(a.children[i], b.children[i], path + "/" + std::to_string(i));
}
void parity(Layout g, float width = 300) {
  auto expected = g;
  expected.compute(width);
  Engine adapter;
  adapter.compute(g, width);
  compare(g, expected, "root");
}
// A retained frame must equal a first frame with the same inputs.
void retained(Engine& adapter, Layout& g, float width = 300, std::optional<float> scale = {}) {
  auto expected = g;
  Engine fresh;
  fresh.compute(expected, width, scale);
  adapter.compute(g, width, scale);
  compare(g, expected, "retained");
}
}  // namespace
int main() {
  TestRunner run;
  run("resizing nested measured cards reflows titles, bodies and baselines", [] {
    Layout grid;
    grid.display = Display::grid;
    grid.columns = 3;
    grid.padding = 12;
    grid.gap = 12;
    int extra = 0;
    for (int i = 0; i < 17; ++i) {
      auto& card = grid.children.emplace_back();
      card.display = Display::column;
      card.align = Align::stretch;
      card.padding = 8;
      card.gap = 6;
      auto& title = card.children.emplace_back();
      title.display = Display::row;
      title.gap = 6;
      title.children.resize(3);
      title.children[0].style = {20, 20};
      title.children[1].style.height = 20;
      title.children[1].style.grow = 1;
      title.children[2].style = {16, 16};
      card.children.emplace_back().style.height = 72;
      card.children.emplace_back().measure = [i, &extra](float width) {
        float chars = std::max(1.f, std::floor(width / 7));
        return Metrics{18 * std::ceil(static_cast<float>(54 + i * 3 + extra) / chars), 14};
      };
    }
    Engine adapter;
    for (float width : {1200.f, 753.f, 988.f, 1200.f, 1200.f, 450.f}) {
      auto expected = grid;
      expected.compute(width);
      adapter.compute(grid, width);
      compare(grid, expected, "cards");
      extra += 11;
    }
  });
  run("resizing large auto rows after cell and column changes", [] {
    Layout grid;
    grid.display = Display::grid;
    grid.columns = 8;
    grid.padding = 8;
    grid.gap = 4;
    grid.children.resize(801);
    for (auto& cell : grid.children)
      cell.style.height = 24;
    Engine adapter;
    auto resize = [&](float width) {
      auto expected = grid;
      expected.compute(width);
      adapter.compute(grid, width);
      compare(grid, expected, "table");
    };
    resize(1200);
    grid.children[517].style.height = 53;
    resize(912);
    grid.columns = 5;
    resize(743);
    grid.children[517].style.height = 12;
    grid.children[518].measure = [](float w) {
      return Metrics{w < 170 ? 56.f : 28.f, 12};
    };
    resize(743);
    resize(1200);
  });
  run("retained weighted rows across resizes, edits and measured fallback", [] {
    auto grid = sample();
    grid.columns = 3;
    grid.children.resize(12);
    grid.rowTracks = {{40, 0}, {120, 2}, {96, 1}, {32, 0}};
    grid.minimumHeight = 720;
    for (int i = 0; i < 12; ++i)
      grid.children[i].style.height = 12.f + static_cast<float>(i) * 3;
    Engine adapter;
    auto compare_frame = [&](float width) {
      auto expected = grid;
      expected.compute(width);
      adapter.compute(grid, width);
      compare(grid, expected, "weighted");
    };
    compare_frame(960);
    compare_frame(581);
    grid.align = Align::center;
    grid.children[5].style.height = 165;
    grid.rowTracks[1] = {80, 1};
    compare_frame(581);
    grid.children[2].measure = [](float) {
      return Metrics{60, 19};
    };
    compare_frame(740);
    grid.children[2].measure = {};
    compare_frame(740);
  });
  run("intrinsic columns share surplus after minimums", [] {
    Layout grid;
    grid.display = Display::grid;
    grid.columns = 2;
    grid.children.resize(2);
    auto& item = grid.children.front();
    item.minContent = [] {
      return 60.f;
    };
    parity(grid, 100);
    grid.columns = 3;
    item.gridColumn = 1;
    item.gridRow = 0;
    item.span = 2;
    parity(grid, 120);
    grid.tracks = {{0, 1, 10}, {0, 1}, {0, 1}};
    parity(grid, 120);
    grid.gap = 4;
    parity(grid, 120);
  });
  run("row minimum content and natural line height", [] {
    Layout row;
    row.display = Display::row;
    row.children.resize(2);
    row.children[0].style = {20, 10};
    row.children[0].minContent = [] {
      return 60.f;
    };
    row.children[1].style.grow = 1;
    parity(row, 100);
    row.minimumHeight = 40;
    row.align = Align::stretch;
    parity(row, 100);
    row.alignContent = Align::stretch;
    parity(row, 100);
    row.children[0].style.maxWidth = 45;
    parity(row, 100);
  });
  run("padded leaf content and baseline", [] {
    Layout leaf;
    leaf.style.height = 10;
    leaf.padding = 3;
    parity(leaf, 100);
    Layout grid;
    grid.display = Display::grid;
    grid.children = {leaf, leaf};
    parity(grid, 100);
  });
  run("weighted minima", [] {
    parity(sample());
  });
  run("successive caps", [] {
    auto g = sample();
    g.rowTracks = {{0, 1, 36}, {0, 3, 74}, {0, 1, 300}};
    parity(g);
  });
  run("percentage of padded room", [] {
    auto g = sample();
    g.rowTracks = {{0, 0, 120, .4f}, {40, 1, 90, .05f}, {0, 2}};
    parity(g);
  });
  run("natural size exceeds budget", [] {
    auto g = sample();
    g.minimumHeight = 25;
    g.children[0].padding = 3;
    parity(g);
  });
  run("capped overflow and alignment", [] {
    auto g = sample();
    g.rowTracks[0] = {0, 1, 16};
    g.children[1].selfAlign = Align::center;
    g.children[2].selfAlign = Align::end;
    parity(g);
  });
  run("implicit rows and unoccupied tracks", [] {
    auto g = sample();
    g.rowTracks.resize(1);
    g.children.back().gridRow = 4;
    parity(g);
    g = sample();
    g.rowTracks.push_back({12, 1});
    parity(g);
  });
  run("dense spans include internal gaps", [] {
    auto g = sample();
    g.columns = 2;
    g.dense = true;
    g.children.resize(5);
    auto& a = g.children.front();
    a.gridColumn = 1;
    a.gridRow = 0;
    a.rowSpan = 2;
    a.style.height = 100;
    g.children[1].span = 2;
    g.children[1].style.height = 26;
    g.children[3].style.height = 20;
    parity(g);
  });
  run("residual alignment", [] {
    auto g = sample();
    for (auto& t : g.rowTracks)
      t.weight = 0;
    for (auto a : {Align::start,
                   Align::center,
                   Align::end,
                   Align::stretch,
                   Align::spaceBetween,
                   Align::spaceAround,
                   Align::spaceEvenly}) {
      g.alignContent = a;
      parity(g);
    }
  });
  run("width-sensitive measurement and retained updates", [] {
    auto g = sample();
    g.children[0].measure = [](float width) {
      return Metrics{width < 140 ? 60.f : 20.f, 9};
    };
    Engine adapter;
    for (float w : {200.f, 120.f, 320.f}) {
      g.rowTracks[1].weight = w / 100;
      auto expected = g;
      expected.compute(w);
      adapter.compute(g, w, {}, 1);
      compare(g, expected, "resized");
    }
  });
  run("template minima", [] {
    auto g = sample();
    g.children.front().measure = [](float w) {
      return Metrics{w < 400 ? 70.f : 20.f, 9};
    };
    g.children.front().maxContent = []() {
      return 500.f;
    };
    for (auto m : {GridMinimum::zero, GridMinimum::minContent, GridMinimum::maxContent}) {
      g.rowTemplate = GridTemplate{3, m};
      parity(g);
    }
  });
  run("nested weighted grid", [] {
    auto g = sample();
    g.minimumHeight = 500;
    g.children[1] = sample();
    parity(g);
  });
  run("nested row alignment survives outer stretch", [] {
    auto g = sample();
    g.minimumHeight = 600;
    g.children[1] = sample();
    g.children[1].alignContent = Align::end;
    parity(g);
    for (auto& track : g.children[1].rowTracks)
      track.weight = 0;
    g.children[1].alignContent = Align::spaceBetween;
    parity(g);
  });
  run("nested rows follow retained parent growth and shrinkage", [] {
    auto grid = sample();
    grid.children[1] = sample();
    auto& inner = grid.children[1];
    inner.children[1] = sample();
    Engine adapter;
    for (float height : {900.f, 500.f, 1100.f, 240.f, 900.f}) {
      grid.minimumHeight = height;
      auto expected = grid;
      expected.compute(300);
      for (int repeat = 0; repeat < 2; ++repeat) {
        adapter.compute(grid, 300);
        compare(grid, expected, "nested");
      }
    }
  });
  run("nested weighted siblings retain independent tracks across resizes and edits", [] {
    auto grid = sample();
    grid.columns = 2;
    grid.minimumHeight = 920;
    grid.children = {sample(), sample(), sample(), sample()};
    Engine adapter;
    auto verify = [&](float width) {
      auto expected = grid;
      expected.compute(width);
      for (int repeat = 0; repeat < 2; ++repeat) {
        auto replacement = grid;
        adapter.compute(replacement, width);
        compare(replacement, expected, "siblings");
      }
    };
    verify(560);
    verify(324);
    auto& inner = grid.children[1];
    inner.rowTracks[0].weight = 5;
    inner.rowTracks[1].maximum = 82;
    verify(324);
    inner.children[0].style.height = 310;
    verify(560);
    inner.children[0].style.height = 24;
    inner.rowTracks.push_back({18, 2});
    verify(560);
    inner.children[0].measure = [](float w) {
      return Metrics{w < 200 ? 55.f : 21.f, 10};
    };
    verify(324);
    verify(560);
    inner.children[0].measure = {};
    verify(560);
    inner.rowTracks[0].weight = -1;
    rejects<std::invalid_argument>([&] {
      adapter.compute(grid, 560);
    });
    inner.rowTracks[0].weight = 1;
    verify(560);
  });
  run("scroll viewport", [] {
    auto g = sample();
    g.viewportHeight = 95.f;
    g.scrollTop = 1000;
    parity(g);
  });
  run("absolute child excluded", [] {
    auto g = sample();
    g.children.emplace_back().absolute = Rect{11, 12, 20, 25};
    parity(g);
  });
  run("viewport uses natural grid alignment", [] {
    auto g = sample();
    g.viewportHeight = 100.f;
    g.alignContent = Align::end;
    parity(g);
    for (auto& t : g.rowTracks)
      t.weight = 0;
    g.alignContent = Align::spaceEvenly;
    parity(g);
  });
  run("fractional distribution matrix", [] {
    for (int n = 0; n < 96; ++n) {
      auto g = sample();
      g.minimumHeight = static_cast<float>(n % 6) * 55.5f;
      g.gap = static_cast<float>(n % 4) * 1.25f;
      g.align = static_cast<Align>(n % 4);
      g.alignContent = static_cast<Align>((n / 4) % 7);
      g.children[0].stretch = n % 3 == 0;
      g.children[1].padding = 1.25f;
      g.rowTracks = {{12, .25f, 54, .1f}, {0, 1.25f, 85}, {7, 0, 60, .2f}};
      parity(g);
    }
  });
  run("empty explicit tracks", [] {
    auto g = sample();
    g.children.clear();
    g.minimumHeight = 0;
    parity(g);
  });
  run("negative and nonfinite weights", [] {
    for (auto weight : {-1.f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
      auto g = sample();
      g.rowTracks[1].weight = weight;
      Engine adapter;
      rejects<std::invalid_argument>([&] {
        g.compute(200);
      });
      rejects<std::invalid_argument>([&] {
        adapter.compute(g, 200);
      });
    }
  });
  run("per-edge padding, margins, independent gaps and relative offsets", [] {
    Layout row;
    row.display = Display::row;
    row.paddingEdges = Edges{8, 8, 8, 16};
    row.horizontalGap = 8.f;
    row.verticalGap = 12.f;
    row.wrap = true;
    row.children.resize(3);
    auto& a = row.children.front();
    a.style.width = .5f;
    a.style.percent = true;
    a.explicitWidth = true;
    a.fixedHeight = 16.f;
    a.margin.left = 4;
    a.offsets.right = 3.f;
    a.offsets.bottom = 2.f;
    row.children[1].style = {16, 16};
    row.children[2].style = {120, 20};
    parity(row, 200);
  });
  run("auto margins on every host display and reverse rows", [] {
    for (auto mode : {Display::row, Display::column, Display::block, Display::grid}) {
      Layout root;
      root.display = mode;
      root.fixedHeight = 80.f;
      root.alignContent = Align::stretch;
      auto& child = root.children.emplace_back();
      child.style.width = 20;
      child.explicitWidth = true;
      child.fixedHeight = 10.f;
      child.autoMargins.left = child.autoMargins.right = true;
      if (mode == Display::row || mode == Display::column)
        child.autoMargins.top = child.autoMargins.bottom = true;
      parity(root, 100);
      child.autoMargins.right = false;
      parity(root, 120);
    }
    Layout row;
    row.display = Display::row;
    row.justify = Align::center;
    row.reverse = true;
    row.children.resize(2);
    for (auto& c : row.children)
      c.style = {10, 10};
    row.children[0].autoMargins.right = true;
    row.children[1].autoMargins.left = true;
    parity(row, 100);
  });
  run("hidden and positioned nodes with opposing or trailing insets", [] {
    Layout parent;
    parent.display = Display::block;
    parent.fixedHeight = 100.f;
    parent.maximumHeight = 64;
    parent.children.resize(3);
    auto& first = parent.children[0];
    first.positioned = true;
    first.offsets = {8.f, 16.f, 8.f, 8.f};
    auto& last = parent.children.back();
    last.positioned = true;
    last.explicitWidth = true;
    last.style = {32, 11};
    last.offsets.right = 12.f;
    last.offsets.bottom = 7.f;
    parent.children[1].hidden = true;
    parity(parent, 200);
  });
  run("retained edits to extended fields and callback visibility", [] {
    Engine adapter;
    Layout root;
    root.display = Display::column;
    root.align = Align::stretch;
    auto& child = root.children.emplace_back();
    child.style.height = 23;
    auto compare_frame = [&] {
      auto reference = root;
      reference.compute(180);
      adapter.compute(root, 180);
      compare(root, reference, "retained");
    };
    compare_frame();
    compare_frame();
    child.hidden = true;
    child.measure = [](float) -> Metrics {
      throw std::logic_error("hidden callback");
    };
    compare_frame();
    child.hidden = false;
    child.measure = {};
    child.explicitWidth = true;
    child.style.width = 0;
    child.fixedHeight = 0.f;
    compare_frame();
    child.fixedHeight.reset();
    child.explicitWidth = false;
    child.maximumHeight = 16;
    child.margin = {1, 2, 3, 4};
    compare_frame();
    child = {};
    child.style.height = 23;
    compare_frame();
  });
  run("aspect ratio, fixed height limits and clipping", [] {
    Layout root;
    root.aspectRatio = 2.f;
    root.maximumHeight = 75;
    root.clipX = root.clipY = true;
    parity(root, 180);
    root.fixedHeight = 23.f;
    root.minimumHeight = 35;
    parity(root, 180);
  });
  run("viewport reserves scrollbar and per-edge padding", [] {
    Layout root;
    root.display = Display::block;
    root.paddingEdges = Edges{2, 3, 5, 7};
    root.scrollbarWidth = 11;
    root.viewportHeight = 30.f;
    root.scrollTop = 100;
    root.verticalGap = 3.f;
    root.children.resize(2);
    for (auto& item : root.children)
      item.style.height = 24;
    parity(root, 180);
  });
  run("grid end lines and full spans affect weighted placement", [] {
    auto g = sample();
    g.columns = 3;
    g.horizontalGap = 7.f;
    g.verticalGap = 4.f;
    g.paddingEdges = Edges{2, 4, 6, 8};
    g.children[0].fullColumnSpan = true;
    g.children[0].rowEnd = 1;
    g.children[1].columnEnd = 2;
    g.children[1].span = 2;
    g.children[1].gridRow = 1;
    g.children[1].rowEnd = 3;
    g.children[2].gridColumn = 2;
    g.children[2].columnEnd = 3;
    g.children[2].gridRow = 1;
    parity(g);
    g.children.resize(1);
    g.children[0].fullRowSpan = true;
    parity(g);
  });
  run("individual baselines and independent alignment", [] {
    Layout row;
    row.display = Display::row;
    row.children.resize(2);
    for (auto& c : row.children) {
      c.style.width = 32;
      c.selfBaseline = true;
    }
    row.children[0].measure = [](float) {
      return Metrics{24, 10};
    };
    row.children[1].measure = [](float) {
      return Metrics{18, 14};
    };
    parity(row);
  });
  run("stacked margins, hidden subtrees and negative offsets", [] {
    for (auto mode : {Display::block, Display::column, Display::grid}) {
      Layout root;
      root.display = mode;
      root.verticalGap = 7.f;
      root.children.resize(3);
      for (auto& item : root.children) {
        item.style.height = 20;
        item.margin = {2, 4, 5, 6};
      }
      auto& middle = root.children[1];
      middle.hidden = true;
      middle.display = Display::row;
      middle.children.emplace_back().measure = [](float) -> Metrics {
        throw std::logic_error("hidden descendant");
      };
      root.children.back().offsets.left = -4.f;
      parity(root, 150);
    }
  });
  run("measured child visibility changes retain neighboring nodes", [] {
    Engine adapter;
    Layout root;
    root.display = Display::column;
    root.align = Align::stretch;
    root.children.resize(2);
    auto& first = root.children.front();
    first.display = Display::row;
    auto& text = first.children.emplace_back();
    text.style.grow = 1;
    root.children.back().style.height = 14;
    for (int i = 0; i < 4; ++i) {
      first.hidden = i % 2 != 0;
      text.measure = [i](float) {
        if (i % 2)
          throw std::logic_error("hidden measurement");
        return Metrics{20.f + static_cast<float>(i), 12};
      };
      auto reference = root;
      reference.compute(160);
      adapter.compute(root, 160);
      compare(root, reference, "visibility");
    }
  });
  run("aspect ratio respects the allocated width inside a column", [] {
    Layout root;
    root.display = Display::column;
    auto& child = root.children.emplace_back();
    child.margin.left = 10;
    child.aspectRatio = 2.f;
    child.maximumHeight = 75;
    parity(root, 110);
    parity(root, 200);
  });
  run("reject invalid host constraints even after repeated clean frames", [] {
    Engine engine;
    Layout grid;
    grid.display = Display::grid;
    grid.children.resize(1);
    auto invalid = [&](auto change) {
      engine.compute(grid, 100);
      engine.compute(grid, 100);
      auto next = grid;
      change(next.children.front());
      rejects<std::invalid_argument>([&] {
        engine.compute(next, 100);
      });
    };
    invalid([](Layout& l) {
      l.maximumHeight = -1;
    });
    invalid([](Layout& l) {
      l.aspectRatio = 0.f;
    });
    invalid([](Layout& l) {
      l.fixedHeight = -1.f;
    });
    invalid([](Layout& l) {
      l.horizontalGap = -1.f;
    });
    invalid([](Layout& l) {
      l.paddingEdges = Edges::all(-1);
    });
    invalid([](Layout& l) {
      l.margin.top = std::numeric_limits<float>::infinity();
    });
    invalid([](Layout& l) {
      l.scrollbarWidth = -1;
    });
    invalid([](Layout& l) {
      l.columnEnd = 0;
    });
    invalid([](Layout& l) {
      l.gridRow = 1;
      l.rowEnd = 1;
    });
  });
  run("resolved rows follow every edit to the grid, its cells and their content", [] {
    for (std::optional<float> scale : {std::optional<float>{}, std::optional<float>{1.5f}}) {
      Layout root;
      root.display = Display::block;
      root.children = {Layout{}, sample(), sample()};
      root.children[0].style.height = 12;
      auto& grid = root.children[1];
      auto& cell = grid.children[1];
      // A nested weighted grid is resolved both as a grid and as a cell.
      grid.children[2] = sample();
      float line = 13;
      cell.measure = [&line](float) {
        return Metrics{line, 9};
      };
      Engine adapter;
      auto frame = [&](float width = 300) {
        retained(adapter, root, width, scale);
        retained(adapter, root, width, scale);
      };
      frame();
      const std::vector<std::function<void()>> edits{
          [&] {
            line = 140;
          },
          [&] {
            root.children[0].style.height = 31;
          },
          [&] {
            cell.stretch = true;
          },
          [&] {
            cell.selfAlign = Align::end;
          },
          [&] {
            cell.stretch = false;
          },
          [&] {
            cell.margin = {3, 1, 6, 2};
          },
          [&] {
            cell.minimumHeight = 170;
          },
          [&] {
            cell.fixedHeight = 21.f;
          },
          [&] {
            cell.offsets.top = 5.f;
          },
          [&] {
            cell.hidden = true;
          },
          [&] {
            cell.hidden = false;
          },
          [&] {
            cell.rowSpan = 2;
          },
          [&] {
            grid.rowTracks[0].weight = 4;
          },
          [&] {
            grid.rowTracks[1].maximum = 25;
          },
          [&] {
            grid.alignContent = Align::spaceEvenly;
          },
          [&] {
            grid.alignContent = Align::stretch;
          },
          [&] {
            grid.align = Align::center;
          },
          [&] {
            grid.verticalGap = 9.f;
          },
          [&] {
            grid.minimumHeight = 410;
          },
          [&] {
            grid.padding = 2;
          },
          [&] {
            grid.children[2].minimumHeight = 90;
          },
          [&] {
            grid.children[2].children[0].style.height = 77;
          },
          [&] {
            grid.columns = 2;
          },
          [&] {
            grid.children.erase(grid.children.begin());
          },
          [&] {
            grid.children.insert(grid.children.begin(), Layout{});
          },
          [&] {
            root.children.erase(root.children.begin());
          },
      };
      for (const auto& edit : edits) {
        edit();
        frame();
      }
      frame(180);
      frame(300);
    }
  });
  run("a grid that loses its weighted rows drops their content height", [] {
    auto grid = sample();
    grid.viewportHeight = 60.f;
    grid.children[0].style.height = 300;
    Engine adapter;
    retained(adapter, grid);
    grid.rowTracks.clear();
    grid.minimumHeight = 0;
    grid.children[0].style.height = 90;
    retained(adapter, grid);
  });
  run("resolved intrinsic columns shrink with the space around their grid", [] {
    Layout outer;
    outer.display = Display::grid;
    outer.justifyItems = Align::center;
    auto& inner = outer.children.emplace_back();
    inner.display = Display::grid;
    auto& text = inner.children.emplace_back();
    text.measure = [](float width) {
      return Metrics{width < 126 ? 26.f : 13.f, 9};
    };
    text.minContent = [] {
      return 21.f;
    };
    text.maxContent = [] {
      return 126.f;
    };
    Engine adapter;
    adapter.compute(outer, 300, {}, 1);
    near(outer.children[0].bounds.w, 126);
    outer.columns = 4;
    adapter.compute(outer, 300, {}, 1);
    near(outer.children[0].bounds.w, 75);
    near(outer.children[0].bounds.h, 26);
    auto expected = outer;
    Engine fresh;
    fresh.compute(expected, 300);
    compare(outer, expected, "retained");
  });
  run("scaled frames follow edits, resizing and scale changes", [] {
    Layout list;
    list.display = Display::block;
    list.gap = 3;
    for (int i = 0; i < 6; ++i) {
      auto& row = list.children.emplace_back();
      row.display = Display::row;
      row.padding = 2.3f;
      row.children.resize(2);
      row.children[0].style = {20.3f, 11.1f};
      row.children[1].style.grow = 1;
      row.children[1].measure = [](float width) {
        return Metrics{width < 150 ? 26.f : 13.f, 9};
      };
    }
    Engine adapter;
    for (float scale : {1.5f, 1.25f, 1.f})
      for (float width : {300.3f, 300.3f, 161.7f, 300.3f}) {
        retained(adapter, list, width, scale);
        list.children[2].children[0].style.height += 7.37f;
        retained(adapter, list, width, scale);
        list.children[4].children[1].bounds = {};
        retained(adapter, list, width, scale);
      }
  });
  return run.failures != 0;
}
