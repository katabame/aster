#include "sessionsettings.h"

#include "assistanttext.h"
#include "chordtiming.h"
#include "furigana.h"

#include <algorithm>
#include <charconv>

namespace aster {

namespace {

struct Reader {
    const SettingValue &value;

    std::string get(const char *key, const char *fallback = "") const {
        std::string text = value(key);
        return text.empty() ? fallback : text;
    }
    bool getBool(const char *key, bool fallback) const {
        std::string text = value(key);
        for (char &c : text) {
            c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
        }
        return text == "true" || text == "1" || text == "yes" || text == "on"    ? true
               : text == "false" || text == "0" || text == "no" || text == "off" ? false
                                                                                  : fallback;
    }
    int getInt(const char *key, int fallback, int least, int most) const {
        const std::string text = value(key);
        int number = fallback;
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), number);
        const bool whole = parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size();
        return whole ? std::clamp(number, least, most) : fallback;
    }
};

} // namespace

void readSettings(const SettingValue &value, SessionConfig &config) {
    const Reader read{value};
    config.profile = read.get("Profile");
    config.useContext = read.getBool("UseContext", true);
    config.numCandidates = read.getInt("NumCandidates", 6, 1, 16);
    config.pageSize = read.getInt("PageSize", 9, 1, 10);
    config.enablePrediction = read.getBool("EnablePrediction", true);
    config.numPredictions = read.getInt("NumPredictions", 4, 1, 9);
    config.enableLearning = read.getBool("EnableLearning", true);
    config.enableEmoji = read.getBool("EnableEmoji", true);
    config.fullWidthSpace = read.getBool("FullWidthSpace", true);
    config.comma = U'、';
    config.period = U'。';
    parsePunctuation(read.get("Punctuation"), config);
    config.predictNext = read.getBool("PredictNext", false);
    config.predictPhrases = read.getBool("PredictPhrases", false);
    config.hintHomophones = read.getBool("HintHomophones", false);
    config.checkHomophones = read.getBool("CheckHomophones", false);
    config.suggestWords = read.getBool("SuggestWords", false);
    config.enableRomaji = read.getBool("EnableRomaji", true);
    config.furiganaStyle = parseFuriganaStyle(read.get("FuriganaStyle", "paren"));
    config.alnumWidth = parseAlnumWidth(read.get("AlnumWidth", "keep"));
    config.autoCloseBrackets = read.getBool("AutoCloseBrackets", false);
    config.spaceAroundAlnum = read.getBool("SpaceAroundAlnum", false);
    config.enableEnglishCompletion = read.getBool("EnableEnglishCompletion", true);
    config.showMeanings = read.getBool("ShowMeanings", true);
    config.showMeaningList = read.getBool("ShowMeaningList", true);
    config.enableEmojiShortcodes = read.getBool("EnableEmojiShortcodes", true);
    config.enableSymbols = read.getBool("EnableSymbols", true);
    config.enableSingleKanji = read.getBool("EnableSingleKanji", true);
    config.enableDateTime = read.getBool("EnableDateTime", true);
    config.enableCalculator = read.getBool("EnableCalculator", true);
    config.enablePostalCode = read.getBool("EnablePostalCode", true);
    config.enableKanjiParts = read.getBool("EnableKanjiParts", true);
    config.enableTranslations = read.getBool("EnableTranslations", true);
    config.correctKeyShift = read.getBool("CorrectKeyShift", true);
    config.correctEnglish = read.getBool("CorrectEnglish", true);
    config.keepTyped = read.getBool("KeepTyped", true);
    config.correctTypos = read.getBool("CorrectTypos", true);
    config.chordTiming = ChordTiming::parse(read.get("ChordTiming")).value_or(ChordTiming());
    config.chordInput = read.getBool("ChordInput", false);
    config.liveConversion = read.getBool("LiveConversion", false);
    config.commitOnPeriod = read.getBool("CommitOnPeriod", false);
    config.kanaInput = read.getBool("KanaInput", false);
    config.thumbShift = read.getBool("ThumbShift", false);
    config.thumbShiftTime = read.getInt("ThumbShiftTime", 100, 20, 500);
    config.thumbLeft = parseKeyBinding(read.get("ThumbLeftKey", "Muhenkan"))
                            .value_or(KeyBinding{Key::Sym::Muhenkan});
    config.thumbRight =
        parseKeyBinding(read.get("ThumbRightKey", "Henkan")).value_or(KeyBinding{Key::Sym::Henkan});
    config.keepRepeats = read.getBool("KeepRepeatedLetters", false);
    config.assistantCommands = assistantAddress(read.get("AssistantUrl"))
                                   ? assistantCommands(read.get("AssistantCommands"))
                                   : std::vector<AssistantCommand>{};
}

void readSymbols(const SettingValue &value, SessionConfig &config) {
    const Reader read{value};
    setSymbols(read.get("Symbols"), read.getBool("HalfWidthSymbols", false),
               read.getBool("WaveDash", false), config);
}

} // namespace aster
