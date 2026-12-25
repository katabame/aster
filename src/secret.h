#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace aster::secret {

// Texts that nobody can read without a passphrase: backups, and what devices share. A key is
// made of the passphrase with Argon2id, which takes a while and 64 MiB on purpose, and the
// text is encrypted with XChaCha20-Poly1305 (Monocypher). A file begins with a line
//
//   Aster encrypted 1<TAB>KiB for the key<TAB>passes for the key<TAB>salt<TAB>nonce
//
// (the last two as hexadecimal digits). Then come 16 bytes that tell whether that line and
// all after it are as they were written, and the encrypted text.

using Salt = std::array<uint8_t, 16>;

// What it takes to make a key.
struct Cost {
    uint32_t memory = 64 * 1024; // KiB
    uint32_t passes = 3;
    bool operator==(const Cost &) const = default;
};

struct Key {
    Salt salt{}; // what it was made with: a file needs the same
    Cost cost;
    std::array<uint8_t, 32> bytes{};
    bool operator==(const Key &) const = default;
};

// nullopt: there is not that much memory, or (for a new salt) no random numbers.
std::optional<Key> newKey(std::string_view passphrase, Cost cost = {});
std::optional<Key> keyFor(std::string_view passphrase, const Salt &salt, Cost cost);

// Whether it is such a file, of whatever version.
bool isEncrypted(std::string_view file);
bool isOfLaterVersion(std::string_view file);
// What a key for the file has to be made with, but for the passphrase. nullopt: it is no
// such file, or one of a later version.
std::optional<Key> keyOf(std::string_view file); // (its `bytes` are not set)

// nullopt: there are no random numbers.
std::optional<std::string> encrypt(std::string_view text, const Key &key);
// nullopt: it was encrypted with another key, or it was changed since.
std::optional<std::string> decrypt(std::string_view file, const Key &key);

// One that nobody guesses (empty: there are no random numbers): k7mf-92xq-h3pd-wv8t-n4ra.
std::string newPassphrase();
// As it is meant: without the spaces and line breaks around it, which come with copying.
std::string passphraseOf(std::string_view typed);
// Those that the user makes up have to have as many characters.
inline constexpr size_t kShortestPassphrase = 8;

// A key as a line of text, to keep it in a file.
std::string keyText(const Key &key);
std::optional<Key> parseKey(std::string_view text);

} // namespace aster::secret
