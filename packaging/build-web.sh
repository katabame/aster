#!/bin/bash
# Makes the page to try Aster in (https://aster.kataba.me/try/), as files.
#
#   packaging/build-web.sh <output-dir> [<version>]
#
# Run it from a checkout of Aster, where podman or docker is. $ASTER_MODEL: the model, if it
# is there already (it is checked all the same). What is compiled stays in .cache/web.
set -euo pipefail

root=$(realpath "$(dirname "$0")/..")
out=$(realpath -m "$1")
version=${2:-$(sed -n 's/^set(ASTER_SOURCE_VERSION "\(.*\)")$/\1/p' "$root/CMakeLists.txt")}
# (Emscripten 7.0.5.)
emsdk=docker.io/emscripten/emsdk@sha256:a6f0feee5de8397aeec44ca9c01010e04b51dab9e78ac913db5f7a58750e99da
model_url=https://huggingface.co/Miwa-Keita/zenz-v3.2-small-gguf/resolve/ef3e66e3665fe6a19598e6578e9b88a994b647fd/ggml-model-Q5_K_M.gguf
model_sha256=29c223d4c23327b80fd13ebb5ab2555057a46317997d5da391584ffbef0db673

run=$(command -v podman || command -v docker)
build=$root/.cache/web
mkdir -p "$build" "$out"
"$run" run --rm --security-opt label=disable -v "$root:/aster:ro" -v "$build:/build" "$emsdk" bash -ec '
    emcmake cmake -S /aster -B /build -DCMAKE_BUILD_TYPE=Release -DASTER_VERSION='"$version"' > /build/configure.log 2>&1 ||
        { cat /build/configure.log; exit 1; }
    cmake --build /build -j"$(nproc)" --target aster-input-web aster-convert-web > /build/build.log 2>&1 ||
        { tail -n 60 /build/build.log; exit 1; }
    cp /build/_deps/llama-src/LICENSE /build/llama-LICENSE
    cp /emsdk/upstream/emscripten/LICENSE /build/emscripten-LICENSE
    chmod -R a+rX /build'

install -m 644 "$build"/aster-{input,convert}.{js,wasm} "$root"/web/{convert.js,index.html,try.js} \
    "$root"/data/{mozc-extras,emoji-shortcodes}.tsv "$out/"
model=${ASTER_MODEL:-}
if [ -z "$model" ]; then
    model=$build/model-$model_sha256.gguf
    if [ ! -f "$model" ]; then
        curl -fsSL --retry 5 --retry-all-errors -o "$model.part" "$model_url"
        mv "$model.part" "$model"
    fi
fi
echo "$model_sha256  $model" | sha256sum --check --quiet
install -m 644 "$model" "$out/zenz-v3.2-small.gguf"
sed -i "s/@VERSION@/$version/g" "$out/index.html"
sed -i "s/@MODEL_SIZE@/$(stat -c %s "$model")/; s/@MODEL_SHA256@/$model_sha256/" "$out/try.js"
{
    for part in "Aster:$root/LICENSE" "llama.cpp:$build/llama-LICENSE" \
        "Emscripten:$build/emscripten-LICENSE" "Monocypher:$root/third_party/monocypher/LICENCE.md" \
        "zlib (puff):$root/third_party/puff/LICENSE" \
        "mozc-extras.tsv:$root/data/mozc-extras-LICENSE.txt" \
        "emoji-shortcodes.tsv:$root/data/emoji-shortcodes-LICENSE.txt"; do
        printf '======== %s ========\n\n' "${part%%:*}"
        cat "${part#*:}"
        printf '\n\n'
    done
} > "$out/licenses.txt"
"$run" run --rm --security-opt label=disable -v "$root/web:/web:ro" -v "$out:/page:ro" "$emsdk" \
    node /web/test.mjs /page
! grep -l '@[A-Z_0-9]*@' "$out"/{index.html,try.js}
du -sh "$out"
