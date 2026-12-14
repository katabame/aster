#!/usr/bin/env python3
"""Builds data/emoji-shortcodes.tsv: Slack/Discord-style emoji shortcodes.

    scripts/build-shortcodes.py [<outdir>]   (default: data)

Each line is "code<TAB>emoji" (code without the colons, lower case), in the
order completions are offered: by emoji (Unicode's emoji order, as in Slack's
picker), then by code. Codes come from iamcal/emoji-data (the codes Slack
uses), plus GitHub's gemoji aliases that it lacks. Both are MIT licensed; the
notices go to emoji-shortcodes-LICENSE.txt.
"""

import json
import pathlib
import sys
import urllib.request

IAMCAL_REV = "e77759c296ed37beb0dbd63908b43d8619509c6d"
GEMOJI_REV = "fadaeaf1f1a9be82b321316a6c5502e43138b2f6"
IAMCAL = f"https://raw.githubusercontent.com/iamcal/emoji-data/{IAMCAL_REV}"
GEMOJI = f"https://raw.githubusercontent.com/github/gemoji/{GEMOJI_REV}"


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

    lines = sorted((rank, code, emoji) for code, (rank, emoji) in entries.items())
    out.mkdir(parents=True, exist_ok=True)
    with open(out / "emoji-shortcodes.tsv", "w", encoding="utf-8", newline="\n") as f:
        for _, code, emoji in lines:
            f.write(f"{code}\t{emoji}\n")
    notice = (
        "emoji-shortcodes.tsv is built from:\n\n"
        f"iamcal/emoji-data, https://github.com/iamcal/emoji-data (revision {IAMCAL_REV})\n\n"
        + fetch(f"{IAMCAL}/LICENSE").decode()
        + f"\n\ngithub/gemoji, https://github.com/github/gemoji (revision {GEMOJI_REV})\n\n"
        + fetch(f"{GEMOJI}/LICENSE").decode()
    )
    (out / "emoji-shortcodes-LICENSE.txt").write_text(notice, encoding="utf-8", newline="\n")
    print(f"emoji-shortcodes.tsv: {len(lines)} codes", file=sys.stderr)


if __name__ == "__main__":
    main()
