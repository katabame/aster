#include "worldtime.h"

#include <iterator>

namespace aster {

namespace {

namespace chrono = std::chrono;

// When the clocks are an hour ahead.
enum class Summer {
    None,
    Europe,    // from the last Sunday of March to that of October, at 1:00 UTC
    America,   // from the second Sunday of March to the first of November, at 2:00 there
    Australia, // from the first Sunday of October to that of April, at 2:00 (without it)
    NewZealand // from the last Sunday of September to the first of April, the same
};

struct Place {
    const char *reading;
    const char *name;
    int offset; // minutes, without summer time
    Summer summer;
};

// Checked with the tz database (2026): not those that change their rules now and then.
constexpr int kHour = 60;
constexpr Place kPlaces[] = {
    {"にゅーよーく", "ニューヨーク", -5 * kHour, Summer::America},
    {"わしんとん", "ワシントン", -5 * kHour, Summer::America},
    {"ぼすとん", "ボストン", -5 * kHour, Summer::America},
    {"まいあみ", "マイアミ", -5 * kHour, Summer::America},
    {"とろんと", "トロント", -5 * kHour, Summer::America},
    {"しかご", "シカゴ", -6 * kHour, Summer::America},
    {"だらす", "ダラス", -6 * kHour, Summer::America},
    {"でんばー", "デンバー", -7 * kHour, Summer::America},
    {"ろさんぜるす", "ロサンゼルス", -8 * kHour, Summer::America},
    {"さんふらんしすこ", "サンフランシスコ", -8 * kHour, Summer::America},
    {"しあとる", "シアトル", -8 * kHour, Summer::America},
    {"らすべがす", "ラスベガス", -8 * kHour, Summer::America},
    {"ばんくーばー", "バンクーバー", -7 * kHour, Summer::None}, // (always ahead since March 2026)
    {"はわい", "ハワイ", -10 * kHour, Summer::None},
    {"ほのるる", "ホノルル", -10 * kHour, Summer::None},
    {"さんぱうろ", "サンパウロ", -3 * kHour, Summer::None},
    {"ろんどん", "ロンドン", 0, Summer::Europe},
    {"いぎりす", "イギリス", 0, Summer::Europe},
    {"ぱり", "パリ", 1 * kHour, Summer::Europe},
    {"ふらんす", "フランス", 1 * kHour, Summer::Europe},
    {"べるりん", "ベルリン", 1 * kHour, Summer::Europe},
    {"どいつ", "ドイツ", 1 * kHour, Summer::Europe},
    {"ろーま", "ローマ", 1 * kHour, Summer::Europe},
    {"いたりあ", "イタリア", 1 * kHour, Summer::Europe},
    {"まどりーど", "マドリード", 1 * kHour, Summer::Europe},
    {"おらんだ", "オランダ", 1 * kHour, Summer::Europe},
    {"すいす", "スイス", 1 * kHour, Summer::Europe},
    {"すとっくほるむ", "ストックホルム", 1 * kHour, Summer::Europe},
    {"へるしんき", "ヘルシンキ", 2 * kHour, Summer::Europe},
    {"もすくわ", "モスクワ", 3 * kHour, Summer::None},
    {"いすたんぶーる", "イスタンブール", 3 * kHour, Summer::None},
    {"どばい", "ドバイ", 4 * kHour, Summer::None},
    {"いんど", "インド", 5 * kHour + 30, Summer::None},
    {"でりー", "デリー", 5 * kHour + 30, Summer::None},
    {"ばんこく", "バンコク", 7 * kHour, Summer::None},
    {"べとなむ", "ベトナム", 7 * kHour, Summer::None},
    {"はのい", "ハノイ", 7 * kHour, Summer::None},
    {"じゃかるた", "ジャカルタ", 7 * kHour, Summer::None},
    {"しんがぽーる", "シンガポール", 8 * kHour, Summer::None},
    {"まれーしあ", "マレーシア", 8 * kHour, Summer::None},
    {"ふぃりぴん", "フィリピン", 8 * kHour, Summer::None},
    {"ほんこん", "香港", 8 * kHour, Summer::None},
    {"たいわん", "台湾", 8 * kHour, Summer::None},
    {"たいぺい", "台北", 8 * kHour, Summer::None},
    {"ちゅうごく", "中国", 8 * kHour, Summer::None},
    {"ぺきん", "北京", 8 * kHour, Summer::None},
    {"しゃんはい", "上海", 8 * kHour, Summer::None},
    {"かんこく", "韓国", 9 * kHour, Summer::None},
    {"そうる", "ソウル", 9 * kHour, Summer::None},
    {"にほん", "日本", 9 * kHour, Summer::None},
    {"とうきょう", "東京", 9 * kHour, Summer::None},
    {"しどにー", "シドニー", 10 * kHour, Summer::Australia},
    {"めるぼるん", "メルボルン", 10 * kHour, Summer::Australia},
    {"にゅーじーらんど", "ニュージーランド", 12 * kHour, Summer::NewZealand},
    {"おーくらんど", "オークランド", 12 * kHour, Summer::NewZealand},
    {"きょうていせかいじ", "協定世界時", 0, Summer::None},
};

chrono::sys_seconds sunday(chrono::year year, unsigned month, unsigned index, int hour) {
    const auto day = index == 0
                         ? chrono::sys_days(year / chrono::month(month) / chrono::Sunday[chrono::last])
                         : chrono::sys_days(year / chrono::month(month) / chrono::Sunday[index]);
    return day + chrono::hours(hour);
}

} // namespace

std::optional<WorldPlace> takeWorldPlace(std::string_view &text) {
    const Place *found = nullptr;
    size_t length = 0;
    for (const Place &place : kPlaces) {
        const std::string_view reading = place.reading;
        if (reading.size() > length && text.starts_with(reading)) {
            found = &place;
            length = reading.size();
        }
    }
    if (!found) {
        return std::nullopt;
    }
    text.remove_prefix(length);
    return WorldPlace{found->name, static_cast<size_t>(found - std::begin(kPlaces))};
}

int worldOffset(const WorldPlace &place, chrono::sys_seconds at) {
    const Place &its = kPlaces[place.index];
    // (By the clocks without summer time, in all but Europe.)
    const auto shown = at + chrono::minutes(its.offset);
    const chrono::year year =
        chrono::year_month_day(chrono::floor<chrono::days>(shown)).year();
    bool ahead = false;
    switch (its.summer) {
    case Summer::None: break;
    case Summer::Europe: ahead = at >= sunday(year, 3, 0, 1) && at < sunday(year, 10, 0, 1); break;
    case Summer::America: // (2:00 of summer time is 1:00 without it)
        ahead = shown >= sunday(year, 3, 2, 2) && shown < sunday(year, 11, 1, 1);
        break;
    case Summer::Australia:
        ahead = shown >= sunday(year, 10, 1, 2) || shown < sunday(year, 4, 1, 2);
        break;
    case Summer::NewZealand:
        ahead = shown >= sunday(year, 9, 0, 2) || shown < sunday(year, 4, 1, 2);
        break;
    }
    return its.offset + (ahead ? 60 : 0);
}

chrono::sys_seconds worldMoment(const WorldPlace &place, chrono::sys_seconds shown) {
    const auto guess = shown - chrono::minutes(kPlaces[place.index].offset);
    const auto at = shown - chrono::minutes(worldOffset(place, guess));
    // (Near the change the guess may be on the other side of it.)
    return shown - chrono::minutes(worldOffset(place, at));
}

} // namespace aster
