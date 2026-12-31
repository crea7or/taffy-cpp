#include <taffy/taffy.hpp>

int main() {
  using namespace taffy;
  TaffyTree tree;
  auto message = tree.new_leaf();
  Style column;
  column.display = Display::Block;
  column.size.width = px(320);
  auto root = tree.new_with_children(column, {message});
  float line_height = 16;
  auto measure = [&](NodeId, const MeasureInput&, auto*) {
    return Measurement{{100, line_height}};
  };
  tree.compute_layout_with_measure(root, {}, measure);
  if (tree.layout(root).size.height != 16)
    return 1;
  line_height = 24;
  tree.mark_dirty(message);
  tree.compute_layout_with_measure(root, {}, measure);
  return tree.layout(root).size.height == 24 ? 0 : 1;
}
