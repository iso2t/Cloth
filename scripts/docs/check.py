# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""Check the RST manuals, repository links and source-to-manual pointers."""

from collections import defaultdict
from io import StringIO
from pathlib import Path
import re
import subprocess
import sys
from urllib.parse import unquote, urlsplit

from docutils import nodes
from docutils.core import publish_doctree


ROOT = Path(__file__).resolve().parents[2]
MANUAL = ROOT / "Documentation"
SOURCES = tuple(ROOT / "Compiler" / path / "src" for path in
                ("Frontend", "Backend", "Diagnostics", "Support", "Stdlib/StandardLibrary"))


def repository_files():
    listing = subprocess.check_output(
        ["git", "ls-files", "-z", "--cached", "--others", "--exclude-standard"], cwd=ROOT
    )
    return {ROOT / name.decode() for name in listing.split(b"\0") if name}


def read_page(path, errors):
    warnings = StringIO()
    tree = publish_doctree(
        path.read_text(encoding="utf-8"),
        source_path=str(path.relative_to(ROOT)),
        settings_overrides={
            "file_insertion_enabled": False,
            "raw_enabled": False,
            # Keep the source literal intact without requiring the website highlighter.
            "syntax_highlight": "none",
            "doctitle_xform": False,
            "warning_stream": warnings,
        },
    )
    if warnings.getvalue():
        errors.append(warnings.getvalue().strip())
    return tree


def reachable(start, links):
    pending = [start]
    visited = set()
    while pending:
        path = pending.pop()
        if path not in visited:
            visited.add(path)
            pending.extend(links[path] - visited)
    return visited


def has_anchor(page, fragment):
    # A named hyperlink can take a slug before the heading does. Its invisible
    # target is in the parser's ID table but has no anchor in rendered HTML.
    node = page.ids.get(unquote(fragment))
    return node is not None and not isinstance(node, nodes.target)


def has_explanation(page):
    """Headings, bare links and navigation labels don't explain a topic."""
    for paragraph in page.findall(nodes.paragraph):
        text = " ".join(child.astext() for child in paragraph
                        if not isinstance(child, nodes.reference))
        words = re.findall(r"\w+", text.lower())
        if set(words) - {"and", "or", "see", "also", "next", "previous"}:
            return True
    return False


def check():
    errors = []
    files = repository_files()
    # Compare tracked spellings even on case-insensitive filesystems.
    names = {str(path) for path in files}
    names.update(str(parent) for path in files for parent in path.parents if parent.is_relative_to(ROOT))
    pages = {path: read_page(path, errors) for path in sorted(files)
             if path.suffix == ".rst" and path.is_file()}
    links = defaultdict(set)
    for path, tree in pages.items():
        if path.is_relative_to(MANUAL) and not has_explanation(tree):
            errors.append(f"{path.relative_to(ROOT)}: explain the topic here or link directly "
                          "to its page. Put redirects in the website.")
        for reference in (nodes.reference, nodes.image):
            for node in tree.findall(reference):
                href = node.get("refuri") or node.get("uri")
                if not href:
                    continue
                url = urlsplit(href)
                if url.scheme or url.netloc:
                    continue
                target = (path.parent / unquote(url.path)).resolve() if url.path else path
                location = f"{path.relative_to(ROOT)}:{node.line or node.parent.line or 1}"
                if str(target) not in names or not target.exists():
                    errors.append(f"{location}: missing target {href}")
                elif target in pages:
                    links[path].add(target)
                    if url.fragment and not has_anchor(pages[target], url.fragment):
                        errors.append(f"{location}: missing section {href}")

    root = MANUAL / "index.rst"
    readers = reachable(root, links)
    for entry in (ROOT / "README.rst", MANUAL / "Welcome.rst"):
        if root not in links[entry]:
            errors.append(f"{entry.relative_to(ROOT)}: missing link to Documentation/index.rst")
    for path in sorted(pages):
        if not path.is_relative_to(MANUAL) or path in (root, MANUAL / "Welcome.rst"):
            continue
        index = path.parent / "index.rst"
        if path == index:
            index = path.parent.parent / "index.rst"
        if path not in readers:
            errors.append(f"{path.relative_to(ROOT)}: unreachable from the contents page")
        if index not in pages:
            errors.append(f"{path.relative_to(ROOT)}: missing {index.relative_to(ROOT)}")
        elif path not in links[index]:
            errors.append(f"{index.relative_to(ROOT)}: missing link to {path.relative_to(ROOT)}")
        if index not in links[path]:
            errors.append(f"{path.relative_to(ROOT)}: missing link to parent index")

    pointers = 0
    destinations = {p.relative_to(ROOT).as_posix(): tree for p, tree in pages.items()}
    for path in sorted(files):
        if not path.is_file() or (path.suffix not in (".co", ".clib", ".c", ".h", ".rs", ".py")
                                  and path.name != "Makefile"):
            continue
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        if path.suffix == ".co" and any(path.is_relative_to(folder) for folder in SOURCES):
            if len(lines) < 3 or not re.fullmatch(r"// See Documentation/\S+\.rst(?:#\S+)?", lines[2]):
                errors.append(f"{path.relative_to(ROOT)}:3: missing manual pointer after the license")
        for i, line in enumerate(lines, 1):
            match = re.match(r"\s*(?://|#) See (.+?\.rst)(?:#(\S+))?(?:\s|$)", line)
            if match:
                pointers += 1
                name, fragment = match.groups()
                if name not in destinations:
                    errors.append(f"{path.relative_to(ROOT)}:{i}: stale manual pointer {name}")
                elif fragment and not has_anchor(destinations[name], fragment):
                    errors.append(f"{path.relative_to(ROOT)}:{i}: missing section {name}#{fragment}")

    for error in errors:
        print(error, file=sys.stderr)
    print(f"Checked {len(pages)} pages and {pointers} source pointers. {len(errors)} issues.")
    return bool(errors)


if __name__ == "__main__":
    sys.exit(check())
