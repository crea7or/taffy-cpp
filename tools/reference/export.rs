// Compiled only by refresh.py alongside the pinned upstream XML parser.
use std::io::{self, BufRead};

fn emit(tree: &TaffyTree<TestNodeContext>, id: NodeId) {
    let l = tree.unrounded_layout(id);
    println!(
        "{} {} {} {} {} {} {} {} {} {} {} {} {} {} {}",
        l.location.x,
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
        l.order
    );
    for child in tree.children(id).unwrap() {
        emit(tree, child);
    }
}

fn main() {
    let base = PathBuf::from(std::env::args_os().nth(1).unwrap());
    for line in io::stdin().lock().lines() {
        let file = line.unwrap();
        let data = std::fs::read_to_string(base.join(&file)).unwrap();
        let test = Document::parse(&data).unwrap();
        let root = test.root_element();
        let find = |tag: &str| root.children().find(|n| n.has_tag_name(tag)).unwrap();
        let viewport = find("viewport");
        let space = Size {
            width: parse_or(viewport.attribute("width"), AvailableSpace::MaxContent),
            height: parse_or(viewport.attribute("height"), AvailableSpace::MaxContent),
        };
        let mut tree = TaffyTree::<TestNodeContext>::new();
        tree.disable_rounding();
        let expected = construct_tree(
            find("input").first_element_child().unwrap(),
            find("expectations").first_element_child().unwrap(),
            &mut tree,
            None,
        );
        tree.compute_layout_with_measure(expected.node_id, space, test_measure_function)
            .unwrap();
        println!("@{}", file);
        emit(&tree, expected.node_id);
    }
}
