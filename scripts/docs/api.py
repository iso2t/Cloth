# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""Compare reference pages with declarations and command-line help."""

import argparse
from dataclasses import dataclass, field
import json
from pathlib import Path
import re
import subprocess


ROOT = Path(__file__).resolve().parents[2]
COMPONENTS = ROOT / "Compiler/Stdlib/StandardLibrary/src/std"
PAGES = ROOT / "Documentation/stdlib"


@dataclass
class Node:
    kind: str
    name: str
    line: int
    children: list = field(default_factory=list)

    def public(self):
        return any(node.kind == "Modifier" and node.name == "pub" for node in self.children)


def parse(compiler, path):
    """Read the compiler's indented -P output, including nested public blocks."""
    output = subprocess.check_output([compiler, "-P", "--src", path], text=True, encoding="utf-8")
    stack = []
    for row in output.splitlines():
        match = re.fullmatch(r"( *)(\w+)(?:: (.*))? \[(\d+):\d+-\d+:\d+\]", row)
        if not match:
            # Literal values can include line breaks. They cannot contain declarations.
            continue
        indent, kind, name, line = match.groups()
        node = Node(kind, name, int(line))
        while stack and stack[-1][0] >= len(indent):
            stack.pop()
        if stack:
            stack[-1][1].children.append(node)
        stack.append((len(indent), node))
    if not stack or stack[0][1].kind != "SourceUnit":
        raise ValueError(f"{path}: expected a source tree from cloth -P")
    return stack[0][1]


def exports(parent, prefix=""):
    for node in parent.children:
        # Re-exported declarations are checked in their defining file.
        if node.kind == "ImportDeclaration":
            continue
        if node.kind in ("NamespaceDeclaration", "PublicBlock"):
            yield from exports(node, prefix)
        elif parent.kind == "PublicBlock" or node.public():
            yield node, prefix + node.name
            yield from exports(node, prefix + node.name + ".")


def vocabulary(compiler):
    """Compare the two lookup pages with the compiler's actual spellings."""
    path = ROOT / "Compiler/Frontend/src/token/token.co"
    directory = ROOT / "Documentation/language"
    indexes = {"Keyword": "lexical/Keywords.rst", "Operator": "Symbols.rst"}
    missing = []
    count = 0
    for enum in parse(compiler, path).children:
        if enum.kind != "EnumDeclaration" or enum.name not in indexes:
            continue
        page = directory / indexes.pop(enum.name)
        text = page.read_text(encoding="utf-8")
        for case, _ in exports(enum):
            if case.kind != "EnumCase" or case.name in {"KError", "OError"}:
                continue
            spelling = json.loads(case.children[0].name)
            # A backtick is a delimiter in reStructuredText.
            expected = "U+0060" if case.name == "OBacktick" else f"``{spelling}``"
            if expected not in text:
                missing.append(f"{path.relative_to(ROOT)}:{case.line}: "
                               f"document {spelling!r} in {page.relative_to(ROOT)}")
            count += 1
    if indexes:
        missing.append(f"Missing token declarations: {', '.join(indexes)}")
    if missing:
        raise SystemExit("\n".join(missing))
    print(f"Checked {count} keyword and operator spellings.")


def options(tool, manual):
    """Check whole option names so --output cannot stand in for -o."""
    help_text = subprocess.check_output([tool, "--help"], text=True)
    directory = ROOT / "Documentation" / manual
    reference = "\n".join(path.read_text(encoding="utf-8") for path in directory.rglob("*.rst"))
    option = re.compile(r"(?<![\w-])--?[a-zA-Z][\w-]*")
    advertised = set(option.findall(help_text))
    missing = advertised - set(option.findall(reference))
    if not advertised:
        raise SystemExit(f"{tool} --help: no options found")
    if missing:
        raise SystemExit(f"Documentation/{manual}: missing options {', '.join(sorted(missing))}")
    print(f"Checked {len(advertised)} options in {tool.name} --help.")


def topic(component, qualified):
    """Find the subject page for components with several API chapters."""
    owner = qualified.partition(".")[0]
    if component == "console":
        return "Input" if owner == "input" else "Output"
    if component == "collections":
        if owner in {"Queue", "Stack", "Deque"}:
            return "Queues"
        return {"MapEntry": "Map", "emptySnapshot": "Snapshot"}.get(owner, owner)
    return "index"


def check(compiler):
    """Check name coverage. Overload semantics still need examples and review."""
    count = 0
    errors = []
    for path in sorted(COMPONENTS.rglob("*.co")):
        component = path.relative_to(COMPONENTS).with_suffix("").parts[0]
        directory = PAGES / component
        if not (directory / "index.rst").is_file():
            errors.append(f"{path.relative_to(ROOT)}: missing {directory.relative_to(ROOT)}/index.rst")
            continue
        pages = {p.stem: p.read_text(encoding="utf-8") for p in directory.glob("*.rst")}
        pointers = set(path.read_text(encoding="utf-8").splitlines())
        for page in directory.glob("*.rst"):
            pointer = f"// See {page.relative_to(ROOT).as_posix()}"
            if pointer not in pointers:
                errors.append(f"{path.relative_to(ROOT)}: missing {pointer}")
        for node, qualified in exports(parse(compiler, path)):
            count += 1
            name = node.name
            page = topic(component, qualified)
            text = pages.get(page, "")
            if node.kind == "OperatorDeclaration" and name in ("[]", "[]="):
                # Indexing examples show a subscript between the brackets.
                found = re.search(r"\w+\[\w+\]" + (" =" if name == "[]=" else ""), text)
            else:
                prefix = r"(?<!\w)" if name[0].isalnum() else ""
                found = re.search(prefix + re.escape(name) + r"(?!\w)", text)
            if not found:
                errors.append(f"{path.relative_to(ROOT)}:{node.line}: "
                              f"document {qualified} in {directory.relative_to(ROOT)}/{page}.rst")
    if not count:
        errors.append("No public library declarations found in the compiler's parse tree.")
    if errors:
        raise SystemExit("\n".join(errors))
    print(f"Checked the names of {count} public standard library declarations.")


def ownership(compiler, source):
    """Render checked public obligations and unconditional result relationships."""
    listing = subprocess.check_output(
        [compiler, "--print-ownership", "--kind", "library", "--src", source],
        text=True, encoding="utf-8",
    )
    sections = []
    heading = None
    for line in listing.splitlines():
        if not line.startswith("  "):
            heading = None
            if line.startswith("public ") and not line.startswith("public specialization "):
                heading = line.removeprefix("public ")
            continue
        if heading is None:
            continue
        fact = line.strip()
        if not (fact.startswith("requires owner ") or
                re.match(r"result [0-9]+ (fresh owner |same instance as |field |element |"
                         r"owner (?:removed|taken) from |absent$)", fact)):
            continue
        if heading:
            sections.append(f"``{heading}``\n")
            heading = ""
        sections.append(f"* ``{fact}``")
    return "\n".join(sections).replace("\n``", "\n\n``")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Generate public ownership notes as reStructuredText.")
    parser.add_argument("source", type=Path)
    parser.add_argument("--compiler", type=Path, default=ROOT / "build/cloth")
    args = parser.parse_args()
    notes = ownership(args.compiler, args.source)
    if notes:
        print(notes)
