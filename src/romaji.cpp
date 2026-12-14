#include "romaji.h"

#include "utf8.h"

#include <cctype>
#include <unordered_map>
#include <unordered_set>

namespace aster {

namespace {

struct Table {
    std::unordered_map<std::string, std::u32string> map;
    std::unordered_set<std::string> prefixes; // proper prefixes of keys

    Table() {
        const std::pair<const char *, const char32_t *> entries[] = {
            // vowels
            {"a", U"あ"}, {"i", U"い"}, {"u", U"う"}, {"e", U"え"}, {"o", U"お"},
            {"yi", U"い"}, {"ye", U"いぇ"}, {"wu", U"う"}, {"whu", U"う"},
            {"wha", U"うぁ"}, {"whi", U"うぃ"}, {"whe", U"うぇ"}, {"who", U"うぉ"},
            {"wi", U"うぃ"}, {"we", U"うぇ"},
            // k
            {"ka", U"か"}, {"ki", U"き"}, {"ku", U"く"}, {"ke", U"け"}, {"ko", U"こ"},
            {"ca", U"か"}, {"cu", U"く"}, {"co", U"こ"}, {"qu", U"く"},
            {"kya", U"きゃ"}, {"kyi", U"きぃ"}, {"kyu", U"きゅ"}, {"kye", U"きぇ"}, {"kyo", U"きょ"},
            {"qa", U"くぁ"}, {"qi", U"くぃ"}, {"qe", U"くぇ"}, {"qo", U"くぉ"},
            {"kwa", U"くぁ"}, {"qwa", U"くぁ"},
            // g
            {"ga", U"が"}, {"gi", U"ぎ"}, {"gu", U"ぐ"}, {"ge", U"げ"}, {"go", U"ご"},
            {"gya", U"ぎゃ"}, {"gyi", U"ぎぃ"}, {"gyu", U"ぎゅ"}, {"gye", U"ぎぇ"}, {"gyo", U"ぎょ"},
            {"gwa", U"ぐぁ"},
            // s
            {"sa", U"さ"}, {"si", U"し"}, {"shi", U"し"}, {"su", U"す"}, {"se", U"せ"}, {"so", U"そ"},
            {"ci", U"し"}, {"ce", U"せ"},
            {"sya", U"しゃ"}, {"syi", U"しぃ"}, {"syu", U"しゅ"}, {"sye", U"しぇ"}, {"syo", U"しょ"},
            {"sha", U"しゃ"}, {"shu", U"しゅ"}, {"she", U"しぇ"}, {"sho", U"しょ"},
            // z / j
            {"za", U"ざ"}, {"zi", U"じ"}, {"zu", U"ず"}, {"ze", U"ぜ"}, {"zo", U"ぞ"},
            {"ji", U"じ"},
            {"zya", U"じゃ"}, {"zyi", U"じぃ"}, {"zyu", U"じゅ"}, {"zye", U"じぇ"}, {"zyo", U"じょ"},
            {"ja", U"じゃ"}, {"ju", U"じゅ"}, {"je", U"じぇ"}, {"jo", U"じょ"},
            {"jya", U"じゃ"}, {"jyi", U"じぃ"}, {"jyu", U"じゅ"}, {"jye", U"じぇ"}, {"jyo", U"じょ"},
            // t
            {"ta", U"た"}, {"ti", U"ち"}, {"chi", U"ち"}, {"tu", U"つ"}, {"tsu", U"つ"},
            {"te", U"て"}, {"to", U"と"},
            {"tya", U"ちゃ"}, {"tyi", U"ちぃ"}, {"tyu", U"ちゅ"}, {"tye", U"ちぇ"}, {"tyo", U"ちょ"},
            {"cha", U"ちゃ"}, {"chu", U"ちゅ"}, {"che", U"ちぇ"}, {"cho", U"ちょ"},
            {"cya", U"ちゃ"}, {"cyi", U"ちぃ"}, {"cyu", U"ちゅ"}, {"cye", U"ちぇ"}, {"cyo", U"ちょ"},
            {"tsa", U"つぁ"}, {"tsi", U"つぃ"}, {"tse", U"つぇ"}, {"tso", U"つぉ"},
            {"tha", U"てゃ"}, {"thi", U"てぃ"}, {"thu", U"てゅ"}, {"the", U"てぇ"}, {"tho", U"てょ"},
            {"twu", U"とぅ"},
            // d
            {"da", U"だ"}, {"di", U"ぢ"}, {"du", U"づ"}, {"de", U"で"}, {"do", U"ど"},
            {"dya", U"ぢゃ"}, {"dyi", U"ぢぃ"}, {"dyu", U"ぢゅ"}, {"dye", U"ぢぇ"}, {"dyo", U"ぢょ"},
            {"dha", U"でゃ"}, {"dhi", U"でぃ"}, {"dhu", U"でゅ"}, {"dhe", U"でぇ"}, {"dho", U"でょ"},
            {"dwu", U"どぅ"},
            // n
            {"na", U"な"}, {"ni", U"に"}, {"nu", U"ぬ"}, {"ne", U"ね"}, {"no", U"の"},
            {"nya", U"にゃ"}, {"nyi", U"にぃ"}, {"nyu", U"にゅ"}, {"nye", U"にぇ"}, {"nyo", U"にょ"},
            {"nn", U"ん"}, {"xn", U"ん"}, {"n'", U"ん"},
            // h
            {"ha", U"は"}, {"hi", U"ひ"}, {"hu", U"ふ"}, {"fu", U"ふ"}, {"he", U"へ"}, {"ho", U"ほ"},
            {"hya", U"ひゃ"}, {"hyi", U"ひぃ"}, {"hyu", U"ひゅ"}, {"hye", U"ひぇ"}, {"hyo", U"ひょ"},
            {"fa", U"ふぁ"}, {"fi", U"ふぃ"}, {"fe", U"ふぇ"}, {"fo", U"ふぉ"},
            {"fya", U"ふゃ"}, {"fyu", U"ふゅ"}, {"fyo", U"ふょ"},
            // b
            {"ba", U"ば"}, {"bi", U"び"}, {"bu", U"ぶ"}, {"be", U"べ"}, {"bo", U"ぼ"},
            {"bya", U"びゃ"}, {"byi", U"びぃ"}, {"byu", U"びゅ"}, {"bye", U"びぇ"}, {"byo", U"びょ"},
            // p
            {"pa", U"ぱ"}, {"pi", U"ぴ"}, {"pu", U"ぷ"}, {"pe", U"ぺ"}, {"po", U"ぽ"},
            {"pya", U"ぴゃ"}, {"pyi", U"ぴぃ"}, {"pyu", U"ぴゅ"}, {"pye", U"ぴぇ"}, {"pyo", U"ぴょ"},
            // v
            {"va", U"ゔぁ"}, {"vi", U"ゔぃ"}, {"vu", U"ゔ"}, {"ve", U"ゔぇ"}, {"vo", U"ゔぉ"},
            {"vya", U"ゔゃ"}, {"vyu", U"ゔゅ"}, {"vyo", U"ゔょ"},
            // m
            {"ma", U"ま"}, {"mi", U"み"}, {"mu", U"む"}, {"me", U"め"}, {"mo", U"も"},
            {"mya", U"みゃ"}, {"myi", U"みぃ"}, {"myu", U"みゅ"}, {"mye", U"みぇ"}, {"myo", U"みょ"},
            // y
            {"ya", U"や"}, {"yu", U"ゆ"}, {"yo", U"よ"},
            // r / l-less
            {"ra", U"ら"}, {"ri", U"り"}, {"ru", U"る"}, {"re", U"れ"}, {"ro", U"ろ"},
            {"rya", U"りゃ"}, {"ryi", U"りぃ"}, {"ryu", U"りゅ"}, {"rye", U"りぇ"}, {"ryo", U"りょ"},
            // w
            {"wa", U"わ"}, {"wo", U"を"}, {"wyi", U"ゐ"}, {"wye", U"ゑ"},
            // small kana
            {"xa", U"ぁ"}, {"xi", U"ぃ"}, {"xu", U"ぅ"}, {"xe", U"ぇ"}, {"xo", U"ぉ"},
            {"la", U"ぁ"}, {"li", U"ぃ"}, {"lu", U"ぅ"}, {"le", U"ぇ"}, {"lo", U"ぉ"},
            {"lyi", U"ぃ"}, {"xyi", U"ぃ"}, {"lye", U"ぇ"}, {"xye", U"ぇ"},
            {"xya", U"ゃ"}, {"xyu", U"ゅ"}, {"xyo", U"ょ"},
            {"lya", U"ゃ"}, {"lyu", U"ゅ"}, {"lyo", U"ょ"},
            {"xtu", U"っ"}, {"ltu", U"っ"}, {"xtsu", U"っ"}, {"ltsu", U"っ"},
            {"xwa", U"ゎ"}, {"lwa", U"ゎ"}, {"xka", U"ゕ"}, {"lka", U"ゕ"},
            {"xke", U"ゖ"}, {"lke", U"ゖ"},
            // symbols
            {"-", U"ー"}, {",", U"、"}, {".", U"。"}, {"[", U"「"}, {"]", U"」"},
            {"!", U"！"}, {"?", U"？"}, {"~", U"〜"}, {"/", U"・"},
            {"z,", U"‥"}, {"z.", U"…"}, {"z/", U"・"}, {"z-", U"〜"},
            {"zh", U"←"}, {"zj", U"↓"}, {"zk", U"↑"}, {"zl", U"→"},
            {"z[", U"『"}, {"z]", U"』"},
        };
        for (const auto &[k, v] : entries) {
            std::string key(k);
            map.emplace(key, std::u32string(v));
            for (size_t len = 1; len < key.size(); ++len) {
                prefixes.insert(key.substr(0, len));
            }
        }
    }
};

const Table &table() {
    static const Table t;
    return t;
}

bool isVowel(char c) {
    return c == 'a' || c == 'i' || c == 'u' || c == 'e' || c == 'o';
}

bool isConsonant(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) && !isVowel(c);
}

} // namespace

bool Romaji::accepts(char c) {
    if (std::isalpha(static_cast<unsigned char>(c))) {
        return true;
    }
    const auto &t = table();
    std::string s(1, c);
    return t.map.count(s) || t.prefixes.count(s);
}

bool Romaji::continues(const std::string &pending, char c) {
    if (pending.empty()) {
        return false;
    }
    const auto &t = table();
    std::string s = pending;
    s.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return t.map.count(s) || t.prefixes.count(s);
}

std::u32string Romaji::feed(std::string &pending, char c) {
    const auto &t = table();
    std::u32string out;
    pending.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));

    while (!pending.empty()) {
        const bool exact = t.map.count(pending) > 0;
        const bool prefix = t.prefixes.count(pending) > 0;
        if (prefix) {
            // Wait for more input (e.g. "n" may become "na").
            // "nn" is both exact and handled below; nothing else is ambiguous.
            break;
        }
        if (exact) {
            out += t.map.at(pending);
            pending.clear();
            break;
        }
        // No match. Handle sokuon / hatsuon heuristics.
        if (pending.size() >= 2) {
            const char a = pending[0];
            const char b = pending[1];
            if (a == b && isConsonant(a) && a != 'n') {
                out += U"っ";
                pending.erase(0, 1);
                continue;
            }
            if (a == 'n' && b != 'y' && b != '\'' && !isVowel(b)) {
                out += U"ん";
                pending.erase(0, 1);
                continue;
            }
        }
        // Emit the first character as is and retry with the rest.
        out.push_back(static_cast<char32_t>(static_cast<unsigned char>(pending[0])));
        pending.erase(0, 1);
    }
    return out;
}

std::u32string Romaji::flush(std::string &pending) {
    std::u32string out;
    if (pending == "n") {
        out = U"ん";
    } else if (!pending.empty()) {
        const auto &t = table();
        if (auto it = t.map.find(pending); it != t.map.end()) {
            out = it->second;
        } else {
            out = toU32(pending);
        }
    }
    pending.clear();
    return out;
}

} // namespace aster
