#!/usr/bin/env python3
"""Builds data/translations.tsv: Japanese words and what they are in English.

    build-translations.py <english.txt> <out.tsv> [directory with a.txt ... z.txt]

Turns EJDict-hand (English to Japanese, CC0) around: the short meanings of the
words in english.txt (most frequent first, see download-model.sh) become the
keys. Writes "Japanese<TAB>English<TAB>cost" lines, sorted bytewise by key and
then by cost, at most three a word, as Aster's dictionary lookup expects. The
files of EJDict are downloaded unless there is a directory with them.
"""

import math
import re
import sys
import urllib.request
from pathlib import Path

REVISION = "bea8345bd7c1d094bb60f71972d2ed145c96f29f"
URL = f"https://raw.githubusercontent.com/kujirahand/EJDict/{REVISION}/src/"
WORDS = 3         # kept of a Japanese word
MAX_CHARS = 10    # of a Japanese word
MAX_RANK = 30000  # rarer English words are left out
MAX_COST = 3400   # meanings further down an entry are seldom what is meant

# What is not the meaning itself: labels, examples, what it goes with.
BRACKETS = re.compile(r"《[^《》]*》|\([^()]*\)|（[^（）]*）|〈[^〈〉]*〉|\[[^\[\]]*\]|【[^【】]*】")
JAPANESE = re.compile(r"[ぁ-ゖァ-ヺー一-鿿々〆ヶ]+")
ONLY_KANA = re.compile(r"[ぁ-ゖー]+")
# (…を)食べる, (…の)上に: left over once the brackets are gone.
PARTICLES = "をにがはへのとでも"
# Words of grammar (this: 今日 as in this day), and titles of elsewhere.
LEFT_OUT = set("this that these those is are am was were be been being do does did the an it he "
               "she him her his they them we us you me my of sri pan".split())


def meanings(text: str):
    """(sense, place in it, highlighted, word) of an entry."""
    for sense, part in enumerate(re.split(r"\s+/\s+", text)):
        if re.search(r"《(俗|古|文|詩|まれ|方言|軽べつ|卑|補助)", part):
            sense += 3
        # A label such as 《the Book》 or 《複数形で》: the meaning of another form.
        if re.search(r"《[^》]*(複数形で|the |The |a ~|the~)[^》]*》", part):
            sense += 2
        while BRACKETS.search(part):
            part = BRACKETS.sub("\0", part)
        for place, word in enumerate(re.split(r"[,;，；、・]", part)):
            highlighted = "『" in word
            word = re.sub(r"[『』\0\s]", "", word)
            cut = word.startswith(("…", "・", "~", "〜"))
            word = word.lstrip("…・~〜")
            if cut:
                word = word.lstrip(PARTICLES)
            yield sense, place, highlighted, word
            if "《形》" in text and len(word) > 2 and word.endswith("な"):
                yield sense, place, highlighted, word[:-1]  # 便利な
            if len(word) in (2, 3) and word.endswith("色"):
                yield sense, place + 1, highlighted, word[:-1]  # 青色


def main() -> None:
    ranks = {}
    for rank, word in enumerate(Path(sys.argv[1]).read_text(encoding="utf-8").split()):
        ranks.setdefault(word, rank)
    found: dict[str, dict[str, int]] = {}
    for letter in "abcdefghijklmnopqrstuvwxyz":
        if len(sys.argv) > 3:
            data = (Path(sys.argv[3]) / f"{letter}.txt").read_bytes()
        else:
            with urllib.request.urlopen(f"{URL}{letter}.txt") as response:
                data = response.read()
        for line in data.decode("utf-8").splitlines():
            names, tab, text = line.partition("\t")
            if not tab:
                continue
            for english in (name.strip() for name in names.split(",")):
                rank = ranks.get(english.lower())
                if rank is None or rank >= MAX_RANK or english.lower() in LEFT_OUT or not re.fullmatch(r"[A-Za-z][A-Za-z'-]+", english):
                    continue
                for sense, place, highlighted, word in meanings(text):
                    if not 1 <= len(word) <= MAX_CHARS or not JAPANESE.fullmatch(word):
                        continue
                    if len(word) == 1 and ONLY_KANA.fullmatch(word):
                        continue
                    cost = ((170 if highlighted else 900) * min(sense, 14) + 350 * place + (0 if highlighted else 700)
                            + int(200 * math.log2(1 + rank / 400)))
                    if cost <= MAX_COST:
                        known = found.setdefault(word, {})
                        known[english] = min(cost, known.get(english, cost))
    lines = []
    for word, englishes in found.items():
        for english, cost in sorted(englishes.items(), key=lambda item: (item[1], item[0]))[:WORDS]:
            lines.append((word.encode(), cost, english))
    lines.sort()
    with open(sys.argv[2], "wb") as out:
        for word, cost, english in lines:
            out.write(word + f"\t{english}\t{cost}\n".encode())
    print(f"{len(lines)} lines, {len(found)} Japanese words")


if __name__ == "__main__":
    main()
