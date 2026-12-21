#!/usr/bin/env python3
"""Builds data/emoji-shortcodes.tsv: Slack/Discord-style emoji shortcodes.

    scripts/build-shortcodes.py [<outdir>]   (default: data)

Each line is "code<TAB>emoji" (code without the colons, lower case), in the
order completions are offered: by emoji (Unicode's emoji order, as in Slack's
picker), then by code. Codes come from iamcal/emoji-data (the codes Slack
uses), plus GitHub's gemoji aliases that it lacks, then those of emojibase-data:
JoyPixels' (the codes Discord uses: slight_smile, thumbsup_tone2), emojibase's
and CLDR's English names (white_question_mark). For the emoji none has yet, a
code made of the English name in Unicode's emoji-test.txt (pickle). Every code
with grey also has gray, and the other way round. A code in more than one keeps
the emoji of the first. Emoji in a skin tone come last, in their emoji's order. The sources are
MIT licensed; the notices, and Unicode's, go to emoji-shortcodes-LICENSE.txt.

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
EMOJIBASE_VERSION = "18.0.0"
EMOJIBASE = f"https://cdn.jsdelivr.net/npm/emojibase-data@{EMOJIBASE_VERSION}"
EMOJIBASE_PRESETS = ["joypixels", "emojibase", "cldr"]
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


def from_hex(codes: str) -> str:
    return "".join(chr(int(cp, 16)) for cp in re.split(r"[- ]+", codes.strip()))


def main() -> None:
    out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "data")
    iamcal = json.loads(fetch(f"{IAMCAL}/emoji.json"))
    gemoji = json.loads(fetch(f"{GEMOJI}/db/emoji.json"))

    test = fetch(UNICODE).decode()
    tests = []  # (fully-qualified emoji, English name), in Unicode's order
    for line in test.splitlines():
        m = re.match(r"([0-9A-F ]+);\s*fully-qualified\s*#\s*\S+\s+E[\d.]+\s+(.*)", line)
        if m:
            tests.append((from_hex(m.group(1)), m.group(2)))
    qualified = {bare(emoji): emoji for emoji, _ in tests}

    entries = {}  # code -> (rank, emoji)
    rank_of = {}  # emoji without variation selectors -> (rank, emoji)
    for e in iamcal:
        emoji = from_hex(e["unified"])
        rank_of[bare(emoji)] = ((e["sort_order"], 0), emoji)
        for code in e["short_names"]:
            entries.setdefault(code.lower(), ((e["sort_order"], 0), emoji))
    for i, e in enumerate(gemoji):
        rank, emoji = rank_of.get(bare(e["emoji"]), ((100000 + i, 0), e["emoji"]))
        for code in e["aliases"]:
            entries.setdefault(code.lower(), (rank, emoji))

    ends = [len(entries)]  # number of codes after Slack's and GitHub's, then each preset
    # emojibase-data. Emoji in a skin tone come after all the others (so that
    # they do not push other emoji out of the completions), in their emoji's
    # order.
    tones = {chr(int(t, 16)): n for t, n in TONES.items()}
    test_rank = {bare(emoji): 200000 + i for i, (emoji, _) in enumerate(tests)}

    def placed(emoji: str):
        key = bare(emoji)
        if key in rank_of:
            return rank_of[key]
        emoji = qualified.get(key, emoji)
        tone = next((tones[c] for c in key if c in tones), 0)
        base = "".join(c for c in key if c not in tones)
        rank = rank_of[base][0][0] if base in rank_of else test_rank.get(base, 300000)
        return (rank + (1000000 if tone else 0), tone), emoji

    for preset in EMOJIBASE_PRESETS:
        codes = json.loads(fetch(f"{EMOJIBASE}/en/shortcodes/{preset}.json"))
        for hexcode, names in codes.items():
            rank, emoji = placed(from_hex(hexcode))
            for code in [names] if isinstance(names, str) else names:
                entries.setdefault(code.lower(), (rank, emoji))
        ends.append(len(entries))

    # Emoji that none has: a code of the name (fully qualified ones, not in
    # a skin tone), after all the others.
    known = {bare(emoji) for _, emoji in entries.values()}
    for i, (emoji, name) in enumerate(tests):
        if "skin tone" in name or bare(emoji) in known:
            continue
        code = re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_")
        if code and code not in entries:
            entries[code] = ((400000 + i, 0), emoji)
            known.add(bare(emoji))

    # grey and gray both.
    for code, value in list(entries.items()):
        for a, b in (("grey", "gray"), ("gray", "grey")):
            if a in code:
                entries.setdefault(code.replace(a, b), value)

    # Among the codes of an emoji, Slack's and GitHub's first, then those of
    # each preset in turn (one of them is shown with the completion),
    # alphabetically within each.
    source = {}
    for i, code in enumerate(entries):
        source[code] = next(n for n, end in enumerate(ends + [len(entries)]) if i < end)
    lines = sorted((rank, source[code], code, emoji) for code, (rank, emoji) in entries.items())
    toned = {}
    for e in iamcal:
        emoji = bare("".join(chr(int(cp, 16)) for cp in e["unified"].split("-")))
        for tone, variation in e.get("skin_variations", {}).items():
            if tone in TONES:  # (not two of them, as in 🧑‍🤝‍🧑)
                made = "".join(chr(int(cp, 16)) for cp in variation["unified"].split("-"))
                toned[f"{emoji}:skin-tone-{TONES[tone]}"] = made
    out.mkdir(parents=True, exist_ok=True)
    with open(out / "emoji-shortcodes.tsv", "w", encoding="utf-8", newline="\n") as f:
        for *_, code, emoji in lines:
            f.write(f"{code}\t{emoji}\n")
        for code in sorted(toned):
            f.write(f"{code}\t{toned[code]}\n")
    notice = (
        "emoji-shortcodes.tsv is built from:\n\n"
        f"iamcal/emoji-data, https://github.com/iamcal/emoji-data (revision {IAMCAL_REV})\n\n"
        + fetch(f"{IAMCAL}/LICENSE").decode()
        + f"\n\ngithub/gemoji, https://github.com/github/gemoji (revision {GEMOJI_REV})\n\n"
        + fetch(f"{GEMOJI}/LICENSE").decode()
        + f"\n\nemojibase-data, https://github.com/milesj/emojibase (npm version {EMOJIBASE_VERSION}; "
        + "the JoyPixels, emojibase and CLDR shortcodes)\n\n"
        + fetch(f"{EMOJIBASE}/LICENSE").decode()
        + f"\n\nUnicode emoji-test.txt, {UNICODE} (the names of emoji the others lack)\n\n"
        + fetch("https://www.unicode.org/license.txt").decode()
    )
    (out / "emoji-shortcodes-LICENSE.txt").write_text(notice, encoding="utf-8", newline="\n")
    print(f"emoji-shortcodes.tsv: {len(lines)} codes, {len(toned)} skin tones", file=sys.stderr)


if __name__ == "__main__":
    main()
