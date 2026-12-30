# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Rank Cloth files and routines and flag private imports for manual review."""

import argparse
from pathlib import Path
import re
import subprocess
import sys
from typing import NamedTuple


class Node(NamedTuple):
    indent: int
    kind: str
    value: str
    start: int
    end: int


DEFAULT_COMPILER = "build/cloth.exe" if sys.platform == "win32" else "build/cloth"
# Match the span at the end of each row printed by util/ast_printer.co.
ROW = re.compile(r"^( *)(\w+)(?:: (.*))? \[(\d+):\d+-(\d+):\d+\]$", re.MULTILINE)
ROUTINES = {"FunctionDeclaration", "MethodDeclaration", "ConstructorDeclaration",
            "DestructorDeclaration", "OperatorDeclaration"}
TYPES = {"TypeReference", "ReturnType", "TypeArgument", "TypeExpression", "ParentType",
         "TypeBound", "DefaultType", "StateOwner"}


def parse(compiler, path):
    result = subprocess.run([compiler, "-P", "--src", path], stdout=subprocess.PIPE, encoding="utf-8")
    if result.returncode or not result.stdout.startswith("SourceUnit ["):
        raise ValueError(f"Could not parse {path} with {compiler} -P")
    return [Node(len(indent), kind, value, int(start), int(end))
            for indent, kind, value, start, end in ROW.findall(result.stdout)]


def references(nodes):
    used = set()
    for i, node in enumerate(nodes):
        if node.kind in {"NameExpression", "CallExpression", "NamespaceOpening"}:
            used.add(node.value)
        elif node.kind in TYPES:
            used.update(re.findall(r"\w+(?:::\w+)*", node.value))
        elif node.kind in {"ScopedCallExpression", "ProviderExpression"}:
            if i + 1 < len(nodes) and nodes[i + 1].kind == "NameExpression":
                used.add(f"{nodes[i + 1].value}::{node.value}")
    return used


def private_directives(nodes, kind):
    # A public group can publish all of its children. Only inspect standalone directives.
    for i, header in enumerate(nodes):
        if header.indent != 2 or header.kind != kind:
            continue
        end = i + 1
        while end < len(nodes) and nodes[end].indent > header.indent:
            end += 1
        children = nodes[i + 1:end]
        if not any(item.kind == "Modifier" for item in children):
            yield header, children


def selections(children):
    for index, item in enumerate(children):
        if item.kind != "ImportSelection" or item.value == "*":
            continue
        name = item.value
        if index + 1 < len(children) and children[index + 1].kind == "ImportAlias":
            name = children[index + 1].value
        yield item, name


def candidates(nodes):
    used = references(nodes)
    opened = set()
    # Openings can precede imports and rename an already aliased selection.
    for header, children in private_directives(nodes, "NamespaceOpening"):
        if not children or children[0].value == "*":
            opened.add(header.value)
        for item, local in selections(children):
            if local in used:
                used.add(f"{header.value}::{item.value}")

    for header, children in private_directives(nodes, "ImportDeclaration"):
        qualifier = header.value.rpartition("::")[0]
        if children and children[0].kind == "ImportAlias":
            qualifier = children[0].value
        if not children and qualifier == "std":
            if not any(name == "std" or name.startswith("std::") for name in used):
                yield header.start, header.value

        for item, name in selections(children):
            qualified = f"{qualifier}::{name}" if qualifier else name
            if qualified not in used and not (qualifier in opened and name in used):
                yield item.start, qualified


def sources(paths):
    files = set()
    for path in paths:
        if path.is_file() and path.suffix in {".co", ".clib"}:
            files.add(path)
        elif path.is_dir():
            files.update(f for f in path.rglob("*") if f.suffix in {".co", ".clib"} and f.is_file())
        else:
            raise ValueError(f"Expected a Cloth source file or directory, got {path}")
    if not files:
        raise ValueError("No Cloth sources found")
    return sorted(files)


def review(compiler, paths):
    files, routines = [], []
    count = 0
    for path in sources(paths):
        nodes = parse(compiler, path)
        files.append((len(path.read_bytes().splitlines()), str(path)))
        for node in nodes:
            if node.kind in ROUTINES:
                routines.append((node.end - node.start + 1, f"{path}:{node.start} {node.value}"))
        for line, name in candidates(nodes):
            print(f"{path}:{line}  Possibly unused import  {name}")
            count += 1

    print(f"Files reviewed  {len(files)}    Routines  {len(routines)}    Import candidates  {count}")
    for title, entries in [("Largest files", files), ("Longest routines", routines)]:
        if not entries:
            continue
        print(title)
        for size, label in sorted(entries, reverse=True)[:5]:
            print(f"  {size:5} lines  {label}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+", type=Path, help="Cloth files or source directories")
    parser.add_argument("--compiler", default=DEFAULT_COMPILER)
    args = parser.parse_args()
    try:
        review(args.compiler, args.paths)
    except (OSError, ValueError) as error:
        sys.exit(str(error))
