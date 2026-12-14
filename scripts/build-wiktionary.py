#!/usr/bin/env python3
"""Builds data/wiktionary-meanings.tsv from a dump of the Japanese Wiktionary.

    build-wiktionary.py <jawiktionary-YYYYMMDD-pages-articles.xml.bz2> <out.tsv>

The dump is at https://dumps.wikimedia.org/jawiktionary/ (dated dumps are kept
for a few months only, so the result is kept in the repository). Writes
"word<TAB>meaning<TAB>sense number" lines, sorted bytewise by word and then by
sense, as meanings.tsv: the first senses of the Japanese words, from their
日本語 sections. Aster prefers them to Japanese WordNet's (translations of the
English WordNet, stiff and sometimes off) for Japanese words; English words
keep EJDict-hand's. The text is CC BY-SA 4.0 (see
data/wiktionary-meanings-LICENSE.txt).
"""

import bz2
import re
import sys
import xml.etree.ElementTree as ET

SENSES = 2          # senses kept per word
MAX_CHARS = 50      # of a sense (Aster shows 60 characters of them all)
MAX_WORD_CHARS = 16

JA_HEADERS = {"{{L|ja}}", "{{ja}}", "日本語", "[[日本語]]", "{{L|jpn}}"}

# Templates whose text is their first argument after the language code, or
# their first argument.
LINK_TEMPLATES = {"l", "m", "t", "t+", "link", "lang", "ll", "mention"}
TEXT_TEMPLATES = {"w", "wp", "ふりがな", "ruby", "vern", "taxlink", "ja-r", "gloss", "q",
                  "qualifier", "i", "nowrap"}
# Okurigana: {{おくりがな|食|う|くう}} is 食う, {{おくりがな2|走|はし|る|はしる}} 走る.
OKURIGANA_TEMPLATES = {"おくりがな", "おくりがな2"}
# Usage labels, mostly English codes (slang, weather, ...): left out.
LABEL_TEMPLATES = {"lb", "label", "context", "タグ", "cx", "term-context", "tlb", "ラベル"}
# A sense that only points to another entry: {{wagokanji of|はしる}}.
REFERENCE = re.compile(r"\{\{\s*[\w-]+ of\s*\|\s*([^|}]+?)\s*[|}]")


def template(match: re.Match) -> str:
    parts = match.group(1).split("|")
    name = parts[0].strip()
    args = [a.strip() for a in parts[1:] if "=" not in a]
    lower = name.lower()
    if lower in LINK_TEMPLATES:
        return (args[2] if len(args) > 2 and args[2] else args[1]) if len(args) > 1 else ""
    if lower in TEXT_TEMPLATES or name in TEXT_TEMPLATES:
        if lower in ("gloss", "q", "qualifier", "i"):
            return "（" + "、".join(args) + "）" if args else ""
        return args[0] if args else ""
    if name in OKURIGANA_TEMPLATES:
        index = 2 if name == "おくりがな2" else 1
        return args[0] + (args[index] if len(args) > index else "") if args else ""
    return ""


def clean(text: str) -> str:
    text = re.sub(r"<!--.*?-->", "", text, flags=re.S)
    text = re.sub(r"<ref[^>]*/>", "", text)
    text = re.sub(r"<ref[^>]*>.*?</ref>", "", text, flags=re.S)
    text = re.sub(r"<rt>.*?</rt>|<rp>.*?</rp>", "", text)
    text = re.sub(r"<br\s*/?>", " ", text)
    text = re.sub(r"<[^>]+>", "", text)
    # Templates, innermost first.
    for _ in range(10):
        new = re.sub(r"\{\{([^{}]*)\}\}", template, text)
        if new == text:
            break
        text = new
    text = re.sub(r"\[\[(?:Category|カテゴリ|File|ファイル|画像|Image):[^\]]*\]\]", "", text,
                  flags=re.I)
    text = re.sub(r"\[\[[^\]|]*\|([^\]]*)\]\]", r"\1", text)
    text = re.sub(r"\[\[(?:w:|wikipedia:|:)?([^\]]*)\]\]", r"\1", text, flags=re.I)
    text = re.sub(r"\[https?://\S+\s*([^\]]*)\]", r"\1", text)
    text = text.replace("'''", "").replace("''", "")
    text = text.replace("{{", "").replace("}}", "").replace("[[", "").replace("]]", "")
    text = re.sub(r"\s+", " ", text).strip()
    text = re.sub(r"（\s*）|\(\s*\)", "", text).strip()
    text = re.sub(r"[。.]?\s*cf\..*$", "", text).strip()
    # Notes on the entry itself: its reading （とうきょう）, サ変, 語義1のうち,
    # 以下、語源・関連語・訳語は….
    text = re.sub(r"^（[ぁ-んァ-ヶー、・ ]+）|^（サ変）", "", text).strip()
    text = re.sub(r"^語義\d+(?:のうち|の)(?:特に)?、?", "", text).strip()
    text = re.sub(r"。?以下、.*$", "", text).strip()
    if text.endswith("。"):
        text = text[:-1]
    if len(text) > MAX_CHARS:
        text = text[: MAX_CHARS - 1] + "…"
    return text


def senses(section: str):
    """The first senses, or the word the first sense points to."""
    out = []
    for line in section.splitlines():
        m = re.match(r"#(?![#*:;])\s*(.*)", line)
        if not m:
            continue
        if not out:
            ref = REFERENCE.match(m.group(1))
            if ref:
                return ref.group(1)
        sense = clean(m.group(1))
        sense = re.sub(r"^こと。", "", sense)
        if not out:
            # 「つねに」を参照, →つねに
            ref = re.fullmatch(r"「([^」]+)」を参照|→\s*(\S+)", sense)
            if ref:
                return ref.group(1) or ref.group(2)
            # The first sense only a reading (犬: いぬ): the senses after it
            # would mislead.
            if is_hiragana(sense):
                return []
        # Leftovers of markup, or only a reading (雨: あめ, which is also 天),
        # are no meaning.
        if (len(sense) < 2 or sense in out or re.fullmatch(r"[\W_]+", sense)
                or is_hiragana(sense) or re.fullmatch(r"（[^）]*）|\([^)]*\)", sense)):
            continue
        out.append(sense)
        if len(out) == SENSES:
            break
    return out


def language_sections(text: str):
    """(header, body) of each level-2 section."""
    pieces = re.split(r"^==(?!=)\s*(.*?)\s*==\s*$", text, flags=re.M)
    for i in range(1, len(pieces) - 1, 2):
        yield pieces[i].replace(" ", ""), pieces[i + 1]


def is_japanese(word: str) -> bool:
    return any("぀" <= c <= "ヿ" or "㐀" <= c <= "鿿" or c == "々"
               for c in word) and not any(c.isspace() for c in word)


def is_hiragana(text: str) -> bool:
    return bool(text) and all("ぁ" <= c <= "ゖ" or c == "ー" for c in text)


def main() -> None:
    dump, out_path = sys.argv[1], sys.argv[2]
    japanese = {}
    references = {}  # 走る → はしる
    for _, el in ET.iterparse(bz2.open(dump), events=("end",)):
        if not el.tag.endswith("}page"):
            continue
        ns = el.find("{*}ns")
        title_el = el.find("{*}title")
        text_el = el.find("{*}revision/{*}text")
        if (ns is None or ns.text != "0" or el.find("{*}redirect") is not None
                or title_el is None or text_el is None or not text_el.text):
            el.clear()
            continue
        title = title_el.text
        for header, body in language_sections(text_el.text):
            if header in JA_HEADERS and is_japanese(title) and len(title) <= MAX_WORD_CHARS:
                found = senses(body)
                if isinstance(found, str):
                    references.setdefault(title, found)
                elif found and title not in japanese:
                    japanese[title] = found
        el.clear()
    for word, target in references.items():
        if word not in japanese and target in japanese:
            japanese[word] = japanese[target]
    rows = []
    for word, found in japanese.items():
        for n, sense in enumerate(found, 1):
            rows.append((word.encode(), n, sense))
    rows.sort()
    with open(out_path, "wb") as out:
        for word, n, sense in rows:
            out.write(word + b"\t" + sense.replace("\t", " ").encode() + b"\t" +
                      str(n).encode() + b"\n")
    print(f"{len(japanese)} words", file=sys.stderr)


if __name__ == "__main__":
    main()
