#!/usr/bin/env python3
"""Builds the language model that ranks candidates (src/languagemodel.h).

    build-language-model.py <out.gguf> [directory with the files of the model]

Takes llm-jp-3-150m, by the Research and Development Center for Large Language
Models at the National Institute of Informatics (Apache License 2.0), and
writes it as llama.cpp reads it, in 16 bits. Only the pieces of text that
Japanese candidates can have stay: kana, the kanji of JIS X 0208, signs,
single bytes, and the English ones that are met most. The others (Chinese,
Korean, code) are half of them, and each word costs time for all. Needs numpy
and gguf (pip install gguf). What is published was made smaller after that,
with the program of llama.cpp (in fewer bits than these it no longer ranks the
candidates of short sentences any better than zenz does):

    llama-quantize --token-embedding-type q4_K out.gguf llm-jp-3-150m.gguf Q8_0
"""

import hashlib
import json
import struct
import sys
import urllib.request
from pathlib import Path

import numpy as np
from gguf import GGUFWriter, TokenType

REVISION = "b112feef602fff752e4dac4c30af6a2c2fa41c7a"
URL = f"https://huggingface.co/llm-jp/llm-jp-3-150m/resolve/{REVISION}/"
FILES = {
    "config.json": "d5eb2e6c59d644bc077e08111359cc15ed21669e7bba8f48f3cfa4450fff7b0c",
    "tokenizer.json": "955dc1fa623fab38cc92a3f4ee172423ae6d73201c4207569bfdf5626bc733f0",
    "model.safetensors": "257d0c9e56fe2b585cc13a0c9550234b30c00eca021ce23bda37989db95b7fb2",
}
ENGLISH = 8000  # pieces without any Japanese, the most common first


def read(name, directory):
    path = Path(directory) / name if directory else None
    if path and path.exists():
        data = path.read_bytes()
    else:
        with urllib.request.urlopen(URL + name) as answer:
            data = answer.read()
    if hashlib.sha256(data).hexdigest() != FILES[name]:
        sys.exit(f"{name}: not the file that is expected")
    return data


def is_japanese(piece):
    """Whether it can be in Japanese text: with kana or kanji, or only signs."""
    try:
        piece.encode("iso2022_jp")  # (the kanji of JIS X 0208)
    except UnicodeEncodeError:
        return False
    others = [c for c in piece if "Ͱ" <= c <= "ӿ"]  # (it has Greek and Russian, too)
    return not piece.isascii() and (not others or len(piece) == 1)


def kept(vocabulary):
    """The pieces that stay, by their numbers."""
    special = [i for i, (piece, _) in enumerate(vocabulary[:8 + 256])]
    others = [(i, piece.replace("▁", " ").strip(" ") or " ", score)
              for i, (piece, score) in enumerate(vocabulary) if i >= len(special)]
    japanese = [i for i, piece, _ in others if is_japanese(piece)]
    english = [(score, i) for i, piece, score in others if piece.isascii()]
    english.sort(reverse=True)
    return sorted(special + japanese + [i for _, i in english[:ENGLISH]])


def main():
    if not 2 <= len(sys.argv) <= 3 or sys.argv[1].startswith("-"):
        sys.exit(__doc__)
    directory = sys.argv[2] if len(sys.argv) == 3 else None
    config = json.loads(read("config.json", directory))
    tokenizer = json.loads(read("tokenizer.json", directory))
    data = read("model.safetensors", directory)
    size = struct.unpack("<Q", data[:8])[0]
    head = json.loads(data[8:8 + size])

    def tensor(name):
        about = head[name]
        assert about["dtype"] == "BF16"
        begin, end = about["data_offsets"]
        half = np.frombuffer(data, np.uint16, (end - begin) // 2, 8 + size + begin)
        return (half.astype(np.uint32) << 16).view(np.float32).reshape(about["shape"])

    vocabulary = tokenizer["model"]["vocab"]
    assert tokenizer["model"]["type"] == "Unigram"
    assert [piece for piece, _ in vocabulary[:3]] == ["<unk>", "<s>", "</s>"]
    assert vocabulary[8][0] == "<0x00>" and vocabulary[8 + 255][0] == "<0xFF>"
    stay = kept(vocabulary)
    print(len(stay), "of", len(vocabulary), "pieces")

    heads = config["num_attention_heads"]
    width = config["hidden_size"]
    out = GGUFWriter(sys.argv[1], "llama")
    out.add_name("llm-jp-3-150m")
    out.add_description("llm-jp-3-150m of https://huggingface.co/llm-jp, changed for Aster: "
                        "only the pieces of text that Japanese candidates can have")
    out.add_license("apache-2.0")
    out.add_source_url(URL.replace("/resolve/", "/tree/").rstrip("/"))
    out.add_file_type(1)
    out.add_block_count(config["num_hidden_layers"])
    out.add_context_length(config["max_position_embeddings"])
    out.add_embedding_length(width)
    out.add_feed_forward_length(config["intermediate_size"])
    out.add_head_count(heads)
    out.add_head_count_kv(config["num_key_value_heads"])
    out.add_layer_norm_rms_eps(config["rms_norm_eps"])
    out.add_rope_dimension_count(width // heads)
    out.add_rope_freq_base(float(config["rope_theta"]))
    out.add_vocab_size(len(stay))
    out.add_tokenizer_model("llama")
    out.add_tokenizer_pre("default")
    out.add_token_list([vocabulary[i][0].encode() for i in stay])
    out.add_token_scores([vocabulary[i][1] for i in stay])
    out.add_token_types([TokenType.UNKNOWN if i == 0 else TokenType.CONTROL if i < 8 else
                         TokenType.BYTE if i < 8 + 256 else TokenType.NORMAL for i in stay])
    out.add_bos_token_id(1)
    out.add_eos_token_id(2)
    out.add_add_bos_token(False)
    out.add_add_space_prefix(False)

    def add(name, values):
        flat = values.ndim == 1  # (what it is normed by stays as it is)
        out.add_tensor(name, np.ascontiguousarray(values.astype(np.float32 if flat else np.float16)))

    def turned(values):
        """As llama.cpp has the parts that a position turns."""
        return (values.reshape(heads, 2, values.shape[0] // heads // 2, values.shape[1])
                .swapaxes(1, 2).reshape(values.shape))

    add("token_embd.weight", tensor("model.embed_tokens.weight")[stay])
    for i in range(config["num_hidden_layers"]):
        of, to = f"model.layers.{i}.", f"blk.{i}."
        add(to + "attn_norm.weight", tensor(of + "input_layernorm.weight"))
        add(to + "attn_q.weight", turned(tensor(of + "self_attn.q_proj.weight")))
        add(to + "attn_k.weight", turned(tensor(of + "self_attn.k_proj.weight")))
        add(to + "attn_v.weight", tensor(of + "self_attn.v_proj.weight"))
        add(to + "attn_output.weight", tensor(of + "self_attn.o_proj.weight"))
        add(to + "ffn_norm.weight", tensor(of + "post_attention_layernorm.weight"))
        add(to + "ffn_gate.weight", tensor(of + "mlp.gate_proj.weight"))
        add(to + "ffn_down.weight", tensor(of + "mlp.down_proj.weight"))
        add(to + "ffn_up.weight", tensor(of + "mlp.up_proj.weight"))
    add("output_norm.weight", tensor("model.norm.weight"))
    add("output.weight", tensor("lm_head.weight")[stay])
    out.write_header_to_file()
    out.write_kv_data_to_file()
    out.write_tensors_to_file()
    out.close()


if __name__ == "__main__":
    main()
