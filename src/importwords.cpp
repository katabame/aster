#include "importwords.h"

#include "utf8.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#endif

namespace aster {

namespace {

// UserDictionary.PosType of Mozc, by number.
constexpr const char *kPosTypes[] = {
    "名詞", "名詞", "短縮よみ", "サジェストのみ", "固有名詞", "人名", "姓", "名", "組織", "地名", "名詞サ変", "名詞形動",
    "数", "アルファベット", "記号", "顔文字", "副詞", "連体詞", "接続詞", "感動詞", "接頭語", "助数詞", "接尾一般",
    "接尾人名", "接尾地名", "動詞ワ行五段", "動詞カ行五段", "動詞サ行五段", "動詞タ行五段", "動詞ナ行五段", "動詞マ行五段",
    "動詞ラ行五段", "動詞ガ行五段", "動詞バ行五段", "動詞ハ行四段", "動詞一段", "動詞カ変", "動詞サ変", "動詞ザ変", "動詞ラ変",
    "形容詞", "終助詞", "句読点", "独立語", "抑制単語"};

// What others call them, where no rule below makes it.
constexpr std::pair<std::string_view, const char *> kOthers[] = {
    // MS-IME
    {"形容動詞", "名詞形動"},     {"接尾語", "接尾一般"},       {"さ変名詞", "名詞サ変"},   {"ざ変名詞", "名詞サ変"},
    {"形動名詞", "名詞形動"},     {"副詞的名詞", "名詞"},       {"さ変形動名詞", "名詞形動"}, {"地名その他", "地名"},
    {"あわ行五段", "動詞ワ行五段"}, {"姓名接頭語", "接頭語"},     {"地名接頭語", "接頭語"},   {"姓名接尾語", "接尾人名"},
    {"地名接尾語", "接尾地名"},   {"その他自立語", "名詞"},     {"慣用句", "独立語"},       {"人名接尾語", "接尾人名"},
    // ATOK
    {"固有人姓", "姓"},           {"固有人名", "名"},           {"固有人他", "人名"},       {"固有地名", "地名"},
    {"固有組織", "組織"},         {"固有商品", "固有名詞"},     {"固有一般", "固有名詞"},   {"名詞ザ変", "名詞サ変"},
    {"名サ形動", "名詞形動"},     {"形容詞ウ", "形容詞"},       {"形容詞イ", "形容詞"},     {"形容詞エ", "形容詞"},
    {"形動タリ", "名詞形動"},     {"ワ行五段音便", "動詞ワ行五段"}, {"ハ行四段", "動詞ハ行四段"}, {"数詞", "数"},
    {"冠数詞", "接頭語"},         {"単漢字", "名詞"},
    // Kotoeri (macOS)
    {"普通名詞", "名詞"},         {"その他の固有名詞", "固有名詞"}, {"サ変名詞", "名詞サ変"}, {"組織名接尾語", "接尾一般"},
    {"数字列接尾語", "助数詞"},   {"無品詞", "独立語"},
};

// Reads the fields of a message one after the other.
class Message {
public:
    explicit Message(std::string_view bytes) : rest_(bytes) {}

    // The next one: its number, and its value if it is a number, or else its bytes. False: there is
    // none (or it is broken: see good()).
    bool next() {
        if (rest_.empty()) {
            return false;
        }
        const auto key = varint();
        if (!key || *key >> 3 == 0) {
            return fails();
        }
        field = *key >> 3;
        number = 0;
        bytes = {};
        size_t size = 0;
        switch (*key & 7) {
        case 0:
            if (const auto value = varint()) {
                number = *value;
                return true;
            }
            return fails();
        case 1: size = 8; break;
        case 2:
            if (const auto length = varint(); length && *length <= rest_.size()) {
                size = static_cast<size_t>(*length);
                break;
            }
            return fails();
        case 5: size = 4; break;
        default: return fails();
        }
        if (size > rest_.size()) {
            return fails();
        }
        bytes = rest_.substr(0, size);
        rest_.remove_prefix(size);
        return true;
    }
    bool good() const { return good_; }

    uint64_t field = 0, number = 0;
    std::string_view bytes;

private:
    bool fails() {
        good_ = false;
        return false;
    }
    std::optional<uint64_t> varint() {
        uint64_t out = 0;
        for (int shift = 0; shift < 64 && !rest_.empty(); shift += 7) {
            const auto byte = static_cast<unsigned char>(rest_.front());
            rest_.remove_prefix(1);
            out |= static_cast<uint64_t>(byte & 0x7F) << shift;
            if ((byte & 0x80) == 0) {
                return out;
            }
        }
        return std::nullopt;
    }

    std::string_view rest_;
    bool good_ = true;
};

std::string inOneLine(std::string_view text) {
    std::string out(text);
    std::replace_if(out.begin(), out.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; }, ' ');
    return out;
}

} // namespace

std::optional<std::vector<UserWord>> mozcWords(std::string_view bytes) {
    std::vector<UserWord> out;
    Message storage(bytes);
    bool any = false;
    while (storage.next()) {
        if (storage.field != 2) { // (the version)
            continue;
        }
        any = true;
        Message dictionary(storage.bytes);
        std::vector<UserWord> words;
        bool enabled = true;
        while (dictionary.next()) {
            if (dictionary.field == 2) { // (older versions could turn a dictionary off)
                enabled = dictionary.number != 0;
            }
            if (dictionary.field != 4) {
                continue;
            }
            Message entry(dictionary.bytes);
            UserWord word;
            word.pos = "名詞";
            bool removed = false;
            while (entry.next()) {
                switch (entry.field) {
                case 1: word.reading = normalizeUserReading(inOneLine(entry.bytes)); break;
                case 2: word.text = inOneLine(entry.bytes); break;
                case 3: word.pos = mozcPosOf(entry.bytes); break; // (by its name, long ago)
                case 4: word.comment = inOneLine(entry.bytes); break;
                case 5: word.pos = entry.number < std::size(kPosTypes) ? kPosTypes[entry.number] : "名詞"; break;
                case 10: removed = entry.number != 0; break;
                default: break;
                }
            }
            if (!entry.good() || checkUtf8(word.reading + word.text + word.comment + word.pos) != Utf8State::Valid) {
                return std::nullopt;
            }
            if (!removed && !word.reading.empty() && !isBlankText(word.text) && word.pos != "抑制単語") {
                words.push_back(std::move(word));
            }
        }
        if (!dictionary.good()) {
            return std::nullopt;
        }
        if (enabled) {
            out.insert(out.end(), std::make_move_iterator(words.begin()), std::make_move_iterator(words.end()));
        }
    }
    return storage.good() && any ? std::optional(std::move(out)) : std::nullopt;
}

std::string mozcPosOf(std::string_view name) {
    while (!name.empty() && (name.back() == '*' || name.back() == '$' || name.back() == ' ')) { // (of ATOK)
        name.remove_suffix(1);
    }
    for (const char *known : kPosTypes) {
        if (name == known) {
            return known;
        }
    }
    for (const auto &[other, mozc] : kOthers) {
        if (name == other) {
            return mozc;
        }
    }
    // か行五段, カ行五段, 一段動詞, サ変動詞.
    const std::string verb = [&] {
        const std::u32string plain = toU32(name);
        if (plain.size() == 4 && plain.ends_with(U"行五段")) {
            const char32_t row = plain[0] >= U'ぁ' && plain[0] <= U'ゖ' ? plain[0] + 0x60 : plain[0];
            return toU8(U"動詞" + std::u32string(1, row) + U"行五段");
        }
        return plain.size() == 4 && plain.ends_with(U"動詞") ? "動詞" + toU8(plain.substr(0, 2)) : std::string();
    }();
    return std::any_of(std::begin(kPosTypes), std::end(kPosTypes), [&](const char *known) { return verb == known; })
               ? verb
               : std::string(name);
}

std::optional<std::vector<UserWord>>
wordsFrom(const std::filesystem::path &file,
          const std::function<std::optional<std::string>(const std::string &)> &shiftJis) {
    auto bytes = fileContents(file);
    if (!bytes) {
        return std::nullopt;
    }
    const std::string name = toU8Path(file.filename());
    if (name.ends_with(".db")) {
        auto words = mozcWords(*bytes);
        return words && !words->empty() ? std::move(words) : std::nullopt;
    }
    UserDictionary dictionary;
    if (!dictionary.assign(*bytes)) {
        const auto text = shiftJis ? shiftJis(*bytes) : std::nullopt;
        if (!text || !dictionary.assign(*text)) {
            return std::nullopt;
        }
    }
    auto words = dictionary.words();
    for (UserWord &word : words) {
        word.pos = mozcPosOf(word.pos);
    }
    return words.empty() ? std::nullopt : std::optional(std::move(words));
}

std::vector<MozcDictionary> mozcDictionaries() {
    namespace fs = std::filesystem;
    std::vector<MozcDictionary> out;
    const auto add = [&out](const char *name, const fs::path &folder) {
        std::error_code ec;
        const fs::path file = folder / "user_dictionary.db";
        if (fs::is_regular_file(file, ec) && fs::file_size(file, ec) > 0) {
            out.push_back({name, file});
        }
    };
#ifdef _WIN32
    PWSTR found = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppDataLow, 0, nullptr, &found))) {
        const fs::path low(found);
        add("Google 日本語入力", low / L"Google" / L"Google Japanese Input");
        add("Mozc", low / L"Mozc");
    }
    CoTaskMemFree(found);
#else
    const char *config = std::getenv("XDG_CONFIG_HOME"), *home = std::getenv("HOME");
    if (config && *config) {
        add("Mozc", fs::path(config) / "mozc");
    } else if (home && *home) {
        add("Mozc", fs::path(home) / ".config" / "mozc");
    }
    if (out.empty() && home && *home) {
        add("Mozc", fs::path(home) / ".mozc");
    }
#endif
    return out;
}

} // namespace aster
