#include "secret.h"

#include "monocypher.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <memory>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
// (After it.)
#include <bcrypt.h>
#else
#include <sys/random.h>
#endif

namespace aster::secret {

namespace {

constexpr std::string_view kName = "Aster encrypted ";
constexpr std::string_view kVersion = "1";
constexpr std::string_view kKeyName = "Aster key 1";
constexpr size_t kNonce = 24, kMac = 16;

bool randomBytes(uint8_t *out, size_t size) {
#ifdef _WIN32
    return BCryptGenRandom(nullptr, out, static_cast<ULONG>(size),
                           BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
    return getrandom(out, size, 0) == static_cast<ssize_t>(size); // (up to 256 at once)
#endif
}

std::string toHex(const uint8_t *bytes, size_t size) {
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < size; ++i) {
        out += kDigits[bytes[i] >> 4];
        out += kDigits[bytes[i] & 15];
    }
    return out;
}

template <size_t Size>
bool fromHex(std::string_view text, std::array<uint8_t, Size> &out) {
    if (text.size() != 2 * Size) {
        return false;
    }
    for (size_t i = 0; i < Size; ++i) {
        const char *digits = text.data() + 2 * i;
        if (const auto [end, error] = std::from_chars(digits, digits + 2, out[i], 16);
            error != std::errc() || end != digits + 2) {
            return false;
        }
    }
    return true;
}

bool fromDecimal(std::string_view text, uint32_t &out) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
    return error == std::errc() && end == text.data() + text.size();
}

// More than a file may ask for: nobody waits for that, and there may not be the memory.
bool isBearable(Cost cost) {
    return cost.memory >= 8 && cost.memory <= 1024 * 1024 && cost.passes >= 1 && cost.passes <= 20;
}

std::vector<std::string_view> fieldsOf(std::string_view line) {
    std::vector<std::string_view> fields;
    while (true) {
        const size_t tab = line.find('\t');
        fields.push_back(line.substr(0, tab));
        if (tab == std::string_view::npos) {
            return fields;
        }
        line.remove_prefix(tab + 1);
    }
}

// The line at the beginning of a file.
struct Head {
    Key key; // without its bytes
    std::array<uint8_t, kNonce> nonce{};
    size_t size = 0; // of the line, with its end
};

std::optional<Head> headOf(std::string_view file) {
    const size_t end = file.substr(0, 200).find('\n');
    if (!isEncrypted(file) || end == std::string_view::npos) {
        return std::nullopt;
    }
    Head head;
    head.size = end + 1;
    const auto fields = fieldsOf(file.substr(0, end));
    if (fields.size() != 5 || fields[0].substr(kName.size()) != kVersion ||
        !fromDecimal(fields[1], head.key.cost.memory) ||
        !fromDecimal(fields[2], head.key.cost.passes) || !isBearable(head.key.cost) ||
        !fromHex(fields[3], head.key.salt) || !fromHex(fields[4], head.nonce)) {
        return std::nullopt;
    }
    return head;
}

const uint8_t *bytesOf(std::string_view text) {
    return reinterpret_cast<const uint8_t *>(text.data());
}

} // namespace

std::optional<Key> keyFor(std::string_view passphrase, const Salt &salt, Cost cost) {
    if (!isBearable(cost) || passphrase.size() > 10000) {
        return std::nullopt;
    }
    const std::unique_ptr<void, decltype(&std::free)> memory(
        std::malloc(size_t{cost.memory} * 1024), &std::free);
    if (!memory) {
        return std::nullopt;
    }
    Key key{salt, cost, {}};
    crypto_argon2(key.bytes.data(), static_cast<uint32_t>(key.bytes.size()), memory.get(),
                  {CRYPTO_ARGON2_ID, cost.memory, cost.passes, 1},
                  {bytesOf(passphrase), salt.data(), static_cast<uint32_t>(passphrase.size()),
                   static_cast<uint32_t>(salt.size())},
                  crypto_argon2_no_extras);
    return key;
}

std::optional<Key> newKey(std::string_view passphrase, Cost cost) {
    Salt salt;
    return randomBytes(salt.data(), salt.size()) ? keyFor(passphrase, salt, cost) : std::nullopt;
}

bool isEncrypted(std::string_view file) { return file.substr(0, kName.size()) == kName; }

bool isOfLaterVersion(std::string_view file) {
    const std::string_view version = file.substr(0, file.find_first_of("\t\n"));
    return isEncrypted(file) && version.substr(kName.size()) != kVersion;
}

std::optional<Key> keyOf(std::string_view file) {
    const auto head = headOf(file);
    return head ? std::optional(head->key) : std::nullopt;
}

std::optional<std::string> encrypt(std::string_view text, const Key &key) {
    std::array<uint8_t, kNonce> nonce;
    if (!randomBytes(nonce.data(), nonce.size())) {
        return std::nullopt;
    }
    std::string file = std::string(kName) + std::string(kVersion) + '\t' +
                       std::to_string(key.cost.memory) + '\t' + std::to_string(key.cost.passes) +
                       '\t' + toHex(key.salt.data(), key.salt.size()) + '\t' +
                       toHex(nonce.data(), nonce.size()) + '\n';
    const size_t head = file.size();
    file.resize(head + kMac + text.size());
    auto *out = reinterpret_cast<uint8_t *>(file.data());
    crypto_aead_lock(out + head + kMac, out + head, key.bytes.data(), nonce.data(), out, head,
                     bytesOf(text), text.size());
    return file;
}

std::optional<std::string> decrypt(std::string_view file, const Key &key) {
    const auto head = headOf(file);
    if (!head || head->key.salt != key.salt || head->key.cost != key.cost ||
        file.size() < head->size + kMac) {
        return std::nullopt;
    }
    const std::string_view mac = file.substr(head->size, kMac), rest = file.substr(head->size + kMac);
    std::string text(rest.size(), '\0');
    if (crypto_aead_unlock(reinterpret_cast<uint8_t *>(text.data()), bytesOf(mac), key.bytes.data(),
                           head->nonce.data(), bytesOf(file), head->size, bytesOf(rest),
                           rest.size()) != 0) {
        return std::nullopt;
    }
    return text;
}

std::string newPassphrase() {
    // 5 bits each: without l, o, 0 and 1, which look alike.
    constexpr std::string_view kCharacters = "abcdefghijkmnpqrstuvwxyz23456789";
    static_assert(kCharacters.size() == 32);
    std::array<uint8_t, 20> bytes;
    if (!randomBytes(bytes.data(), bytes.size())) {
        return {};
    }
    std::string out;
    for (size_t i = 0; i < bytes.size(); ++i) {
        out += i > 0 && i % 4 == 0 ? "-" : "";
        out += kCharacters[bytes[i] % kCharacters.size()];
    }
    crypto_wipe(bytes.data(), bytes.size());
    return out;
}

std::string passphraseOf(std::string_view typed) {
    constexpr std::string_view kSpace = " \t\r\n";
    const size_t first = typed.find_first_not_of(kSpace);
    return first == std::string_view::npos
               ? std::string()
               : std::string(typed.substr(first, typed.find_last_not_of(kSpace) - first + 1));
}

std::string keyText(const Key &key) {
    return std::string(kKeyName) + '\t' + std::to_string(key.cost.memory) + '\t' +
           std::to_string(key.cost.passes) + '\t' + toHex(key.salt.data(), key.salt.size()) + '\t' +
           toHex(key.bytes.data(), key.bytes.size()) + '\n';
}

std::optional<Key> parseKey(std::string_view text) {
    const auto fields = fieldsOf(text.substr(0, text.find_first_of("\r\n")));
    Key key;
    if (fields.size() != 5 || fields[0] != kKeyName || !fromDecimal(fields[1], key.cost.memory) ||
        !fromDecimal(fields[2], key.cost.passes) || !isBearable(key.cost) ||
        !fromHex(fields[3], key.salt) || !fromHex(fields[4], key.bytes)) {
        return std::nullopt;
    }
    return key;
}

} // namespace aster::secret
