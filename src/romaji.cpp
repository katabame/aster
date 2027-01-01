#include "romaji.h"

#include "utf8.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <tuple>

namespace aster {

namespace {

bool isVowel(char c) {
    return c == 'a' || c == 'i' || c == 'u' || c == 'e' || c == 'o';
}

bool isConsonant(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) && !isVowel(c);
}

// Keys as they are typed: printable ASCII.
bool isTypable(std::string_view keys) {
    return std::all_of(keys.begin(), keys.end(), [](char c) { return c > 0x20 && c < 0x7F; });
}

} // namespace

RomajiProblem romajiProblem(const RomajiRule &rule) {
    const auto &[keys, kana, next] = rule;
    if (keys.empty()) {
        return RomajiProblem::NoKeys;
    }
    // (Mozc's {special keys} are not typed.)
    if (!isTypable(keys) || (keys.size() > 1 && keys.find('{') != std::string::npos) ||
        std::any_of(keys.begin(), keys.end(), [](char c) { return c >= 'A' && c <= 'Z'; })) {
        return RomajiProblem::Keys;
    }
    if (kana.empty() && next.empty()) {
        return RomajiProblem::Nothing;
    }
    if (!isTypable(next)) {
        return RomajiProblem::Next;
    }
    return next.size() >= keys.size() ? RomajiProblem::LongNext : RomajiProblem::None;
}

RomajiRule parseRomajiRule(std::string_view line) {
    if (!line.empty() && line.back() == '\r') {
        line.remove_suffix(1);
    }
    RomajiRule rule;
    if (line.find('\t') == std::string_view::npos) {
        return rule;
    }
    for (std::string *field : {&rule.keys, &rule.kana, &rule.next}) {
        const size_t tab = line.find('\t');
        *field = line.substr(0, tab);
        line.remove_prefix(tab == std::string_view::npos ? line.size() : tab + 1);
    }
    std::u32string kana = toU32(rule.kana);
    std::replace(kana.begin(), kana.end(), U'ヴ', U'ゔ'); // readings are hiragana
    rule.kana = toU8(kana);
    return rule;
}

void RomajiTable::add(const std::string &keys, std::u32string kana, std::string next) {
    rules_[keys] = {std::move(kana), std::move(next)};
    for (size_t len = 1; len < keys.size(); ++len) {
        prefixes_.insert(keys.substr(0, len));
    }
}

const RomajiTable &RomajiTable::standard() {
    static const RomajiTable table = [] {
        RomajiTable t;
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
        for (const auto &[keys, kana] : entries) {
            t.add(keys, kana);
        }
        return t;
    }();
    return table;
}

std::shared_ptr<const RomajiTable> RomajiTable::load(const std::string &path,
                                                     bool keepRepeats) {
    const auto text = fileContents(pathFromUtf8(path));
    auto table = text ? parse(*text) : nullptr;
    if (table && keepRepeats) {
        auto keeping = std::make_shared<RomajiTable>(*table);
        keeping->keepRepeats();
        keeping->identify();
        return keeping;
    }
    return table;
}

void RomajiTable::identify() {
    std::uint32_t hash = 2166136261U; // (FNV-1a)
    auto add = [&hash](std::string_view text) {
        for (const char c : text) {
            hash = (hash ^ static_cast<unsigned char>(c)) * 16777619U;
        }
        hash = (hash ^ 0xFFU) * 16777619U;
    };
    for (const RomajiRule &rule : rules()) { // (in the order of their keys)
        add(rule.keys);
        add(rule.kana);
        add(rule.next);
    }
    add(kept_);
    id_ = std::max(hash, 1U);
}

void RomajiTable::keepRepeats() {
    for (char c = 'a'; c <= 'z'; ++c) {
        if (!isConsonant(c) || c == 'n') {
            continue;
        }
        // (A table that stands on its own says it in a rule: ww<TAB>っ<TAB>w.)
        const std::string one(1, c);
        const auto rule = rules_.find(one + c);
        if (rule == rules_.end() ? implicitRules_
                                 : rule->second.kana == U"っ" && rule->second.next == one &&
                                       !rules_.count(one)) {
            if (rule != rules_.end()) {
                rules_.erase(rule);
            }
            kept_ += c;
        }
    }
}

std::shared_ptr<const RomajiTable> RomajiTable::standardKeepingRepeats() {
    static const auto table = [] {
        auto t = std::make_shared<RomajiTable>(standard());
        t->keepRepeats();
        return t;
    }();
    return table;
}

std::shared_ptr<const RomajiTable> RomajiTable::parse(std::string_view text) {
    if (text.substr(0, 3) == "\xEF\xBB\xBF") {
        text.remove_prefix(3);
    }
    if (checkUtf8(text) != Utf8State::Valid) {
        return nullptr;
    }
    RomajiTable own;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        const RomajiRule rule = parseRomajiRule(line);
        if (romajiProblem(rule) == RomajiProblem::None) {
            own.add(rule.keys, toU32(rule.kana), rule.next);
        }
    }
    if (own.rules_.empty()) {
        return nullptr;
    }
    for (const char *vowel : {"a", "i", "u", "e", "o"}) {
        if (!own.rules_.count(vowel)) {
            auto table = std::make_shared<RomajiTable>(standard());
            for (auto &[keys, rule] : own.rules_) {
                table->add(keys, std::move(rule.kana), std::move(rule.next));
            }
            table->identify();
            return table;
        }
    }
    own.implicitRules_ = false;
    own.identify();
    return std::make_shared<RomajiTable>(std::move(own));
}

std::shared_ptr<const RomajiTable>
RomajiTable::withSymbols(const std::vector<std::pair<char, char32_t>> &symbols) const {
    auto table = std::make_shared<RomajiTable>(*this);
    for (const auto &[key, symbol] : symbols) {
        const std::string keys(1, key);
        const auto own = rules_.find(keys);
        const auto usual = standard().rules_.find(keys);
        if (own == rules_.end() ||
            (usual != standard().rules_.end() && own->second.kana == usual->second.kana)) {
            table->add(keys, std::u32string(1, symbol));
        }
    }
    return table;
}

std::vector<RomajiRule> RomajiTable::rules() const {
    std::map<std::string, RomajiRule> all;
    for (const auto &[keys, rule] : rules_) {
        all[keys] = {keys, toU8(rule.kana), rule.next};
    }
    if (implicitRules_) {
        for (char c = 'a'; c <= 'z'; ++c) {
            if (c == 'n') {
                all.try_emplace("n", RomajiRule{"n", "ん", ""});
            } else if (isConsonant(c) && !rules_.count(std::string(1, c))) {
                // (One with a rule of its own is never doubled: see feed.)
                const std::string twice(2, c);
                all.try_emplace(twice, RomajiRule{twice, "っ", std::string(1, c)});
            }
        }
    }
    std::vector<RomajiRule> rules;
    for (auto &[keys, rule] : all) {
        rules.push_back(std::move(rule));
    }
    return rules;
}

std::string RomajiTable::keysFor(std::u32string_view kana) const {
    auto rank = [](const std::string &keys) { // (few type し with a c, or く with a q)
        const bool rare = !keys.empty() && (keys.front() == 'c' || keys.front() == 'q');
        return std::tuple(keys.size(), rare, keys);
    };
    std::string best;
    for (const auto &[keys, rule] : rules_) {
        if (rule.kana == kana && rule.next.empty() && (best.empty() || rank(keys) < rank(best))) {
            best = keys;
        }
    }
    return best;
}

std::string RomajiTable::keysForText(std::u32string_view kana) const {
    std::string out;
    bool doubled = false; // a っ before this
    for (size_t i = 0; i < kana.size();) {
        if (kana[i] == U'っ' && !doubled && i + 1 < kana.size()) {
            doubled = true;
            ++i;
            continue;
        }
        size_t length = kana[i] == U'ん' ? 1 : std::min<size_t>(kana.size() - i, 3);
        std::string keys = kana[i] == U'ん' ? "nn" : "";
        for (; keys.empty() && length > 0; length -= keys.empty()) {
            keys = keysFor(kana.substr(i, length)); // (きょ before き)
        }
        if (keys.empty()) {
            return {};
        }
        if (doubled) {
            const bool consonant = std::string_view("aiueon").find(keys.front()) == std::string_view::npos;
            out += consonant && keys.front() >= 'a' && keys.front() <= 'z' ? std::string(1, keys.front())
                                                                             : keysFor(U"っ");
        }
        doubled = false;
        out += keys;
        i += length;
    }
    std::string pending;
    std::u32string made; // (a table of the user's may have other rules)
    for (const char c : out) {
        made += feed(pending, c);
    }
    return pending.empty() && made == kana ? out : std::string();
}

bool RomajiTable::accepts(char c) const {
    if (std::isalpha(static_cast<unsigned char>(c))) {
        return true;
    }
    const std::string s(1, c);
    return rules_.count(s) || prefixes_.count(s);
}

bool RomajiTable::continues(const std::string &pending, char c) const {
    if (pending.empty()) {
        return false;
    }
    std::string s = pending;
    s.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return rules_.count(s) || prefixes_.count(s);
}

bool RomajiTable::takeLongest(std::string &pending, std::u32string &out) const {
    for (size_t length = pending.size(); length > 0; --length) {
        if (const auto it = rules_.find(pending.substr(0, length)); it != rules_.end()) {
            out += it->second.kana;
            pending.replace(0, length, it->second.next);
            return true;
        }
    }
    return false;
}

std::u32string RomajiTable::feed(std::string &pending, char c) const {
    std::u32string out;
    pending.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));

    while (!pending.empty()) {
        if (prefixes_.count(pending)) {
            // Wait for more input (e.g. "n" may become "na").
            break;
        }
        if (const auto it = rules_.find(pending); it != rules_.end()) {
            out += it->second.kana;
            pending = it->second.next; // goes on with the next key
            break;
        }
        // No match. A shorter rule that was waiting for more ("n" → ん in a
        // table that has it), then the sokuon / hatsuon heuristics.
        if (takeLongest(pending, out)) {
            continue;
        }
        if (pending.size() >= 2) {
            const char a = pending[0];
            const char b = pending[1];
            if (a == b && kept_.find(a) != std::string::npos) {
                const size_t run = std::min(pending.find_first_not_of(a), pending.size());
                if (run == pending.size()) {
                    break; // what it is depends on how many there are
                }
                const std::string rest = pending.substr(run - 1);
                if (run == 2 && (rules_.count(rest) || prefixes_.count(rest))) {
                    out += U'っ';
                } else {
                    out.append(run - 1, static_cast<char32_t>(a));
                }
                pending = rest;
                continue;
            }
            if (implicitRules_ && a == b && isConsonant(a) && a != 'n') {
                out += U"っ";
                pending.erase(0, 1);
                continue;
            }
            if (implicitRules_ && a == 'n' && b != 'y' && b != '\'' && !isVowel(b)) {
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

std::u32string RomajiTable::flush(std::string &pending) const {
    std::u32string out;
    while (!pending.empty()) {
        if (takeLongest(pending, out)) {
            continue;
        }
        if (implicitRules_ && pending == "n") {
            out += U'ん';
            pending.clear();
            break;
        }
        out.push_back(static_cast<char32_t>(static_cast<unsigned char>(pending[0])));
        pending.erase(0, 1);
    }
    return out;
}

} // namespace aster
