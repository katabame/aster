#!/bin/sh
# Downloads the data Aster uses into ${XDG_DATA_HOME:-~/.local/share}/aster:
#
#   zenz-v3.1-small.gguf  conversion model (CC-BY-SA-4.0, by Miwa-Keita)
#   dictionary.tsv        word dictionary built from the Mozc open-source
#                         dictionary (IPAdic based; see dictionary-LICENSE.txt)
#   english.txt           frequent English words for completion, from English
#                         Wikipedia word counts (see english-LICENSE.txt)
#
# Usage: aster-download-model [--no-dictionary]  (model only)
set -eu

with_dictionary=1
for arg in "$@"; do
    case $arg in
    --no-dictionary) with_dictionary=0 ;;
    -h | --help) sed -n '2,11p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "unknown option: $arg" >&2; exit 2 ;;
    esac
done

dest="${XDG_DATA_HOME:-$HOME/.local/share}/aster"
mkdir -p "$dest"

model_url="https://huggingface.co/Miwa-Keita/zenz-v3.1-small-gguf/resolve/main/ggml-model-Q5_K_M.gguf"
echo "Downloading the zenz model..."
curl -fL --progress-bar -o "$dest/zenz-v3.1-small.gguf.part" "$model_url"
mv "$dest/zenz-v3.1-small.gguf.part" "$dest/zenz-v3.1-small.gguf"
echo "saved: $dest/zenz-v3.1-small.gguf"

[ "$with_dictionary" = 1 ] || exit 0

# Pinned Mozc revision.
mozc_rev=777d74052f210f307ebab08d7ae052cdba36da19
base="https://raw.githubusercontent.com/google/mozc/$mozc_rev/src/data/dictionary_oss"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
echo "Downloading the Mozc dictionary..."
for i in 0 1 2 3 4 5 6 7 8 9; do
    curl -fsSL -o "$work/dictionary0$i.txt" "$base/dictionary0$i.txt"
done
curl -fsSL -o "$work/README.txt" "$base/README.txt"

# Mozc lines are "reading<TAB>left id<TAB>right id<TAB>cost<TAB>word". Keep
# reading, word and the lowest cost of each pair, sorted bytewise by reading
# and then by cost, as Aster's dictionary lookup expects.
echo "Building the dictionary..."
LC_ALL=C awk -F '\t' 'NF >= 5 { print $1 "\t" $5 "\t" $4 }' "$work"/dictionary0*.txt |
    LC_ALL=C sort -t "$(printf '\t')" -k1,1 -k3,3n |
    LC_ALL=C awk -F '\t' '!seen[$1 "\t" $2]++' > "$work/dictionary.tsv"
mv "$work/dictionary.tsv" "$dest/dictionary.tsv"
cp "$work/README.txt" "$dest/dictionary-LICENSE.txt"
echo "saved: $dest/dictionary.tsv ($(wc -l < "$dest/dictionary.tsv") entries)"

# English words, most frequent first: plain words of three letters or more and
# contractions (don't, I'm), without possessives (band's).
wordfreq_rev=798ea9062d6e5aed1fa87deeeda1cd99d5b37903
wordfreq="https://raw.githubusercontent.com/IlyaSemenov/wikipedia-word-frequency/$wordfreq_rev"
echo "Downloading English word frequencies..."
curl -fsSL -o "$work/enwiki.txt" "$wordfreq/results/enwiki-2023-04-13.txt"
curl -fsSL -o "$work/wordfreq-LICENSE" "$wordfreq/LICENSE"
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
echo "saved: $dest/english.txt ($(wc -l < "$dest/english.txt") words)"
