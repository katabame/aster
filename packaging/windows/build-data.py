#!/usr/bin/env python3
"""Builds the data files bundled with the Windows installer.

    build-data.py <outdir> [--mozc <dir>] [--cache <dir>]

Writes to <outdir>:
  dictionary.tsv       words of the Mozc open-source dictionary (IPAdic based)
                       and the words Mozc adds by hand:
                       reading<TAB>word<TAB>cost<TAB>left id<TAB>right id,
                       sorted bytewise by reading and then by cost; the same
                       file aster-download-model builds
  mozc-connection.txt  Mozc's connection costs and parts of speech (verbatim)
  mozc-pos.txt
  english.txt          frequent English words for completion, most frequent
                       first; the same file aster-download-model builds
  meanings.tsv         meanings in Japanese: word<TAB>meaning<TAB>sense number,
                       sorted like dictionary.tsv; English words (lower case)
                       from EJDict-hand, Japanese words from Japanese WordNet;
                       the same file aster-download-model builds
  names.tsv            names of people, works, places and so on, from the
                       titles of the Japanese Wikipedia: reading<TAB>name,
                       sorted bytewise; the same file aster-download-model
                       builds
  dictionary-LICENSE.txt, mozc-LICENSE.txt, english-LICENSE.txt,
  ejdict-LICENSE.txt, wordnet-LICENSE.txt, names-LICENSE.txt

The source files are downloaded from pinned revisions unless --mozc names a
directory that already holds them. --cache names one to keep the downloads in for the
next time, by their addresses: another revision of a file has another address.
"""

import argparse
import gzip
import hashlib
import http.client
import pathlib
import re
import sys
import time
import urllib.request

MOZC_REV = "777d74052f210f307ebab08d7ae052cdba36da19"
BASE = f"https://raw.githubusercontent.com/google/mozc/{MOZC_REV}"
FILES = {f"dictionary0{i}.txt": f"src/data/dictionary_oss/dictionary0{i}.txt" for i in range(10)}
FILES["README.txt"] = "src/data/dictionary_oss/README.txt"
FILES["connection.txt"] = "src/data/dictionary_oss/connection_single_column.txt"
FILES["id.def"] = "src/data/dictionary_oss/id.def"
FILES["manual-words.tsv"] = "src/data/dictionary_manual/words.tsv"
FILES["manual-places.tsv"] = "src/data/dictionary_manual/places.tsv"
# Cost of the manually added words (Mozc's own costs are about 5000-9000).
MANUAL_COST = 7000
# Parts of speech of the manually added words, by their POS names.
MANUAL_POS = {
    "固有名詞": "名詞,固有名詞,一般,*,*,*,*",
    "名詞サ変": "名詞,サ変接続,*,*,*,*,*",
    "名詞形動": "名詞,形容動詞語幹,*,*,*,*,*",
    "人名": "名詞,固有名詞,人名,一般,*,*,*",
    "姓": "名詞,固有名詞,人名,姓,*,*,*",
    "名": "名詞,固有名詞,人名,名,*,*,*",
    "組織": "名詞,固有名詞,組織,*,*,*,*",
    "地名": "名詞,固有名詞,地域,一般,*,*,*",
    "副詞": "副詞,一般,*,*,*,*,*",
}
MANUAL_POS_DEFAULT = "名詞,一般,*,*,*,*,*"
FILES["LICENSE"] = "LICENSE"

WORDFREQ_REV = "798ea9062d6e5aed1fa87deeeda1cd99d5b37903"
WORDFREQ = f"https://raw.githubusercontent.com/IlyaSemenov/wikipedia-word-frequency/{WORDFREQ_REV}"
WORDFREQ_FILES = {"enwiki.txt": "results/enwiki-2023-04-13.txt", "wordfreq-LICENSE": "LICENSE"}

EJDICT_REV = "bea8345bd7c1d094bb60f71972d2ed145c96f29f"
EJDICT = f"https://raw.githubusercontent.com/kujirahand/EJDict/{EJDICT_REV}"
EJDICT_LETTERS = "abcdefghijklmnopqrstuvwxyz"
EJDICT_FILES = {f"ejdict-{c}.txt": f"src/{c}.txt" for c in EJDICT_LETTERS}
EJDICT_FILES["ejdict-LICENSE"] = "LICENSE"

WORDNET_REV = "2b83ca74e2d4c38599056e147741a8dfbe7804fc"
WORDNET = "https://github.com/bond-lab/wnja"
WORDNET_FILES = {
    "wnjpn-ok.tab.gz": "releases/download/v1.1/wnjpn-ok.tab.gz",
    "wnjpn-def.tab.gz": "releases/download/v1.1/wnjpn-def.tab.gz",
    "wordnet-license.txt": f"raw/{WORDNET_REV}/docs/license.txt", # (LICENSE is a link to it)
}

NAMES_REV = "v2026.12.21.215743"
NAMES_SHA256 = "f1c7c776748d97fdc70a02f643f37cf511c9b8797fb1f5a29e8612726727146c"
NAMES = "https://github.com/tokuhirom/jawiki-kana-kanji-dict"
NAMES_FILES = {"names-skk.txt": f"releases/download/{NAMES_REV}/SKK-JISYO.jawiki"}

# Senses kept per word.
MEANING_SENSES = 2


def download(url: str) -> bytes:
    # A server that is busy is asked again a little later.
    for wait in (5, 20, 60, 120, 0):
        try:
            with urllib.request.urlopen(url, timeout=60) as response:
                return response.read()
        except (OSError, http.client.HTTPException) as error:
            code = getattr(error, "code", 0) # (of HTTP; 0: there was no answer)
            if not wait or (code and code != 429 and code < 500):
                raise
            print(f"{url}: {error}; again in {wait} seconds", file=sys.stderr)
            time.sleep(wait)
    raise AssertionError


def fetch(src: pathlib.Path, cache: pathlib.Path | None) -> None:
    src.mkdir(parents=True, exist_ok=True)
    used = set()
    sources = ((BASE, FILES), (WORDFREQ, WORDFREQ_FILES), (EJDICT, EJDICT_FILES),
               (WORDNET, WORDNET_FILES), (NAMES, NAMES_FILES))
    for base, files in sources:
        for name, path in files.items():
            target = src / name
            url = f"{base}/{path}"
            kept = cache and cache / hashlib.sha256(url.encode()).hexdigest()
            used.add(kept)
            if target.exists():
                continue
            if kept and kept.exists():
                data = kept.read_bytes()
            else:
                print(f"downloading {path}", file=sys.stderr)
                data = download(url)
                if kept:
                    cache.mkdir(parents=True, exist_ok=True)
                    part = kept.with_suffix(".part")
                    part.write_bytes(data)
                    part.replace(kept)
            target.write_bytes(data)
    if cache and cache.exists(): # (what this version does not use is of an older one)
        for old in [file for file in cache.iterdir() if file not in used]:
            old.unlink()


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
    """reading<TAB>word<TAB>cost<TAB>left id<TAB>right id, sorted like
    `LC_ALL=C sort -t TAB -k1,1 -k3,3n` (ties broken by the whole line),
    keeping the cheapest entry of each word and part of speech."""
    pos_ids = {}
    with open(src / "id.def", "rb") as f:
        for line in f:
            number, _, name = line.rstrip(b"\n").partition(b" ")
            pos_ids[name] = number
    entries = []
    for i in range(10):
        with open(src / f"dictionary0{i}.txt", "rb") as f:
            for line in f:
                fields = line.rstrip(b"\n").split(b"\t")
                if len(fields) >= 5:
                    entries.append((fields[0], fields[4], int(fields[3]), fields[1], fields[2]))
    # Words Mozc adds to its dictionary by hand ("reading<TAB>word<TAB>POS").
    for name in ("manual-words.tsv", "manual-places.tsv"):
        with open(src / name, "rb") as f:
            for line in f:
                fields = line.rstrip(b"\n").split(b"\t")
                if len(fields) >= 2 and not line.startswith(b"#") and fields[0] and fields[1]:
                    pos = MANUAL_POS.get(fields[2].decode() if len(fields) > 2 else "",
                                         MANUAL_POS_DEFAULT)
                    pos_id = pos_ids[pos.encode()]
                    entries.append((fields[0], fields[1], MANUAL_COST, pos_id, pos_id))
    lines = []
    for reading, word, cost, lid, rid in entries:
        line = b"\t".join((reading, word, str(cost).encode(), lid, rid))
        lines.append((reading, cost, line, (reading, word, lid, rid)))
    lines.sort(key=lambda e: (e[0], e[1], e[2]))
    seen = set()
    count = 0
    with open(out / "dictionary.tsv", "wb") as f:
        for _, _, line, key in lines:
            if key in seen:
                continue
            seen.add(key)
            f.write(line + b"\n")
            count += 1
    (out / "mozc-connection.txt").write_bytes((src / "connection.txt").read_bytes())
    (out / "mozc-pos.txt").write_bytes((src / "id.def").read_bytes())
    return count


ENGLISH_WORD = re.compile(
    r"[a-z]{3,}|[a-z]+(n't|'re|'ve|'ll|'d|'m)|(it|that|he|she|let|what|there|here|who|where)'s"
)
ENGLISH_WORDS = 50000


def build_english(src: pathlib.Path, out: pathlib.Path) -> int:
    # Plain words of three letters or more and contractions (don't, I'm),
    # without possessives (band's), most frequent first.
    words = []
    with open(src / "enwiki.txt", "rb") as f:
        for line in f:
            fields = line.split()
            if fields and ENGLISH_WORD.fullmatch(fields[0].decode("utf-8", "replace")):
                words.append(fields[0])
                if len(words) == ENGLISH_WORDS:
                    break
    (out / "english.txt").write_bytes(b"".join(w + b"\n" for w in words))
    notice = (
        "english.txt lists the most frequent words of English Wikipedia (April 2023),\n"
        "from wikipedia-word-frequency by Ilya Semenov,\n"
        f"https://github.com/IlyaSemenov/wikipedia-word-frequency (revision {WORDFREQ_REV}),\n"
        "under the following license.\n\n"
    )
    (out / "english-LICENSE.txt").write_bytes(
        notice.encode() + (src / "wordfreq-LICENSE").read_bytes()
    )
    return len(words)


def build_meanings(src: pathlib.Path, out: pathlib.Path) -> int:
    entries = []
    # EJDict-hand: "headword[,variant...]<TAB>sense / sense / ...". Emphasis
    # marks 『』 are dropped; headwords are matched in lower case.
    for c in EJDICT_LETTERS:
        with open(src / f"ejdict-{c}.txt", "rb") as f:
            for line in f:
                fields = line.rstrip(b"\r\n").split(b"\t")
                if len(fields) != 2:
                    continue
                senses = fields[1].replace("『".encode(), b"").replace("』".encode(), b"")
                senses = [s.strip() for s in senses.split(b" / ") if s.strip()]
                for word in fields[0].split(b","):
                    word = word.strip().lower()
                    if word:
                        for i, sense in enumerate(senses[:MEANING_SENSES]):
                            entries.append((word, sense, i))
    # Japanese WordNet: the first sentence of the Japanese definition of each
    # synset of the word, in the order the word's synsets are listed.
    # (download-model.sh builds the same file with awk: keep them in step.)
    definitions = {}
    with gzip.open(src / "wnjpn-def.tab.gz", "rb") as f:
        for line in f:
            fields = line.rstrip(b"\r\n").split(b"\t")
            if len(fields) == 4 and fields[1] == b"0" and fields[3].strip():
                definitions[fields[0]] = fields[3].strip()
    senses = {}
    with gzip.open(src / "wnjpn-ok.tab.gz", "rb") as f:
        for line in f:
            fields = line.rstrip(b"\r\n").split(b"\t")
            # English words (all ASCII) are left to EJDict.
            if (len(fields) >= 2 and fields[0] in definitions
                    and not re.fullmatch(rb"[ -~]*", fields[1])):
                n = senses.get(fields[1], 0)
                if n < MEANING_SENSES:
                    entries.append((fields[1], definitions[fields[0]], n))
                    senses[fields[1]] = n + 1
    return write_sorted(entries, out / "meanings.tsv")


def build_names(src: pathlib.Path, out: pathlib.Path) -> int:
    # A dictionary for SKK: "reading /name/name;note/". Without the readings of
    # two kana, the names that are the reading itself, the numbers with one kanji
    # (16日 is a title, too) and those with variation selectors.
    # (download-model.sh builds the same file with awk: keep them in step.)
    skk = (src / "names-skk.txt").read_bytes()
    if hashlib.sha256(skk).hexdigest() != NAMES_SHA256:
        sys.exit("names-skk.txt is not the file that was expected")
    lines = set()
    for line in skk.split(b"\n"):
        reading, slash, names = line.partition(b" /")
        if line.startswith(b";") or not slash or len(reading) < 9:
            continue
        for name in names.split(b"/"):
            name = name.partition(b";")[0].rstrip(b" ")
            counted = name.lstrip(b"0123456789")
            if (name and name != reading and b"\xf3\xa0\x84" not in name
                    and (counted == name or len(counted) != 3 or counted.isascii())):
                lines.add(reading + b"\t" + name + b"\n")
    (out / "names.tsv").write_bytes(b"".join(sorted(lines)))
    (out / "names-LICENSE.txt").write_text(
        "names.tsv: titles of articles of the Japanese Wikipedia (https://ja.wikipedia.org/)\n"
        "with their readings, from jawiki-kana-kanji-dict by tokuhirom,\n"
        f"{NAMES} (release {NAMES_REV}).\n\n"
        "The text of Wikipedia is available under the Creative Commons Attribution-ShareAlike\n"
        "License 4.0 (https://creativecommons.org/licenses/by-sa/4.0/), and so is this file.\n",
        encoding="utf-8", newline="\n")
    return len(lines)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("outdir", type=pathlib.Path)
    parser.add_argument("--mozc", type=pathlib.Path, help="directory with the Mozc files")
    parser.add_argument("--cache", type=pathlib.Path, help="directory to keep downloads in")
    args = parser.parse_args()
    out = args.outdir
    out.mkdir(parents=True, exist_ok=True)
    src = args.mozc or out / "mozc-src"
    fetch(src, args.cache)
    words = build_dictionary(src, out)
    english = build_english(src, out)
    meanings = build_meanings(src, out)
    names = build_names(src, out)
    (out / "ejdict-LICENSE.txt").write_bytes(
        b"meanings.tsv: English words from EJDict-hand by kujirahand,\n"
        + f"https://github.com/kujirahand/EJDict (revision {EJDICT_REV}).\n\n".encode()
        + (src / "ejdict-LICENSE").read_bytes()
    )
    (out / "wordnet-LICENSE.txt").write_bytes(
        b"meanings.tsv: Japanese words from Japanese WordNet 1.1,\n"
        b"https://github.com/bond-lab/wnja.\n\n" + (src / "wordnet-license.txt").read_bytes()
    )
    (out / "dictionary-LICENSE.txt").write_bytes((src / "README.txt").read_bytes())
    (out / "mozc-LICENSE.txt").write_bytes((src / "LICENSE").read_bytes())
    print(
        f"dictionary.tsv: {words} entries, "
        f"english.txt: {english} words, meanings.tsv: {meanings} entries, "
        f"names.tsv: {names} names",
        file=sys.stderr,
    )


if __name__ == "__main__":
    main()
