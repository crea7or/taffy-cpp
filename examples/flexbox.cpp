#include <taffy/taffy.hpp>

int main() {
  using namespace taffy;
  TaffyTree<> tree;
  Style row;
  row.size = {px(300), px(40)};
  row.gap.width = px(8);
  Style icon;
  icon.size = {px(24), px(24)};
  Style body;
  body.flex_grow = 1;
  auto a = tree.new_leaf(icon);
  auto b = tree.new_leaf(body);
  auto root = tree.new_with_children(row, {a, b});
  tree.compute_layout(root);
  const auto& bounds = tree.layout(b);
  return bounds.location.x == 32 && bounds.size.width == 268 ? 0 : 1;
}
