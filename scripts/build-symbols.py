#!/usr/bin/env python3
"""Builds data/symbols.tsv: symbols by reading (ひだり → ←), from Mozc.

    scripts/build-symbols.py [<outdir>]   (default: data)

Lines are "reading<TAB>symbol<TAB>rank<TAB>description", sorted bytewise by
reading and then by rank, like dictionary.tsv. Readings are Mozc's
hiragana ones; the rank is the order of Mozc's symbol.tsv, with arrows
first (ひだり is ← before ◁). Mozc's license goes to symbols-LICENSE.txt.
"""

import pathlib
import sys
import urllib.request

MOZC_REV = "777d74052f210f307ebab08d7ae052cdba36da19"
BASE = f"https://raw.githubusercontent.com/google/mozc/{MOZC_REV}"


def fetch(path: str) -> bytes:
    print(f"downloading {path}", file=sys.stderr)
    with urllib.request.urlopen(f"{BASE}/{path}") as response:
        return response.read()


def is_hiragana(text: str) -> bool:
    return bool(text) and all("ぁ" <= ch <= "ゟ" or ch == "ー" for ch in text)


def main() -> None:
    out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "data")
    rows = fetch("src/data/symbol/symbol.tsv").decode("utf-8").splitlines()
    entries = {}
    for line_number, line in enumerate(rows[1:]):
        fields = line.split("\t")
        if len(fields) < 4 or not fields[1]:
            continue
        symbol, description = fields[1], fields[3].strip()
        if len(fields) > 4 and fields[4].strip():
            description += " " + fields[4].strip()  # 矢印 左
        rank = line_number + (0 if fields[3].strip() == "矢印" else 10000)
        for reading in fields[2].split(" "):
            if is_hiragana(reading):
                key = (reading, symbol)
                if key not in entries or entries[key][0] > rank:
                    entries[key] = (rank, description)
    lines = sorted(
        (reading.encode(), rank, symbol, description)
        for (reading, symbol), (rank, description) in entries.items()
    )
    out.mkdir(parents=True, exist_ok=True)
    with open(out / "symbols.tsv", "wb") as f:
        for reading, rank, symbol, description in lines:
            f.write(reading + f"\t{symbol}\t{rank}\t{description}\n".encode())
    (out / "symbols-LICENSE.txt").write_bytes(
        b"symbols.tsv is built from Mozc's symbol data, https://github.com/google/mozc "
        + f"(revision {MOZC_REV}).\n\n".encode()
        + fetch("LICENSE")
    )
    print(f"symbols.tsv: {len(lines)} entries", file=sys.stderr)


if __name__ == "__main__":
    main()
