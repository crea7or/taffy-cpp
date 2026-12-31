#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

namespace taffy {
namespace detail {
inline constexpr int max_grid_count = std::numeric_limits<std::uint16_t>::max();
inline constexpr int max_grid_line = std::numeric_limits<std::int16_t>::max();
inline constexpr int max_grid_tracks = 10'000;
inline constexpr std::size_t max_layout_depth = 128;
}  // namespace detail

template <class T>
struct Size {
  T width{}, height{};
  constexpr T& axis(bool vertical) noexcept { return vertical ? height : width; }
  constexpr const T& axis(bool vertical) const noexcept { return vertical ? height : width; }
  bool operator==(const Size&) const = default;
};
template <class T>
struct Point {
  T x{}, y{};
  constexpr T& axis(bool vertical) noexcept { return vertical ? y : x; }
  constexpr const T& axis(bool vertical) const noexcept { return vertical ? y : x; }
  bool operator==(const Point&) const = default;
};
template <class T>
struct Rect {
  T left{}, right{}, top{}, bottom{};
  static constexpr Rect all(T v) { return {v, v, v, v}; }
  constexpr T start(bool vertical) const { return vertical ? top : left; }
  constexpr T end(bool vertical) const { return vertical ? bottom : right; }
  bool operator==(const Rect&) const = default;
};

enum class Unit { Auto, Length, Percent, MinContent, MaxContent, Fraction, FitLength, FitPercent, Content };
struct Length {
  Unit unit = Unit::Auto;
  float value = 0;
  constexpr bool is_auto() const noexcept { return unit == Unit::Auto; }
  bool operator==(const Length&) const = default;
};
constexpr Length px(float value) {
  return {Unit::Length, value};
}
// Percentages are fractions. percent(0.5f) means 50%.
constexpr Length percent(float fraction) {
  return {Unit::Percent, fraction};
}
constexpr Length fr(float weight) {
  return {Unit::Fraction, weight};
}
inline constexpr Length content_basis{Unit::Content};
inline constexpr Length min_content{Unit::MinContent}, max_content{Unit::MaxContent};

struct AvailableSpace {
  enum class Kind { Definite, MinContent, MaxContent };
  Kind kind = Kind::MaxContent;
  float value = 0;
  static constexpr AvailableSpace definite(float value) { return {Kind::Definite, value}; }
  static constexpr AvailableSpace min_content() { return {Kind::MinContent}; }
  static constexpr AvailableSpace max_content() { return {}; }
  constexpr std::optional<float> pixels() const {
    if (kind == Kind::Definite)
      return value;
    return std::nullopt;
  }
  bool operator==(const AvailableSpace&) const = default;
};
using Space = Size<AvailableSpace>;
using Dimensions = Size<std::optional<float>>;

enum class Display { Flex, Block, Grid, None };
enum class Position { Static, Relative, Absolute };
enum class Overflow { Visible, Clip, Hidden, Scroll };
enum class BoxSizing { BorderBox, ContentBox };
enum class FlexDirection { Row, Column, RowReverse, ColumnReverse };
// NoWrapAlignContent keeps a single line at its natural cross size before alignment.
enum class FlexWrap { NoWrap, Wrap, WrapReverse, NoWrapAlignContent };
enum class Align {
  Normal,
  Start,
  End,
  FlexStart,
  FlexEnd,
  Center,
  Stretch,
  Baseline,
  SafeCenter,
  SafeEnd,
  SpaceBetween,
  SpaceAround,
  SpaceEvenly
};
enum class GridFlow { Row, RowDense, Column, ColumnDense };

struct Track {
  Length min{}, max{};
  bool operator==(const Track&) const = default;
};
constexpr Track minmax(Length min, Length max) {
  return {min, max};
}
constexpr Track track(Length length) {
  return {length.unit == Unit::Fraction ? Length{} : length, length};
}
// Intrinsic track capped at the supplied length, subject to its automatic minimum.
constexpr Track fit_content(Length cap) {
  if (cap.unit != Unit::Length && cap.unit != Unit::Percent)
    throw std::invalid_argument("fit-content argument");
  return {{}, {cap.unit == Unit::Length ? Unit::FitLength : Unit::FitPercent, cap.value}};
}
inline std::vector<Track> repeat(int count, Track value) {
  if (count <= 0 || count > detail::max_grid_count)
    throw std::invalid_argument("grid repeat");
  return std::vector<Track>(static_cast<std::size_t>(count), value);
}
struct GridPlacement {
  enum class Kind { Auto, Line, Span };
  Kind kind = Kind::Auto;
  int value = 0;
  bool operator==(const GridPlacement&) const = default;
};
constexpr GridPlacement line(int index) {
  if (index == 0 || index < std::numeric_limits<std::int16_t>::min() || index > detail::max_grid_line)
    throw std::invalid_argument("grid line");
  return {GridPlacement::Kind::Line, index};
}
constexpr GridPlacement span(int count) {
  if (count <= 0 || count > detail::max_grid_count)
    throw std::invalid_argument("grid span");
  return {GridPlacement::Kind::Span, count};
}
struct GridRange {
  GridPlacement start{}, end{};
  bool operator==(const GridRange&) const = default;
};
struct Style {
  Display display = Display::Flex;
  Position position = Position::Static;
  BoxSizing box_sizing = BoxSizing::BorderBox;
  Point<Overflow> overflow{};
  float scrollbar_width = 0;
  Size<Length> size{}, min_size{}, max_size{};
  std::optional<float> aspect_ratio;
  Rect<Length> inset{}, margin = Rect<Length>::all(px(0)), padding = Rect<Length>::all(px(0)),
                        border = Rect<Length>::all(px(0));
  Size<Length> gap{px(0), px(0)};
  FlexDirection flex_direction = FlexDirection::Row;
  FlexWrap flex_wrap = FlexWrap::NoWrap;
  float flex_grow = 0, flex_shrink = 1;
  Length flex_basis{};
  Align align_items = Align::Normal, justify_items = Align::Normal;
  std::optional<Align> align_self, justify_self;
  Align align_content = Align::Normal, justify_content = Align::Normal;
  std::vector<Track> grid_template_columns, grid_template_rows;
  Track grid_auto_columns{}, grid_auto_rows{};
  GridFlow grid_auto_flow = GridFlow::Row;
  GridRange grid_column{}, grid_row{};
  bool operator==(const Style&) const = default;
};
}  // namespace taffy
