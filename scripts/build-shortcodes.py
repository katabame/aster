#!/usr/bin/env python3
"""Builds data/emoji-shortcodes.tsv: Slack/Discord-style emoji shortcodes.

    scripts/build-shortcodes.py [<outdir>]   (default: data)

Each line is "code<TAB>emoji" (code without the colons, lower case), in the
order completions are offered: by emoji (Unicode's emoji order, as in Slack's
picker), then by code. Codes come from iamcal/emoji-data (the codes Slack
uses), plus GitHub's gemoji aliases that it lacks, and for the emoji neither
has yet, a code made of the English name in Unicode's emoji-test.txt (pickle).
Both are MIT licensed; the notices, and Unicode's, go to
emoji-shortcodes-LICENSE.txt.

After them come the skin tones, as Slack writes them after an emoji
(:+1::skin-tone-3:): "emoji:skin-tone-N<TAB>emoji in that tone", the emoji
without variation selectors (FE0F). Nothing types such a code.
"""

import json
import pathlib
import re
import sys
import urllib.request

IAMCAL_REV = "e77759c296ed37beb0dbd63908b43d8619509c6d"
GEMOJI_REV = "fadaeaf1f1a9be82b321316a6c5502e43138b2f6"
IAMCAL = f"https://raw.githubusercontent.com/iamcal/emoji-data/{IAMCAL_REV}"
GEMOJI = f"https://raw.githubusercontent.com/github/gemoji/{GEMOJI_REV}"
UNICODE_VERSION = "18.0.0"
UNICODE = f"https://www.unicode.org/Public/{UNICODE_VERSION}/emoji/emoji-test.txt"
# Skin tone modifiers as Slack numbers them (1 is no tone).
TONES = {"1F3FB": 2, "1F3FC": 3, "1F3FD": 4, "1F3FE": 5, "1F3FF": 6}


def fetch(url: str) -> bytes:
    print(f"downloading {url}", file=sys.stderr)
    with urllib.request.urlopen(url) as response:
        return response.read()


def bare(emoji: str) -> str:
    return emoji.replace("️", "")


def main() -> None:
    out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "data")
    iamcal = json.loads(fetch(f"{IAMCAL}/emoji.json"))
    gemoji = json.loads(fetch(f"{GEMOJI}/db/emoji.json"))

    entries = {}  # code -> (rank, emoji)
    rank_of = {}  # emoji without variation selectors -> (rank, emoji)
    for e in iamcal:
        emoji = "".join(chr(int(cp, 16)) for cp in e["unified"].split("-"))
        rank_of[bare(emoji)] = (e["sort_order"], emoji)
        for code in e["short_names"]:
            entries.setdefault(code.lower(), (e["sort_order"], emoji))
    for i, e in enumerate(gemoji):
        rank, emoji = rank_of.get(bare(e["emoji"]), (100000 + i, e["emoji"]))
        for code in e["aliases"]:
            entries.setdefault(code.lower(), (rank, emoji))

    # Emoji that neither has: a code of the name (fully qualified ones, not in
    # a skin tone), after all the others.
    known = {bare(emoji) for _, emoji in entries.values()}
    test = fetch(UNICODE).decode()
    for i, line in enumerate(test.splitlines()):
        m = re.match(r"[0-9A-F ]+;\s*fully-qualified\s*#\s*(\S+)\s+E[\d.]+\s+(.*)", line)
        if not m or "skin tone" in m.group(2) or bare(m.group(1)) in known:
            continue
        code = re.sub(r"[^a-z0-9]+", "_", m.group(2).lower()).strip("_")
        if code and code not in entries:
            entries[code] = (200000 + i, m.group(1))
            known.add(bare(m.group(1)))

    lines = sorted((rank, code, emoji) for code, (rank, emoji) in entries.items())
    toned = {}
    for e in iamcal:
        emoji = bare("".join(chr(int(cp, 16)) for cp in e["unified"].split("-")))
        for tone, variation in e.get("skin_variations", {}).items():
            if tone in TONES:  # (not two of them, as in 🧑‍🤝‍🧑)
                made = "".join(chr(int(cp, 16)) for cp in variation["unified"].split("-"))
                toned[f"{emoji}:skin-tone-{TONES[tone]}"] = made
    out.mkdir(parents=True, exist_ok=True)
    with open(out / "emoji-shortcodes.tsv", "w", encoding="utf-8", newline="\n") as f:
        for _, code, emoji in lines:
            f.write(f"{code}\t{emoji}\n")
        for code in sorted(toned):
            f.write(f"{code}\t{toned[code]}\n")
    notice = (
        "emoji-shortcodes.tsv is built from:\n\n"
        f"iamcal/emoji-data, https://github.com/iamcal/emoji-data (revision {IAMCAL_REV})\n\n"
        + fetch(f"{IAMCAL}/LICENSE").decode()
        + f"\n\ngithub/gemoji, https://github.com/github/gemoji (revision {GEMOJI_REV})\n\n"
        + fetch(f"{GEMOJI}/LICENSE").decode()
        + f"\n\nUnicode emoji-test.txt, {UNICODE} (the names of emoji the others lack)\n\n"
        + fetch("https://www.unicode.org/license.txt").decode()
    )
    (out / "emoji-shortcodes-LICENSE.txt").write_text(notice, encoding="utf-8", newline="\n")
    print(f"emoji-shortcodes.tsv: {len(lines)} codes, {len(toned)} skin tones", file=sys.stderr)


if __name__ == "__main__":
    main()
