// Differential replay of unrounded Rust 0.17.0 layouts. See tools/reference.
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <span>
#include <map>
#include <numeric>
#include <sstream>
#include <string_view>
#include <taffy/taffy.hpp>

#include "check.hpp"
using namespace taffy;
namespace {
using AS = AvailableSpace;
using Geometry = std::array<float, 15>;
struct Text {
  std::vector<int> words;
  bool vertical = false;
};
Measurement ahem(NodeId, const MeasureInput& q, Text* text) {
  if (!text)
    return {};
  bool v = text->vertical;
  auto& words = text->words;
  constexpr float glyph = 10.f;
  const float longest = static_cast<float>(*std::max_element(words.begin(), words.end())) * glyph;
  const float total = static_cast<float>(std::accumulate(words.begin(), words.end(), std::int64_t{})) * glyph;
  auto a = q.available_space.axis(v);
  float w = q.known_dimensions.axis(v).value_or(
      a.kind == AS::Kind::MinContent ? longest : std::min(total, a.pixels().value_or(total)));
  w = std::max(longest, w);
  int lines = 1;
  std::int64_t current = 0;
  for (auto word : words) {
    if (current > 0 && static_cast<float>(current + word) > std::floor(w / glyph)) {
      ++lines;
      current = 0;
    }
    current += word;
  }
  Measurement m;
  m.size.axis(v) = q.known_dimensions.axis(v).value_or(w);
  m.size.axis(!v) = q.known_dimensions.axis(!v).value_or(static_cast<float>(lines) * glyph);
  if (!v)
    m.first_baseline = 8.f;
  return m;
}
Length length(const std::string& v) {
  if (v == "auto")
    return {};
  if (v == "min-content")
    return min_content;
  if (v == "max-content")
    return max_content;
  if (v.ends_with("fr"))
    return fr(std::stof(v));
  if (v.ends_with("px"))
    return px(std::stof(v));
  if (v.ends_with("%"))
    return percent(std::stof(v) / 100);
  throw std::runtime_error("bad length " + v);
}
AS space(const std::string& v) {
  if (v == "min-content")
    return AS::min_content();
  if (v == "max-content")
    return AS::max_content();
  return AS::definite(length(v).value);
}
Track parse_track(const std::string& v) {
  if (v.starts_with("fit-content(") && v.ends_with(')'))
    return fit_content(length(v.substr(12, v.size() - 13)));
  auto p = v.find('/');
  if (p == std::string::npos)
    return track(length(v));
  return minmax(length(v.substr(0, p)), length(v.substr(p + 1)));
}
GridPlacement placement(const std::string& v) {
  if (v == "auto")
    return {};
  if (v.starts_with("s"))
    return taffy::span(std::stoi(v.substr(1)));
  return line(std::stoi(v));
}
Align alignment(const std::string& v) {
  static const std::map<std::string, Align> modes{{"start", Align::Start},
                                                  {"end", Align::End},
                                                  {"flex-start", Align::FlexStart},
                                                  {"flex-end", Align::FlexEnd},
                                                  {"stretch", Align::Stretch},
                                                  {"center", Align::Center},
                                                  {"safe-center", Align::SafeCenter},
                                                  {"safe-end", Align::SafeEnd},
                                                  {"baseline", Align::Baseline},
                                                  {"space-around", Align::SpaceAround},
                                                  {"space-evenly", Align::SpaceEvenly},
                                                  {"space-between", Align::SpaceBetween}};
  return modes.at(v);
}
void decode(Style& s, Text& text, const std::string& token) {
  auto pos = token.find('=');
  auto k = token.substr(0, pos), v = token.substr(pos + 1);
  if (k == "display")
    s.display = v == "block"  ? Display::Block
                : v == "grid" ? Display::Grid
                : v == "none" ? Display::None
                              : Display::Flex;
  else if (k == "box-sizing")
    s.box_sizing = BoxSizing::ContentBox;
  else if (k == "position")
    s.position = v == "absolute" ? Position::Absolute : Position::Relative;
  else if (k == "aspect-ratio")
    s.aspect_ratio = std::stof(v);
  else if (k == "width")
    s.size.width = length(v);
  else if (k == "height")
    s.size.height = length(v);
  else if (k == "min-width")
    s.min_size.width = length(v);
  else if (k == "min-height")
    s.min_size.height = length(v);
  else if (k == "max-width")
    s.max_size.width = length(v);
  else if (k == "max-height")
    s.max_size.height = length(v);
  else if (k == "row-gap")
    s.gap.height = length(v);
  else if (k == "column-gap")
    s.gap.width = length(v);
  else if (k == "flex-grow")
    s.flex_grow = std::stof(v);
  else if (k == "flex-shrink")
    s.flex_shrink = std::stof(v);
  else if (k == "flex-basis")
    s.flex_basis = v == "content" ? content_basis : length(v);
  else if (k == "flex-direction")
    s.flex_direction = v == "column"           ? FlexDirection::Column
                       : v == "column-reverse" ? FlexDirection::ColumnReverse
                                               : FlexDirection::RowReverse;
  else if (k == "flex-wrap")
    s.flex_wrap = v == "wrap" ? FlexWrap::Wrap : FlexWrap::WrapReverse;
  else if (k == "overflow-x" || k == "overflow-y")
    (k == "overflow-x" ? s.overflow.x : s.overflow.y) = v == "scroll" ? Overflow::Scroll : Overflow::Hidden;
  else if (k == "scrollbar-width")
    s.scrollbar_width = std::stof(v);
  else if (k == "align-items")
    s.align_items = alignment(v);
  else if (k == "align-self") {
    if (v != "auto")
      s.align_self = alignment(v);
  } else if (k == "align-content")
    s.align_content = alignment(v);
  else if (k == "justify-content")
    s.justify_content = alignment(v);
  else if (k == "justify-items")
    s.justify_items = alignment(v);
  else if (k == "justify-self") {
    if (v != "auto")
      s.justify_self = alignment(v);
  } else if (k == "grid-auto-flow")
    s.grid_auto_flow = v == "column"         ? GridFlow::Column
                       : v == "row-dense"    ? GridFlow::RowDense
                       : v == "column-dense" ? GridFlow::ColumnDense
                                             : GridFlow::Row;
  else if (k == "grid-auto-rows")
    s.grid_auto_rows = parse_track(v);
  else if (k == "grid-auto-columns")
    s.grid_auto_columns = parse_track(v);
  else if (k == "grid-row-start")
    s.grid_row.start = placement(v);
  else if (k == "grid-row-end")
    s.grid_row.end = placement(v);
  else if (k == "grid-column-start")
    s.grid_column.start = placement(v);
  else if (k == "grid-column-end")
    s.grid_column.end = placement(v);
  else if (k.starts_with("grid-template-")) {
    auto& tracks = k == "grid-template-rows" ? s.grid_template_rows : s.grid_template_columns;
    std::istringstream list(v);
    std::string part;
    while (std::getline(list, part, ','))
      tracks.push_back(parse_track(part));
  } else if (k == "text") {
    std::istringstream list(v);
    std::string part;
    while (std::getline(list, part, ','))
      text.words.push_back(std::stoi(part));
  } else if (k == "writing-mode")
    text.vertical = true;
  else {
    auto& e = k.starts_with("padding-")  ? s.padding
              : k.starts_with("margin-") ? s.margin
              : k.starts_with("border-") ? s.border
                                         : s.inset;
    if (k.ends_with("left"))
      e.left = length(v);
    else if (k.ends_with("right"))
      e.right = length(v);
    else if (k.ends_with("top"))
      e.top = length(v);
    else if (k.ends_with("bottom"))
      e.bottom = length(v);
    else
      throw std::runtime_error("unsupported token " + token);
  }
}
struct Case {
  TaffyTree<Text> tree;
  std::vector<NodeId> nodes;
  std::vector<Geometry> expected;
  void read(std::istream& file, int n) {
    tree.reserve(n);
    for (int k = 0; k < n; ++k) {
      Geometry g{};
      int parent = -1;
      for (auto& x : g)
        file >> x;
      check(bool(file >> parent), "truncated geometry");
      expected.push_back(g);
      std::string row;
      std::getline(file, row);
      std::istringstream in(row);
      Style style;
      Text text;
      for (std::string token; in >> token;)
        decode(style, text, token);
      auto id = text.words.empty() ? tree.new_leaf(style) : tree.new_leaf_with_context(style, std::move(text));
      if (parent >= 0)
        tree.add_child(nodes.at(parent), id);
      nodes.push_back(id);
    }
  }
  bool matches(Space available, const std::string& name) {
    tree.compute_layout_with_measure(nodes.at(0), available, ahem);
    constexpr std::array fields{"x",
                                "y",
                                "width",
                                "height",
                                "padding.left",
                                "padding.right",
                                "padding.top",
                                "padding.bottom",
                                "border.left",
                                "border.right",
                                "border.top",
                                "border.bottom",
                                "scrollbar.width",
                                "scrollbar.height",
                                "order"};
    for (std::size_t i = 0; i < nodes.size(); ++i) {
      auto& l = tree.layout(nodes[i]);
      Geometry actual{l.location.x,
                      l.location.y,
                      l.size.width,
                      l.size.height,
                      l.padding.left,
                      l.padding.right,
                      l.padding.top,
                      l.padding.bottom,
                      l.border.left,
                      l.border.right,
                      l.border.top,
                      l.border.bottom,
                      l.scrollbar_size.width,
                      l.scrollbar_size.height,
                      static_cast<float>(l.order)};
      for (std::size_t j = 0; j < fields.size(); ++j)
        if (!(std::abs(actual.at(j) - expected[i].at(j)) <= .001f)) {
          std::cerr << name << " node " << i << " " << fields.at(j) << " rust=" << expected[i].at(j)
                    << " cpp=" << actual.at(j) << '\n';
          return false;
        }
    }
    return true;
  }
};
}  // namespace
int main(int argc, char** argv) {
  const std::span args(argv, static_cast<std::size_t>(argc));
  if (argc < 2)
    return 2;
  const bool mutations = argc == 3 && std::string_view(args[2]) == "--mutations";
  std::ifstream file(std::filesystem::path(args[1]) / (mutations ? "mutations.txt" : "taffy.txt"));
  std::optional<Case> retained;
  int count = 0, bad = 0, n = 0;
  std::string marker, name, w, h;
  std::map<std::string, std::pair<int, int>> groups;
  while (file >> marker >> name >> w >> h >> n) {
    try {
      check(marker == "@" && n > 0, "malformed fixture");
      Case c;
      c.read(file, n);
      if (mutations) {
        // Every five Rust snapshots describe one tree with successive edits.
        if (count % 5 == 0)
          retained.emplace();
        auto& live = *retained;
        if (live.nodes.empty()) {
          for (auto id : c.nodes) {
            live.nodes.push_back(live.tree.new_leaf(c.tree.style(id)));
            if (live.nodes.size() > 1)
              live.tree.add_child(live.nodes.front(), live.nodes.back());
          }
        } else {
          check(live.nodes.size() == c.nodes.size(), "changed mutation topology");
          for (std::size_t i = 0; i < c.nodes.size(); ++i)
            live.tree.set_style(live.nodes[i], c.tree.style(c.nodes[i]));
        }
        live.expected = std::move(c.expected);
        ++count;
        if (!live.matches({space(w), space(h)}, name) || !live.matches({space(w), space(h)}, name))
          ++bad;
        continue;
      }
      if (argc > 2 && name.find(args[2]) == std::string::npos)
        continue;
      ++count;
      auto& stats = groups[name.substr(0, name.find('/'))];
      ++stats.second;
      if (c.matches({space(w), space(h)}, name))
        ++stats.first;
      else
        ++bad;
    } catch (const std::exception& e) {
      std::cerr << name << " " << e.what() << '\n';
      return 2;
    }
  }
  for (auto& [group, stats] : groups)
    std::cout << group << " " << stats.first << "/" << stats.second << '\n';
  std::cout << count - bad << "/" << count << " passed\n";
  return bad || !count || (mutations ? count != 120 : argc == 2 && count != 3050);
}
