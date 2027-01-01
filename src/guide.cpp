#include "guide.h"

#include "keypresets.h"
#include "settingfields.h"

#include <algorithm>

namespace aster {

const std::vector<GuideTopic> &guideTopics() {
    static const std::vector<GuideTopic> topics = {
        {"入力方式",
         "ふだんの打ち方を選んでください。",
         // (A layout of one's own would go before all of these.)
         {{"ローマ字入力", {{"KanaInput", ""}, {"ThumbShift", ""}, {"ChordInput", ""}, {"KanaLayout", ""}}},
          {"ローマ字入力。1 つの音のキーを同時に押す（K+O → こ）",
           {{"KanaInput", ""}, {"ThumbShift", ""}, {"ChordInput", "true"}, {"KanaLayout", ""}}},
          {"かな入力（JIS 配列のキーに書いてあるかな）",
           {{"KanaInput", "true"}, {"ThumbShift", ""}, {"ChordInput", ""}, {"KanaLayout", ""}}},
          {"親指シフト（NICOLA）",
           {{"KanaInput", ""}, {"ThumbShift", "true"}, {"ChordInput", ""}, {"KanaLayout", ""}}}},
         true,
         "きょうはいいてんきですね"},
        {"変換のしかた",
         "打っている間に自動で変換するか、Space を押したときに変換するかを選んでください。",
         {{"Space で変換する", {{"LiveConversion", ""}, {"CommitOnPeriod", ""}}},
          {"打っている間に変換する（ライブ変換）。Enter で確定", {{"LiveConversion", "true"}, {"CommitOnPeriod", ""}}},
          {"打っている間に変換して、。！？ を打つと確定する",
           {{"LiveConversion", "true"}, {"CommitOnPeriod", "true"}}}},
         true,
         "あしたはあめなので、いえでほんをよみます。"},
        {"予測と、誤変換の知らせ",
         "使うものを選んでください（いくつでも）。どれも、このパソコンの中だけで働きます。",
         {{"確定した後に、続きの言葉を候補に出す（Tab で選ぶ）", {{"PredictNext", "true"}}},
          {"ライブ変換で迷った同音語を、打っている間に知らせる", {{"HintHomophones", "true"}}},
          {"同音の誤変換らしい語を、確定した後に知らせる", {{"CheckHomophones", "true"}}},
          {"何度か書いた文を、次から初めだけで予測に出す", {{"PredictPhrases", "true"}}}},
         false,
         "せいさくのもくてきをせつめいします"},
        {"句読点と数",
         "書き方を選んでください。",
         {{"句読点を ，．にする", {{"Punctuation", "，．"}}},
          {"数を算用数字にそろえる（3人、20分前）", {{"NumberStyle", "arabic"}}},
          {"数字と英字を半角にそろえる", {{"AlnumWidth", "half"}}},
          {"日本語と英数字の間に空白を入れる（日本語と Linux）", {{"SpaceAroundAlnum", "true"}}},
          {"かっこを打つと、閉じるほうも入れる（「 → 「」）", {{"AutoCloseBrackets", "true"}}},
          {"Space で半角の空白を入れる", {{"FullWidthSpace", "false"}}}},
         false,
         "さんにんで、にじゅっぷんまえにつきました。"},
        {"キー",
         "ほかの日本語入力に慣れているなら、変換中のキーを合わせられます。後から「キー」のページで、1 つずつ変えられます。",
         {{"Aster の標準（Space で変換、← → で文節、Shift+← → で長さ）", settingsOf(keyPresets()[0])},
          {"MS-IME 風（Ctrl+U・I・O・P・T でかな・カナ・英数。無変換でカタカナ）", settingsOf(keyPresets()[1])},
          {"ATOK 風（変換中の ← → で文節の長さ、Shift+← → で文節の移動）", settingsOf(keyPresets()[2])}},
         true,
         "きょうはいしゃにいく"},
        {"名前とほかのパソコン",
         "名前がよく出てくる文章を書くなら、固有名詞の辞書を使ってください。\n"
         "ほかのパソコンと学習やユーザー辞書を共有するには、「学習」のページの「共有フォルダー」で、"
         "Syncthing や Dropbox などのフォルダーを選びます。",
         {{"固有名詞の辞書を使う（人名、作品名、地名など）", {{"EnableNames", "true"}}}},
         false,
         ""},
    };
    return topics;
}

void Guide::go(bool forward) {
    if (forward && !isLast()) {
        ++at_;
    } else if (!forward && at_ > 0) {
        --at_;
    }
}

std::string Guide::value(const std::string &key) const {
    const auto it = chosen_.find(key);
    return it != chosen_.end() ? it->second : now_(key);
}

// ("" is the default, and so is that itself.)
bool Guide::has(const std::string &key, const std::string &wanted) const {
    for (const KeyActionInfo &action : keyActions()) {
        if (key == std::string("Key") + action.name) {
            const std::string now = value(key);
            return parseKeyBindings(now.empty() ? action.defaults : now) ==
                   parseKeyBindings(wanted.empty() ? action.defaults : wanted);
        }
    }
    std::string usual;
    for (const auto &field : settingFields()) {
        if (field.key == key) {
            usual = field.fallback;
        }
    }
    const std::string now = value(key);
    return (now.empty() ? usual : now) == (wanted.empty() ? usual : wanted);
}

bool Guide::isChosen(size_t option) const {
    const auto &settings = topic().options[option].settings;
    return std::all_of(settings.begin(), settings.end(),
                       [this](const auto &one) { return has(one.first, one.second); });
}

void Guide::choose(size_t option, bool on) {
    for (const auto &[key, value] : topic().options[option].settings) {
        chosen_[key] = on ? value : std::string();
    }
}

std::map<std::string, std::string> Guide::changes() const {
    std::map<std::string, std::string> out;
    for (const auto &[key, value] : chosen_) {
        Guide before(now_);
        if (!before.has(key, value)) {
            out[key] = value;
        }
    }
    return out;
}

} // namespace aster
