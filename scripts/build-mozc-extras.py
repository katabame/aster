#!/usr/bin/env python3
"""Builds data/mozc-extras.tsv from Mozc's data: what is offered besides the
conversion itself.

    scripts/build-mozc-extras.py [<outdir>]   (default: data)

Lines are "key<TAB>text<TAB>rank<TAB>kind<TAB>comment", sorted bytewise by key
and then by rank, like dictionary.tsv. Kinds:

  correction  a word often read wrong: key is the wrong reading, comment the
              right one (ふいんき → 雰囲気, ふんいき)
  symbol      symbols by reading, plain arrows first (ひだり → ←, 矢印 左)
  emoticon    emoticons by reading (にこにこ → (^^))
  kanji       single kanji by reading (あい → 藍), in Mozc's order
  variant     key is a kanji, text its variant, comment the kind of variant
              (会 → 會, 旧字体)
  emoji       emoji by reading, in Mozc's order (ねこ → 🐈), comment the name
              Mozc gives some (犬の足跡)

Mozc's license goes to mozc-extras-LICENSE.txt.
"""

import pathlib
import sys
import urllib.request

MOZC_REV = "777d74052f210f307ebab08d7ae052cdba36da19"
BASE = f"https://raw.githubusercontent.com/google/mozc/{MOZC_REV}"


def fetch(path: str) -> str:
    print(f"downloading {path}", file=sys.stderr)
    with urllib.request.urlopen(f"{BASE}/{path}") as response:
        return response.read().decode("utf-8")


def is_hiragana(text: str) -> bool:
    return bool(text) and all("ぁ" <= ch <= "ゟ" or ch == "ー" for ch in text)


def rows(text: str):
    for line in text.splitlines():
        if line and not line.startswith("#"):
            yield line.split("\t")


def main() -> None:
    out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "data")
    entries = {}  # (key, text, kind) -> (rank, comment)

    def add(key, text, rank, kind, comment=""):
        if not key or not text:
            return
        k = (key, text, kind)
        if k not in entries or entries[k][0] > rank:
            entries[k] = (rank, comment)

    for i, f in enumerate(rows(fetch("src/data/dictionary_oss/reading_correction.tsv"))):
        if len(f) >= 3 and is_hiragana(f[1]):
            add(f[1], f[0], i, "correction", f[2])

    symbols = list(rows(fetch("src/data/symbol/symbol.tsv")))[1:]  # after the header
    for i, f in enumerate(symbols):
        if len(f) < 4:
            continue
        description = f[3].strip()
        if len(f) > 4 and f[4].strip():
            description += " " + f[4].strip()  # 矢印 左
        rank = 10000 + i + (0 if f[3].strip() == "矢印" else 10000)
        for reading in f[2].split(" "):
            if is_hiragana(reading):
                add(reading, f[1], rank, "symbol", description)

    for i, f in enumerate(rows(fetch("src/data/emoticon/emoticon.tsv"))):
        if len(f) >= 2 and f[0]:
            for reading in f[1].split(" "):
                if is_hiragana(reading):
                    add(reading, f[0], 30000 + i, "emoticon", "顔文字")

    for f in rows(fetch("src/data/single_kanji/single_kanji.tsv")):
        if len(f) >= 2 and is_hiragana(f[0]):
            for i, kanji in enumerate(f[1]):
                add(f[0], kanji, 100000 + i, "kanji", "単漢字")

    # code points, emoji, readings, name, ...
    for i, f in enumerate(rows(fetch("src/data/emoji/emoji_data.tsv"))):
        if len(f) >= 3 and f[1]:
            name = f[3].strip() if len(f) > 3 else ""
            for reading in f[2].split(" "):
                if is_hiragana(reading):
                    add(reading, f[1], 200000 + i, "emoji", name)

    kind = ""
    for i, line in enumerate(fetch("src/data/single_kanji/variant_rule.txt").splitlines()):
        if not line or line.startswith("#"):
            continue
        f = line.split("\t")
        if len(f) == 1:
            kind = f[0].strip()  # 旧字体, 異体字, ...
        elif kind and f[0] and f[1]:
            add(f[1], f[0], i, "variant", kind)  # original → variant

    lines = sorted(
        (key.encode(), rank, text, kind, comment)
        for (key, text, kind), (rank, comment) in entries.items()
    )
    out.mkdir(parents=True, exist_ok=True)
    with open(out / "mozc-extras.tsv", "wb") as f:
        for key, rank, text, kind, comment in lines:
            f.write(key + f"\t{text}\t{rank}\t{kind}\t{comment}\n".encode())
    (out / "mozc-extras-LICENSE.txt").write_text(
        "mozc-extras.tsv is built from Mozc's data (reading corrections, symbols,\n"
        "emoticons, single kanji, kanji variants and emoji), https://github.com/google/mozc\n"
        f"(revision {MOZC_REV}).\n\n" + fetch("LICENSE"),
        encoding="utf-8",
        newline="\n",
    )
    counts = {}
    for _, _, _, kind, _ in lines:
        counts[kind] = counts.get(kind, 0) + 1
    print(f"mozc-extras.tsv: {len(lines)} entries {counts}", file=sys.stderr)


if __name__ == "__main__":
    main()
