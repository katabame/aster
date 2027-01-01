#include "misuses.h"

#include "furigana.h"
#include "letters.h"

#include <algorithm>
#include <string>
#include <utility>

namespace aster {

namespace {

using View = std::u32string_view;

struct Row {
    View wrong; // (several of them: a|b)
    View right;
    View unlessBefore = {}; // not if one of these follows
    View onlyBefore = {};   // only if one of these does
    bool alone = false;     // not in the middle of a word in kanji (目的を得る)
};

constexpr Row kTwice[] = {
    {U"まず最初に", U"最初に"},
    {U"まず初めに|まず始めに", U"初めに"},
    {U"まずはじめに", U"はじめに"},
    {U"一番最初|いちばん最初", U"最初"},
    {U"一番最後|いちばん最後", U"最後"},
    {U"一番最新|最も最新", U"最新"},
    {U"一番最適|最も最適", U"最適"},
    {U"一番最高|最も最高", U"最高"},
    {U"一番最大|最も最大", U"最大"},
    {U"最も最小", U"最小"},
    {U"一番ベスト|最もベスト", U"ベスト"},
    {U"一番トップ", U"トップ"},
    {U"後で後悔|あとで後悔|後から後悔|あとから後悔|後になって後悔|あとになって後悔", U"後悔", {}, {}, true},
    {U"違和感を感じ", U"違和感を覚え"},
    {U"犯罪を犯", U"罪を犯"},
    {U"過半数を超え|過半数を越え", U"半数を超え"},
    {U"過半数以上", U"過半数"},
    {U"今現在", U"現在", {}, {}, true},
    {U"炎天下の下で|炎天下のもとで", U"炎天下で"},
    {U"あらかじめ予約|予め予約|前もって予約", U"予約"},
    {U"あらかじめ予定|予め予定|前もって予定", U"予定"},
    {U"あらかじめ予告|予め予告", U"予告"},
    {U"返事を返し", U"返事をし"},
    {U"返事を返す", U"返事をする"},
    {U"返事を返さな", U"返事をしな"},
    {U"頭痛が痛", U"頭が痛"},
    {U"馬から落馬", U"落馬"},
    {U"元旦の朝", U"元日の朝"},
    {U"沿岸沿い", U"沿岸"},
    {U"必ず必要", U"必要"},
    {U"日本に来日|日本へ来日", U"来日"},
    {U"挙式を挙げ|挙式をあげ", U"式を挙げ"},
    {U"捺印を押", U"印を押"},
    {U"思いがけないハプニング|予期せぬハプニング|予期しないハプニング", U"ハプニング"},
    {U"すべて一任|全て一任", U"一任"},
    {U"およそ約|約およそ|だいたい約|大体約", U"約"},
    {U"途中で中断", U"中断"},
    {U"途中で中座", U"中座"},
    {U"引き続き継続|続けて継続", U"継続"},
    {U"再び再開|再度再開", U"再開"},
    {U"再び再会|再度再会", U"再会"},
    {U"再び再発|再度再発", U"再発"},
    {U"後で後述|後ほど後述|のちほど後述|のちに後述", U"後述", {}, {}, true},
    {U"先に前述|先ほど前述", U"前述"},
    {U"はっきり明言|はっきりと明言", U"明言"},
    {U"余分な贅肉|余分なぜい肉", U"贅肉"},
    {U"各自それぞれ|それぞれ各自", U"各自"},
    {U"毎日ごとに", U"毎日"},
    {U"毎週ごとに", U"毎週"},
    {U"毎月ごとに", U"毎月"},
    {U"毎年ごとに", U"毎年"},
    {U"毎回ごとに", U"毎回"},
    {U"お体ご自愛|お体をご自愛|お身体ご自愛|お身体をご自愛|おからだをご自愛", U"ご自愛"},
    {U"いまだに未|未だに未|いまだ未|未だ未", U"未"},
    {U"加工を加え", U"手を加え"},
    {U"色が変色", U"変色"},
    {U"血が出血", U"出血"},
    {U"内定が決まっ|内定が決まり", U"内定が出"},
    {U"内定が決まる", U"内定が出る"},
    {U"成功裏のうちに|成功裡のうちに", U"成功裏に"},
};

constexpr Row kIdioms[] = {
    {U"的を得|まとを得", U"的を射", U"意", {}, true},
    {U"汚名挽回|汚名ばん回", U"汚名返上"},
    {U"汚名を挽回|汚名をばん回", U"汚名を返上"},
    {U"名誉返上", U"名誉挽回"},
    {U"足元をすくわ|足下をすくわ|足もとをすくわ|足元を掬わ|足下を掬わ", U"足をすくわ"},
    {U"押しも押されぬ", U"押しも押されもせぬ"},
    {U"押しも押されない", U"押しも押されもしない"},
    {U"取り付く暇|取りつく暇|とりつく暇|取り付くひま|取りつくひま|とりつくひま", U"取り付く島"},
    {U"寸暇を惜しまず", U"寸暇を惜しんで"},
    {U"怒り心頭に達", U"怒り心頭に発"},
    {U"間髪を置かず|間髪をおかず", U"間髪をいれず"},
    {U"上や下への", U"上を下への"},
    {U"二の舞を踏んだ", U"二の舞を演じた"},
    {U"二の舞を踏んで", U"二の舞を演じて"},
    {U"二の舞を踏む", U"二の舞を演じる"},
    {U"二の舞を踏ま|二の舞を踏み", U"二の舞を演じ"},
    {U"雪辱を晴ら|雪辱をはら", U"雪辱を果た"},
    {U"論戦を張", U"論陣を張"},
    {U"眉をしかめ", U"眉をひそめ"},
    {U"口先三寸", U"舌先三寸"},
    {U"照準を当て", U"照準を合わせ"},
    {U"脚光を集め", U"脚光を浴び"},
    {U"白羽の矢が当たっ", U"白羽の矢が立っ"},
    {U"白羽の矢が当たり", U"白羽の矢が立ち"},
    {U"白羽の矢が当たる", U"白羽の矢が立つ"},
    {U"乗るか反るか", U"のるかそるか"},
    {U"藁をもすが|わらをもすが", U"藁にもすが"},
    {U"風下にも置け|風下にもおけ", U"風上にも置け"},
    {U"公算が強", U"公算が大き"},
    {U"一抹の望み", U"一縷の望み"},
    {U"天地天命", U"天地神明"},
    {U"永遠と", U"延々と", {}, U"続話喋待歩繰流走"},
    {U"うる覚え|うるおぼえ", U"うろ覚え"},
    {U"役不足ですが", U"力不足ですが"},
    {U"役不足ではありますが", U"力不足ではありますが"},
    {U"役不足かもしれませんが", U"力不足かもしれませんが"},
    {U"濡れ手に粟|ぬれ手に粟|濡れ手に泡|ぬれ手に泡", U"濡れ手で粟"},
    {U"覆水盆に戻らず", U"覆水盆に返らず"},
    {U"火蓋を切って落とした|火ぶたを切って落とした", U"火蓋を切った"},
    {U"火蓋を切って落とす|火ぶたを切って落とす", U"火蓋を切る"},
    {U"火蓋が切って落とされ|火ぶたが切って落とされ", U"火蓋が切られ"},
    {U"明るみになっ|明るみになり", U"明るみに出"},
    {U"明るみになる", U"明るみに出る"},
    {U"熱にうなされ", U"熱に浮かされ", {}, {}, true},
    {U"采配を振るっ", U"采配を振っ"},
    {U"采配を振るう", U"采配を振る"},
    {U"采配を振るい", U"采配を振り"},
    {U"愛想を振りま|愛想をふりま", U"愛嬌を振りま"},
    {U"上には上がいる", U"上には上がある", {}, {}, true},
    {U"間が持てな", U"間が持たな", {}, {}, true},
    {U"素人はだし|素人跣", U"玄人はだし"},
    {U"薄皮をはぐよう|薄皮を剥ぐよう", U"薄紙をはぐよう"},
    {U"口を濁", U"言葉を濁", {}, {}, true},
    {U"心血を傾けた", U"心血を注いだ"},
    {U"心血を傾けて", U"心血を注いで"},
    {U"心血を傾ける", U"心血を注ぐ"},
    {U"袖振り合うも多少の縁|袖すり合うも多少の縁|袖触れ合うも多少の縁", U"袖振り合うも多生の縁"},
};

constexpr Row kKana[] = {
    {U"こんにちわ", U"こんにちは"},
    {U"こんばんわ", U"こんばんは"},
    {U"そうゆう", U"そういう"},
    {U"こうゆう", U"こういう"},
    {U"どうゆう", U"どういう"},
    {U"ああゆう", U"ああいう"},
    {U"づつ", U"ずつ", U"みう"},
    {U"やむおえ|やむ負え|やむ終え|やむ追え|止むおえ|止む負え|止む終え|止む追え", U"やむを得"},
    {U"ざるおえ|ざる負え|ざる終え|ざる追え", U"ざるを得"},
    {U"かたずけ|片ずけ", U"片づけ"},
    {U"かたずい|片ずい", U"片づい"},
    {U"ちかずく", U"近づく"},
    {U"ちかずい", U"近づい"},
    {U"つずけ", U"つづけ"},
    {U"つずく", U"つづく"},
    {U"つずい", U"つづい"},
    {U"ちじむ", U"ちぢむ"},
    {U"ちじめ", U"ちぢめ"},
    {U"ちじまっ|ちじまる", U"ちぢまっ"},
    {U"ふいんき", U"雰囲気"},
    {U"おうきい", U"おおきい"},
    {U"おうきな", U"おおきな"},
    {U"おうきく", U"おおきく"},
    {U"おうぜい", U"おおぜい"},
    {U"どおして", U"どうして", {}, {}, true},
    {U"どおやって", U"どうやって"},
    {U"はづかし", U"はずかし"},
    {U"おとづれ", U"おとずれ"},
    {U"いちぢく", U"いちじく"},
    {U"いつもどうり", U"いつもどおり"},
    {U"思いどうり|おもいどうり", U"思いどおり"},
    {U"シュミレーション", U"シミュレーション"},
    {U"シュミレート", U"シミュレート"},
    {U"シュミレータ", U"シミュレータ"},
    {U"コミニケーション|コミニュケーション", U"コミュニケーション"},
    {U"コミニティ|コミニュティ", U"コミュニティ"},
    {U"アボガド", U"アボカド", U"ロ"},
    {U"ディスクトップ", U"デスクトップ"},
    {U"シュチュエーション|シュチエーション", U"シチュエーション"},
    {U"バトミントン", U"バドミントン"},
    {U"人間ドッグ", U"人間ドック"},
    {U"ハンドバック", U"ハンドバッグ"},
    {U"キューピット", U"キューピッド"},
    {U"ダブルベット", U"ダブルベッド"},
    {U"シングルベット", U"シングルベッド"},
    {U"ベットルーム", U"ベッドルーム"},
    {U"テトラポット", U"テトラポッド"},
    {U"フューチャリング", U"フィーチャリング"},
    {U"フューチャーし", U"フィーチャーし"},
    {U"フューチャーす", U"フィーチャーす"},
    {U"フューチャーされ", U"フィーチャーされ"},
    {U"ビックデータ", U"ビッグデータ"},
    {U"ビックニュース", U"ビッグニュース"},
    {U"キャスティングボード", U"キャスティングボート"},
    {U"デットライン", U"デッドライン"},
    {U"デットヒート", U"デッドヒート"},
    {U"デットボール", U"デッドボール"},
    {U"デットロック", U"デッドロック"},
    {U"レクレーション", U"レクリエーション"},
};

constexpr Row kKanji[] = {
    {U"絶対絶命", U"絶体絶命"},
    {U"五里夢中", U"五里霧中"},
    {U"危機一発", U"危機一髪"},
    {U"短刀直入", U"単刀直入"},
    {U"興味深々|興味深深", U"興味津々"},
    {U"異句同音", U"異口同音"},
    {U"厚顔無知", U"厚顔無恥"},
    {U"温古知新", U"温故知新"},
    {U"心気一転|新規一転", U"心機一転"},
    {U"一身同体", U"一心同体"},
    {U"無我無中", U"無我夢中"},
    {U"不和雷同", U"付和雷同"},
    {U"首尾一環", U"首尾一貫"},
    {U"百戦練磨", U"百戦錬磨"},
    {U"言語同断", U"言語道断"},
    {U"自我自賛|自我自讃", U"自画自賛"},
    {U"前代未問", U"前代未聞"},
    {U"縦横無人", U"縦横無尽"},
    {U"諸行無情", U"諸行無常"},
    {U"針少棒大", U"針小棒大"},
    {U"大義名文", U"大義名分"},
    {U"抱腹絶到", U"抱腹絶倒"},
    {U"臨気応変", U"臨機応変"},
    {U"朝礼暮改", U"朝令暮改"},
    {U"粉骨砕心", U"粉骨砕身"},
    {U"晴天白日", U"青天白日"},
    {U"晴天の霹靂|晴天のへきれき", U"青天の霹靂"},
    {U"万場一致", U"満場一致"},
    {U"電光石化", U"電光石火"},
    {U"疑心暗気", U"疑心暗鬼"},
    {U"画竜点晴|画龍点晴", U"画竜点睛"},
    {U"新規巻き直し", U"新規まき直し"},
    {U"人事不詳", U"人事不省"},
    {U"意気統合", U"意気投合"},
    {U"意味慎重|意味深重", U"意味深長"},
    {U"荒唐無形", U"荒唐無稽"},
    {U"支離滅烈", U"支離滅裂"},
    {U"天真爛満", U"天真爛漫"},
    {U"日新月歩", U"日進月歩"},
    {U"馬事東風", U"馬耳東風"},
    {U"本末転到", U"本末転倒"},
    {U"容姿淡麗", U"容姿端麗"},
    {U"有名無質", U"有名無実"},
    {U"快刀乱魔", U"快刀乱麻"},
    {U"公明盛大", U"公明正大"},
    {U"三身一体|三味一体", U"三位一体"},
    {U"質実剛建", U"質実剛健"},
    {U"初志貫撤", U"初志貫徹"},
    {U"森羅万障", U"森羅万象"},
    {U"速戦速決", U"速戦即決"},
    {U"独断先行", U"独断専行"},
    {U"不眠不急", U"不眠不休"},
    {U"傍若無尽|傍若無神", U"傍若無人"},
    {U"用意周倒", U"用意周到"},
    {U"責任転化", U"責任転嫁"},
    {U"価値感", U"価値観", U"覚情"},
    {U"人生感", U"人生観", U"覚動"},
    {U"世界感", U"世界観", U"覚染情性動"},
    {U"過少評価", U"過小評価"},
    {U"最少限", U"最小限"},
    {U"不可決", U"不可欠"},
    {U"完壁", U"完璧"},
    {U"専問", U"専門"},
    {U"除々に", U"徐々に"},
};

constexpr Row kSpoken[] = {
    {U"違くて|ちがくて", U"違って"},
    {U"違くな|ちがくな", U"違わな"},
    {U"違かっ|ちがかっ", U"違っ"},
    {U"ってゆう", U"っていう"},
    {U"ってゆって", U"って言って"},
    {U"ってゆった", U"って言った"},
};

bool isNumber(char32_t c) {
    return (c >= U'0' && c <= U'9') || (c >= U'０' && c <= U'９') ||
           View(U"一二三四五六七八九十百千万億兆数半,，.．〜～").find(c) != View::npos;
}
bool isKatakana(char32_t c) { return (c >= U'ァ' && c <= U'ヶ') || c == U'ー'; }
bool isKanjiHere(View text, size_t at) { return at < text.size() && hasKanji(text.substr(at, 1)); }
bool isOneOf(View text, size_t at, View these) {
    return at < text.size() && these.find(text[at]) != View::npos;
}

} // namespace

std::vector<Homophone> misusesOf(View text) {
    std::vector<Homophone> out;
    auto add = [&](size_t begin, size_t length, std::u32string instead, const char *why) {
        if (std::none_of(out.begin(), out.end(), [&](const Homophone &other) {
                return begin < other.begin + other.length && other.begin < begin + length;
            })) {
            out.push_back({begin, length, std::move(instead), why});
        }
    };
    auto look = [&](const auto &rows, const char *why) {
        for (const Row &row : rows) {
            for (size_t from = 0; from <= row.wrong.size();) {
                const size_t to = std::min(row.wrong.find(U'|', from), row.wrong.size());
                const View wrong = row.wrong.substr(from, to - from);
                from = to + 1;
                for (size_t at = text.find(wrong); at != View::npos; at = text.find(wrong, at + 1)) {
                    const size_t end = at + wrong.size();
                    if (isOneOf(text, end, row.unlessBefore) ||
                        (!row.onlyBefore.empty() && !isOneOf(text, end, row.onlyBefore)) ||
                        (row.alone && at > 0 && isKanjiHere(text, at - 1))) {
                        continue;
                    }
                    add(at, wrong.size(), std::u32string(row.right), why);
                }
            }
        }
    };
    look(kKanji, kWrongKanji);
    look(kIdioms, kIdiom);
    look(kKana, kWrongKana);
    look(kTwice, kSaidTwice);
    look(kSpoken, kTalk);

    for (size_t i = 0; i < text.size(); ++i) {
        const View rest = text.substr(i);
        // 約10分ほど.
        if (text[i] == U'約' && i + 1 < text.size() && isNumber(text[i + 1])) {
            size_t end = i + 1;
            while (end < text.size() && isNumber(text[end])) {
                ++end;
            }
            size_t unit = 0;
            while (end < text.size() && unit < 8 && !text.substr(end).starts_with(U"程度") &&
                   (isKanjiHere(text, end) || isKatakana(text[end]) || isAsciiLetter(text[end]) ||
                    isOneOf(text, end, U"%％℃㎡"))) {
                ++end;
                ++unit;
            }
            for (const View more : {View(U"ほど"), View(U"くらい"), View(U"ぐらい"), View(U"程度")}) {
                if (unit > 0 && text.substr(end).starts_with(more)) {
                    add(i, end + more.size() - i, std::u32string(text.substr(i, end - i)), kSaidTwice);
                }
            }
        }
        // 第2回目, 第三番目.
        if (text[i] == U'第' && i + 1 < text.size() && isNumber(text[i + 1])) {
            size_t end = i + 1;
            while (end < text.size() && isNumber(text[end])) {
                ++end;
            }
            if (isOneOf(text, end, U"回日番作戦曲弾話") && isOneOf(text, end + 1, U"目")) {
                add(i, end + 2 - i,
                    text[end] == U'番' ? std::u32string(text.substr(i + 1, end + 1 - i))
                                       : std::u32string(text.substr(i, end + 1 - i)),
                    kSaidTwice);
            }
        }
        // 各部屋ごと. (各自ごと, 各地ごと: not without 各.)
        if (text[i] == U'各' && !(i > 0 && isKanjiHere(text, i - 1))) {
            size_t end = i + 1;
            while (end < text.size() && end < i + 9 && (isKanjiHere(text, end) || isKatakana(text[end])) &&
                   text[end] != U'毎') {
                ++end;
            }
            const View noun = text.substr(i + 1, end - i - 1);
            if ((text.substr(end).starts_with(U"ごと") || text.substr(end).starts_with(U"毎")) &&
                !isOneOf(noun, 0, U"自地種人社位々界所") &&
                (noun.size() >= 2 || isOneOf(noun, 0, U"国県州月班章店駅"))) {
                add(i, end - i, std::u32string(noun), kSaidTwice);
            }
        }
        // 読みずらい, 見ずらく.
        if (rest.starts_with(U"ずら") && i > 0 &&
            isOneOf(text, i - 1, U"いきぎしじちにびみりえけげせぜてでねべめれ見居出来着寝得") &&
            (isOneOf(text, i + 2, U"いく") || rest.substr(2).starts_with(U"かっ") ||
             rest.substr(2).starts_with(U"けれ") || rest.substr(2).starts_with(U"そう"))) {
            add(i, 2, U"づら", kWrongKana);
        }
        // 義務ずける, 近ずく. (必ずけんかをする.)
        if (text[i] == U'ず' && i > 0 && isKanjiHere(text, i - 1) &&
            !isOneOf(text, i - 1, U"必見出来得") &&
            (isOneOf(text, i + 1, U"け") ||
             (isOneOf(text, i - 1, U"近気基傷色名") && isOneOf(text, i + 1, U"くいかき")))) {
            add(i - 1, 3, std::u32string{text[i - 1], U'づ', text[i + 1]}, kWrongKana);
        }
        // 予定どうり, そのとうり.
        if (rest.starts_with(U"どうり") && i > 0 && isKanjiHere(text, i - 1)) {
            add(i, 3, U"どおり", kWrongKana);
        }
        if (rest.starts_with(U"とうり") && i > 0 && isOneOf(text, i - 1, U"のたるいう") &&
            (i + 3 == text.size() || isOneOf(text, i + 3, U"、。，．にのでだなと！？!?"))) {
            add(i, 3, U"とおり", kWrongKana);
        }
        // とゆうこと. (もっとゆう: 言う.)
        if (rest.starts_with(U"とゆう") && isOneOf(text, i + 3, U"このかよわもふ風感人話事訳") &&
            !(i > 0 && isOneOf(text, i - 1, U"っひ"))) {
            add(i, 3, U"という", kWrongKana);
        }
        // いちを確認する. (位置を in kana is not at the beginning, as a rule.)
        if (rest.starts_with(U"いちを") &&
            (i == 0 || isOneOf(text, i - 1, U"、。，．「『（(！？!? 　はも"))) {
            add(i, 3, U"一応", kWrongKana);
        }
        if (rest.starts_with(U"ゆいつの") && (i == 0 || isOneOf(text, i - 1, U"、。，．「『（(はがのもでにを"))) {
            add(i, 4, U"唯一の", kWrongKana);
        }
    }
    std::sort(out.begin(), out.end(),
              [](const Homophone &a, const Homophone &b) { return a.begin < b.begin; });
    return out;
}

} // namespace aster
