#!/bin/sh
# Downloads the data Aster uses into ${XDG_DATA_HOME:-~/.local/share}/aster:
#
#   zenz-v3.2-small.gguf  conversion model (CC-BY-SA-4.0, by Miwa-Keita)
#   dictionary.tsv        word dictionary built from the Mozc open-source
#                         dictionary (IPAdic based; see dictionary-LICENSE.txt)
#   mozc-connection.txt   Mozc's costs of connecting parts of speech, and
#   mozc-pos.txt          the parts of speech (same license as the dictionary)
#   english.txt           frequent English words for completion, from English
#                         Wikipedia word counts (see english-LICENSE.txt)
#   meanings.tsv          meanings in Japanese, from EJDict-hand (English) and
#                         Japanese WordNet (see ejdict-LICENSE.txt and
#                         wordnet-LICENSE.txt)
#   names.tsv             names of people, works, places and so on, from the
#                         titles of the Japanese Wikipedia (see
#                         names-LICENSE.txt); only with --only names, and used
#                         only with the setting EnableNames
#   cat-translate-0.8b.gguf  model that puts Japanese into English (MIT, by
#                         CyberAgent; see cat-translate-LICENSE.txt); only with
#                         --only translate
#
# What was fetched is written to data-version.txt there.
#
# Usage: aster-download-model [--only PART[,PART...]] [--versions]
#   --only PART...   only these: model, dictionary, english, meanings, names,
#                    translate
#   --no-dictionary  the same as --only model
#   --versions       only prints what there is to fetch: the name of each part,
#                    its version and its file, with tabs between them
set -eu

# Pinned revisions. (With another way to build a file from the same sources,
# raise the number after it.)
model_rev=ef3e66e3665fe6a19598e6578e9b88a994b647fd
mozc_rev=777d74052f210f307ebab08d7ae052cdba36da19
wordfreq_rev=798ea9062d6e5aed1fa87deeeda1cd99d5b37903
ejdict_rev=bea8345bd7c1d094bb60f71972d2ed145c96f29f
wordnet_rev=2b83ca74e2d4c38599056e147741a8dfbe7804fc
names_rev=v2026.12.21.215743
names_sha256=f1c7c776748d97fdc70a02f643f37cf511c9b8797fb1f5a29e8612726727146c
# (Windows: windows/settings/translatorpage.cpp.)
translate_rev=c770a1944b55223ccbe766c770882c30c9866445
translate_sha256=4218077dd3189e2037b8535c1135d9365c4231861ae7d88a56dc5538468a1bc2
translate_license_rev=b555f93ef67846b6ed2773e0d2f16ceb0d30adb9

versions() {
    printf '%s\t%s\t%s\n' \
        model "$model_rev" zenz-v3.2-small.gguf \
        dictionary "$mozc_rev-1" dictionary.tsv \
        english "$wordfreq_rev-1" english.txt \
        meanings "$ejdict_rev-$wordnet_rev-1" meanings.tsv \
        names "$names_rev-1" names.tsv \
        translate "$translate_rev" cat-translate-0.8b.gguf
}

parts=model,dictionary,english,meanings
while [ $# -gt 0 ]; do
    case $1 in
    --no-dictionary) parts=model ;;
    --only)
        [ $# -ge 2 ] || { echo "--only: which part?" >&2; exit 2; }
        parts=$2
        shift
        ;;
    --versions) versions; exit 0 ;;
    -h | --help) sed -n '2,29p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done
for part in $(echo "$parts" | tr , ' '); do
    case $part in
    model | dictionary | english | meanings | names | translate) ;;
    *) echo "unknown part: $part" >&2; exit 2 ;;
    esac
done
wants() {
    case ,$parts, in *",$1,"*) return 0 ;; esac
    return 1
}

dest="${XDG_DATA_HOME:-$HOME/.local/share}/aster"
mkdir -p "$dest"
# Next to the data, so that moving a finished file there cannot stop halfway.
work=$(mktemp -d "$dest/.download.XXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

# Downloads $2 to the file $1, quietly unless $3 says how. When the server is busy or the
# connection fails, it is tried again after a while. (curl could do so by itself, but would
# not tell. Without a network at all, and for what is not there, it fails at once.)
get() {
    for pause in 5 20 60 120 0; do
        status=0
        code=$(curl -fL "${3:--sS}" --connect-timeout 30 --speed-limit 1 --speed-time 60 \
            -w '%{http_code}' -o "$1" "$2") || status=$?
        case $status:$code in
        0:*) return 0 ;;
        22:408 | 22:429 | 22:5??) ;;
        7:* | 16:* | 18:* | 28:* | 35:* | 52:* | 55:* | 56:* | 92:*) ;;
        *) return "$status" ;;
        esac
        [ "$pause" -gt 0 ] || return "$status"
        # (The settings window looks for these words.)
        echo "Trying again in $pause seconds..." >&2
        sleep "$pause"
    done
}

# Notes the version of a part that is in its place.
fetched() {
    {
        [ ! -f "$dest/data-version.txt" ] || grep -v "^$1	" "$dest/data-version.txt" || true
        versions | cut -f 1,2 | grep "^$1	"
    } > "$work/data-version.txt"
    mv "$work/data-version.txt" "$dest/data-version.txt"
}

if wants model; then
model_url="https://huggingface.co/Miwa-Keita/zenz-v3.2-small-gguf/resolve/$model_rev/ggml-model-Q5_K_M.gguf"
echo "Downloading the zenz model..."
get "$work/model.gguf" "$model_url" --progress-bar
mv "$work/model.gguf" "$dest/zenz-v3.2-small.gguf"
rm -f "$dest/zenz-v3.2-small.gguf.part" # (left by 0.16 and before)
fetched model
echo "saved: $dest/zenz-v3.2-small.gguf"
if [ -e "$dest/zenz-v3.1-small.gguf" ]; then
    echo "no longer used (unless ModelPath names it): $dest/zenz-v3.1-small.gguf"
fi
fi

if wants dictionary; then
base="https://raw.githubusercontent.com/google/mozc/$mozc_rev/src/data/dictionary_oss"
echo "Downloading the Mozc dictionary..."
for i in 0 1 2 3 4 5 6 7 8 9; do
    get "$work/dictionary0$i.txt" "$base/dictionary0$i.txt"
done
get "$work/README.txt" "$base/README.txt"
get "$work/connection.txt" "$base/connection_single_column.txt"
get "$work/id.def" "$base/id.def"
manual="https://raw.githubusercontent.com/google/mozc/$mozc_rev/src/data/dictionary_manual"
get "$work/manual-words.tsv" "$manual/words.tsv"
get "$work/manual-places.tsv" "$manual/places.tsv"

# Mozc lines are "reading<TAB>left id<TAB>right id<TAB>cost<TAB>word". Write
# "reading<TAB>word<TAB>cost<TAB>left id<TAB>right id", sorted bytewise by
# reading and then by cost, as Aster's dictionary lookup expects, keeping the
# lowest cost of each word and part of speech.
echo "Building the dictionary..."
# Words Mozc adds by hand ("reading<TAB>word<TAB>POS") get cost 7000 and the
# part of speech their POS names. (Each step writes a file: in a pipe, sh
# notices only a failure of the last command.)
{
    LC_ALL=C awk -F '\t' 'NF >= 5 { print $1 "\t" $5 "\t" $4 "\t" $2 "\t" $3 }' "$work"/dictionary0*.txt
    LC_ALL=C awk -F '\t' '
        FNR == NR {
            split($0, f, " ")
            id[substr($0, length(f[1]) + 2)] = f[1]
            next
        }
        !/^#/ && NF >= 2 && $1 != "" && $2 != "" {
            pos = "名詞,一般,*,*,*,*,*"
            if ($3 == "固有名詞") pos = "名詞,固有名詞,一般,*,*,*,*"
            else if ($3 == "名詞サ変") pos = "名詞,サ変接続,*,*,*,*,*"
            else if ($3 == "名詞形動") pos = "名詞,形容動詞語幹,*,*,*,*,*"
            else if ($3 == "人名") pos = "名詞,固有名詞,人名,一般,*,*,*"
            else if ($3 == "姓") pos = "名詞,固有名詞,人名,姓,*,*,*"
            else if ($3 == "名") pos = "名詞,固有名詞,人名,名,*,*,*"
            else if ($3 == "組織") pos = "名詞,固有名詞,組織,*,*,*,*"
            else if ($3 == "地名") pos = "名詞,固有名詞,地域,一般,*,*,*"
            else if ($3 == "副詞") pos = "副詞,一般,*,*,*,*,*"
            print $1 "\t" $2 "\t" 7000 "\t" id[pos] "\t" id[pos]
        }' "$work/id.def" "$work/manual-words.tsv" "$work/manual-places.tsv"
} > "$work/entries"
LC_ALL=C sort -t "$(printf '\t')" -k1,1 -k3,3n -o "$work/sorted" "$work/entries"
LC_ALL=C awk -F '\t' '!seen[$1 "\t" $2 "\t" $4 "\t" $5]++' "$work/sorted" > "$work/dictionary.tsv"
mv "$work/dictionary.tsv" "$dest/dictionary.tsv"
mv "$work/connection.txt" "$dest/mozc-connection.txt"
mv "$work/id.def" "$dest/mozc-pos.txt"
cp "$work/README.txt" "$dest/dictionary-LICENSE.txt"
fetched dictionary
echo "saved: $dest/dictionary.tsv ($(wc -l < "$dest/dictionary.tsv") entries)"
fi

# English words, most frequent first: plain words of three letters or more and
# contractions (don't, I'm), without possessives (band's).
if wants english; then
wordfreq="https://raw.githubusercontent.com/IlyaSemenov/wikipedia-word-frequency/$wordfreq_rev"
echo "Downloading English word frequencies..."
get "$work/enwiki.txt" "$wordfreq/results/enwiki-2023-04-13.txt"
get "$work/wordfreq-LICENSE" "$wordfreq/LICENSE"
LC_ALL=C awk -v q="'" '
    BEGIN { contraction = "^([a-z]+(n" q "t|" q "re|" q "ve|" q "ll|" q "d|" q "m)|(it|that|he|she|let|what|there|here|who|where)" q "s)$" }
    $1 ~ /^[a-z][a-z][a-z]+$/ || $1 ~ contraction { print $1; if (++n == 50000) exit }
' "$work/enwiki.txt" > "$work/english.txt"
mv "$work/english.txt" "$dest/english.txt"
{
    echo "english.txt lists the most frequent words of English Wikipedia (April 2023),"
    echo "from wikipedia-word-frequency by Ilya Semenov,"
    echo "https://github.com/IlyaSemenov/wikipedia-word-frequency (revision $wordfreq_rev),"
    echo "under the following license."
    echo
    cat "$work/wordfreq-LICENSE"
} > "$dest/english-LICENSE.txt"
fetched english
echo "saved: $dest/english.txt ($(wc -l < "$dest/english.txt") words)"
fi

# Meanings in Japanese: word<TAB>meaning<TAB>sense number, sorted like the
# dictionary. English words (lower case) come from EJDict-hand, Japanese words
# from Japanese WordNet (the first sentence of each definition), two senses a
# word. packaging/windows/build-data.py builds the same file.
if wants meanings; then
ejdict="https://raw.githubusercontent.com/kujirahand/EJDict/$ejdict_rev"
wordnet="https://github.com/bond-lab/wnja"
echo "Downloading EJDict-hand and Japanese WordNet..."
for c in a b c d e f g h i j k l m n o p q r s t u v w x y z; do
    get "$work/ejdict-$c.txt" "$ejdict/src/$c.txt"
done
get "$work/ejdict-LICENSE" "$ejdict/LICENSE"
get "$work/wnjpn-ok.tab.gz" "$wordnet/releases/download/v1.1/wnjpn-ok.tab.gz"
get "$work/wnjpn-def.tab.gz" "$wordnet/releases/download/v1.1/wnjpn-def.tab.gz"
get "$work/wordnet-LICENSE" "$wordnet/raw/$wordnet_rev/docs/license.txt"
gzip -dc "$work/wnjpn-ok.tab.gz" > "$work/wnjpn-ok.tab"
gzip -dc "$work/wnjpn-def.tab.gz" > "$work/wnjpn-def.tab"
echo "Building the meanings..."
trim='function trim(s) { gsub(/^[ \t\v\f\r\n]+|[ \t\v\f\r\n]+$/, "", s); return s }'
{
    # EJDict-hand: "headword[,variant...]<TAB>sense / sense / ...".
    LC_ALL=C awk -F '\t' "$trim"'
        { sub(/\r$/, "") }
        NF == 2 {
            text = $2
            gsub(/『|』/, "", text)
            n = split(text, parts, " / ")
            m = 0
            for (i = 1; i <= n; i++) {
                sense = trim(parts[i])
                if (sense != "") senses[m++] = sense
            }
            k = split($1, words, ",")
            for (j = 1; j <= k; j++) {
                word = tolower(trim(words[j]))
                if (word == "") continue
                for (i = 0; i < m && i < 2; i++) print word "\t" senses[i] "\t" i
            }
        }
    ' "$work"/ejdict-?.txt
    # Japanese WordNet; English words (all ASCII) are left to EJDict.
    LC_ALL=C awk -F '\t' "$trim"'
        { sub(/\r$/, "") }
        FNR == NR {
            if (NF == 4 && $2 == "0" && trim($4) != "") def[$1] = trim($4)
            next
        }
        NF >= 2 && ($1 in def) && $2 !~ /^[ -~]*$/ && count[$2] < 2 {
            print $2 "\t" def[$1] "\t" count[$2]++
        }
    ' "$work/wnjpn-def.tab" "$work/wnjpn-ok.tab"
} > "$work/entries"
LC_ALL=C sort -t "$(printf '\t')" -k1,1 -k3,3n -o "$work/sorted" "$work/entries"
LC_ALL=C awk -F '\t' '!seen[$1 "\t" $2]++' "$work/sorted" > "$work/meanings.tsv"
mv "$work/meanings.tsv" "$dest/meanings.tsv"
{
    echo "meanings.tsv: English words from EJDict-hand by kujirahand,"
    echo "https://github.com/kujirahand/EJDict (revision $ejdict_rev)."
    echo
    cat "$work/ejdict-LICENSE"
} > "$dest/ejdict-LICENSE.txt"
{
    echo "meanings.tsv: Japanese words from Japanese WordNet 1.1,"
    echo "https://github.com/bond-lab/wnja."
    echo
    cat "$work/wordnet-LICENSE"
} > "$dest/wordnet-LICENSE.txt"
fetched meanings
echo "saved: $dest/meanings.tsv ($(wc -l < "$dest/meanings.tsv") entries)"
fi

# Names, for conversion: reading<TAB>name, sorted bytewise, from a dictionary for
# SKK ("reading /name/name;note/") made of the titles of the Japanese Wikipedia.
# Without the readings of two kana, the names that are the reading itself, the
# numbers with one kanji (16日 is a title, too) and those with variation
# selectors. packaging/windows/build-data.py builds the same file.
if wants names; then
names="https://github.com/tokuhirom/jawiki-kana-kanji-dict"
echo "Downloading the names..."
get "$work/names-skk.txt" "$names/releases/download/$names_rev/SKK-JISYO.jawiki" --progress-bar
if command -v sha256sum > /dev/null; then
    echo "$names_sha256  $work/names-skk.txt" | sha256sum -c > /dev/null
fi
LC_ALL=C awk -v selector="$(printf '\363\240\204')" '
    /^;/ { next }
    {
        at = index($0, " /")
        if (at < 10) next # (three kana have nine bytes)
        reading = substr($0, 1, at - 1)
        n = split(substr($0, at + 2), names, "/")
        for (i = 1; i <= n; i++) {
            name = names[i]
            sub(/;.*/, "", name)
            sub(/ +$/, "", name)
            if (name == "" || name == reading || index(name, selector)) continue
            counted = name
            sub(/^[0-9]+/, "", counted)
            if (counted != name && length(counted) == 3 && counted !~ /^[ -~]/) continue
            print reading "\t" name
        }
    }
' "$work/names-skk.txt" > "$work/entries"
LC_ALL=C sort -u -o "$work/names.tsv" "$work/entries"
mv "$work/names.tsv" "$dest/names.tsv"
{
    echo "names.tsv: titles of articles of the Japanese Wikipedia (https://ja.wikipedia.org/)"
    echo "with their readings, from jawiki-kana-kanji-dict by tokuhirom,"
    echo "$names (release $names_rev)."
    echo
    echo "The text of Wikipedia is available under the Creative Commons Attribution-ShareAlike"
    echo "License 4.0 (https://creativecommons.org/licenses/by-sa/4.0/), and so is this file."
} > "$dest/names-LICENSE.txt"
fetched names
echo "saved: $dest/names.tsv ($(wc -l < "$dest/names.tsv") names)"
echo "used only with EnableNames=True (Fcitx5: the settings of Aster)"
fi

# The model that puts Japanese into English, for the entry of that name in the list of Alt+;.
if wants translate; then
hub="https://huggingface.co"
echo "Downloading the translation model..."
get "$work/translate-LICENSE" "$hub/cyberagent/CAT-Translate-0.8b/resolve/$translate_license_rev/LICENSE"
get "$work/translate.gguf" "$hub/mmnga-o/CAT-Translate-0.8b-gguf/resolve/$translate_rev/CAT-Translate-0.8b-Q4_K_M.gguf" --progress-bar
if command -v sha256sum > /dev/null; then
    echo "$translate_sha256  $work/translate.gguf" | sha256sum -c > /dev/null
fi
mv "$work/translate.gguf" "$dest/cat-translate-0.8b.gguf"
{
    echo "cat-translate-0.8b.gguf: CAT-Translate-0.8b by CyberAgent,"
    echo "https://huggingface.co/cyberagent/CAT-Translate-0.8b, made smaller (Q4_K_M) by mmnga-o,"
    echo "https://huggingface.co/mmnga-o/CAT-Translate-0.8b-gguf (revision $translate_rev)."
    echo
    cat "$work/translate-LICENSE"
} > "$dest/cat-translate-LICENSE.txt"
fetched translate
echo "saved: $dest/cat-translate-0.8b.gguf"
fi
