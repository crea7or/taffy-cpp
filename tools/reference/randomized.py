"""Generate deterministic mutation oracles with the pinned Rust XML helper."""
import random
import subprocess
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

from refresh import data, flatten, prepare, work


def generate():
    prepare()
    rng = random.Random(170)
    cases = {}
    with tempfile.TemporaryDirectory(dir=work) as folder:
        for group in range(24):
            mode = ("flex", "block", "grid")[group % 3]
            root = ET.Element("div", display=mode, width=f"{rng.randrange(260, 500)}px")
            if mode == "grid":
                root.set("grid-template-columns", "1fr 2fr 1fr")
            if mode != "block":
                root.set("column-gap", f"{rng.randrange(8)}px")
            for _ in range(rng.randrange(3, 8)):
                leaf = ET.SubElement(root, "div", height=f"{rng.randrange(8, 65)}px")
                if mode != "grid":
                    leaf.set("width", f"{rng.randrange(15, 75)}px")
                if mode == "flex":
                    leaf.set("flex-grow", str(rng.randrange(3)))
            for step in range(5):
                if step == 2:
                    root.set("width", f"{rng.randrange(200, 420)}px")
                elif step:
                    rng.choice(root).set("height", f"{rng.randrange(1, 81)}px")
                name = f"{group}-{step}.xml"
                doc = ET.Element("test", name=name)
                ET.SubElement(doc, "viewport")
                ET.SubElement(doc, "input").append(root)
                parent = ET.SubElement(doc, "expectations")
                for i, _ in enumerate(root.iter()):
                    node = ET.SubElement(parent, "node", x="0", y="0", width="0", height="0")
                    if i == 0:
                        parent = node
                ET.ElementTree(doc).write(Path(folder) / name)
                rows = []
                flatten(root, -1, rows)
                cases[name] = rows
        cmd = ["cargo", "run", "--offline", "--locked", "--manifest-path",
               work / "Cargo.toml", "--", folder]
        output = subprocess.run(cmd, input="\n".join(cases) + "\n", check=True,
                                stdout=subprocess.PIPE, text=True).stdout
    lines = iter(output.splitlines())
    result = []
    for name, rows in cases.items():
        if next(lines) != "@" + name:
            raise ValueError(name)
        result.append(f"@ {name} max-content max-content {len(rows)}")
        for row in rows:
            result.append(f"{next(lines)} {row}")
    (data / "mutations.txt").write_text("\n".join(result) + "\n", encoding="utf8", newline="\n")


if __name__ == "__main__":
    generate()
