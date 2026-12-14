#!/usr/bin/env python3
"""Builds the data files bundled with the Windows installer.

    build-data.py <outdir> [--mozc <dir>]

Writes to <outdir>:
  dictionary.tsv       words of the Mozc open-source dictionary (IPAdic based):
                       reading<TAB>word<TAB>cost, sorted bytewise by reading and
                       then by cost; the same file aster-download-model builds
  emoji.tsv            emoji by reading, from Mozc's emoji data (same format)
  dictionary-LICENSE.txt, mozc-LICENSE.txt

The Mozc files are downloaded from a pinned revision unless --mozc names a
directory that already holds them.
"""

import argparse
import pathlib
import sys
import urllib.request

MOZC_REV = "777d74052f210f307ebab08d7ae052cdba36da19"
BASE = f"https://raw.githubusercontent.com/google/mozc/{MOZC_REV}"
FILES = {f"dictionary0{i}.txt": f"src/data/dictionary_oss/dictionary0{i}.txt" for i in range(10)}
FILES["README.txt"] = "src/data/dictionary_oss/README.txt"
FILES["emoji_data.tsv"] = "src/data/emoji/emoji_data.tsv"
FILES["LICENSE"] = "LICENSE"


def fetch(src: pathlib.Path) -> None:
    src.mkdir(parents=True, exist_ok=True)
    for name, path in FILES.items():
        target = src / name
        if not target.exists():
            print(f"downloading {path}", file=sys.stderr)
            with urllib.request.urlopen(f"{BASE}/{path}") as response:
                target.write_bytes(response.read())


def write_sorted(entries, path: pathlib.Path) -> int:
    # Same order as `LC_ALL=C sort -t TAB -k1,1 -k3,3n` (ties broken by the
    # whole line, i.e. by the word), keeping the first (cheapest) entry of
    # each reading/word pair.
    entries.sort(key=lambda e: (e[0], e[2], e[1]))
    seen = set()
    count = 0
    with open(path, "wb") as out:
        for reading, word, cost in entries:
            if (reading, word) in seen:
                continue
            seen.add((reading, word))
            out.write(reading + b"\t" + word + b"\t" + str(cost).encode() + b"\n")
            count += 1
    return count


def build_dictionary(src: pathlib.Path, out: pathlib.Path) -> int:
    entries = []
    for i in range(10):
        with open(src / f"dictionary0{i}.txt", "rb") as f:
            for line in f:
                fields = line.rstrip(b"\n").split(b"\t")
                if len(fields) >= 5:
                    entries.append((fields[0], fields[4], int(fields[3])))
    return write_sorted(entries, out / "dictionary.tsv")


def is_hiragana(text: str) -> bool:
    return bool(text) and all("ぁ" <= ch <= "ゟ" or ch == "ー" for ch in text)


def build_emoji(src: pathlib.Path, out: pathlib.Path) -> int:
    # emoji_data.tsv: code points, emoji, readings (space separated), ...
    entries = []
    with open(src / "emoji_data.tsv", encoding="utf-8") as f:
        for order, line in enumerate(f):
            if line.startswith("#"):
                continue
            fields = line.rstrip("\n").split("\t")
            if len(fields) < 3 or not fields[1]:
                continue
            for reading in fields[2].split(" "):
                if is_hiragana(reading):
                    entries.append((reading.encode(), fields[1].encode(), order))
    return write_sorted(entries, out / "emoji.tsv")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("outdir", type=pathlib.Path)
    parser.add_argument("--mozc", type=pathlib.Path, help="directory with the Mozc files")
    args = parser.parse_args()
    out = args.outdir
    out.mkdir(parents=True, exist_ok=True)
    src = args.mozc or out / "mozc-src"
    fetch(src)
    words = build_dictionary(src, out)
    emoji = build_emoji(src, out)
    (out / "dictionary-LICENSE.txt").write_bytes((src / "README.txt").read_bytes())
    (out / "mozc-LICENSE.txt").write_bytes((src / "LICENSE").read_bytes())
    print(f"dictionary.tsv: {words} entries, emoji.tsv: {emoji} entries", file=sys.stderr)


if __name__ == "__main__":
    main()
