// Minimal unit tests for the parts that do not need the model: runs them all.
#include "tests.h"
#include "translation.h"

int main(int argc, char **argv) {
    if (argc > 1 && std::string(argv[1]) == aster::kTranslatorOption) {
        return fakeTranslator();
    }
    sessionTests();
    translationTests();
    romajiCandidateTests();
    furiganaTests();
    afterCommitTests();
    suggestWordTests();
    sentencePhraseTests();
    restyleTests();
    userSpaceTests();
    conjugationTests();
    rephraseTests();
    rephraseVerbTests();
    proofreadTests();
    kanaModeTests();
    fileTests();
    documentTests();
    contactTests();
    presetTests();
    importTests();
    assistantTests();
    assistTests();
    recentTests();
    selectionTests();
    settlingTests();
    kanjiPartsTests();
    escapeTests();
    directTests();
    appSettingTests();
    typedAheadTests();
    autoCommitTests();
    noticeTests();
    symbolTests();
    alnumTests();
    bracketTests();
    chordTests();
    liveConversionTests();
    usageTests();
    updateTests();
    releaseNotesTests();
    downloadTests();
    discordTests();
    sessionStateTests();
    userDictionaryTests();
    learningTests();
    learnedWordTests();
    nameTests();
    textWordTests();
    computedTests();
    momentTests();
    misspelledTests();
    townTests();
    ownNotationTests();
    writingStyleTests();
    retypingTests();
    candidateChangesTests();
    operationsTests();
    pasteTests();
    honorificTests();
    translatorTests(argv[0]);
    kanaLayoutTests();
    undoTests();
    shownOnTheWayTests();
    trialTests();
    formerTests();
    punctuationTests();
    englishTests();
    mixedTests();
    englishRunTests();
    tokenTests();
    blockTests();
    formsTests();
    emojiUseTests();
    slipTests();
    punctuationCandidateTests();
    modelNameTests();
    cpuShareTests();
    rightContextTests();
    paceTests();
    statsTests();
    settingTests();
    reconversionTests();
    protocolTests();
    expect("basic", romaji("konnnichiha"), "こんにちは");
    expect("n-cons", romaji("kanji"), "かんじ");
    expect("n-end", romaji("hon"), "ほん");
    expect("sokuon", romaji("kitte"), "きって");
    expect("sokuon-ch", romaji("macchi"), "まっち");
    expect("youon", romaji("kyouha"), "きょうは");
    expect("symbols", romaji("a-,.[]"), "あー、。「」");
    expect("n-apos", romaji("kan'i"), "かんい");
    expect("n-y", romaji("konnya"), "こんや");
    expect("shi", romaji("shinbun"), "しんぶん");
    expect("tsu", romaji("tsukue"), "つくえ");
    expect("ltu", romaji("ltu"), "っ");
    expect("fa", romaji("fairu"), "ふぁいる");
    expect("upper", romaji("Aster"), "Asてr");

    {
        aster::Composer c;
        for (char ch : std::string("aiu")) c.insert(ch);
        c.moveLeft();
        c.insert('k');
        expect("display-pending", aster::toU8(c.displayText()), "あいkう");
        c.insert('a');
        expect("insert-mid", aster::toU8(c.kana()), "あいかう");
        c.backspace();
        expect("backspace", aster::toU8(c.kana()), "あいう");
    }

    {
        aster::Composer c;
        c.setAlphaMode(true);
        for (char ch : std::string("Apple")) c.insert(ch);
        c.setAlphaMode(false);
        for (char ch : std::string("nokanji")) c.insert(ch);
        expect("alpha-mode", aster::toU8(c.kana()), "Appleのかんじ");
        c.clear();
        expect("alpha-reset", c.alphaMode() ? "on" : "off", "off");
    }

    romajiTableTests();
    romajiEditorTests();
    emojiTests();
    repeatTests();
    kanaInputTests();

    expect("kata", aster::toU8(aster::hiraganaToKatakana(U"きょうはいいてんき")), "キョウハイイテンキ");
    expect("half", aster::toU8(aster::toHalfWidth(U"がっこう")), "ｶﾞｯｺｳ");

    aster::ZenzCondition cond;
    cond.leftContext = "今日は";
    cond.profile = "開発者";
    expect("prompt", aster::Zenz::buildPrompt("てんき", cond),
           "\xEE\xB8\x83開発者\xEE\xB8\x82今日は\xEE\xB8\x80テンキ\xEE\xB8\x81");
    cond.rightContext = "が良い ので散歩に行く。それから家に帰って昼ご飯を食べた。午後はずっと本を読んで過ごした";
    expect("prompt-right", aster::Zenz::buildPrompt("てんき", cond),
           "\xEE\xB8\x83開発者\xEE\xB8\x82今日は\xEE\xB8\x87が良い　ので散歩に行く。それから家に帰って昼ご飯を食べた。午後はずっと本を読んで"
           "\xEE\xB8\x80テンキ\xEE\xB8\x81");

    auto align = [](const char32_t *out, const char32_t *reading, bool complete) {
        return aster::alignsWithReading(out, reading, complete) ? "yes" : "no";
    };
    expect("align-ok", align(U"橋を渡る", U"はしをわたる", true), "yes");
    expect("align-kata", align(U"アイス", U"あいす", true), "yes");
    expect("align-ascii", align(U"ICE", U"あいす", true), "yes");
    expect("align-echo", align(U"汽堂の歴史を調べた。", U"きしゃがはしる", true), "no");
    expect("align-prefix", align(U"橋を", U"はしをわたる", false), "yes");
    expect("align-short", align(U"橋を", U"はしをわたる", true), "no");
    expect("align-kana-mismatch", align(U"箸が", U"はしをわたる", false), "no");

    expect("align-english", align(U"AppleのiPhone", U"Appleのiphone", true), "no");
    expect("align-english-ok", align(U"AppleのiPhoneを買う", U"AppleのiPhoneをかう", true), "yes");
    expect("align-english-kanji", align(U"林檎の", U"Appleの", true), "no");
    expect("align-repeated-kanji", align(U"返還与与与与与与与与与", U"へんかん", true), "no");
    expect("align-repeated-kanji-partial", align(U"返還与与与", U"へんかん", false), "no");
    expect("align-kanji-one-kana-each", align(U"返還", U"へんかん", true), "yes");
    expect("align-jukujikun", align(U"今日は", U"きょうは", true), "yes");
    expect("align-jukujikun-short", align(U"雪崩", U"なだれ", true), "yes");
    expect("align-digits", align(U"2000円", U"にせんえん", true), "yes");
    expect("align-fullwidth-digits", align(U"２０００", U"にせん", true), "yes");
    expect("align-english-prefix", align(U"App", U"Appleの", false), "yes");
    // What the user typed besides kana stays: emoji, arrows, brackets.
    expect("align-emoji", align(U"了解👍です", U"りょうかい👍です", true), "yes");
    expect("align-emoji-prefix", align(U"了解👍", U"りょうかい👍です", false), "yes");
    expect("align-emoji-swallowed", align(U"粒間田ね", U"りょう🎉またね", true), "no");
    expect("align-emoji-other", align(U"了解◎", U"りょうかい👍", true), "no");
    expect("align-emoji-dropped", align(U"了解", U"りょうかい👍", true), "no");
    expect("align-arrow", align(U"次→", U"つぎ→", true), "yes");
    expect("align-brackets", align(U"（括弧）", U"（かっこ）", true), "yes");
    expect("align-typed-digit", align(U"午前９時", U"ごぜん９じ", true), "yes");
    expect("align-typed-digit-swallowed", align(U"午前餐", U"ごぜん９じ", true), "no");
    expect("align-invisible", align(U"hello\u00A0世界", U"helloせかい", true), "no");
    expect("align-english-too-long", align(U"Apples", U"Apple", false), "no");
    expect("align-space", align(U"New　York", U"New York", true), "yes");
    // Numbers read as numbers; the model copies them from the context.
    expect("align-copied-number", align(U"PHP8.2", U"へんこう", true), "no");
    expect("align-copied-number-partial", align(U"PHP8", U"へんこう", false), "no");
    expect("align-decimal", align(U"8.2", U"はってんに", true), "yes");
    expect("align-number-open", align(U"バージョン2", U"ばーじょんにてんいち", false), "yes");
    expect("align-number-unit", align(U"3.5倍", U"さんてんごばい", true), "yes");
    expect("align-number-mixed", align(U"１2", U"じゅうに", true), "yes");
    // Numbers also read the Japanese way (2つ, 1人, 3日, 20歳).
    expect("align-number-native", align(U"2つ目の角", U"ふたつめのかど", true), "yes");
    expect("align-number-native-person", align(U"1人で", U"ひとりで", true), "yes");
    expect("align-number-native-day", align(U"3日後", U"みっかご", true), "yes");
    expect("align-number-native-first", align(U"1日", U"ついたち", true), "yes");
    expect("align-number-native-twenty", align(U"20歳", U"はたち", true), "yes");
    expect("align-number-native-twentieth", align(U"2月20日", U"にがつはつか", true), "yes");
    expect("align-number-hundreds", align(U"300回", U"さんびゃっかい", true), "yes");
    expect("align-number-native-open", align(U"2", U"ふたつめ", false), "yes");
    expect("align-number-word", align(U"５", U"ご", true), "yes");
    expect("align-number-not-word", align(U"5", U"う", true), "no");
    {
        // Words in Latin letters and how they read (a word and its kana, one
        // space apart): words the model writes for what was typed, and words
        // it copies from the context.
        const char *reads[] = {
        "Linux りなっくす", "Windows ういんどうず", "Chrome くろーむ", "Google ぐーぐる", "Gmail じーめーる",
        "Excel えくせる", "iPhone あいふぉん", "Python ぱいそん", "Java じゃば", "Docker どっかー",
        "computer こんぴゅーたー", "update あっぷでーと", "server さーばー", "smartphone すまーとふぉん",
        "keyboard きーぼーど", "Microsoft まいくろそふと", "Amazon あまぞん", "Apple あっぷる", "Facebook ふぇいすぶっく",
        "YouTube ゆーちゅーぶ", "Twitter ついったー", "ThinkPad しんくぱっど", "theme てーま", "Node のーど",
        "React りあくと", "Vue びゅー", "Rust らすと", "GitHub ぎっとはぶ", "Slack すらっく", "Zoom ずーむ",
        "Ubuntu うぶんつ", "Fedora ふぇどら", "Wi-Fi わいふぁい", "Bluetooth ぶるーとぅーす", "Kubernetes くばねてす",
        "Tango たんご", "OneDrive わんどらいぶ", "Office おふぃす", "Edge えっじ", "Christmas くりすます",
        "Steam すちーむ", "Japan じゃぱん", "knife ないふ", "night ないと", "Photoshop ふぉとしょっぷ",
        "Xcode えっくすこーど", "eBay いーべい", "Unity ゆにてぃ", "Netflix ねっとふりっくす", "Instagram いんすたぐらむ",
        "LINE らいん", "Discord でぃすこーど", "Mozc もずく", "macOS まっくおーえす", "Word わーど",
        "PowerPoint ぱわーぽいんと", "HTML えいちてぃーえむえる", "USB ゆーえすびー", "PC ぴーしー", "AI えーあい",
        "NHK えぬえいちけー", "SNS えすえぬえす", "PHP ぴーえいちぴー", "ICE あいす", "NASA なさ", "Ice あいす",
        "Fcitx ふぁいてぃくす", "Vim ゔぃむ", "Emacs いーまっくす", "Git ぎっと", "Firefox ふぁいあふぉっくす",
        "Safari さふぁり", "Android あんどろいど", "Kotlin ことりん", "Swift すうぃふと", "Ruby るびー", "Perl ぱーる",
        "JavaScript じゃばすくりぷと", "TypeScript たいぷすくりぷと", "Go ごー", "CPU しーぴーゆー", "GPU じーぴーゆー",
        "Intel いんてる", "AMD えーえむでぃー", "NVIDIA えぬびでぃあ", "Nintendo にんてんどう", "Sony そにー",
        "Toyota とよた", "Tokyo とうきょう", "email いーめーる", "password ぱすわーど", "login ろぐいん",
        "download だうんろーど", "cloud くらうど", "database でーたべーす", "program ぷろぐらむ", "software そふとうぇあ",
        "hardware はーどうぇあ", "internet いんたーねっと", "network ねっとわーく", "project ぷろじぇくと",
        "manager まねーじゃー", "design でざいん", "chat ちゃっと", "check ちぇっく", "coffee こーひー", "cake けーき",
        "game げーむ", "music みゅーじっく", "party ぱーてぃー", "happy はっぴー", "OK おーけー", "Xerox ぜろっくす",
        "Wikipedia うぃきぺでぃあ", "Zenzai ぜんざい", "Aster あすたー", "Debian でびあん", "Arch あーち",
        "Steam すてぃーむ", "Visual びじゅある", "Studio すたじお", "Code こーど", "Claude くろーど",
        "Anthropic あんそろぴっく", "OpenAI おーぷんえーあい", "ChatGPT ちゃっとじーぴーてぃー", "white ほわいと",
        "what わっと", "station すてーしょん", "Tesla てすら", "Uber うーばー", "Spotify すぽてぃふぁい",
        "Notion のーしょん", "Figma ふぃぐま", "Canva きゃんば", "Excel えくせる", "Teams ちーむず",
        "Outlook あうとるっく", "Dropbox どろっぷぼっくす", "Adobe あどび", "Mac まっく", "iPad あいぱっど",
        "Kindle きんどる", "Switch すいっち", "PlayStation ぷれいすてーしょん", "Xbox えっくすぼっくす",
        };
        const char *doesNotRead[] = {
        "Linux へんこう", "Hinux へんこう", "React へんこう", "PHP へんこう", "Linuxinux へんこう", "Tango おなじたんご",
        "Windows せってい", "Google けんさく", "Docker せってい", "Python かんすう", "Linux かーねる",
        "Windows きのうのよる", "iPhone あいぼう", "Apple あっぷでーと", "Excel えき", "Zoom ずっと", "Slack すくらっぷ",
        };
        auto check = [](const char *pair) {
            const std::string text = pair;
            const size_t space = text.find(' ');
            return aster::latinReads(aster::toU32(text.substr(0, space)),
                                     aster::toU32(text.substr(space + 1)));
        };
        for (const char *pair : reads) {
            expect(std::string("latin-reads ") + pair, check(pair) ? "yes" : "no", "yes");
        }
        for (const char *pair : doesNotRead) {
            expect(std::string("latin-does-not-read ") + pair, check(pair) ? "yes" : "no", "no");
        }
    }
    // A word in Latin letters starts with its sound or its letter's name.
    expect("align-copied-word", align(U"Linux", U"へんこう", true), "no");
    expect("align-copied-word-dash", align(U"-React", U"へんこう", true), "no");
    expect("align-latin-sound", align(U"Linux", U"りなっくす", true), "yes");
    expect("align-latin-letter-name", align(U"HTML", U"えいちてぃーえむえる", true), "yes");
    expect("align-latin-prefix", align(U"Win", U"うぃんどうず", false), "yes");
    expect("align-copied-similar-word", align(U"Hinux", U"へんこう", true), "no");
    expect("align-camel-case", align(U"GitHubで", U"ぎっとはぶで", true), "yes");

    auto utf8 = [](const std::string &s) {
        switch (aster::checkUtf8(s)) {
        case aster::Utf8State::Valid: return "valid";
        case aster::Utf8State::IncompleteTail: return "incomplete";
        default: return "invalid";
        }
    };
    expect("utf8-valid", utf8("絵文字🐱"), "valid");
    expect("utf8-tail", utf8(std::string("絵") + std::string("\xF0\x9F\x90")), "incomplete");
    expect("utf8-invalid", utf8(std::string("\xF0\x9F") + "缶"), "invalid");
    {
        char32_t lo = 0, hi = 0;
        const bool ok = aster::incompleteTailRange("\xF0\x9F", &lo, &hi);
        expect("tail-range", ok && lo == 0x1F000 && hi == 0x1FFFF ? "ok" : "ng", "ok");
        expect("tail-complete", aster::incompleteTailRange("猫", &lo, &hi) ? "yes" : "no", "no");
    }
    expect("emoji", aster::isEmoji(U'🐱') && !aster::isEmoji(U'絵') && !aster::isEmoji(U'★') ? "ok" : "ng", "ok");

    {
        aster::UserHistory h(3);
        h.record("えもじ", "絵文字");
        h.record("はし", "箸");
        h.record("はし", "橋");
        std::vector<std::string> cands = {"♥", "絵文字", "絵もじ"};
        h.rerank("えもじ", cands);
        expect("rerank", cands[0] + cands[1] + cands[2] + std::to_string(cands.size()), "絵文字♥絵もじ3");
        expect("lookup-recent", h.lookup("はし").front(), "橋");
        expect("predict", h.predict("えも", 5).empty() ? "" : h.predict("えも", 5).front(), "絵文字");
        h.record("あ", "亜"); // evicts the oldest (えもじ)
        expect("capacity", h.lookup("えもじ").empty() ? "evicted" : "kept", "evicted");
        const std::string path = (std::filesystem::temp_directory_path() / "aster-history-test.tsv").string();
        h.save(path);
        aster::UserHistory loaded;
        loaded.load(path);
        expect("load", loaded.lookup("はし").front() + loaded.lookup("あ").front(), "橋亜");
        std::filesystem::remove(path);
    }
    deletedLetterTests();
    evaluationTests();
    gpuStateTests();
    modelTests();
    languageModelTests();
    meantTests();
    historyContextTests();
    backupTests();
    autoBackupTests();
    secretTests();
    encryptedSyncTests();
    encryptedBackupTests();
    notationDataTests();
    respellTests();
    segmentTests();
    longHistoryTests();
    unreadableTests();
    historyChangesTests();
    inflectionTests();
    alphaTests();
    addWordTests();
    phraseTests();
    typoTests();
    thumbShiftTests();
    syncTests();

    {
        const std::string path = (std::filesystem::temp_directory_path() / "aster-dict-test.tsv").string();
        {
            std::ofstream out(path);
            out << "あ\t亜\t3000\n"
                   "おう\t王\t2000\n"
                   "おう\t追う\t2500\n"
                   "おうと\t嘔吐\t4872\n"
                   "おうと\t王都\t5551\n"
                   "おうとつ\t凹凸\t5000\n"
                   "ん\tん\t100\n";
        }
        aster::Dictionary dict;
        expect("dict-load", dict.load(path) ? "ok" : "ng", "ok");
        auto words = [&](const char *reading, size_t limit = 10) {
            std::string joined;
            for (const auto &e : dict.lookup(reading, limit)) joined += e.word + ",";
            return joined;
        };
        expect("dict-exact", words("おうと"), "嘔吐,王都,");
        expect("dict-prefix-shorter", words("おう"), "王,追う,");
        expect("dict-longer", words("おうとつ"), "凹凸,");
        expect("dict-first", words("あ"), "亜,");
        expect("dict-last", words("ん"), "ん,");
        expect("dict-missing", words("おうとう"), "");
        expect("dict-limit", words("おうと", 1), "嘔吐,");
        std::filesystem::remove(path);
    }

    if (failures == 0) std::cout << "all tests passed\n";
    return failures == 0 ? 0 : 1;
}
