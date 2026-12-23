#include "conjugation.h"

#include <array>

namespace aster {

namespace {

struct Verb {
    char type;
    // As VerbForm has them; "-": none.
    std::array<std::u32string_view, kVerbForms> endings;
};

constexpr std::u32string_view kNone = U"-";

constexpr Verb kVerbs[] = {
    {'1', {U"る", U"", U"", U"", U"", U"られ", U"させ", U"られ", U"れ", U"よう", U"る"}},
    {'k', {U"く", U"き", U"い", U"か", U"か", U"かれ", U"かせ", U"け", U"け", U"こう", U"く"}},
    {'q', {U"く", U"き", U"っ", U"か", U"か", U"かれ", U"かせ", U"け", U"け", U"こう", U"く"}},
    {'g', {U"ぐ", U"ぎ", U"い", U"が", U"が", U"がれ", U"がせ", U"げ", U"げ", U"ごう", U"ぐ"}},
    {'s', {U"す", U"し", U"し", U"さ", U"さ", U"され", U"させ", U"せ", U"せ", U"そう", U"す"}},
    {'t', {U"つ", U"ち", U"っ", U"た", U"た", U"たれ", U"たせ", U"て", U"て", U"とう", U"つ"}},
    {'n', {U"ぬ", U"に", U"ん", U"な", U"な", U"なれ", U"なせ", U"ね", U"ね", U"のう", U"ぬ"}},
    {'b', {U"ぶ", U"び", U"ん", U"ば", U"ば", U"ばれ", U"ばせ", U"べ", U"べ", U"ぼう", U"ぶ"}},
    {'m', {U"む", U"み", U"ん", U"ま", U"ま", U"まれ", U"ませ", U"め", U"め", U"もう", U"む"}},
    {'r', {U"る", U"り", U"っ", U"ら", U"ら", U"られ", U"らせ", U"れ", U"れ", U"ろう", U"る"}},
    // (い only before ます: いらっしゃいます, いらっしゃりながら)
    {'l', {U"る", U"い", U"っ", U"ら", U"ら", kNone, kNone, kNone, U"れ", kNone, U"る"}},
    {'w', {U"う", U"い", U"っ", U"わ", U"わ", U"われ", U"わせ", U"え", U"え", U"おう", U"う"}},
    {'u', {U"う", U"い", U"う", U"わ", U"わ", U"われ", U"わせ", U"え", U"え", U"おう", U"う"}},
    {'C', {U"くる", U"き", U"き", U"こ", U"こ", U"こられ", U"こさせ", U"こられ", U"くれ", U"こよう",
           U"くる"}},
    {'S', {U"する", U"し", U"し", U"し", U"せ", U"され", U"させ", U"でき", U"すれ", U"しよう", U"す"}},
    {'a', {U"する", U"し", U"し", U"さ", U"さ", U"され", U"させ", U"せ", U"すれ", U"そう", U"す"}},
    {'d', {U"する", U"し", U"し", U"し", U"せ", U"せられ", U"させ", kNone, U"すれ", U"しよう", U"す"}},
    {'e', {U"する", U"し", U"し", U"し", U"せ", U"され", U"させ", kNone, U"すれ", U"しよう", U"す"}},
    {'Z', {U"ずる", U"じ", U"じ", U"じ", U"じ", U"じられ", U"じさせ", U"じられ", U"じれ", U"じよう",
           U"ず"}},
};

struct Other {
    std::string_view types;
    VerbForm form;
    std::u32string_view ending;
};

constexpr Other kOthers[] = {
    {"l", VerbForm::Continuative, U"り"},
    {"S", VerbForm::Potential, U"出来"},
    {"ae", VerbForm::Passive, U"せられ"}, // 課せられる, 発される
    {"d", VerbForm::Passive, U"され"},
    {"a", VerbForm::Negative, U"し"}, // 属しない, 有さない
    {"de", VerbForm::Negative, U"さ"},
    {"a", VerbForm::Zu, U"せ"},
    {"de", VerbForm::Zu, U"さ"},
    {"a", VerbForm::Conditional, U"せ"}, // 愛せば
    {"Z", VerbForm::Zu, U"ぜ"},          // 応ぜず
    {"Z", VerbForm::Passive, U"ぜられ"},
    {"Z", VerbForm::Conditional, U"ずれ"},
    {"Sade", VerbForm::Should, U"する"}, // 検討するべき
    {"Z", VerbForm::Should, U"ずる"},
};

// The type that a verb without a potential is conjugated as.
char withPotential(char type) {
    constexpr std::string_view kWithout = "KGXTBMRW", kWith = "kgstbmrw";
    const size_t at = kWithout.find(type);
    return at == std::string_view::npos ? type : kWith[at];
}

} // namespace

std::optional<std::u32string_view> verbEnding(char type, VerbForm form) {
    if (withPotential(type) != type) {
        return form == VerbForm::Potential ? std::nullopt : verbEnding(withPotential(type), form);
    }
    for (const Verb &verb : kVerbs) {
        if (verb.type == type) {
            const std::u32string_view ending = verb.endings[static_cast<size_t>(form)];
            return ending == kNone ? std::nullopt : std::optional(ending);
        }
    }
    return std::nullopt;
}

std::vector<std::u32string_view> otherVerbEndings(char type, VerbForm form) {
    std::vector<std::u32string_view> found;
    for (const Other &other : kOthers) {
        if (other.form == form && other.types.find(type) != std::string_view::npos) {
            found.push_back(other.ending);
        }
    }
    return found;
}

bool isVoiced(char type) {
    return std::string_view("gnbm").find(withPotential(type)) != std::string_view::npos;
}

} // namespace aster
