#include <taffy/taffy.hpp>

int main() {
  using namespace taffy;
  TaffyTree tree;
  Style grid;
  grid.display = Display::Grid;
  grid.size = {px(640), px(360)};
  grid.grid_template_columns = {track(px(160)), track(fr(1))};
  grid.gap.width = px(16);
  auto sidebar = tree.new_leaf();
  auto panel = tree.new_leaf();
  auto root = tree.new_with_children(grid, {sidebar, panel});
  tree.compute_layout(root);
  const auto& result = tree.layout(panel);
  return result.location.x == 176 && result.size.width == 464 ? 0 : 1;
}
