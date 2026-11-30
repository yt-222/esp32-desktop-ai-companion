"""Check that relative links in Markdown files point at existing files.

Usage: python tools/check_links.py [root]
Exits non-zero when a local link target is missing (anchors are ignored).
"""
import os
import re
import sys

LINK = re.compile(r"\[[^\]]*\]\(([^)\s]+)\)")
IMG = re.compile(r"<img[^>]+src=\"([^\"]+)\"")
SKIP_PREFIX = ("http://", "https://", "mailto:", "#")


def check(root):
    broken = []
    total = 0
    for dirpath, _dirs, files in os.walk(root):
        if ".git" in dirpath or "_work" in dirpath:
            continue
        for name in files:
            if not name.endswith(".md"):
                continue
            path = os.path.join(dirpath, name)
            with open(path, encoding="utf-8") as fh:
                text = fh.read()
            for match in list(LINK.finditer(text)) + list(IMG.finditer(text)):
                target = match.group(1).split("#")[0].strip()
                if not target or target.startswith(SKIP_PREFIX):
                    continue
                total += 1
                resolved = os.path.normpath(os.path.join(dirpath, target))
                if not os.path.exists(resolved):
                    broken.append((os.path.relpath(path, root), target))
    return total, broken


if __name__ == "__main__":
    root = sys.argv[1] if len(sys.argv) > 1 else os.getcwd()
    total, broken = check(root)
    for src, target in broken:
        print(f"MISSING {src} -> {target}")
    print(f"check_links: {total} local link(s), {len(broken)} broken")
    sys.exit(1 if broken else 0)
