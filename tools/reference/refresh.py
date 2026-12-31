"""Export the pinned Taffy XML suite for offline C++ replay. Run from the project root."""
import argparse
import collections
import pathlib
import re
import subprocess
import xml.etree.ElementTree as ET

P = pathlib.Path
PIN = "c74da34971bf2dceb597dedb937e7dbbf83a96dc"
up = P("build/upstream").resolve()
work = P("build/reference")
data = P("tests/fixtures")
xml = up / "tests/xml"


def prepare():
    sha = subprocess.check_output(["git", "-C", up, "rev-parse", "HEAD"], text=True).strip()
    if sha != PIN:
        raise ValueError(f"Expected {PIN}, got {sha}")
    (work / "src").mkdir(exist_ok=True, parents=True)
    (work / "Cargo.lock").write_bytes(P(__file__).with_name("Cargo.lock").read_bytes())
    (work / "Cargo.toml").write_text(f"""[package]
name="taffy-reference"
version="0.0.0"
edition="2024"
[features]
default=["flexbox_balance"]
flexbox_balance=[]
[dependencies]
taffy={{path="{up.as_posix()}",features=["parse"]}}
taffy_test_helpers={{path="{up.as_posix()}/tests/common"}}
roxmltree="0.21"
[workspace]
""")
    # Reuse the actual style parser, tree builder and Ahem context from the checkout.
    source = (up / "tests/xml.rs").read_text(encoding="utf8")
    parts = [source[:source.index("#[path")],
             source[source.index("#[derive(Debug)]"):source.index("/// A single token")],
             source[source.index("fn construct_tree"):source.index("fn get_computed_expectations")],
             source[source.index("fn build_expectations"):],
             P(__file__).with_name("export.rs").read_text(encoding="utf8")]
    (work / "src/main.rs").write_text("#![allow(unused,unexpected_cfgs)]\n" + "\n".join(parts),
                                      encoding="utf8")


class Unsupported(Exception):
    pass


def tokens(value):
    depth = 0
    token = ""
    for c in value + " ":
        if c.isspace() and not depth:
            if token:
                yield token
                token = ""
        else:
            depth += (c == "(") - (c == ")")
            token += c


def tracks(value):
    for t in tokens(value):
        if "[" in t or "]" in t:
            raise Unsupported("named grid lines")
        if t.startswith("repeat("):
            repeat, pattern = t[7:-1].split(",", 1)
            if not repeat.isdigit():
                raise Unsupported("auto-repeat")
            yield from list(tracks(pattern)) * int(repeat)
        elif t.startswith("minmax("):
            yield t[7:-1].replace(" ", "").replace(",", "/")
        elif t.startswith("fit-content("):
            yield t
        else:
            yield t


def attrs(node, root_leaf):
    for k, v in node.attrib.items():
        if k == "direction":
            if v != "ltr" and not root_leaf:
                raise Unsupported("RTL")
            continue
        if k in {"float", "clear", "contain", "text-align", "flex-line-count", "grid-lanes-direction", "fit-tolerance"}:
            raise Unsupported(k)
        if k == "display" and v in {"flow-root", "grid-lanes"}:
            raise Unsupported(v)
        if k == "flex-wrap" and "balance" in v:
            raise Unsupported("balance")
        # In a uniform LTR tree self-start/end use the physical start/end.
        # Explicit unsafe alignment is the default overflow policy.
        if v.startswith("unsafe "):
            v = v.removeprefix("unsafe ")
        if v in {"self-start", "self-end"}:
            v = v.removeprefix("self-")
        if k.startswith(("grid-template-", "grid-auto-")) and k != "grid-auto-flow":
            fields = list(tracks(v))
            if k.startswith("grid-auto-") and len(fields) != 1:
                raise Unsupported("cyclic implicit tracks")
            v = ",".join(fields)
        elif k.startswith(("grid-row-", "grid-column-")):
            if not re.fullmatch(r"auto|-?\d+|span \d+", v):
                raise Unsupported("named grid placement")
            v = v.replace("span ", "s")
        elif (k in {"width", "height", "flex-basis"}
              and not (k == "flex-basis" and v == "content")
              and not re.fullmatch(r"auto|min-content|max-content|-?[\d.]+(px|%)", v)):
            raise Unsupported("sizing keyword")
        yield k + "=" + v.replace(" ", "-")
    if not len(node) and node.text:
        yield "text=" + ",".join(str(len(t.encode())) for t in node.text.strip().split("\u200b"))


def flatten(node, parent, rows):
    index = len(rows)
    rows.append(f"{parent} " + " ".join(attrs(node, parent == -1 and not len(node))))
    for child in node:
        flatten(child, index, rows)


def refresh():
    data.mkdir(parents=True, exist_ok=True)
    cases, excluded = {}, []
    for path in sorted(xml.glob("*/*.xml")):
        key = path.relative_to(xml).as_posix()
        try:
            if path.parent.name in {"grid_lanes", "float", "contain"}:
                raise Unsupported(path.parent.name)
            root = ET.parse(path)
            rows = []
            flatten(root.find("input")[0], -1, rows)
            vp = root.find("viewport")
            cases[key] = (vp.get("width", "max-content"), vp.get("height", "max-content"), rows)
        except Unsupported as reason:
            excluded.append(f"{key}\t{reason}")
    if len(cases) + len(excluded) != 7360:
        raise ValueError("incomplete pinned fixture set")
    command = ["cargo", "run", "--offline", "--locked", "--manifest-path", work / "Cargo.toml", "--", xml]
    output = subprocess.run(command, input="\n".join(cases)+"\n", text=True, check=True,
                            stdout=subprocess.PIPE).stdout
    lines = iter(output.splitlines())
    result = []
    for key, (w, h, rows) in cases.items():
        if next(lines) != "@"+key:
            raise ValueError(key)
        result.append(f"@ {key} {w} {h} {len(rows)}")
        for row in rows:
            result.append(f"{next(lines)} {row}".rstrip())
    for filename, values in [("taffy.txt", result), ("excluded.tsv", excluded)]:
        (data / filename).write_text("\n".join(values)+"\n", encoding="utf8", newline="\n")
    print(len(cases), "included,", len(excluded), "excluded")
    print(collections.Counter(row.split("\t")[1] for row in excluded))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--prepare", action="store_true")
    args = parser.parse_args()
    prepare()
    if not args.prepare:
        refresh()
