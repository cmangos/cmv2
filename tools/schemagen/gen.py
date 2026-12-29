# SPDX-License-Identifier: MIT
"""Generates, from the description of what travels of a character (schema/character/), the rows and the codecs of the link:
src/common/link/include/cm/link/msg/gen/ (see rowgen.py). They are committed: building needs no Python, and a test generates
them again and compares.

Usage: python3 -I tools/schemagen/gen.py [--check]
  --check   writes nothing: compares with the files of the tree, exit 1 and the names of those that differ

To add a table that travels: describe it in schema/character/, run this, list it in CM_LINK_ROW_DOMAINS (msg/RowOps.h), then
create it in the store's database and write it there (src/vault/db).
"""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))

import model    # noqa: E402
import rowgen   # noqa: E402


def main(argv):
    if argv not in ([], ["--check"]):
        print("usage: gen.py [--check]", file=sys.stderr)
        return 2
    try:
        files = rowgen.outputs(model.load())
    except model.DescriptionError as e:
        print(f"schemagen: description refused: {e}", file=sys.stderr)
        return 2
    differ = [p for p, text in sorted(files.items()) if (p.read_text(encoding="utf-8") if p.exists() else None) != text]
    for path in differ:
        if argv:
            print(f"schemagen: {path.relative_to(model.ROOT)} differs from the description (python3 -I "
                  "tools/schemagen/gen.py)", file=sys.stderr)
        else:
            path.write_text(files[path], encoding="utf-8", newline="\n")
    print(f"schemagen: {len(files)} files, {len(differ)} {'differ' if argv else 'written'}")
    return 1 if argv and differ else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
