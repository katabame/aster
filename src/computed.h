#pragma once

#include <ctime>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// A candidate worked out from the reading instead of looked up.
struct Computed {
    std::string text;
    std::string comment;
    // What it is, if there are several ways to write it (date), and which of them this
    // is (y/m/d): Forms remembers those that were chosen.
    std::string_view kind = {};
    std::string_view form = {};
};

// Dates and times (きょう → 2026/12/16, いま → 14:05, けいろうのひ → the next one)
// at `now`, local time. A date that is a holiday says so in its comment.
std::vector<Computed> dateCandidates(std::u32string_view reading, const std::tm &now);

// A day told by how far it is or by its week (3にちご, みっかまえ,
// 3えいぎょうびご, らいしゅうのげつようび, らいげつまつ), and a year of the
// western calendar or of an era in the other (2026ねん → 令和8年).
std::vector<Computed> relativeDateCandidates(std::u32string_view reading, const std::tm &now);

// A day that was typed in digits (12/25 → 12月25日), and how far it is
// (12/31まで → あと8日).
std::vector<Computed> typedDateCandidates(std::u32string_view reading, const std::tm &now);

// A time told by how far it is (30ぷんご → 15:05), and the time between two
// (14:35-15:10 → 35分).
std::vector<Computed> timeCandidates(std::u32string_view reading, const std::tm &now);

// A day and a time of it (あしたの21じ → 2027/01/01 21:00, 1月1日（金）21時), for Discord also
// as what it shows everyone in their own time (<t:1798804800:F>).
std::vector<Computed> momentCandidates(std::u32string_view reading, const std::tm &now,
                                       bool discord = false);

// The time elsewhere now (にゅーよーくのいま), and what a time there is here (ろんどんの9じ).
std::vector<Computed> worldTimeCandidates(std::u32string_view reading, const std::tm &now);

// How old somebody is who was born then (1985ねんうまれ), and the animal of a year (2027ねんのえと).
std::vector<Computed> ageCandidates(std::u32string_view reading, const std::tm &now);

// A price with something taken off (1000えんの3わりびき → 700円), and with or without the
// consumption tax (1000えんぜいこみ → 1,100円).
std::vector<Computed> priceCandidates(std::u32string_view reading);

// The seconds since 1970 (unixtime), and new identifiers (uuid). `text` is what was
// typed or its reading.
std::vector<Computed> unixTimeCandidates(std::string_view text, const std::tm &now);
std::vector<Computed> uuidCandidates(std::string_view text);

// An amount in other units (5km → 3.107mi, 100f → 37.78℃). `text` is what was
// typed or its reading (30つぼ → 99.17㎡).
std::vector<Computed> unitCandidates(std::string_view text);

// A phrase of the user's dictionary with {date}, {time}, {br}, ... filled in.
// nullopt when it has none of these. `behind`: how many characters are to be right of the
// caret once it is typed (of what follows {cursor}).
std::optional<std::string> expandTemplate(const std::string &text, const std::tm &now,
                                          size_t *behind = nullptr);

// A blank of a phrase, by what there is between {? and }: 名前, 名前=田中 (that is in it until
// something is typed), 敬称=様|さん|御中 (one of them is to be chosen).
struct PhraseBlank {
    std::string name;
    std::vector<std::string> choices;
};
PhraseBlank blankOf(std::string_view mark);
// What stands for {clipboard} until the phrase is put in.
inline constexpr const char *kClipboardShown = "〔クリップボード〕";

// The value of a formula ending in "=" (12*3= → 36).
std::vector<Computed> calculatorCandidates(std::u32string_view reading);

// The same with numbers as programs have them, by the keys that were typed (0xff= → 255).
std::vector<Computed> baseCandidates(std::string_view text);
// Hours and minutes (9:00+1:30= → 10:30), and days (2026/12/31-2026/12/16= → 15日,
// 2026/12/16+100=).
std::vector<Computed> clockCandidates(std::u32string_view reading);
std::vector<Computed> dayFormulaCandidates(std::u32string_view reading, const std::tm &now);

// How many "(" are missing at the start of what would be a formula with them
// (1+2)/4= → 1). 0: none, or it is no formula anyway.
size_t missingBrackets(std::u32string_view reading);

// Other ways to write a number (1234 → 1,234, 千二百三十四).
std::vector<Computed> numberCandidates(std::u32string_view reading);

// Other ways to write a date, a time, a year, a number (with what is counted) or an amount
// that stands in a text: 2026/12/27, 令和8年12月27日, 午後2時, 1234円, 千二百, 5km. Empty if
// `text` is not one of them, as a whole.
std::vector<Computed> rewritings(std::string_view text, const std::tm &now);
// Of several numbers their sum (the first, by this name) and their mean.
std::vector<Computed> sumWritings(std::string_view text);
inline constexpr const char *kSumName = "合計";

// The seven digits of a postal code typed as 1000001 or 100-0001, or empty.
std::string postalCode(std::u32string_view reading);

// The local time now.
std::tm localTime();

} // namespace aster
