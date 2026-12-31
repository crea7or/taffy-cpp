#include <algorithm>
#include <cmath>
#include <string>
#include <taffy/taffy.hpp>

int main() {
  using namespace taffy;
  TaffyTree<std::string> tree;
  Style label;
  label.size.width = px(40);
  auto id = tree.new_leaf_with_context(label, "abcdefghij");
  // Demonstrate a fixed-width font with character wrapping.
  tree.compute_layout_with_measure(id, {}, [](NodeId, const MeasureInput& in, const std::string* text) {
    if (!text || text->empty())
      return Measurement{};
    const float count = static_cast<float>(text->size());
    const auto space = in.available_space.width;
    const float intrinsic = space.kind == AvailableSpace::Kind::MinContent ? 8.f : 8.f * count;
    const float width = in.known_dimensions.width.value_or(space.pixels().value_or(intrinsic));
    const float columns = std::max(1.f, std::floor(width / 8));
    return Measurement{{8 * std::min(count, columns), 16 * std::ceil(count / columns)}, 12.f};
  });
  return tree.layout(id).size.height == 32 ? 0 : 1;
}
