#!/usr/bin/env python3
"""Builds data/romaji-azik.tsv, the romaji table of AZIK.

    scripts/build-azik.py [<outdir>]   (default: data)

The rules come from https://github.com/toriwasa/azik-roman-table (CC0 1.0) at
a pinned commit. Added are ji, ん for an n that nothing follows, っ for the
consonants whose doubling means nothing else in AZIK, and Aster's symbols.
"""

import pathlib
import sys
import urllib.request

COMMIT = "81262e05c52312df71d8f6a80ff0e3ac9608c68a"
URL = f"https://raw.githubusercontent.com/toriwasa/azik-roman-table/{COMMIT}/azik_romantable.txt"
ADDED = {"ji": "じ", "n": "ん", "!": "！", "?": "？", "/": "・"}


def main() -> None:
    outdir = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "data")
    with urllib.request.urlopen(URL) as response:
        source = response.read().decode("utf-8-sig")
    rules: dict[str, tuple[str, str]] = {}
    for line in source.splitlines():
        fields = line.rstrip().split("\t")
        if len(fields) < 2 or not fields[0]:
            continue
        keys, kana = fields[0], fields[1].replace("ヴ", "ゔ")
        if rules.setdefault(keys, (kana, "")) != (kana, ""):
            sys.exit(f"{keys} has two meanings")
    for keys, kana in ADDED.items():
        rules.setdefault(keys, (kana, ""))
    for consonant in "bcdfghjkmprstvwxyz":
        rules.setdefault(consonant * 2, ("っ", consonant))
    with open(outdir / "romaji-azik.tsv", "w", encoding="utf-8", newline="\n") as out:
        for keys, (kana, rest) in rules.items():
            out.write(f"{keys}\t{kana}" + (f"\t{rest}" if rest else "") + "\n")
    print(f"{len(rules)} rules", file=sys.stderr)


if __name__ == "__main__":
    main()
