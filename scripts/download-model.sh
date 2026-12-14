#!/bin/sh
# Downloads the zenz-v3.1-small model (CC-BY-SA-4.0, by Miwa-Keita) used by Aster.
set -eu
dest="${XDG_DATA_HOME:-$HOME/.local/share}/aster"
mkdir -p "$dest"
url="https://huggingface.co/Miwa-Keita/zenz-v3.1-small-gguf/resolve/main/ggml-model-Q5_K_M.gguf"
curl -fL --progress-bar -o "$dest/zenz-v3.1-small.gguf.part" "$url"
mv "$dest/zenz-v3.1-small.gguf.part" "$dest/zenz-v3.1-small.gguf"
echo "saved: $dest/zenz-v3.1-small.gguf"
